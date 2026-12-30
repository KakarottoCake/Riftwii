/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* In-game Wii netplay runtime: KPAD gate, /dev/net/ip/top UDP, DI hold, shared clock, checkpoints. */
#include "wnet_hook.h"

#include <stddef.h>

#include "../rtppc.h"

typedef char wnet_ctx_size_check[sizeof(struct rt_wnet_context) == RT_WNET_CONTEXT_BYTES ? 1 : -1];
typedef char wnet_state_mod4_check[(sizeof(struct rt_wnet_state) % 4u) == 0u ? 1 : -1];
typedef char wnet_rx_align_check[(offsetof(struct rt_wnet_state, rx_buf) % 32u) == 0u ? 1 : -1];
typedef char wnet_txp_align_check[(offsetof(struct wnet_send, params) % 32u) == 0u ? 1 : -1];
typedef char wnet_txq_align_check[(offsetof(struct wnet_send, request) % 32u) == 0u && sizeof(struct wnet_send) % 32u == 0u ? 1 : -1];
typedef char wnet_request_size_check[sizeof(struct wnet_request) == 32u ? 1 : -1];
typedef char wnet_rxp_align_check[(offsetof(struct rt_wnet_state, rx_params) % 32u) == 0u ? 1 : -1];
typedef char wnet_rxf_align_check[(offsetof(struct rt_wnet_state, rx_from) % 32u) == 0u ? 1 : -1];

#define WNET_IOS_BIND 2u
#define WNET_IOS_CLOSE 3u
#define WNET_IOS_RECVFROM 12u
#define WNET_IOS_SENDTO 13u
#define WNET_IOS_GETHOSTID 16u
#define WNET_IOS_AF_INET 2u
#define WNET_IOS_NETWORK_CLEANUP 7u /* /dev/net/kd/request, as libogc's net_wc24cleanup */
#define WNET_DI_READ_CMD 0x71u
#define WNET_TICKS_PER_SEC 60750000u
/* A time limit in half seconds, up to a thousandth of a second longer: with
 * the lower 16 bits clear, one instruction loads it. */
#define WNET_HALF_SECONDS(n) (((n) * (WNET_TICKS_PER_SEC / 2u) + 0xFFFFu) & 0xFFFF0000u)

typedef int32_t (*wnet_ioctlv_async_fn)(int32_t fd, uint32_t ioctl, uint32_t in_count, uint32_t out_count,
                                        uint32_t* vec, uint32_t cb, void* arg);
typedef int32_t (*wnet_ioctl_fn)(int32_t fd, uint32_t ioctl, const void* in, uint32_t in_bytes, void* out,
                                 uint32_t out_bytes);
typedef void (*wnet_di_cb_fn)(int32_t result, uint32_t arg);
typedef void (*wnet_remote_cb_fn)(int32_t chan, int32_t result);

/* Entry trampolines in wnet_entry.S. */
int32_t wnet_replay_kpad(int32_t chan, void* status, uint32_t count, int32_t* err, uint32_t takes_error);
int32_t wnet_replay_probe(int32_t chan, uint32_t* type);
int32_t wnet_replay_unified(int32_t chan, void* status, uint32_t count);
void wnet_replay_motor(int32_t chan, uint32_t command);
int32_t wnet_replay_spkctrl(int32_t chan, uint32_t command, uint32_t cb);
int32_t wnet_replay_sendstream(int32_t chan, const void* buf, uint32_t len);
int32_t wnet_replay_canstream(int32_t chan);
int32_t wnet_replay_spkenabled(int32_t chan);
int32_t wnet_replay_info(int32_t chan, uint8_t* info, uint32_t callback);
int32_t wnet_replay_motion(int32_t chan);
int32_t wnet_replay_ipc(uint32_t* request, uint32_t callback);
void wnet_replay_read(int32_t chan, uint8_t* status);
int32_t wnet_replay_format(int32_t chan, uint32_t format);
void wnet_replay_gravity(int32_t chan, uint32_t extension, int16_t* counts);
static void wnet_wait_early_reads(struct rt_wnet_context* c, struct rt_wnet_state* st);

#ifdef RT_TARGET_PPC
__attribute__((used)) void* memcpy(void* dst, const void* src, size_t n) {
    uint8_t* d = (uint8_t*)dst;
    const uint8_t* s = (const uint8_t*)src;
    size_t i;
    for (i = 0u; i < n; ++i) d[i] = s[i];
    return dst;
}

__attribute__((used)) void* memset(void* dst, int v, size_t n) {
    uint8_t* d = (uint8_t*)dst;
    size_t i;
    for (i = 0u; i < n; ++i) d[i] = (uint8_t)v;
    return dst;
}
#endif

static uint32_t wnet_msr(void) {
    uint32_t msr;
    __asm__ volatile("mfmsr %0" : "=r"(msr));
    return msr;
}

/* Whether this call is inside an interrupt handler or its callback
 * (wnet_interrupt_context; runtime/rtleave.h has the context side). */
static __attribute__((noinline)) int wnet_in_interrupt_context(void) {
    const volatile uint32_t* const os = (const volatile uint32_t*)(uintptr_t)0x80000000u;
    return wnet_interrupt_context(os[0xE4u / 4u], os[0xD4u / 4u], wnet_msr());
}

static uint32_t wnet_irq_off(void) {
    const uint32_t msr = wnet_msr();
    __asm__ volatile("mtmsr %0" : : "r"(msr & ~RT_WNET_MSR_EE) : "memory");
    return msr;
}

static void wnet_irq_restore(uint32_t saved) {
    const uint32_t current = wnet_msr();
    const uint32_t restored = wnet_restore_interrupt_bit(current, saved);
    if (restored != current) {
        __asm__ volatile("mtmsr %0" : : "r"(restored) : "memory");
    }
}

static struct rt_wnet_state* wnet_st(const struct rt_wnet_context* c) {
    return (struct rt_wnet_state*)(uintptr_t)c->state;
}

void wnet_on_net_done(struct rt_wnet_context* c, int32_t result, void* arg) {
    struct wnet_request* const request = (struct wnet_request*)arg;
    (void)c;
    request->result = result;
    request->done = 1u;
}

/* Wait for a request already submitted to IOS to finish while briefly
 * letting interrupts run, so a caller that keeps its own interrupts off
 * (an early-SDK KPADRead) does not keep the completion callback from
 * running. Never submits another request or touches the request's buffers. */
static int wnet_wait_done(const struct wnet_request* request) {
    uint32_t msr, start;
    if (request->done) return 1;
    msr = wnet_msr();
    if ((msr & RT_WNET_MSR_EE) == 0u) wnet_irq_restore(RT_WNET_MSR_EE);
    start = rt_ticks();
    while (!request->done) {
        if ((uint32_t)(rt_ticks() - start) > WNET_HALF_SECONDS(1u)) break;
    }
    wnet_irq_restore(msr);
    return request->done != 0u;
}

/* Hands a finished request to IOS again and doesn't wait for the answer: that
 * took half a millisecond each, with the game standing still. */
static void wnet_submit(struct rt_wnet_context* c, struct wnet_request* request, uint32_t ioctl,
                        uint32_t in_cnt, uint32_t out_cnt) {
    const wnet_ioctlv_async_fn fn = (wnet_ioctlv_async_fn)(uintptr_t)c->ioctlv_async;
    request->result = -1;
    if (fn == 0 || c->net_fd < 0 || c->socket < 0) return;
    request->done = 0u;
    rt_flush(request->vec, sizeof(request->vec));
    if (fn(c->net_fd, ioctl, in_cnt, out_cnt, request->vec, c->complete_net, request) < 0) request->done = 1u;
}

/* The slot to build the next packet in, 0 while IOS still has it. */
static struct wnet_send* wnet_next_send(struct rt_wnet_state* st) {
    struct wnet_send* const send = &st->sends[st->next_send];
    return wnet_wait_done(&send->request) ? send : 0;
}

/* `send` is wnet_next_send's and holds the packet. */
static void wnet_udp_send_to(struct rt_wnet_context* c, struct rt_wnet_state* st, struct wnet_send* send,
                             size_t len, unsigned link) {
    struct wnet_endpoint* destination = &st->endpoints[link];
    if (len == 0u || len > WNET_MAX_PACKET_BYTES) return;
    len = net_seal(&destination->link, send->buf, len, sizeof(send->buf));
    if (!len) return;

    /* What never changes is there already (wnet_prepare_state). */
    send->params[0] = (uint32_t)c->socket;
    /* A real Wii's IOS refuses a send whose address says 16 bytes (Dolphin
     * doesn't check): it takes its own 8-byte form, as libogc's bind and
     * connect pass it. With 16, every in-game packet was refused, so two
     * Wiis connected in the menu and then waited for each other's input
     * on a dark screen. */
    send->params[3] = (8u << 24) | (WNET_IOS_AF_INET << 16) | destination->port;
    send->params[4] = destination->ip;

    send->request.vec[0] = (uint32_t)(uintptr_t)send->buf;
    send->request.vec[1] = (uint32_t)len;
    send->request.vec[2] = (uint32_t)(uintptr_t)send->params;

    rt_flush(send->buf, (uint32_t)len);
    rt_flush(send->params, 40u);
    wnet_submit(c, &send->request, WNET_IOS_SENDTO, 2u, 0u);
    st->next_send = (st->next_send + 1u) % WNET_SENDS;
}

static void wnet_handle_rx_packet(struct rt_wnet_context* c, struct rt_wnet_state* st, uint32_t len) {
    struct wnet_rx_info rx;
    uint32_t ack_frame;
    const uint32_t players = st->sync.peer_count;
    const uint32_t links = players + c->watcher_count;
    const uint32_t index = wnet_open_packet(st->endpoints, links, st->rx_from[1], (uint16_t)st->rx_from[0],
                                            st->rx_buf, &len, &st->stats);
    if (index == links) return;
    if (index >= players) {
        struct wnet_watch_peer* watcher = &st->watchers[index - players];
        if (!wnet_decode_watch_ack(st->rx_buf, len, &ack_frame, 0)) return;
        if (ack_frame <= st->cur_frame && (watcher->ack_frame == WNET_NO_FRAME || ack_frame > watcher->ack_frame)) {
            watcher->ack_frame = ack_frame;
            watcher->last_rx_tb = rt_ticks();
        }
        return;
    }
    /* Players are never that far apart, so only a watcher's can be refused. */
    if (!wnet_watch_has_room(wnet_be32(st->rx_buf + 8), st->rx_buf[15], st->cur_frame)) return;
    if (!wnet_decode_packet_peer(&st->sync, index, st->rx_buf, len, &rx)) return;
    if (rx.stop_requested) {
        st->stopped = 1u;
        st->stats.reason = WNET_END_PEER_LEFT;
    }
    if (rx.ckpt_valid) wnet_receive_checkpoint(st, index, &rx.ckpt);
}

static void wnet_prepare_receive(const struct rt_wnet_context* c, struct rt_wnet_state* st) {
    st->rx_params[0] = (uint32_t)c->socket;
    /* The sender's address comes back in the same 8-byte form. */
    st->rx_from[0] = (8u << 24) | (WNET_IOS_AF_INET << 16);
    st->rx_from[1] = 0u;
    st->rx.vec[0] = (uint32_t)(uintptr_t)st->rx_params;
    st->rx.vec[2] = (uint32_t)(uintptr_t)st->rx_buf;
    st->rx.vec[4] = (uint32_t)(uintptr_t)st->rx_from;

    rt_flush(st->rx_params, 8u);
    rt_invalidate(st->rx_buf, sizeof(st->rx_buf));
    /* Flush, not invalidate: IOS reads the length byte of the from
     * buffer; invalidating would drop the CPU's write and leave 0 in
     * RAM, and IOS never completes the receive. */
    rt_flush(st->rx_from, 32u);
}

/* IOS kept the receive for half a second, though it answers one at once,
 * packet or not. It never does then: four testers' Wii Sports room ended at
 * its first updates with the host's receive still out after 15 seconds,
 * while IOS went on sending for it. Closing the socket ends the receive, and
 * the spare one takes its port, so the others notice nothing. Once only. */
static __attribute__((noinline)) void wnet_change_socket(struct rt_wnet_context* c, struct rt_wnet_state* st) {
    const wnet_ioctl_fn control = (wnet_ioctl_fn)(uintptr_t)st->ios_ioctl;
    const uint32_t msr = wnet_msr();
    if (!st->spare_ready || wnet_in_interrupt_context()) return;
    st->spare_ready = 0u;
    /* IOS's answers come by interrupt. The wait before this let them in too. */
    wnet_irq_restore(RT_WNET_MSR_EE);
    st->stats.changed_socket = st->cur_frame + 1u;
    control(c->net_fd, WNET_IOS_CLOSE, st->rx_params, 4u, 0, 0u); /* its first word is the socket */
    st->stats.changed_result = control(c->net_fd, WNET_IOS_BIND, st->spare_bind, sizeof(st->spare_bind), 0, 0u);
    c->socket = (int32_t)st->spare_bind[0];
    /* An answer that still came later would end the next receive early. That
     * costs a packet at worst, which is sent again, and one made of two is
     * refused: its seal doesn't open (wnet_open_packet). Buffers of its own
     * for the spare would take more code than there is room for. */
    (void)wnet_wait_done(&st->rx);
    st->rx.done = 1u;
    wnet_irq_restore(msr);
}

/* Reads the packets that have arrived. An update's own poll (`retry` 0) waits
 * for IOS until it has one from every other console. Whether there are more is
 * left for IOS to answer while the game runs, and read at the next poll,
 * before that one asks for itself: a late packet's successor never waits
 * behind it. */
static void wnet_poll_rx(struct rt_wnet_context* c, struct rt_wnet_state* st, int retry) {
    uint32_t n;
    uint32_t fresh = 0u;
    for (n = 0u; n < 8u && !st->stopped; ++n) {
        const uint32_t left = st->rx_waiting;
        int32_t res;
        /* A timeout ends our wait, not IOS's ownership of the vectors
         * and buffers. No receiver may reuse them until done. */
        if (!wnet_wait_done(&st->rx)) {
            wnet_change_socket(c, st);
            return;
        }
        st->rx_waiting = 0u;
        if (left) {
            res = st->rx.result;
        } else {
            wnet_prepare_receive(c, st);
            wnet_submit(c, &st->rx, WNET_IOS_RECVFROM, 1u, 2u);
            if (!retry && fresh >= st->sync.peer_count) {
                st->rx_waiting = 1u;
                return;
            }
            /* On retries let lower-priority loaders run until IOS answers.
             * Waiting for a retrace would cost a frame, so the thread sleeps
             * for the answer to a question asked just after. Not for the
             * receive itself: that sleep has no time limit, and a receive IOS
             * keeps (wnet_change_socket) would hang the console for good. */
            if (retry && st->ios_ioctl && (wnet_msr() & RT_WNET_MSR_EE) && !wnet_in_interrupt_context())
                ((wnet_ioctl_fn)(uintptr_t)st->ios_ioctl)(c->net_fd, WNET_IOS_GETHOSTID, 0, 0u, 0, 0u);
            if (!wnet_wait_done(&st->rx)) {
                st->rx_waiting = 1u;
                return;
            }
            res = st->rx.result;
            ++fresh;
        }
        if (res <= 0) { /* mostly EAGAIN: nothing there */
            if (left) continue;
            break;
        }
        rt_invalidate(st->rx_buf, (uint32_t)res);
        /* Drop stale lines now, before reading what IOS wrote. */
        rt_invalidate(st->rx_from, 32u);
        if ((uint32_t)res <= WNET_MAX_PACKET_BYTES + NET_GAME_OVERHEAD) {
            wnet_handle_rx_packet(c, st, (size_t)res);
        }
    }
}

static uint32_t wnet_hash_mix(uint32_t h, uint32_t v) {
    h ^= v;
    h *= 16777619u;
    return h;
}

static void wnet_build_checkpoint(const struct rt_wnet_context* c, struct rt_wnet_state* st, uint32_t frame,
                                  const struct wnet_frame_slot* sl, struct wnet_ckpt* out) {
    uint32_t h = 2166136261u;
    uint32_t i;
    /* Only the read count every console has completed goes in: a
     * watch-only console is sent that agreed count, never the players'
     * own counts, so anything else differs there while a load is in
     * flight and reports a false mismatch. */
    const uint32_t agreed_reads = sl == 0 ? 0u : wnet_agreed_reads(sl->local_reads, sl->remote_reads);
    out->frame = frame;
    for (i = 0u; i < WNET_CKPT_WORDS; ++i) {
        const uint32_t addr = c->rng_addrs[i];
        uint32_t val = 0u;
        if (rt_in_ram(addr)) { /* 0 stands for none */
            val = *(const volatile uint32_t*)(uintptr_t)addr;
            if (frame >= c->fault_frame) val ^= 0x00010001u;
            h = wnet_hash_mix(h, val);
        }
        out->words[i] = val;
    }
    if (c->rng_addrs[0] == 0u) {
        /* Generic deterministic fingerprint fallback when no game RNG address is supplied. */
        out->words[0] = frame;
        out->words[1] = agreed_reads;
        if (sl != 0) {
            uint32_t s;
            for (s = 0u; s < c->total_players; ++s) {
                h = wnet_hash_mix(h, ((uint32_t)sl->seats[s].hold << 16) | (uint16_t)sl->seats[s].pos_x);
                h = wnet_hash_mix(h, ((uint32_t)(uint8_t)sl->seats[s].stick_x << 8) | (uint8_t)sl->seats[s].stick_y);
            }
        }
        out->words[2] = h;
        out->words[3] = st->cur_frame;
    }
    out->digest = wnet_hash_mix(h, agreed_reads);
}

static void wnet_capture_checkpoint(const struct rt_wnet_context* c, struct rt_wnet_state* st, uint32_t frame) {
    const struct wnet_frame_slot* sl = wnet_sync_get_slot(&st->sync, frame);
    st->previous_local_ckpt = st->last_local_ckpt;
    wnet_build_checkpoint(c, st, frame, sl, &st->last_local_ckpt);
    wnet_vote_delay(st);
    st->has_last_local_ckpt = 1u;
}

static void wnet_send_player_packet(struct rt_wnet_context* c, struct rt_wnet_state* st,
                                    const struct wnet_ckpt* ckpt, int stop_flag) {
    for (unsigned peer = 0; peer < st->sync.peer_count; ++peer) {
        struct wnet_send* const send = wnet_next_send(st);
        if (!send) return;
        const size_t bytes = wnet_encode_packet_peer(&st->sync, peer, send->buf, WNET_MAX_PACKET_BYTES,
                                                     ckpt, stop_flag);
        wnet_udp_send_to(c, st, send, bytes, peer);
    }
}

/* The main thread asleep (OS_THREAD_STATE_WAITING): parked at a fixed point
 * of its own code, a read it waits for, or something that waits for one. */
static int wnet_main_waits(const struct rt_wnet_context* c, struct rt_wnet_state* st, uint32_t now, uint32_t quiet) {
    const uint32_t t = st->main_thread;
    return t != 0u && *(const volatile uint16_t*)(uintptr_t)(t + 0x2C8u) == 4u &&
           wnet_sleeps_for_read(c, *(const volatile uint32_t*)(uintptr_t)(t + 0x2DCu), now, quiet, &st->picture_wait);
}

/* Give one finished read back to the game (interrupts off). */
static void wnet_hand_over(struct rt_wnet_state* st, struct rt_wnet_di_slot* ds) {
    /* Read before the slot is free: the callback can start the next read. */
    const wnet_di_cb_fn cb = (wnet_di_cb_fn)(uintptr_t)ds->cb;
    ++st->reads_released;
    ds->state = 0u;
    cb(ds->result, ds->arg); /* only a request with a callback gets a slot */
}

/* Hand back, oldest first, the reads every console has finished (the count
 * in the inputs), so a load ends at the same update everywhere. A read that
 * another console still hasn't finished after 10 seconds goes back here
 * alone (wnet_note_extra_read). In a game whose random numbers are known the
 * checks tell whether that let it run ahead; the report names the read in
 * any. It used to end netplay: two testers' Mario Super Sluggers lost each
 * other's Wii Remotes in the middle of a match. */
static void wnet_release_di_reads(struct rt_wnet_state* st, uint32_t min_completed) {
    for (;;) {
        struct rt_wnet_di_slot* pick = 0;
        uint32_t i;
        const uint32_t msr = wnet_irq_off();
        for (i = 0u; i < RT_WNET_DI_SLOTS; ++i) {
            struct rt_wnet_di_slot* ds = &st->di_slots[i];
            if (ds->state == 2u && (pick == 0 || (int32_t)(ds->seq - pick->seq) < 0)) pick = ds;
        }
        if (pick == 0 || st->reads_released >= min_completed) {
            if (pick != 0 && (uint32_t)(st->cur_frame - pick->done_frame) >= 600u) {
                wnet_note_extra_read(st, pick);
                wnet_hand_over(st, pick);
            }
            wnet_irq_restore(msr);
            return;
        }
        wnet_hand_over(st, pick);
        wnet_irq_restore(msr);
    }
}

static void wnet_swap_words(uint32_t a, uint32_t b, uint32_t bytes) {
    uint32_t* const first = (uint32_t*)(uintptr_t)a;
    uint32_t* const second = (uint32_t*)(uintptr_t)b;
    uint32_t i;
    for (i = 0u; i < bytes / 4u; ++i) {
        const uint32_t word = first[i];
        first[i] = second[i];
        second[i] = word;
    }
}

/* One local Remote's status with Motion Plus. The library works on the
 * channel's own block, so a guest's seat lends its block to the Remote's
 * channel for the call. Every reading is taken, as each turns the direction
 * a little further. Returns the read's result, its newest status at the
 * start of st->readings. */
static int32_t wnet_read_motion(struct rt_wnet_context* c, struct rt_wnet_state* st, uint32_t phys, int32_t* err) {
    struct wnet_motion_state* const motion = st->motion;
    struct wnet_motion* const reading = &motion->local[phys];
    const uint32_t work = *(const volatile uint32_t*)(uintptr_t)motion->work_pointer;
    const uint32_t seat = c->local_start + phys;
    const int lend = seat != phys && (work & 3u) == 0u && rt_in_ram(work) &&
                     rt_in_ram(work + WNET_MOTION_WORK_HEADER + 4u * motion->channel_bytes - 1u);
    const uint32_t native = work + phys * motion->channel_bytes;
    const uint32_t lent = work + seat * motion->channel_bytes;
    volatile uint8_t* const native_ready = (volatile uint8_t*)(uintptr_t)(native + motion->ready_offset);
    int32_t result;
    if (lend) {
        /* A finished write to the Remote is reported to its channel's block. */
        if (*native_ready != 0u) *(volatile uint8_t*)(uintptr_t)(lent + motion->ready_offset) = *native_ready;
        wnet_swap_words(native + WNET_MOTION_WORK_HEADER, lent + WNET_MOTION_WORK_HEADER, motion->channel_bytes);
    }
    result = wnet_replay_kpad((int32_t)phys, st->readings, WNET_KPAD_ASKED, err, c->kpad_takes_error);
    if (lend) {
        wnet_swap_words(native + WNET_MOTION_WORK_HEADER, lent + WNET_MOTION_WORK_HEADER, motion->channel_bytes);
        *native_ready = 0u;
    }
    reading->mode = (uint8_t)wnet_replay_motion((int32_t)phys);
    if (result > 0 && *err == 0) wnet_kpad_to_motion(st->readings + motion->result_offset, reading);
    return result;
}

static void wnet_sample_local(struct rt_wnet_context* c, struct rt_wnet_state* st,
                              struct wnet_seat_input out[WNET_MAX_SEATS]) {
    uint32_t phys;
    const struct wnet_frame_slot* previous = wnet_sync_get_slot(&st->sync, st->sync.latest_local_frame);
    st->in_sampler = 1u;
    for (phys = 0u; phys < c->local_count && phys < WNET_MAX_SEATS; ++phys) {
        uint32_t probe_dev = WNET_DEV_NONE;
        int32_t probe_res;
        int32_t kpad_err = 0;
        int32_t kpad_res;
        uint32_t i;
        for (i = 0u; i < WNET_KPAD_SAMPLE_BYTES; ++i) st->readings[i] = 0u; /* the newest: a failed read leaves it */
        probe_res = wnet_replay_probe((int32_t)phys, &probe_dev);
        if (st->motion != 0) {
            kpad_res = wnet_read_motion(c, st, phys, &kpad_err);
        } else {
            kpad_res = wnet_replay_kpad((int32_t)phys, st->readings, WNET_KPAD_ASKED, &kpad_err, c->kpad_takes_error);
        }
        const uint32_t seat = st->sync.map.local_start + phys;
        const struct wnet_seat_input* const before = previous ? &previous->seats[seat] : 0;
        wnet_kpad_to_input(st->readings, c->kpad_status_bytes, kpad_res, probe_res, probe_dev, before, &out[phys]);
        wnet_add_older_readings(st->readings, c->kpad_status_bytes, kpad_res, &out[phys]);
        /* The emulated remote can report "not ready" (-2) for the first few
         * frames of a launch. Games treat a probe of -2 as no controller yet
         * and some then stop calling KPADRead until it becomes ready; that
         * would freeze this console's gate before the remote ever is. Agree
         * the same connected rest pose the startup frames already use and
         * let the real status take over once the remote is ready. A game
         * that reads only connected Remotes (connected_sweep) stops for good
         * when all are gone, as they are for a moment after a launch from the
         * menu, and no update could bring them back: there the pose stands
         * for a missing one too, and its player stands still until it's back. */
        if (out[phys].wpad_err == -2 || (out[phys].wpad_err != 0 && st->connected_sweep))
            wnet_rest_pose(&out[phys], before);
    }
    out[0].music = st->pending_music;
    /* A position stands until the game asks again; a beat is this update's. */
    if (st->tempo_offset != 0) st->pending_music = 0u;
    st->in_sampler = 0u;
}

/* The audio queries already consumed local sequence events. Replace only
 * their game-facing results, before the game's replay override. */
void wnet_on_beat(struct rt_wnet_context* context, uint8_t* small_data, uint32_t* result) {
    if (!(context->flags & RT_WNET_FLAG_ACTIVE)) return;
    struct rt_wnet_state* state = (struct rt_wnet_state*)(uintptr_t)context->state;
    uint16_t* tempo = (uint16_t*)(small_data + state->tempo_offset);
    uint8_t* beat = small_data + state->beat_offset;
    const uint32_t agreed = state->cur_slot.seats[0].music;
    if (state->tempo_offset == 0) {
        /* The function's answer is the playing position itself. */
        if (context->role == WNET_ROLE_HOST) state->pending_music = *result & ~(WNET_MUSIC_STEP - 1u);
        *result = agreed;
        return;
    }
    if (context->role == WNET_ROLE_HOST) {
        state->pending_music = ((uint32_t)*tempo << 16) | ((uint32_t)beat[0] << 8) | beat[1];
    }
    *tempo = agreed ? (uint16_t)(agreed >> 16) : 120u;
    beat[0] = (uint8_t)(agreed >> 8);
    beat[1] = (uint8_t)agreed;
}

uint32_t wnet_native_drop_addr(void);

/* Only restore a slot if it still contains our substitute. The game may
 * already have removed or replaced its handler during shutdown. */
static void wnet_native_slot(uint32_t slot, uint32_t* saved, uint32_t drop, uint32_t stopped) {
    volatile uint32_t* handler = (volatile uint32_t*)(uintptr_t)slot;
    const uint32_t current = *handler;
    if (stopped) {
        if (current == drop) *handler = *saved;
    } else if (current != drop) {
        *saved = current;
        *handler = drop;
    }
}

/* A physical Remote fires WPAD callbacks on its own channel number, while
 * the same console's game channel can belong to another seat. Mute every
 * console's native callbacks and remember the game's handlers so netplay can
 * drive all seats from the agreed input at the frame gate (a host's native
 * callback arrived at a different update than the guest's synthetic one and
 * Mario Party 9 split on the remote-reset dialog). When play ends, give the
 * physical channels back their handlers. */
static void wnet_route_native(const struct rt_wnet_context* c, struct rt_wnet_state* st) {
    const uint32_t drop = wnet_native_drop_addr();
    uint32_t chan;
    for (chan = 0u; chan < c->local_count && chan < WNET_MAX_SEATS; ++chan) {
        uint32_t slot;
        if (c->kpad_connect != 0u) {
            slot = c->kpad_connect + chan * c->kpad_stride;
            wnet_native_slot(slot, &st->native_connect_cb[chan], drop, st->stopped);
        }
        if (c->extension_table != 0u) {
            const uint32_t block = *(const volatile uint32_t*)(uintptr_t)(c->extension_table + chan * 4u);
            if (!rt_in_ram(block)) continue;
            slot = block + c->extension_offset + 4u;
            if (c->kpad_connect == 0u) {
                wnet_native_slot(slot, &st->native_connect_cb[chan], drop, st->stopped);
            }
            slot = block + c->extension_offset;
            /* The library empties this one when the channel's own Remote
             * connects, which on a guest isn't the seat's: keep the game's.
             * Super Mario Galaxy 2 missed player 1's Nunchuk there and asked
             * for it on the guest only. */
            if (!st->stopped && st->announced[chan] && st->native_ext_cb[chan] &&
                *(volatile uint32_t*)(uintptr_t)slot == 0u)
                *(volatile uint32_t*)(uintptr_t)slot = drop;
            wnet_native_slot(slot, &st->native_ext_cb[chan], drop, st->stopped);
        }
    }
}

static uint32_t wnet_connect_cb(const struct rt_wnet_context* c, const struct rt_wnet_state* st, uint32_t seat) {
    uint32_t block;
    if (seat < c->local_count) return st->native_connect_cb[seat];
    if (c->kpad_connect != 0u)
        return *(const volatile uint32_t*)(uintptr_t)(c->kpad_connect + seat * c->kpad_stride);
    if (c->extension_table == 0u) return 0u;
    block = *(const volatile uint32_t*)(uintptr_t)(c->extension_table + seat * 4u);
    if (!rt_in_ram(block)) return 0u;
    return *(const volatile uint32_t*)(uintptr_t)(block + c->extension_offset + 4u);
}

static uint32_t wnet_extension_cb(const struct rt_wnet_context* c, const struct rt_wnet_state* st, uint32_t seat) {
    uint32_t block;
    if (c->extension_table == 0u) return 0u;
    if (seat < c->local_count) return st->native_ext_cb[seat];
    block = *(const volatile uint32_t*)(uintptr_t)(c->extension_table + seat * 4u);
    if (!rt_in_ram(block)) return 0u;
    return *(const volatile uint32_t*)(uintptr_t)(block + c->extension_offset);
}

/* Answer what the game asked of a player's Remote (wnet_on_info,
 * wnet_on_speaker_control), the same on every console, or say that the
 * Remote has gone. The SDK calls these from an interrupt, so games expect
 * nothing to run in between. */
static void wnet_answer(uint32_t* slot, uint32_t seat, int32_t result) {
    const uint32_t callback = *slot;
    *slot = 0u; /* first, as the callback may ask again */
    if (callback != 0u) ((wnet_remote_cb_fn)(uintptr_t)callback)((int32_t)seat, result);
}

static void wnet_answer_remotes(struct rt_wnet_state* st) {
    const uint32_t msr = wnet_irq_off();
    uint32_t seat;
    for (seat = 0u; seat < WNET_MAX_SEATS; ++seat) {
        const int32_t result = st->cur_slot.seats[seat].dev_type == WNET_DEV_NONE ? -1 : 0;
        wnet_answer(&st->info_cb[seat], seat, result);
        if (st->stopped || wnet_speaker_due(st->cur_frame, st->connected_at[seat]))
            wnet_answer(&st->speaker_cb[seat], seat, result);
    }
    wnet_irq_restore(msr);
}

/* Tell the game about seat connections and attachments. Some games register
 * their extension handler only after connection, and Galaxy 2 waits for that
 * handler even when both the probe and the sample report a Nunchuk; the first
 * Galaxy also checks them again minutes later and shows an error when player
 * one's Remote and Nunchuk do not match the other console's. All native
 * callbacks are muted above, so netplay announces every seat on every
 * console from the same agreed slot. */
static void wnet_notify_seats(const struct rt_wnet_context* c, struct rt_wnet_state* st) {
    typedef void (*notify_fn)(int32_t, int32_t);
    uint32_t seat;
    wnet_route_native(c, st);
    for (seat = 0u; seat < c->total_players && seat < WNET_MAX_SEATS; ++seat) {
        const uint8_t device = st->cur_slot.seats[seat].dev_type;
        const uint8_t kind = (uint8_t)(device + 1u); /* zero means disconnected */
        uint32_t callback;
        if (st->announced[seat] == kind) continue;
        if ((!kind || !st->announced[seat]) && (c->kpad_connect || c->extension_table)) {
            callback = wnet_connect_cb(c, st, seat);
            if (!rt_in_ram(callback)) continue;
            ((notify_fn)(uintptr_t)callback)(seat, kind ? 0 : -1);
            /* A connect handler often registers the extension handler, so
             * take the game's new handlers before announcing the extension. */
            wnet_route_native(c, st);
            st->announced[seat] = kind ? WNET_DEV_CORE + 1u : 0u;
            st->connected_at[seat] = (uint8_t)st->cur_frame;
        }
        if (kind && c->extension_table && (device != WNET_DEV_CORE || st->announced[seat] > 1u)) {
            callback = wnet_extension_cb(c, st, seat);
            if (!rt_in_ram(callback)) continue;
            ((notify_fn)(uintptr_t)callback)(seat, device);
        }
        st->announced[seat] = kind;
    }
    wnet_route_native(c, st);
}

static uint32_t wnet_motion_slot(const struct wnet_motion_state* motion, uint32_t chan, uint32_t offset) {
    return motion->kpad_block + chan * motion->kpad_stride + offset;
}

static uint8_t wnet_motion_asked(const struct wnet_motion_state* motion, uint32_t seat) {
    return *(const volatile uint8_t*)&motion->asked[seat];
}

static uint32_t wnet_motion_callback(const struct wnet_motion_state* motion, uint32_t seat) {
    return *(const volatile uint32_t*)&motion->game_cb[seat];
}

/* The game asks each channel for a Motion Plus mode and waits for a callback.
 * Only a channel with a Remote of its own ever gets one, so another player's
 * was switched on again and again (Wii Sports Resort's blinking "OK!").
 * Every console tells the game about every seat from the shared input
 * instead, and a guest's Remote is switched as its seat's player was. */
static void wnet_share_motion_modes(const struct rt_wnet_context* c, struct rt_wnet_state* st) {
    struct wnet_motion_state* const motion = st->motion;
    const struct wnet_motion* row;
    uint32_t seat;
    if (motion == 0) return;
    for (seat = 0u; seat < c->local_count; ++seat) {
        *(volatile uint8_t*)(uintptr_t)wnet_motion_slot(motion, seat, motion->wanted_offset) =
            wnet_motion_asked(motion, st->stopped ? seat : seat + c->local_start);
        *(volatile uint32_t*)(uintptr_t)wnet_motion_slot(motion, seat, motion->callback_offset) =
            st->stopped ? wnet_motion_callback(motion, seat) : wnet_native_drop_addr();
    }
    if (st->stopped) return;
    row = wnet_motion_row(&st->sync, st->cur_frame);
    for (seat = 0u; seat < c->total_players; ++seat) {
        const uint32_t callback = wnet_motion_callback(motion, seat);
        const int32_t news = wnet_motion_news(&motion->changing[seat], wnet_motion_asked(motion, seat),
                                              row[seat].mode, st->cur_slot.seats[seat].dev_type != WNET_DEV_NONE);
        if (news >= 0 && rt_in_ram(callback)) ((wnet_remote_cb_fn)(uintptr_t)callback)((int32_t)seat, news);
    }
}

/* WPAD's "which Motion Plus mode is this channel in": the library's own
 * questions, from its interrupt and while a local Remote is read, are about
 * the Remote; the game's are about the seat. */
int32_t wnet_on_motion_mode(struct rt_wnet_context* c, int32_t chan) {
    struct rt_wnet_state* st = wnet_st(c);
    if (st->motion == 0 || st->stopped || st->in_sampler || !st->gate_started ||
        wnet_in_interrupt_context())
        return wnet_replay_motion(chan);
    if ((uint32_t)chan >= c->total_players) return 0;
    return wnet_motion_row(&st->sync, st->cur_frame)[chan].mode;
}

static void wnet_send_to_watchers(struct rt_wnet_context* c, struct rt_wnet_state* st, uint32_t agreed_frame,
                                  int stop_flag) {
    uint32_t now_tb;
    uint32_t i;
    if (c->role != WNET_ROLE_HOST || c->watcher_count == 0u) return;
    now_tb = rt_ticks();
    for (i = 0u; i < WNET_MAX_WATCHERS; ++i) {
        struct wnet_watch_peer* w = &st->watchers[i];
        const struct wnet_ckpt* ck;
        struct wnet_send* send;
        size_t n;
        if (!w->active || w->dropped) continue;
        if (!stop_flag) {
            if ((w->ack_frame != WNET_NO_FRAME && w->ack_frame >= agreed_frame) || w->last_rx_tb == 0u)
                w->last_rx_tb = now_tb;
            if (!wnet_watch_should_send(&st->sync, w, agreed_frame, now_tb, c->ticks_per_frame)) continue;
        }
        send = wnet_next_send(st);
        if (!send) return;
        ck = stop_flag ? 0 : wnet_watch_checkpoint(st, w->ack_frame);
        n = wnet_encode_watch_packet(&st->sync, w, agreed_frame, send->buf, WNET_MAX_PACKET_BYTES, ck, stop_flag);
        if (n > 0u) {
            wnet_udp_send_to(c, st, send, n, st->sync.peer_count + i);
            w->last_tx_tb = now_tb;
        }
    }
}

static void wnet_send_watch_ack(struct rt_wnet_context* c, struct rt_wnet_state* st, uint32_t now_tb) {
    size_t n;
    struct wnet_send* const send = wnet_next_send(st);
    if (!send || st->sync.remote_recv_frame == WNET_NO_FRAME) return;
    if ((uint32_t)(now_tb - st->watch_last_ack_tb) < (c->ticks_per_frame * 4u)) return;
    n = wnet_encode_watch_ack(&st->sync, (uint16_t)c->local_port, send->buf, sizeof(send->buf));
    if (n > 0u) {
        /* Do not acknowledge past a checkpoint still needed for replay. */
        const uint32_t next = st->last_ckpt_frame + RT_WNET_CKPT_INTERVAL;
        if (st->sync.remote_recv_frame >= next) wnet_put_be32(send->buf + 4, next - 1u);
        wnet_udp_send_to(c, st, send, n, 0);
        st->watch_last_ack_tb = now_tb;
    }
}

static void wnet_save_stats(const struct rt_wnet_context* context, struct rt_wnet_state* state) {
    int fd;
    unsigned bytes = offsetof(struct wnet_stats, history);
    /* IOS's answer comes by interrupt. */
    if ((wnet_msr() & RT_WNET_MSR_EE) == 0u) return;
    if (!state->stats_open || state->history_saved) return;
    fd = ((int (*)(const char*, int))state->stats_open)(state->stats_path, 2);
    if (fd < 0) return;
    state->stats.frames = state->cur_frame;
    state->stats.delay = context->delay;
    if (state->desynced) {
        state->stats.history.checksum = wnet_history_checksum(&state->stats);
        bytes = sizeof(state->stats);
    }
    ((int (*)(int, const void*, int))state->stats_write)(fd, &state->stats, bytes);
    ((int (*)(int))state->stats_close)(fd);
    /* Later menu-exit stages must not overwrite the frozen game. */
    if (state->desynced) state->history_saved = 1u;
}

static void wnet_save_stage(const struct rt_wnet_context* context, struct rt_wnet_state* state, uint32_t stage) {
    state->stats.stage = stage;
    wnet_save_stats(context, state);
}

/* Switch to the game's own controllers and clock before invoking any
 * callbacks. Reads still owned by IOS pass straight through on completion. */
static void wnet_stop(struct rt_wnet_context* context, struct rt_wnet_state* state, int notify) {
    const uint32_t saved = wnet_irq_off();
    if (!wnet_disable_sync(context, state)) {
        wnet_irq_restore(saved);
        return;
    }
    wnet_route_native(context, state);
    wnet_share_motion_modes(context, state);
    wnet_irq_restore(saved);
    if (state->stats.stage == WNET_STAGE_LEAVING) wnet_save_stats(context, state);
    wnet_release_di_reads(state, 0xFFFFFFFFu);
    wnet_answer_remotes(state);

    /* Never borrow a suspended gate's packet buffers or enable interrupts
     * inside shutdown. Lost or skipped notices fall back to the timeout. An
     * update itself may be asked for with interrupts off, as Wii Sports does:
     * its console left without a word, and the others waited 15 seconds. */
    if (!notify || (state->stats.stage == WNET_STAGE_LEAVING && !(saved & RT_WNET_MSR_EE))) return;
    if (wnet_next_send(state) && context->role != WNET_ROLE_WATCH) {
        /* With the checkpoint that differed: the others may still miss it. */
        wnet_send_player_packet(context, state, state->desynced ? &state->last_local_ckpt : 0, 1);
        wnet_send_to_watchers(context, state, state->cur_frame, 1);
    }
    wnet_save_stats(context, state);
}

/* The game restarts IOS next. Nintendo's games shut the network down before
 * that; this one doesn't know it is on. Two real consoles froze going to the
 * Wii Menu with it still open (Dolphin doesn't mind). */
static void wnet_close_network(struct rt_wnet_context* context, struct rt_wnet_state* state) {
    const wnet_ioctl_fn control = (wnet_ioctl_fn)(uintptr_t)state->ios_ioctl;
    int device;
    uint32_t i;
    /* The loader sets both or neither. */
    if (!state->stats_open || context->net_fd < 0) return;
    /* The last sends, which say that this console left, and a receive. */
    for (i = 0u; i < WNET_SENDS; ++i) (void)wnet_wait_done(&state->sends[i].request);
    if (wnet_wait_done(&state->rx)) state->rx_waiting = 0u;
    state->rx_params[0] = (uint32_t)context->socket;
    control(context->net_fd, WNET_IOS_CLOSE, state->rx_params, 4u, 0, 0u);
    ((int (*)(int))state->stats_close)(context->net_fd);
    context->net_fd = -1;
    wnet_save_stage(context, state, WNET_STAGE_CLOSED);
    device = ((int (*)(const char*, int))state->stats_open)(state->network_path, 0);
    /* If it did not open, IOS answers these with an error. */
    control(device, WNET_IOS_NETWORK_CLEANUP, 0, 0u, state->rx_buf, 32u);
    ((int (*)(int))state->stats_close)(device);
    wnet_save_stage(context, state, WNET_STAGE_NETWORK_OFF);
}

void wnet_on_leave(struct rt_wnet_context* context) {
    struct rt_wnet_state* state = wnet_st(context);
    state->stats.stage = WNET_STAGE_LEAVING;
    wnet_stop(context, state, state->gate_started && !state->in_wnet);
    wnet_save_stage(context, state, WNET_STAGE_STOPPED);
    /* Also when the shared game ended earlier and this console went on alone,
     * and even with a request IOS never answered: closing ends it. */
    if (wnet_msr() & RT_WNET_MSR_EE) wnet_close_network(context, state);
}

/* The game's other threads that could run now, up to one for a yes. With
 * `give_up`, those are noted as always busy instead. */
static int wnet_threads_have_work(struct rt_wnet_state* st, int give_up) {
    uint32_t thread = *(const volatile uint32_t*)(uintptr_t)0x800000DCu; /* the SDK's list of threads */
    uint32_t n;
    for (n = 0u; n < 64u && rt_in_ram(thread); ++n) {
        const volatile uint32_t* const words = (const volatile uint32_t*)(uintptr_t)thread;
        const uint32_t state = *(const volatile uint16_t*)(uintptr_t)(thread + 0x2C8u);
        const int ready = state == 1u && (int32_t)words[0x2CCu / 4u] <= 0; /* waits for the CPU, not suspended */
        uint32_t* slot;
        uint32_t* noted = 0;
        uint32_t* free_slot = 0;
        for (slot = st->busy_threads; slot < st->busy_threads + WNET_BUSY_THREADS; ++slot) {
            if (*slot == thread) noted = slot;
            if (*slot == 0u) free_slot = slot;
        }
        if (noted != 0) {
            if (!ready) *noted = 0u;
        } else if (ready && thread != st->main_thread) {
            if (!give_up) return 1;
            if (free_slot != 0) *free_slot = thread;
            /* For the report: which thread, by its place in the game. */
            ++st->stats.gave_up;
            st->stats.gave_up_priority = words[0x2D0u / 4u];
            st->stats.gave_up_pc = words[0x198u / 4u];
            st->stats.gave_up_lr = words[0x84u / 4u];
        }
        thread = words[0x2FCu / 4u];
    }
    return 0;
}

typedef void (*wnet_sleep_thread_fn)(uint32_t queue);

/* Whether a read of the game waits in the drive's queue behind one that isn't
 * shared, a piece of music. Mario Party 8 loads a file piece after piece, and
 * a piece that came a few updates later on one console split the games. */
static int wnet_read_waits(const struct rt_wnet_state* st) {
    return st->first_waiting != 0u && wnet_reads_out(st->di_slots, ~1u) == 0u &&
           ((uint32_t (*)(void))(uintptr_t)st->first_waiting)() != 0u;
}

/* In a wait the others go on hearing from this console, once in `frames`
 * frames: a player's packet with `report`, or a spectator's acknowledgement.
 * Returns when the last one went. */
static __attribute__((noinline)) uint32_t wnet_send_in_wait(struct rt_wnet_context* c, struct rt_wnet_state* st,
                                                            uint32_t now, uint32_t last_tx, uint32_t frames,
                                                            const struct wnet_ckpt* report) {
    if ((uint32_t)(now - last_tx) < c->ticks_per_frame * frames) return last_tx;
    if (c->role == WNET_ROLE_WATCH) {
        wnet_send_watch_ack(c, st, now);
    } else {
        wnet_send_player_packet(c, st, report, 0);
    }
    return now;
}

/* Wait for the requests in one of `states` (a bit each) to end, with bit 0 also
 * for one to begin (wnet_read_waits); with none, until `count` reads have ended
 * in all. The game can read its controllers with interrupts off, and requests
 * end in one. */
static __attribute__((noinline)) void wnet_wait_states(struct rt_wnet_context* c, struct rt_wnet_state* st,
                                                       uint32_t states, uint32_t count) {
    const uint32_t start = rt_ticks();
    const uint32_t msr = wnet_msr();
    uint32_t last_tx = start;
    while (!st->stopped && (wnet_reads_out(st->di_slots, states & ~1u) != 0u ||
                            (st->local_reads_completed & WNET_READS_MASK) < count ||
                            ((states & 1u) != 0u && wnet_read_waits(st)))) {
        const uint32_t now = rt_ticks();
        wnet_irq_restore(RT_WNET_MSR_EE);
        /* A disc that gives trouble. The others have their read by now, so
         * the games are no longer the same: end netplay, as for a console
         * that no longer answers. */
        if ((uint32_t)(now - start) > WNET_HALF_SECONDS(10u)) {
            st->stopped = 1u;
            st->stats.reason = WNET_END_DISC;
            /* A watcher can be short of the agreed count with no read
             * outstanding. Keep the evidence in the unused checkpoint. */
            st->stats.own_words[0] = count;
            st->stats.own_words[1] = st->local_reads_completed & WNET_READS_MASK;
            st->stats.own_words[2] = st->reads_started;
            st->stats.own_words[3] = st->reads_released;
            st->stats.other_words[0] = 1u; /* these are filled in: a count can be 0 */
            break;
        }
        if (!st->in_wnet) continue;
        last_tx = wnet_send_in_wait(c, st, now, last_tx, 4u, 0);
        wnet_poll_rx(c, st, 1);
    }
    wnet_irq_restore(msr);
}

/* Whether the game's own thread runs, not another or an interrupt on it. */
static int wnet_on_game_thread(const struct rt_wnet_state* st) {
    return *(const volatile uint32_t*)(uintptr_t)0x800000E4u == st->main_thread && !wnet_in_interrupt_context();
}

/* The loop in which Donkey Kong Country Returns loads one file at once,
 * without an update or a look at the clock (find_force_load_loop): each time
 * round, what it has begun is finished first. Left to wnet_release_stale_di,
 * every piece took two seconds, and after ten the game's own watchdog
 * started it again. Mario Party 8's look at whether a read is done
 * (find_read_status) too: it waits for files in loops that ask, and no update
 * may fall in its work, which takes each console its own time. Its other
 * threads and its interrupts ask too, for nothing in step. Returns r3 for
 * the game. */
uint32_t wnet_on_force_load(struct rt_wnet_context* c, uint32_t r3) {
    struct rt_wnet_state* st = wnet_st(c);
    if ((c->flags & RT_WNET_FLAG_DI_HOLD) == 0u || wnet_in_interrupt_context()) return r3;
    /* The game thread is only known from the first update on. */
    if (st->main_thread != 0u && *(const volatile uint32_t*)(uintptr_t)0x800000E4u != st->main_thread) return r3;
    /* Before the first update there is no network to keep up meanwhile. */
    st->wnet_thread = st->main_thread;
    st->in_wnet = st->gate_started;
    wnet_wait_states(c, st, 1u | (1u << 1) | (1u << WNET_DI_EARLY) | (1u << WNET_DI_COMMAND), 0u);
    st->in_wnet = 0u;
    wnet_release_di_reads(st, 0xFFFFFFFFu);
    return r3;
}

/* In a long load of game_loads_in_small_reads, the reads the game has begun
 * by this update go back to it now, as soon as this console has them. The
 * others begin the same ones by the same update, so nobody has to say when
 * they are done; the inputs hold the consoles together as always. */
static void wnet_finish_small_reads(struct rt_wnet_context* c, struct rt_wnet_state* st) {
    uint32_t begun;
    /* A read asked for just before this update may still wait behind a
     * command to the drive, for a time of this console's own: that ends
     * first, so that all count the same reads. */
    wnet_wait_early_reads(c, st);
    begun = wnet_reads_out(st->di_slots, (1u << 1) | (1u << 2));
    if (!wnet_long_load(&st->loading, begun)) return;
    wnet_wait_states(c, st, 1u << 1, 0u);
    if (!st->stopped) wnet_release_di_reads(st, st->reads_released + begun);
}

/* A game loads and unpacks on background threads, and its game thread sees
 * the job done whenever this console got there: Wii Sports Resort started
 * its random numbers ten updates apart. So at each update the background
 * threads first finish what they can do; the reads they then wait for come
 * back at an agreed update again. One of its start-up files takes over a
 * second to unpack; a thread that is still busy after five seconds isn't
 * waited for until it has slept. */
static void wnet_settle_threads(struct rt_wnet_context* c, struct rt_wnet_state* st) {
    const uint32_t start = rt_ticks();
    uint32_t last_tx = start;
    uint32_t woke = start;
    uint32_t took = 0u;
    /* The wait could not let them run. Mario Party 8 reads the controllers,
     * and so updates, in the retrace interrupt: no thread runs until that
     * returns, and to sleep there, with no thread running, was a crash. */
    if (st->poll_ioctlv == 0u || wnet_in_interrupt_context()) return;
    while (!st->stopped && wnet_threads_have_work(st, 0)) {
        const uint32_t now = rt_ticks();
        if ((uint32_t)(now - start) > WNET_HALF_SECONDS(10u)) {
            (void)wnet_threads_have_work(st, 1);
            break;
        }
        last_tx = wnet_send_in_wait(c, st, now, last_tx, 4u, 0);
        /* A short job ends within a few polls. For a longer one the poll
         * itself would take most of the time: sleep to the next retrace, and
         * look for as long again. A thread that asks over and over whether
         * something is done sleeps for a moment each time; with one look a
         * retrace it was hardly ever seen asleep (the thread that waits for
         * files in London 2012's movies: half of all waits there). The looks
         * take a seventh of a long job's time: Wii Sports Resort's unpacking
         * at the start went from 1.05 to 1.2 seconds. */
        if ((uint32_t)(now - woke) >> 17 != 0u && c->os_sleep_thread != 0u) { /* 2.2 ms */
            ((wnet_sleep_thread_fn)(uintptr_t)c->os_sleep_thread)(c->retrace_queue);
            ++st->stats.settle_refreshes;
            woke = rt_ticks();
        }
        wnet_poll_rx(c, st, 1);
        took = rt_ticks() - start;
    }
    if (took != 0u) {
        ++st->stats.settled;
        st->stats.settle_time += took / 64u;
        if (took > st->stats.settle_longest) st->stats.settle_longest = took;
    }
}

/* Sample at the checkpoint gate: inputs have arrived, but no callbacks for
 * this update have run. Append releases and the actual returned samples to
 * that same row until the next gate (including clock-driven updates). */
static void wnet_record_gate(const struct rt_wnet_context* context, struct rt_wnet_state* state,
                             struct wnet_update_log* row, int checkpoint) {
    struct wnet_history* history = &state->stats.history;
    const uint32_t frame = state->cur_frame;
    const uint32_t address = context->rng_addrs[0];
    const uint32_t period = context->ticks_per_frame;
    uint32_t steps = 0;
    unsigned index;
    if (rt_in_ram(address)) {
        row->random_word = checkpoint ? state->last_local_ckpt.words[0] : *(const volatile uint32_t*)(uintptr_t)address;
    }
    /* Look up, never allocate or advance, the main thread's clock. */
    for (index = 0; index < WNET_PRE_CLOCK_SLOTS; ++index) {
        if (state->pre_clock[index].thread == state->main_thread) steps = state->pre_clock[index].reads;
    }
    const uint64_t seed = ((uint64_t)context->clock_seed_hi << 32) | context->clock_seed_lo;
    const uint64_t clock = seed + wnet_game_time(wnet_pre_gate_time(steps, period), wnet_frame_time(frame, period), period);
    row->clock_hi = clock >> 32;
    row->clock_lo = (uint32_t)clock;
    row->delay = context->delay;
    row->started = state->reads_started;
    row->completed = state->local_reads_completed;
    row->released = state->reads_released;
    for (index = 0; index < WNET_ASYNC_SLOTS; ++index) {
        if (state->async_names[index] && !(state->async_local & (1u << index))) row->pending |= 1u << index;
    }
    /* The blob uses soft float. Take the first available reading without
     * triggering a lazy FPU switch or disturbing the game's register. */
    if (!frame) history->fpscr = 0xFFFFFFFFu;
    if (history->fpscr == 0xFFFFFFFFu && (wnet_msr() & 0x2000u)) {
        uint32_t scratch[4] __attribute__((aligned(8)));
        __asm__ volatile("stfd 0,0(%0)\n mffs 0\n stfd 0,8(%0)\n lfd 0,0(%0)" : : "b"(scratch) : "memory");
        history->fpscr = scratch[3];
    }
    if (!checkpoint) return;
    history->address = address;
    history->flags = context->flags;
    history->players = context->total_players;
    const struct wnet_motion_state* motion = state->motion;
    if (!motion) return;
    const uint32_t work = *(const volatile uint32_t*)(uintptr_t)motion->work_pointer;
    for (index = 0; index < context->total_players; ++index) {
        history->asked[index] = motion->asked[index];
        history->changing[index] = motion->changing[index];
        history->mode[index] = wnet_motion_row(&state->sync, frame)[index].mode;
        const uint32_t flag = work + index * motion->channel_bytes + motion->measuring_offset;
        history->measuring[index] = 255u;
        if (motion->measuring_offset && rt_in_ram(flag)) /* nor with no work area yet */
            history->measuring[index] = *(const volatile uint8_t*)(uintptr_t)flag;
    }
}

static void wnet_advance_frame(struct rt_wnet_context* c, struct rt_wnet_state* st) {
    struct wnet_seat_input local_in[WNET_MAX_SEATS];
    const uint32_t frame = st->cur_frame;
    const uint32_t target = frame + c->delay;
    const int is_watch = c->role == WNET_ROLE_WATCH;
    const int need_ckpt = (frame > 0u && (frame % RT_WNET_CKPT_INTERVAL) == 0u);
    const uint32_t due = wnet_check_due(frame, is_watch);
    const struct wnet_ckpt* report = st->has_last_local_ckpt ? &st->last_local_ckpt : 0;
    uint32_t i;
    uint32_t last_tx_tb;
    uint32_t wait_start_tb;
    int waited = 0;
    uint32_t idle_tb; /* when the update began, moved on by the time only spent waiting */

    if (st->stopped) {
        /* Ended between two updates (wnet_wait_early_reads): the game's own
         * controllers and clock come back here. */
        wnet_stop(c, st, 1);
        return;
    }
    idle_tb = rt_ticks();
    wnet_note_pause(st, idle_tb - st->released_tb, c->ticks_per_frame);
    struct wnet_update_log* row = wnet_record_update(&st->stats, frame);
    if (!row) return;
    /* Include arrivals in this update's relay, not the following one. */
    wnet_poll_rx(c, st, 0);
    if (!is_watch && !st->stopped && wnet_input_due(&st->sync, target)) {
        for (i = 0u; i < WNET_MAX_SEATS; ++i) {
            local_in[i].dev_type = WNET_DEV_NONE;
            local_in[i].wpad_err = -1;
        }

        wnet_sample_local(c, st, local_in);
        (void)wnet_sync_record_local(&st->sync, target, local_in,
                                     (st->local_reads_completed & WNET_READS_MASK) | (st->async_local << 24));

        if (wnet_sync_should_send(&st->sync, target, 0)) {
            wnet_send_player_packet(c, st, report, 0);
        }
    }

    wnet_note_lead(st);
    wait_start_tb = rt_ticks();
    last_tx_tb = wait_start_tb;
    while (!st->stopped && !st->desynced) {
        const int inputs_ready = wnet_sync_frame_ready(&st->sync, frame);
        uint32_t now_tb;
        const int ckpt_ready = !due || wnet_checkpoints_ready(st, due);
        if (st->test_hold && frame >= st->test_hold) {
            wait_start_tb = rt_ticks(); /* a harness's hold is not a dead peer */
        } else if (inputs_ready && ckpt_ready) {
            break;
        } else {
            waited = 1;
        }
        now_tb = rt_ticks();
        last_tx_tb = wnet_send_in_wait(c, st, now_tb, last_tx_tb, RT_WNET_RESEND_FRAMES, report);
        wnet_poll_rx(c, st, 1);

        /* Every seat and checkpoint gates this frame. Traffic from a live
         * guest must never restart the deadline for a missing one. */
        if ((uint32_t)(now_tb - wait_start_tb) > WNET_HALF_SECONDS(30u)) {
            st->stopped = 1u;
            st->stats.reason = WNET_END_NO_ANSWER;
            wnet_note_network(st);
            break;
        }
    }

    st->released_tb = rt_ticks();
    if (waited) {
        const uint32_t ticks = st->released_tb - wait_start_tb;
        wnet_note_wait(&st->stats, ticks, c->ticks_per_frame);
        const uint32_t ms = ticks / 60750u;
        row->wait_ms = ms > 255u ? 255u : ms;
        idle_tb += ticks;
    }
    if (!st->stopped && !st->desynced) {
        if (need_ckpt) wnet_capture_checkpoint(c, st, frame);
        wnet_record_gate(c, st, row, need_ckpt);
        if (due) {
            wnet_check_checkpoint(st, due);
            if (!st->desynced) wnet_apply_delay(st, due);
            c->delay = st->sync.delay;
        }
    }

    if (st->stopped || st->desynced) {
        wnet_check_after_stop(st);
        wnet_stop(c, st, 1);
        return;
    }

    /* Update prev_seats, switch active cur_slot, and release agreed DI completions. */
    for (i = 0u; i < WNET_MAX_SEATS; ++i) st->prev_seats[i] = st->cur_slot.seats[i];
    {
        const struct wnet_frame_slot* ready_slot = wnet_sync_get_slot(&st->sync, frame);
        if (ready_slot != 0) {
            uint32_t min_reads;
            st->cur_slot = *ready_slot;
            for (i = 0; i < c->total_players; ++i) {
                const struct wnet_seat_input* input = &st->cur_slot.seats[i];
                uint32_t hash = wnet_log_hash(0, input, offsetof(struct wnet_seat_input, tilt) + 1u);
                if (st->motion) {
                    const struct wnet_motion* rotation = &wnet_motion_row(&st->sync, frame)[i];
                    hash = wnet_log_hash(hash, rotation, offsetof(struct wnet_motion, pad));
                }
                row->seats[i].input = hash;
            }
            wnet_answer_remotes(st);
            wnet_notify_seats(c, st);
            wnet_share_motion_modes(c, st);
            min_reads = wnet_agreed_reads(st->cur_slot.local_reads, st->cur_slot.remote_reads) & WNET_READS_MASK;
            row->agreed = min_reads;
            if (c->flags & RT_WNET_FLAG_DI_HOLD) {
                /* The players don't wait for a spectator's disc, nor for its
                 * loader thread, which has to end a load before it counts. */
                const uint32_t start = rt_ticks();
                if (is_watch) {
                    wnet_settle_threads(c, st);
                    wnet_wait_states(c, st, 0u, min_reads);
                }
                wnet_release_di_reads(st, min_reads);
                if (st->small_reads) wnet_finish_small_reads(c, st);
                wnet_settle_threads(c, st);
                idle_tb += rt_ticks() - start;
                row->released = st->reads_released;
                for (i = 0; i < WNET_BUSY_THREADS; ++i) {
                    if (st->busy_threads[i]) ++row->busy;
                }
            }
        }
    }
    /* Another console may have left while the threads settled. No later
     * update gets past the check at the top, so the hooks go back now. */
    if (st->stopped) {
        wnet_check_after_stop(st);
        wnet_stop(c, st, 1);
        return;
    }
    if (is_watch) {
        wnet_send_watch_ack(c, st, rt_ticks());
    } else {
        wnet_send_to_watchers(c, st, frame, 0);
    }
    st->stats.own_time += (rt_ticks() - idle_tb) / 16u;
}

static __attribute__((noinline)) uint32_t wnet_read_vi_retrace(const struct rt_wnet_context* c) {
    if (rt_in_ram(c->retrace_count_ptr)) { /* 0 stands for none */
        return *(const volatile uint32_t*)(uintptr_t)c->retrace_count_ptr;
    }
    return 0u;
}

/* Wait until the next retrace after the last update (or a frame's time when
 * the game has no retrace counter). Not with interrupts off: the retrace count
 * would never move. */

static void wnet_wait_retrace(const struct rt_wnet_context* c, const struct rt_wnet_state* st) {
    if ((wnet_msr() & RT_WNET_MSR_EE) == 0u) return;
    if (c->os_sleep_thread != 0u) {
        /* Sleep on the queue the retrace interrupt wakes, as the game's
         * own VIWaitForRetrace does (interrupts off around the check, so
         * the wakeup can't fall between it and the sleep). A busy wait at
         * the game thread's priority starves the threads below it:
         * Kirby's Return to Dream Land's movie player stopped on the
         * guest, whose game thread read the controller again before
         * every retrace during the opening movie. */
        const uint32_t msr = wnet_irq_off();
        while (!st->stopped && wnet_read_vi_retrace(c) == st->gate_vi) {
            ((wnet_sleep_thread_fn)(uintptr_t)c->os_sleep_thread)(c->retrace_queue);
        }
        wnet_irq_restore(msr);
    } else {
        while ((uint32_t)(rt_ticks() - st->last_gate_tb) < c->ticks_per_frame / 2u) {
        }
    }
}

/* Mario Party 8's own work in the retrace interrupt, the
 * controllers with it. It comes at another point of the game's work on every
 * console (a load, a full frame). The consoles are only alike when that work
 * is done (wnet_at_rest). A retrace before that never happened: no work for
 * it, and the count goes back, so VIWaitForRetrace waits on. After
 * nine seconds of it one counts all the same (and makes an update, so the
 * next nine seconds begin), or all of them once netplay has ended. */
void wnet_on_retrace_work(uint32_t count, struct rt_wnet_context* c) {
    struct rt_wnet_state* st = (struct rt_wnet_state*)(uintptr_t)c->state;
    const volatile uint32_t* const os = (const volatile uint32_t*)(uintptr_t)0x80000000u;
    /* The queue the game thread sleeps on; before the first update it isn't
     * known, and the first in the retrace queue will do. */
    const uint32_t waiting = st->main_thread != 0u
                                 ? *(const volatile uint32_t*)(uintptr_t)(st->main_thread + 0x2DCu) == c->retrace_queue
                                 : *(const volatile uint32_t*)(uintptr_t)c->retrace_queue;
    /* Not in the middle of an update either, made by a read of the clock. */
    if (!st->in_wnet &&
        (st->stopped || wnet_at_rest(st->di_slots, os[0xE4u / 4u], waiting, &st->retrace_waits) ||
         /* 8.8 seconds. Signed: the loader puts the first one's time ahead. */
         (int32_t)(rt_ticks() - st->last_gate_tb) >= (int32_t)(1u << 29))) {
        st->retrace_busy = 1u;
        ((void (*)(uint32_t))(uintptr_t)st->retrace_work)(count);
        st->retrace_busy = 0u;
        return;
    }
    --*(volatile uint32_t*)(uintptr_t)c->retrace_count_ptr;
}

/* The thread that decodes a movie, between two pictures: the read it began
 * ends first, in this update. Not while a shared read is out: that one goes
 * back to the game at an update, and the movie's waits behind it in the
 * drive's queue on every console. Mario Party 8 loads a minigame while it
 * shows a movie of it. */
void wnet_on_movie_picture(const struct rt_wnet_state* st) {
    const volatile uint32_t* const reading = (const volatile uint32_t*)(uintptr_t)st->movie_reading;
    while (reading[0] > reading[-1] && wnet_reads_out(st->di_slots, ~1u) == 0u) {
    }
}

int32_t wnet_on_kpad(struct rt_wnet_context* c, int32_t chan, uint8_t* status, uint32_t count, int32_t* err,
                     uint32_t caller_lr) {
    struct rt_wnet_state* st = wnet_st(c);
    int32_t* out_err;
    if ((c->flags & RT_WNET_FLAG_ACTIVE) == 0u) {
        /* The game goes on asking for Motion Plus where netplay looks. */
        if (st->stopped) wnet_share_motion_modes(c, st);
        return wnet_replay_kpad(chan, status, count, err, c->kpad_takes_error);
    }
    out_err = c->kpad_takes_error ? err : 0;
    if (st->in_wnet || st->in_sampler) {
        return wnet_replay_kpad(chan, status, count, err, c->kpad_takes_error);
    }

    /* Publish the thread before the flag so a clock read sees its owner. */
    st->wnet_thread = *(const volatile uint32_t*)(uintptr_t)0x800000E4u;
    st->in_wnet = 1u;

    if ((uint32_t)chan < WNET_MAX_SEATS) {
        const uint32_t bit = 1u << (uint32_t)chan;
        const uint32_t vi = wnet_read_vi_retrace(c);
        int advance = 0;

        const int next_sweep = st->connected_sweep && wnet_starts_connected_sweep(st, (uint32_t)chan);
        if (!st->gate_started) {
            wnet_wait_early_reads(c, st);
            st->gate_started = 1u;
            st->cur_frame = 0u;
            st->chan_seen_mask = bit;
            advance = 1;
        } else if (next_sweep || (st->chan_seen_mask & bit) != 0u) {
            int vi_changed = (c->retrace_count_ptr != 0u) ? (vi != st->gate_vi)
                                                          : ((uint32_t)(rt_ticks() - st->last_gate_tb) >=
                                                             (c->ticks_per_frame / 2u));
            if (st->connected_sweep) vi_changed = next_sweep;
            /* A new sweep waits for the retrace (wnet_starts_sweep). Not with
             * interrupts off: the retrace count would never move. */
            else if (!vi_changed && wnet_starts_sweep(st, (uint32_t)chan, caller_lr)) {
                /* The retrace only moves in an interrupt, so a main loop
                 * that keeps interrupts off (Mario Party 8) counts the
                 * sweep without waiting, as before. */
                wnet_wait_retrace(c, st);
                vi_changed = 1;
            }
            if (vi_changed) {
                ++st->cur_frame;
                st->chan_seen_mask = bit;
                advance = 1;
            }
        } else {
            wnet_read_same_update(st, (uint32_t)chan, caller_lr);
        }

        if (advance) {
            st->sweep_caller = chan == 0 ? caller_lr : 0u;
            /* In the retrace interrupt it's the one that waits for that; later
             * a movie's decoder may be the first in that queue. The thread the
             * interrupt fell on says nothing: once it was Mario Party 8's
             * sound thread, whose clock reads then made updates and waited for
             * a retrace, with the sound's lock held that the game waited for. */
            if (st->wnet_thread != 0u && st->retrace_busy == 0u) st->main_thread = st->wnet_thread;
            else if (st->main_thread == 0u) st->main_thread = *(const volatile uint32_t*)(uintptr_t)c->retrace_queue;
            wnet_advance_frame(c, st);
            st->clock_reads = 0u;
            st->gate_vi = wnet_read_vi_retrace(c);
            st->last_gate_tb = rt_ticks();
        }
    }

    st->in_wnet = 0u;
    if (st->stopped) return wnet_replay_kpad(chan, status, count, err, c->kpad_takes_error);
    if ((uint32_t)chan >= c->total_players || status == 0 || count == 0u) {
        if (out_err != 0) *out_err = -1;
        return 0;
    }
    {
        const int32_t result = wnet_input_to_kpads(&st->cur_slot.seats[chan], &st->prev_seats[chan], status,
                                                   c->kpad_status_bytes, count, st->cur_frame, out_err);
        int32_t reading;
        for (reading = 0; st->motion != 0 && reading < result; ++reading) {
            wnet_motion_to_kpad(&wnet_motion_row(&st->sync, st->cur_frame)[chan],
                                status + (uint32_t)reading * c->kpad_status_bytes + st->motion->result_offset);
        }
        struct wnet_sample_log* sample = &st->stats.history.rows[st->cur_frame % WNET_HISTORY_ROWS].seats[chan];
        const unsigned samples = sample->count + result;
        sample->count = samples > 63u ? 63u : samples;
        sample->kpad = wnet_log_hash(sample->kpad, status, (result ? result : 1) * c->kpad_status_bytes);
        if (st->motion && result > 0) {
            sample->motion = wnet_log_hash(sample->motion, status + st->motion->result_offset, WNET_MOTION_KPAD_BYTES);
        }
        return result;
    }
}

int32_t wnet_on_probe(struct rt_wnet_context* c, int32_t chan, uint32_t* type) {
    struct rt_wnet_state* st = wnet_st(c);
    if ((c->flags & RT_WNET_FLAG_ACTIVE) == 0u || st->in_sampler) {
        return wnet_replay_probe(chan, type);
    }
    /* WPAD's interrupt handlers configure the physical remote, not the
     * network seat that the game sees on this channel. A main loop that keeps
     * interrupts off still runs in its own context, not an interrupt's, and
     * retrace_work is the game too, but for the wait on the network in it
     * (both flags are 0 or 1). */
    if (wnet_in_interrupt_context() && st->retrace_busy <= st->in_wnet) return wnet_replay_probe(chan, type);
    return wnet_probe_seat(&st->cur_slot, c->total_players, chan, type);
}

int32_t wnet_on_unified(struct rt_wnet_context* c, int32_t chan, uint8_t* status, uint32_t count) {
    struct rt_wnet_state* st = wnet_st(c);
    if ((c->flags & RT_WNET_FLAG_ACTIVE) == 0u || st->in_sampler || !st->gate_started) {
        return wnet_replay_unified(chan, status, count);
    }
    if ((uint32_t)chan >= c->total_players || status == 0) return -1;
    {
        const struct wnet_seat_input* seat = &st->cur_slot.seats[chan];
        if (seat->dev_type == WNET_DEV_NONE || seat->wpad_err != 0) return -1;
        wnet_unified_samples(status, c->unified_bytes, count, seat);
    }
    return 1;
}

/* The game asks how many counts of a controller's raw samples are one g. Every
 * Wii Remote has its own calibration, there's none before it connects, and
 * another player's never does; netplay's samples (wnet_unified_sample) are
 * made with one number. Donkey Kong Country Returns divided by a Remote's
 * calibration before it was there and its shakes never worked again, on
 * that console alone. The controller library's own calls are for this
 * console's Remotes and keep theirs. */
void wnet_on_gravity(struct rt_wnet_context* c, int32_t chan, uint32_t extension, int16_t* counts, uint32_t unused,
                     uint32_t caller_lr) {
    (void)unused;
    if (counts == 0 || (c->flags & RT_WNET_FLAG_ACTIVE) == 0u || wnet_in_kpad(c->kpad_read, caller_lr)) {
        wnet_replay_gravity(chan, extension, counts);
        return;
    }
    counts[0] = counts[1] = counts[2] = WNET_COUNTS_PER_G;
}

static __attribute__((noinline)) uint32_t wnet_map_seat(const struct rt_wnet_context* c, int32_t chan) {
    const struct rt_wnet_state* state = wnet_st(c);
    return wnet_seat_to_phys(&state->sync.map, (uint32_t)chan);
}

/* Inactive hooks pass even an invalid channel through to the original call. */
static int wnet_output_channel(const struct rt_wnet_context* c, int32_t* chan) {
    uint32_t phys;
    if ((c->flags & RT_WNET_FLAG_ACTIVE) == 0u) return 1;
    phys = wnet_map_seat(c, *chan);
    if (phys == 0xFFu) return 0;
    *chan = (int32_t)phys;
    return 1;
}

void wnet_on_read(struct rt_wnet_context* c, int32_t chan, uint8_t* status, uint32_t unused1, uint32_t unused2,
                  uint32_t caller_lr) {
    struct rt_wnet_state* st = wnet_st(c);
    const uint32_t bytes = (uint32_t)chan < WNET_MAX_SEATS ? st->raw_bytes[chan] : 0u;
    (void)unused1;
    (void)unused2;
    if (!status || !wnet_game_call(c, st, caller_lr))
        wnet_replay_read(chan, status);
    else if (bytes != WNET_RAW_UNKNOWN && wnet_wpad_shared(c, st))
        wnet_read_seat(c, st, chan, status, bytes);
    else
        wnet_read_native(chan, status, bytes, wnet_replay_read);
}

int32_t wnet_on_format(struct rt_wnet_context* c, int32_t chan, uint32_t format, uint32_t unused1, uint32_t unused2,
                       uint32_t caller_lr) {
    struct rt_wnet_state* st = wnet_st(c);
    uint32_t phys = 0xFFu; /* the Remote here that plays the seat: none */
    int32_t result;
    (void)unused1;
    (void)unused2;
    if (!wnet_game_call(c, st, caller_lr)) return wnet_replay_format(chan, format);
    if (format < WNET_RAW_FORMATS && wnet_wpad_shared(c, st)) {
        /* Local setup can fail while a Remote reconnects. Only the agreed
         * seat decides whether the game continues to WPADRead on every console. */
        result = wnet_probe_seat(&st->cur_slot, c->total_players, chan, 0);
        phys = wnet_map_seat(c, chan);
    } else {
        /* A later device's report isn't one we can make: that channel stays
         * this console's own, request and reads, as without these hooks. */
        result = wnet_replay_format(chan, format);
    }
    if (result == 0) {
        wnet_note_format(st, chan, format);
        if (phys != 0xFFu && wnet_move_format(st, (int32_t)phys)) wnet_replay_format((int32_t)phys, format);
    }
    return result;
}

/* The game rumbles a channel, which netplay made a seat: the rumble goes to
 * the Wii Remote that plays that seat on this console, and a seat another
 * console plays rumbles nothing here. Without this a guest playing as
 * player 2 holds Wii Remote 1, so player 1's rumble shook it (testers on two
 * real Wiis, New Super Mario Bros. Wii). WPADControlMotor returns nothing and
 * takes no callback, so dropping a call leaves the game nothing to wait for. */
void wnet_on_motor(struct rt_wnet_context* c, int32_t chan, uint32_t command) {
    if (!wnet_output_channel(c, &chan)) return;
    wnet_replay_motor(chan, command);
}

/* WPADGetInfoAsync(chan, info, callback): the battery and what is plugged
 * in. Another console's Remote can't answer here, and Mario Party 9 waits for
 * every player's before a board. Every seat gets the same answer on every
 * console, a full battery: a real one that is low would put a message on one
 * console only. The callback comes at the next update, as games may note that
 * they wait only once this returns. */
int32_t wnet_on_info(struct rt_wnet_context* c, int32_t chan, uint8_t* info, uint32_t callback) {
    struct rt_wnet_state* st = wnet_st(c);
    if (st->stopped || (uint32_t)chan >= c->total_players) return wnet_replay_info(chan, info, callback);
    wnet_seat_info(info, st->cur_slot.seats[chan].dev_type, (uint32_t)chan);
    st->info_cb[chan] = callback;
    return 0;
}

/* Route Wii Remote speaker calls per seat, matching rumble: a seat played on
 * another console sounds nothing here. The game hears the same answer to
 * WPADControlSpeaker on every console, at the same update (wnet_speaker_due):
 * Mario Party 9 keeps its "communications interrupted" message up until the
 * speaker is back on, so the real answer closed it only on the console with
 * that Remote. */
int32_t wnet_on_speaker_control(struct rt_wnet_context* c, int32_t chan, uint32_t command, uint32_t cb) {
    struct rt_wnet_state* st = wnet_st(c);
    uint32_t phys;
    if (st->stopped) return wnet_replay_spkctrl(chan, command, cb);
    if ((uint32_t)chan >= c->total_players) {
        if (cb != 0u) ((wnet_remote_cb_fn)(uintptr_t)cb)(chan, -1);
        return -1;
    }
    phys = wnet_map_seat(c, chan);
    if (phys != 0xFFu) wnet_replay_spkctrl((int32_t)phys, command, 0u);
    st->speaker_cb[chan] = cb;
    return 0;
}

int32_t wnet_on_send_stream(struct rt_wnet_context* c, int32_t chan, const void* buf, uint32_t len) {
    if (!wnet_output_channel(c, &chan)) return -1;
    return wnet_replay_sendstream(chan, buf, len);
}

int32_t wnet_on_can_stream(struct rt_wnet_context* c, int32_t chan) {
    if (!wnet_output_channel(c, &chan)) return 0;
    return wnet_replay_canstream(chan);
}

int32_t wnet_on_speaker_enabled(struct rt_wnet_context* c, int32_t chan) {
    if (!wnet_output_channel(c, &chan)) return 0;
    return wnet_replay_spkenabled(chan);
}

/* A free hand-over slot for a read (or a held load mark) that will
 * call cb(result, arg) once released, or RT_WNET_DI_SLOTS when all are
 * busy. */
static uint32_t wnet_take_di_slot(struct rt_wnet_state* st, uint32_t cb, uint32_t arg, uint8_t state) {
    const uint32_t msr = wnet_irq_off();
    uint32_t i;
    for (i = 0u; i < RT_WNET_DI_SLOTS; ++i) {
        struct rt_wnet_di_slot* ds = &st->di_slots[i];
        if (ds->state == 0u) {
            ds->state = state;
            ds->cb = cb;
            ds->arg = arg;
            ds->result = 0;
            ds->bytes = 0u;
            if (state < WNET_DI_EARLY) ds->seq = st->reads_started++;
            break;
        }
    }
    wnet_irq_restore(msr);
    return i;
}

int32_t wnet_on_ioctl(struct rt_wnet_context* c, uint32_t* args) {
    struct rt_wnet_state* st = wnet_st(c);
    uint32_t i;
    if (st->stopped || (c->flags & RT_WNET_FLAG_DI_HOLD) == 0u) {
        return -1;
    }
    if (st->small_reads) st->gate_vi = wnet_read_vi_retrace(c);
    if (st->small_reads && args[1] != WNET_DI_READ_CMD && args[1] < 0x100u && args[6] != 0u) {
        i = wnet_take_di_slot(st, args[6], args[7], WNET_DI_COMMAND);
        if (i >= RT_WNET_DI_SLOTS) return -1;
        args[6] = c->complete_di;
        args[7] = (uint32_t)(uintptr_t)&st->di_slots[i];
        return (int32_t)i;
    }
    /* Match /dev/di DVDLowRead (cmd 0x71, in_len 32, non-null out & cb). */
    if (args[1] != WNET_DI_READ_CMD || args[3] != 0x20u || args[4] == 0u || args[5] == 0u || args[6] == 0u) {
        return -1;
    }
    if (!args[2] || (args[2] & 3u)) return -1;
    const uint32_t start_word = ((const uint32_t*)(uintptr_t)args[2])[2];
    if (wnet_music_read(st, start_word, args[5])) return -1;
    i = wnet_take_di_slot(st, args[6], args[7], st->gate_started ? 1u : WNET_DI_EARLY);
    if (i < RT_WNET_DI_SLOTS) {
        st->di_slots[i].word = start_word;
        st->di_slots[i].bytes = args[5];
        args[6] = c->complete_di;
        args[7] = (uint32_t)(uintptr_t)&st->di_slots[i];
        return (int32_t)i;
    }
    return -1;
}

int32_t wnet_after_ioctl(struct rt_wnet_context* c, int32_t slot, int32_t result) {
    struct rt_wnet_state* st = wnet_st(c);
    if (slot >= 0 && (uint32_t)slot < RT_WNET_DI_SLOTS && result < 0) {
        st->di_slots[slot].state = 0u;
    }
    return result;
}

/* Every IOS call of game_loads_in_small_reads. Donkey Kong Country Returns
 * copies whole files from the disc to a temporary one in the Wii's memory,
 * a piece read and a piece written in turn, and reads them back from there.
 * How long the memory takes differs from console to console, so its opens,
 * closes, reads and writes (1 to 5) go back to the game as disc reads do.
 * Not those RiftWii's own runtime makes for one call of the game: it copies
 * a save to the SD card that way when the game puts it in place. Held back,
 * they kept that call from ending while netplay waited for it. The runtime
 * is above all of the game's program, and so above its small data (r13).
 * A call that waits for its answer has no callback, and passes too. */
int32_t wnet_on_ipc(struct rt_wnet_context* c, uint32_t* request, uint32_t callback) {
    struct rt_wnet_state* st = wnet_st(c);
    uint32_t slot = RT_WNET_DI_SLOTS;
    uint32_t game_data;
    __asm__("mr %0, 13" : "=r"(game_data));
    if (!st->stopped && (c->flags & RT_WNET_FLAG_DI_HOLD) != 0u && request != 0 &&
        request[0] - 1u < 5u && request[8] - 1u < game_data) {
        /* A disc read asked for just before counts first (WNET_DI_COMMAND). */
        if ((wnet_msr() & RT_WNET_MSR_EE) != 0u) wnet_wait_early_reads(c, st);
        if (!st->stopped) slot = wnet_take_di_slot(st, request[8], request[9], st->gate_started ? 1u : WNET_DI_EARLY);
        if (slot < RT_WNET_DI_SLOTS) {
            request[8] = c->complete_di;
            request[9] = (uint32_t)(uintptr_t)&st->di_slots[slot];
        }
    }
    return wnet_after_ioctl(c, (int32_t)slot, wnet_replay_ipc(request, callback));
}

static void wnet_release_stale_di(const struct rt_wnet_context* c, struct rt_wnet_state* st);

void wnet_on_di_done(struct rt_wnet_context* c, int32_t result, void* arg) {
    struct rt_wnet_state* st = wnet_st(c);
    struct rt_wnet_di_slot* ds = (struct rt_wnet_di_slot*)arg;
    const int failed = wnet_read_failed(ds, result);
    if (failed) ++st->stats.failed_reads;
    if (failed || ds->state >= WNET_DI_EARLY) {
        const wnet_di_cb_fn cb = (wnet_di_cb_fn)(uintptr_t)ds->cb;
        ds->state = 0u;
        cb(result, ds->arg);
        return;
    }
    ds->result = result;
    ds->done_frame = st->cur_frame;
    ds->state = 2u;
    ++st->local_reads_completed;
    /* Netplay stopped while the read was on its way: nobody releases it. */
    if (!st->gate_started) {
        wnet_hand_over(st, ds);
        return;
    }
    wnet_release_stale_di(c, st);
}

/* No gate for 4 retraces and the main thread asleep: it waits inside a load
 * (a synchronous read, or a loader thread that waits for one), at the same
 * point of its code on every console, and no update comes until the read
 * does: hand everything finished over now. A main thread that is only busy
 * (a level being built), or sleeps for the graphics chip or the next picture
 * (wnet_sleeps_for_read), gets its reads at its next gate, unless 2 seconds
 * pass without one: then it may be polling for the read itself, and a
 * mismatch the checkpoints report beats a game that never goes on. */
static void wnet_release_stale_di(const struct rt_wnet_context* c, struct rt_wnet_state* st) {
    if ((c->flags & RT_WNET_FLAG_DI_HOLD) == 0u || !st->gate_started) return;
    if ((st->in_wnet | st->in_sampler) != 0u) return;
    {
        const uint32_t now = wnet_read_vi_retrace(c);
        const uint32_t quiet = now - st->gate_vi;
        if (quiet < WNET_QUIET_RETRACES || (quiet < 120u && !wnet_main_waits(c, st, now, quiet))) return;
    }
    wnet_release_di_reads(st, 0xFFFFFFFFu); /* all of them, oldest first */
}

/* Before the first update a game loads its first files, asking again and
 * again whether they are there and reading its clock as it asks. How often
 * depends on the drive, and so did what was loaded when the updates began:
 * Donkey Kong Country Returns took its random numbers from that clock, and
 * reached its title screen earlier on the console with the faster drive.
 * With the read over at every such look, all consoles do the same. After
 * 5 seconds the disc gives trouble and the consoles no longer are, which
 * ends netplay. */
static void wnet_wait_early_reads(struct rt_wnet_context* c, struct rt_wnet_state* st) {
    wnet_wait_states(c, st, (1u << WNET_DI_EARLY) | (1u << WNET_DI_COMMAND), 0u);
}

static uint64_t wnet_clock_seed(const struct rt_wnet_context* c) {
    return ((uint64_t)c->clock_seed_hi << 32) | (uint64_t)c->clock_seed_lo;
}

/* An update made by the game thread's clock reads (wnet_clock_read_updates):
 * after the next retrace, the same step a controller read takes. With
 * interrupts off the retrace count never moves (Mario Party 8's main loop
 * keeps them off), so it's an update without the wait, as a repeat
 * controller sweep is there. */
static void wnet_spin_update(struct rt_wnet_context* c, struct rt_wnet_state* st) {
    wnet_wait_retrace(c, st);
    st->wnet_thread = *(const volatile uint32_t*)(uintptr_t)0x800000E4u;
    st->in_wnet = 1u;
    ++st->cur_frame;
    st->chan_seen_mask = 0u; /* the next controller sweep reads this update (wnet_read_same_update) */
    st->sweep_caller = 0u;
    wnet_advance_frame(c, st);
    st->gate_vi = wnet_read_vi_retrace(c);
    st->last_gate_tb = rt_ticks();
    st->in_wnet = 0u;
}

/* The game's clock past the seed, or 0 (the real clock) for a read that
 * isn't shared. Before the first update there is no agreed frame yet, but
 * games seed their random numbers from the clock while they start (Wii
 * Sports on its first thread): every thread gets one fixed step per read
 * of its own. After that the game thread follows the agreed frame time;
 * other start-up threads still advance per read as well as per frame.
 * Interrupts and threads that didn't read then keep the real clock. */
static int wnet_clock_value(struct rt_wnet_context* c, uint64_t* out, uint32_t outer) {
    struct rt_wnet_state* st = wnet_st(c);
    struct wnet_pre_clock* clock;
    uint32_t th, game, frame, steps = 0u, msr;
    uint64_t startup;
    th = *(const volatile uint32_t*)(uintptr_t)0x800000E4u;
    /* The game thread goes on, so it isn't stuck on a read: in
     * game_loads_in_small_reads the quiet time (wnet_release_stale_di) begins
     * again here and at each read. Counted from the last update, a long
     * stretch without one gave Donkey Kong Country Returns every read as
     * soon as it was over, and the console with the faster drive was one
     * file ahead when the updates went on. */
    if (st->small_reads && wnet_on_game_thread(st)) {
        st->gate_vi = wnet_read_vi_retrace(c);
    } else if (wnet_clock_may_hand_over(wnet_msr())) wnet_release_stale_di(c, st);
    if ((c->flags & RT_WNET_FLAG_CLOCK) == 0u) return 0;
    /* Only the thread inside netplay's own code (the controller sampler
     * runs there too) gets the real clock for that: another thread that runs
     * while it waits on the network stays on the shared clock, so its clock
     * never steps back. */
    if ((st->in_wnet && th == st->wnet_thread) || wnet_in_interrupt_context()) return 0;
    /* The SDK's alarm code calls the clock wrapper with interrupts off, and
     * the alarm interrupt checks against the real clock, so the wrapper and
     * the plain read it makes next stay real (interrupts stay off between
     * them, so no other read takes the mark). Any other read with interrupts
     * off is the game's own and stays shared: Super Mario Galaxy 2 times its
     * music beat, and the title animations that follow it, from a read with
     * interrupts off on the game thread. */
    if ((wnet_msr() & RT_WNET_MSR_EE) == 0u && wnet_clock_alarm_read(&st->sys_inner, outer)) return 0;
    /* A game that watches its commands to the drive end (WNET_DI_COMMAND)
     * must see each at the same look, at any time. */
    if ((!st->gate_started || st->small_reads) && (wnet_msr() & RT_WNET_MSR_EE) != 0u)
        wnet_wait_early_reads(c, st);
    if (!st->gate_started && (wnet_msr() & RT_WNET_MSR_EE) != 0u) {
        /* This game's first update waits for a Remote to connect. Announce
         * the seats at the first clock read after it asks to be told, the
         * same one on every console, rather than when the console's own
         * Remote gets there. The handler expects interrupts off; a clock
         * read of its own then doesn't come back here. */
        if (st->announce_early) {
            const uint32_t saved = wnet_irq_off();
            wnet_notify_seats(c, st);
            wnet_irq_restore(saved);
        }
    }
    /* Interrupts off, so no thread switch splits taking a slot from
     * counting the read, and the game thread is read once for both choices
     * below (another thread's update could change it in between). */
    msr = wnet_irq_off();
    game = st->main_thread;
    frame = st->cur_frame;
    clock = wnet_thread_clock(st->pre_clock, th);
    if (clock != 0) {
        steps = clock->reads;
        if (!st->gate_started) steps = wnet_startup_step(clock, (msr & RT_WNET_MSR_EE) != 0u);
        else if (th != game) steps = wnet_clock_step(clock, frame);
    }
    wnet_irq_restore(msr);
    startup = wnet_pre_gate_time(steps, c->ticks_per_frame);
    if (st->gate_started) {
        /* The game thread, outside the gate itself (the network wait
         * unmasks interrupts): its reads count toward an update. An
         * interrupt's callback is already kept out above; with interrupts off
         * the update doesn't wait for the retrace (see wnet_spin_update). */
        if (!st->in_wnet && th == game) {
            if (wnet_clock_read_updates(&st->clock_reads, st->small_reads)) wnet_spin_update(c, st);
            if (st->stopped) return 0;
            frame = st->cur_frame;
        } else if (th == game || clock == 0) {
            return 0;
        }
        /* Another thread still steps once per read, so a thread that waits
         * on the clock while the game thread waits on it gets there. */
        const uint64_t elapsed = wnet_frame_time(frame, c->ticks_per_frame);
        *out = th == game ? wnet_game_time(startup, elapsed, c->ticks_per_frame) : startup + elapsed;
    } else if (clock == 0) {
        return 0;
    } else {
        *out = startup;
    }
    return 1;
}

/* `caller` is where the read returns to, 0 for OSGetTick, which returns only
 * the low word, in the register of the high one. */
int32_t wnet_on_ostime(struct rt_wnet_context* c, uint64_t* out, uint32_t outer, uint32_t caller) {
    uint64_t t;
    /* Before anything else: an update or a disc read handed over here would
     * run while the graphics chip is held in reset. */
    if (wnet_clock_reset_read(c, caller) || wnet_clock_ipc_read(c, caller)) return 0;
    if (!wnet_clock_value(c, &t, outer)) return 0;
    t += wnet_clock_seed(c);
    *out = caller != 0u ? t : t << 32;
    return 1;
}

/* The game thread asking whether a background job is done: the agreed
 * answer (wnet_async_answer). Other threads, and netplay's own wait, get the
 * game's answer. */
uint32_t wnet_on_async_end(struct rt_wnet_context* c, uint32_t done, uint32_t name) {
    struct rt_wnet_state* st = wnet_st(c);
    if (!st->gate_started || st->in_wnet ||
        *(const volatile uint32_t*)(uintptr_t)0x800000E4u != st->main_thread)
        return done;
    {
        const uint32_t agreed = (st->cur_slot.local_reads & st->cur_slot.remote_reads) >> 24;
        return (uint32_t)wnet_async_answer(st->async_names, &st->async_local, name, (int)done, agreed,
                                           c->role == WNET_ROLE_WATCH);
    }
}

/* Wii Sports seeds Tennis when it takes the scene loader's message. The
 * worker can finish an update later on the host even with identical disc
 * timing. Leave the message queued until all players have one. The game's
 * receive helper treats a null queue as empty. */
uint32_t wnet_on_scene_poll(struct rt_wnet_context* c, uint32_t queue) {
    if (!queue || !(c->flags & RT_WNET_FLAG_ACTIVE)) return queue;
    const uint32_t pending = *(const volatile uint32_t*)(uintptr_t)(queue + 0x1Cu);
    return wnet_on_async_end(c, pending != 0u, queue) ? queue : 0u;
}

/* New Super Mario Bros. Wii's loader thread has finished a load: the disc
 * read is already held until every console has it, but the loader then
 * unpacks it on its own thread, at each console's own pace, and the game
 * thread sees "finished" at whatever update that ends on. Its title demos
 * then started their levels an update or more apart (two Geckos, lava
 * demo). The mark goes through the reads' hand-over instead, so it reaches
 * the game at the same update everywhere; 0 lets the game's own step run
 * now (before the first update, or every slot busy). */
uint32_t wnet_on_load_done(struct rt_wnet_context* c, uint32_t command, uint32_t finish) {
    struct rt_wnet_state* st = wnet_st(c);
    uint32_t i;
    if ((c->flags & RT_WNET_FLAG_DI_HOLD) == 0u || !st->gate_started) return 0u;
    i = wnet_take_di_slot(st, finish, command, 1u);
    if (i >= RT_WNET_DI_SLOTS) return 0u;
    {
        /* Interrupts off as for a read's completion, which runs from the
         * IPC interrupt: one arriving halfway through would lose a count
         * of finished reads, and its read would then wait for the next. */
        const uint32_t msr = wnet_irq_off();
        wnet_on_di_done(c, 0, &st->di_slots[i]);
        wnet_irq_restore(msr);
    }
    return 1u;
}

/* Games that seed gameplay, such as New Super Mario Bros. Wii's random
 * number generator, hash the console owner's nickname from SYSCONF item
 * IPL.NIK (item 12, 22 bytes). Return the same blank 22 bytes on every
 * console so both consoles see the same owner nickname. Other items and
 * lengths fall through to the game's own SDK lookup. */
int32_t wnet_on_scfind(struct rt_wnet_context* c, uint8_t* dst, uint32_t len, uint32_t id) {
    if (c == 0 || (c->flags & RT_WNET_FLAG_ACTIVE) == 0u) return 0;
    return wnet_scfill_nickname(dst, len, id);
}
