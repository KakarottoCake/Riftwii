/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* In-game Wii netplay runtime: KPAD gate, /dev/net/ip/top UDP, DI hold, shared clock, checkpoints. */
#include "wnet_hook.h"

#include <stddef.h>

typedef char wnet_ctx_size_check[sizeof(struct rt_wnet_context) == RT_WNET_CONTEXT_BYTES ? 1 : -1];
typedef char wnet_state_mod4_check[(sizeof(struct rt_wnet_state) % 4u) == 0u ? 1 : -1];
typedef char wnet_rx_align_check[(offsetof(struct rt_wnet_state, rx_buf) % 32u) == 0u ? 1 : -1];
typedef char wnet_txp_align_check[(offsetof(struct rt_wnet_state, tx_params) % 32u) == 0u ? 1 : -1];
typedef char wnet_rxp_align_check[(offsetof(struct rt_wnet_state, rx_params) % 32u) == 0u ? 1 : -1];
typedef char wnet_rxf_align_check[(offsetof(struct rt_wnet_state, rx_from) % 32u) == 0u ? 1 : -1];
typedef char wnet_vec_align_check[(offsetof(struct rt_wnet_state, vec) % 32u) == 0u ? 1 : -1];

#define WNET_IOS_RECVFROM 12u
#define WNET_IOS_SENDTO 13u
#define WNET_IOS_AF_INET 2u
#define WNET_IOS_EAGAIN (-6)
#define WNET_DI_READ_CMD 0x71u
#define WNET_TICKS_PER_SEC 60750000u

typedef int32_t (*wnet_ioctlv_async_fn)(int32_t fd, uint32_t ioctl, uint32_t in_count, uint32_t out_count,
                                        uint32_t* vec, uint32_t cb, void* arg);
typedef void (*wnet_di_cb_fn)(int32_t result, uint32_t arg);
typedef void (*wnet_speaker_cb_fn)(int32_t chan, int32_t result);

/* Entry trampolines in wnet_entry.S. */
int32_t wnet_replay_kpad(int32_t chan, void* status, uint32_t count, int32_t* err, uint32_t takes_error);
int32_t wnet_replay_probe(int32_t chan, uint32_t* type);
int32_t wnet_replay_unified(int32_t chan, void* status, uint32_t count);

int32_t wnet_on_kpad(struct rt_wnet_context* c, int32_t chan, uint8_t* status, uint32_t count, int32_t* err,
                     uint32_t caller_lr);
int32_t wnet_on_probe(struct rt_wnet_context* c, int32_t chan, uint32_t* type);
int32_t wnet_on_unified(struct rt_wnet_context* c, int32_t chan, uint8_t* status, uint32_t count);
void wnet_replay_motor(int32_t chan, uint32_t command);
void wnet_on_motor(struct rt_wnet_context* c, int32_t chan, uint32_t command);
int32_t wnet_replay_spkctrl(int32_t chan, uint32_t command, uint32_t cb);
int32_t wnet_on_speaker_control(struct rt_wnet_context* c, int32_t chan, uint32_t command, uint32_t cb);
void wnet_on_speaker_done(struct rt_wnet_context* c, int32_t phys, int32_t result);
int32_t wnet_replay_sendstream(int32_t chan, const void* buf, uint32_t len);
int32_t wnet_on_send_stream(struct rt_wnet_context* c, int32_t chan, const void* buf, uint32_t len);
int32_t wnet_replay_canstream(int32_t chan);
int32_t wnet_on_can_stream(struct rt_wnet_context* c, int32_t chan);
int32_t wnet_replay_spkenabled(int32_t chan);
int32_t wnet_on_speaker_enabled(struct rt_wnet_context* c, int32_t chan);
int32_t wnet_on_ioctl(struct rt_wnet_context* c, uint32_t* args);
int32_t wnet_after_ioctl(struct rt_wnet_context* c, int32_t slot, int32_t result);
int32_t wnet_on_ostime(struct rt_wnet_context* c, uint64_t* out, uint32_t outer);
int32_t wnet_on_ostick(struct rt_wnet_context* c, uint32_t* out);
int32_t wnet_on_scfind(struct rt_wnet_context* c, uint8_t* dst, uint32_t len, uint32_t id);
uint32_t wnet_on_async_end(struct rt_wnet_context* c, uint32_t done, uint32_t name);
uint32_t wnet_on_load_done(struct rt_wnet_context* c, uint32_t command, uint32_t finish);
void wnet_on_net_done(struct rt_wnet_context* c, int32_t result, void* arg);
void wnet_on_di_done(struct rt_wnet_context* c, int32_t result, void* arg);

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

static uint32_t wnet_tb(void) {
    uint32_t tb;
    __asm__ volatile("mftb %0" : "=r"(tb) : : "memory");
    return tb;
}

static uint32_t wnet_msr(void) {
    uint32_t msr;
    __asm__ volatile("mfmsr %0" : "=r"(msr));
    return msr;
}

/* Whether this call is inside an interrupt handler or its callback
 * (wnet_interrupt_context; runtime/rtleave.h has the context side). */
static int wnet_in_interrupt_context(void) {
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

static void wnet_flush(const void* p, uint32_t len) {
    uintptr_t line = (uintptr_t)p & ~(uintptr_t)31u;
    const uintptr_t end = (uintptr_t)p + len;
    for (; line < end; line += 32u) __asm__ volatile("dcbf 0, %0" : : "r"(line) : "memory");
    __asm__ volatile("sync" : : : "memory");
}

static void wnet_invalidate(const void* p, uint32_t len) {
    uintptr_t line = (uintptr_t)p & ~(uintptr_t)31u;
    const uintptr_t end = (uintptr_t)p + len;
    for (; line < end; line += 32u) __asm__ volatile("dcbi 0, %0" : : "r"(line) : "memory");
    __asm__ volatile("sync" : : : "memory");
}

static int wnet_in_ram(uint32_t a) {
    return (a >= 0x80000000u && a < 0x81800000u) || (a >= 0x90000000u && a < 0x94000000u);
}

static struct rt_wnet_state* wnet_st(const struct rt_wnet_context* c) {
    if (c == 0 || c->magic != RT_WNET_CONTEXT_MAGIC || c->state == 0u) return 0;
    return (struct rt_wnet_state*)(uintptr_t)c->state;
}

static void wnet_init_state(const struct rt_wnet_context* c, struct rt_wnet_state* st) {
    uint32_t* p = (uint32_t*)(void*)st;
    const uint32_t words = (uint32_t)(offsetof(struct rt_wnet_state, music_count) / 4u);
    uint32_t i;
    struct wnet_seat_map map;
    for (i = 0u; i < words; ++i) {
        if (i != offsetof(struct rt_wnet_state, in_wnet) / 4u &&
            (i < offsetof(struct rt_wnet_state, pre_clock) / 4u ||
             i >= (offsetof(struct rt_wnet_state, pre_clock) + sizeof st->pre_clock) / 4u)) {
            p[i] = 0u;
        }
    }
    st->net_done = 1u;
    (void)wnet_seat_map_init(&map, c->role, c->total_players, c->local_count, c->local_start);
    wnet_sync_init(&st->sync, &map, c->delay, c->max_batch, (c->flags & RT_WNET_FLAG_LOW_BW) ? WNET_FLAG_LOW_BW : 0u);
    wnet_seed_startup_slot(&st->cur_slot, c->total_players);
    for (i = 0u; i < WNET_MAX_SEATS; ++i) {
        st->prev_seats[i].dev_type = WNET_DEV_NONE;
        st->prev_seats[i].wpad_err = -1;
    }
    st->ticks_per_sec = WNET_TICKS_PER_SEC;
    {
        const uint32_t seed = (c->delay > 0u) ? (c->delay - 1u) : WNET_NO_FRAME;
        for (i = 0u; i < c->watcher_count && i < WNET_MAX_WATCHERS; ++i) {
            struct wnet_watch_peer* w = &st->watchers[i];
            w->ip = c->watcher_ips[i];
            w->port = (uint16_t)c->watcher_ports[i];
            w->active = 1u;
            w->ack_frame = seed;
            w->last_sent_frame = seed;
        }
    }
    st->initialized = 1u;
}

void wnet_on_net_done(struct rt_wnet_context* c, int32_t result, void* arg) {
    struct rt_wnet_state* st = wnet_st(c);
    (void)arg;
    if (st == 0) return;
    st->net_res = result;
    st->net_done = 1u;
}

/* Wait for a request already submitted to IOS to finish while briefly
 * letting interrupts run, so a caller that keeps its own interrupts off
 * (an early-SDK KPADRead) does not keep the completion callback from
 * running. Never submits another request or touches the request's buffers. */
static int wnet_wait_net_done(struct rt_wnet_state* st) {
    uint32_t msr, start;
    if (st->net_done) return 1;
    msr = wnet_msr();
    if ((msr & RT_WNET_MSR_EE) == 0u) wnet_irq_restore(RT_WNET_MSR_EE);
    start = wnet_tb();
    while (!st->net_done) {
        if ((uint32_t)(wnet_tb() - start) > (WNET_TICKS_PER_SEC / 2u)) break;
    }
    wnet_irq_restore(msr);
    return st->net_done != 0u;
}

static int32_t wnet_net_ioctlv(struct rt_wnet_context* c, struct rt_wnet_state* st, uint32_t ioctl,
                               uint32_t in_cnt, uint32_t out_cnt) {
    wnet_ioctlv_async_fn fn = (wnet_ioctlv_async_fn)(uintptr_t)c->ioctlv_async;
    uint32_t start;
    int32_t q;
    if (fn == 0 || c->net_fd < 0 || c->socket < 0) return -1;
    if (!wnet_wait_net_done(st)) return -1000;
    st->net_done = 0u;
    st->net_res = -1;
    wnet_flush(st->vec, sizeof(st->vec));
    q = fn(c->net_fd, ioctl, in_cnt, out_cnt, st->vec, c->complete_net, st);
    if (q < 0) {
        st->net_done = 1u;
        return q;
    }
    /* Early-SDK games (Mario Party 8) call KPADRead with external interrupts
     * disabled, so the IPC interrupt that invokes the old SDK's completion
     * callback cannot run while we wait. Unmask interrupts for the wait and
     * restore the caller's state afterwards. */
    {
        const uint32_t msr = wnet_msr();
        int32_t result = -1000;
        if ((msr & RT_WNET_MSR_EE) == 0u) wnet_irq_restore(RT_WNET_MSR_EE);
        start = wnet_tb();
        while (!st->net_done) {
            if ((uint32_t)(wnet_tb() - start) > (WNET_TICKS_PER_SEC / 2u)) break;
        }
        if (st->net_done) result = st->net_res;
        wnet_irq_restore(msr);
        return result;
    }
}

static int wnet_in_outage(const struct rt_wnet_context* c, struct rt_wnet_state* st, uint32_t frame) {
    if (c->outage_frames == 0u) return 0;
    if (st->outage_start_tb == 0u) {
        if (frame < c->outage_frame) return 0;
        st->outage_start_tb = wnet_tb();
        if (st->outage_start_tb == 0u) st->outage_start_tb = 1u;
    }
    return (uint32_t)(wnet_tb() - st->outage_start_tb) < (c->outage_frames * c->ticks_per_frame);
}

static void wnet_udp_send_to(struct rt_wnet_context* c, struct rt_wnet_state* st, size_t len, uint32_t frame,
                             uint32_t dst_ip, uint32_t dst_port, unsigned link) {
    uint32_t i;
    if (len == 0u || len > WNET_MAX_PACKET_BYTES) return;
    if (wnet_in_outage(c, st, frame)) return;
    ++st->total_tx_attempts;
    if (c->loss_mod != 0u && (st->total_tx_attempts % c->loss_mod) == 0u) return;
    len = net_seal(&c->links[link], st->tx_buf, len, sizeof(st->tx_buf));
    if (!len) return;

    for (i = 0u; i < 16u; ++i) st->tx_params[i] = 0u;
    st->tx_params[0] = (uint32_t)c->socket;
    /* No per-call flag: a real Wii's IOS refuses a send that carries flag 4
     * (SO_MSG_NONBLOCK, -63 EOPNOTSUPP), though Dolphin accepts it. The
     * loader already made the socket non-blocking with fcntl. */
    st->tx_params[1] = 0u;
    st->tx_params[2] = 1u;
    /* A real Wii's IOS refuses a send whose address says 16 bytes (Dolphin
     * doesn't check): it takes its own 8-byte form, as libogc's bind and
     * connect pass it. With 16, every in-game packet was refused, so two
     * Wiis connected in the menu and then waited for each other's input
     * on a dark screen. */
    st->tx_params[3] = (8u << 24) | (WNET_IOS_AF_INET << 16) | (dst_port & 0xFFFFu);
    st->tx_params[4] = dst_ip;

    st->vec[0] = (uint32_t)(uintptr_t)st->tx_buf;
    st->vec[1] = (uint32_t)len;
    st->vec[2] = (uint32_t)(uintptr_t)st->tx_params;
    st->vec[3] = 40u;

    wnet_flush(st->tx_buf, (uint32_t)len);
    wnet_flush(st->tx_params, 40u);
    if (wnet_net_ioctlv(c, st, WNET_IOS_SENDTO, 2u, 0u) == (int32_t)len) {
        ++st->sync.tx_packets;
        st->sync.tx_bytes += (uint32_t)len;
    }
}

static void wnet_udp_send(struct rt_wnet_context* c, struct rt_wnet_state* st, size_t len, uint32_t frame) {
    wnet_udp_send_to(c, st, len, frame, c->peer_ip, c->peer_port, 0);
}

static void wnet_handle_watch_ack(struct rt_wnet_state* st, uint32_t ack_frame, uint16_t ack_port) {
    const uint32_t src_ip = st->rx_from[1];
    const uint16_t src_port = (uint16_t)(st->rx_from[0] & 0xFFFFu);
    /* IOS can report no source port (0); use the port in the ack then. */
    const uint16_t port = wnet_watch_ack_port(src_port, ack_port);
    uint32_t i;
    for (i = 0u; i < WNET_MAX_WATCHERS; ++i) {
        struct wnet_watch_peer* w = &st->watchers[i];
        if (!w->active || w->dropped || w->ip != src_ip) continue;
        if (port != 0u && w->port != port) continue;
        w->last_rx_tb = wnet_tb();
        if (ack_frame != WNET_NO_FRAME && ack_frame <= st->cur_frame &&
            (w->ack_frame == WNET_NO_FRAME || ack_frame > w->ack_frame)) {
            w->ack_frame = ack_frame;
        }
        return;
    }
}

static void wnet_handle_rx_packet(struct rt_wnet_context* c, struct rt_wnet_state* st, size_t len) {
    struct wnet_rx_info rx;
    uint32_t ack_frame;
    uint16_t ack_port;
    const uint16_t port = (uint16_t)st->rx_from[0];
    for (unsigned index = 0; index < c->watcher_count && index < WNET_MAX_WATCHERS; ++index) {
        if (!wnet_peer_endpoint_matches(c->watcher_ips[index], c->watcher_ports[index], st->rx_from[1], port))
            continue;
        size_t plain = net_game_open(&c->links[index + 1], st->rx_buf, len, WNET_MAGIC_INPUT);
        if (!plain) continue;
        if (wnet_decode_watch_ack(st->rx_buf, plain, &ack_frame, &ack_port))
            wnet_handle_watch_ack(st, ack_frame, c->watcher_ports[index]);
        return;
    }
    if (!wnet_peer_endpoint_matches(c->peer_ip, c->peer_port, st->rx_from[1], port)) return;
    len = net_game_open(&c->links[0], st->rx_buf, len, WNET_MAGIC_INPUT);
    if (!len) return;
    if (c->role == WNET_ROLE_WATCH &&
        (len < 16u || st->rx_buf[13] != 0u || st->rx_buf[14] != st->sync.map.total_players)) {
        return;
    }
    if (!wnet_decode_packet(&st->sync, st->rx_buf, len, &rx)) return;
    st->sync.rx_bytes += NET_GAME_OVERHEAD;
    if (rx.stop_requested) st->stopped = 1u;
    if (rx.ckpt_valid) wnet_receive_checkpoint(st, &rx.ckpt);
}

static void wnet_poll_rx(struct rt_wnet_context* c, struct rt_wnet_state* st, uint32_t frame) {
    uint32_t n;
    if (wnet_in_outage(c, st, frame)) return;
    for (n = 0u; n < 8u; ++n) {
        int32_t res;
        /* A timeout ends our wait, not IOS's ownership of the vectors
         * and buffers. No sender or receiver may reuse them until done. */
        if (!wnet_wait_net_done(st)) return;
        st->rx_params[0] = (uint32_t)c->socket;
        /* Same as sends: no per-call nonblocking flag, the socket already is. */
        st->rx_params[1] = 0u;
        /* The sender's address comes back in the same 8-byte form. */
        st->rx_from[0] = (8u << 24) | (WNET_IOS_AF_INET << 16);
        st->rx_from[1] = 0u;
        st->vec[0] = (uint32_t)(uintptr_t)st->rx_params;
        st->vec[1] = 8u;
        st->vec[2] = (uint32_t)(uintptr_t)st->rx_buf;
        st->vec[3] = sizeof(st->rx_buf);
        st->vec[4] = (uint32_t)(uintptr_t)st->rx_from;
        st->vec[5] = 8u;

        wnet_flush(st->rx_params, 8u);
        wnet_invalidate(st->rx_buf, sizeof(st->rx_buf));
        /* Flush, not invalidate: IOS reads the length byte of the from
         * buffer; invalidating would drop the CPU's write and leave 0 in
         * RAM, and IOS never completes the receive. */
        wnet_flush(st->rx_from, 32u);
        res = wnet_net_ioctlv(c, st, WNET_IOS_RECVFROM, 1u, 2u);
        if (res == WNET_IOS_EAGAIN || res <= 0) break;
        wnet_invalidate(st->rx_buf, (uint32_t)res);
        /* Drop stale lines now, before reading what IOS wrote. */
        wnet_invalidate(st->rx_from, 32u);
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
    for (i = 0u; i < WNET_CKPT_WORDS; ++i) out->words[i] = 0u;
    for (i = 0u; i < 4u; ++i) {
        const uint32_t addr = c->rng_addrs[i];
        if (addr != 0u && wnet_in_ram(addr)) {
            uint32_t val = *(const volatile uint32_t*)(uintptr_t)addr;
            if (c->fault_type == 1u && !st->fault_injected && frame >= c->fault_frame && i == 0u) {
                val ^= 0x00010001u;
                st->fault_injected = 1u;
            }
            out->words[i] = val;
            h = wnet_hash_mix(h, val);
        }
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
    wnet_build_checkpoint(c, st, frame, sl, &st->pending_local_ckpt);
    st->has_pending_local_ckpt = 1u;
    st->previous_local_ckpt = st->last_local_ckpt;
    st->last_local_ckpt = st->pending_local_ckpt;
    st->has_last_local_ckpt = 1u;
}

static void wnet_send_player_packet(struct rt_wnet_context* c, struct rt_wnet_state* st, uint32_t frame,
                                    const struct wnet_ckpt* ckpt, int stop_flag) {
    if (!wnet_wait_net_done(st)) return;
    const size_t n = wnet_encode_packet(&st->sync, st->tx_buf, WNET_MAX_PACKET_BYTES, ckpt, stop_flag);
    if (n > 0u) wnet_udp_send(c, st, n, frame);
}

static void wnet_check_checkpoint(struct rt_wnet_context* c, struct rt_wnet_state* st, uint32_t frame) {
    const struct wnet_ckpt* lc = &st->pending_local_ckpt;
    const struct wnet_ckpt* pc = &st->pending_peer_ckpt;
    uint32_t i;
    (void)c;
    st->last_ckpt_frame = frame;
    st->last_local_digest = lc->digest;
    st->last_peer_digest = pc->digest;
    ++st->ckpt_checked;
    if (lc->digest != pc->digest || lc->words[0] != pc->words[0] || lc->words[1] != pc->words[1] ||
        lc->words[2] != pc->words[2] || lc->words[3] != pc->words[3]) {
        st->desynced = 1u;
        st->desync_frame = frame;
        for (i = 0u; i < WNET_CKPT_WORDS; ++i) {
            st->desync_local[i] = lc->words[i];
            st->desync_peer[i] = pc->words[i];
        }
        wnet_flush(&st->desynced, 64u);
        /* Notify peer to stop. */
        if (c->role != WNET_ROLE_WATCH) wnet_send_player_packet(c, st, frame, lc, 1);
    }
    st->has_pending_local_ckpt = 0u;
    st->has_pending_peer_ckpt = 0u;
    wnet_receive_checkpoint(st, &st->next_peer_ckpt);
}

/* The main thread asleep (OS_THREAD_STATE_WAITING): parked at a fixed point
 * of its own code, a read it waits for, or something that waits for one. */
static int wnet_main_asleep(const struct rt_wnet_state* st) {
    const uint32_t t = st->main_thread;
    return wnet_in_ram(t) && *(const volatile uint16_t*)(uintptr_t)(t + 0x2C8u) == 4u;
}

/* Give one finished read back to the game (interrupts off). */
static void wnet_hand_over(struct rt_wnet_state* st, struct rt_wnet_di_slot* ds) {
    const int32_t res = ds->result;
    const uint32_t cb = ds->cb;
    const uint32_t arg = ds->arg;
    ds->state = 0u;
    ++st->reads_released;
    if (cb != 0u) ((wnet_di_cb_fn)(uintptr_t)cb)(res, arg);
}

/* Hand back, oldest first, the reads every console has finished (the count
 * in the inputs), so a load ends at the same update everywhere. The last
 * resort after 2 seconds keeps a game going if the counts ever stop
 * matching; with the music reads left out (wnet_on_ioctl) they should
 * not. */
static void wnet_release_di_reads(struct rt_wnet_state* st, uint32_t min_completed) {
    for (;;) {
        struct rt_wnet_di_slot* pick = 0;
        uint32_t i;
        const uint32_t msr = wnet_irq_off();
        for (i = 0u; i < RT_WNET_DI_SLOTS; ++i) {
            struct rt_wnet_di_slot* ds = &st->di_slots[i];
            if (ds->state == 2u && (pick == 0 || (int32_t)(ds->seq - pick->seq) < 0)) pick = ds;
        }
        if (pick == 0 || (st->reads_released >= min_completed && (uint32_t)(st->cur_frame - pick->done_frame) < 120u)) {
            wnet_irq_restore(msr);
            return;
        }
        wnet_hand_over(st, pick);
        wnet_irq_restore(msr);
    }
}

static void wnet_sample_local(struct rt_wnet_context* c, struct rt_wnet_state* st,
                              struct wnet_seat_input out[WNET_MAX_SEATS]) {
    uint8_t scratch[WNET_KPAD_SAMPLE_BYTES];
    uint32_t phys;
    st->in_sampler = 1u;
    for (phys = 0u; phys < c->local_count && phys < WNET_MAX_SEATS; ++phys) {
        uint32_t probe_dev = WNET_DEV_NONE;
        int32_t probe_res;
        int32_t kpad_err = 0;
        int32_t kpad_res;
        uint32_t i;
        for (i = 0u; i < sizeof(scratch); ++i) scratch[i] = 0u;
        probe_res = wnet_replay_probe((int32_t)phys, &probe_dev);
        kpad_res = wnet_replay_kpad((int32_t)phys, scratch, 1u, &kpad_err, c->kpad_takes_error);
        wnet_kpad_to_input(scratch, c->kpad_status_bytes, kpad_res, probe_res, probe_dev, &out[phys]);
        /* The emulated remote can report "not ready" (-2) for the first few
         * frames of a launch. Games treat a probe of -2 as no controller yet
         * and some then stop calling KPADRead until it becomes ready; that
         * would freeze this console's gate before the remote ever is. Agree
         * the same connected rest pose the startup frames already use and
         * let the real status take over once the remote is ready. */
        if (out[phys].wpad_err == -2) {
            uint32_t j;
            for (j = 0u; j < sizeof(out[phys]); ++j) ((uint8_t*)&out[phys])[j] = 0u;
            out[phys].dev_type = WNET_DEV_CORE;
            out[phys].wpad_err = 0;
            out[phys].acc_y = -32;
        }
    }
    out[0].music = st->pending_music;
    st->pending_music = 0u;
    st->in_sampler = 0u;
}

/* The audio queries already consumed local sequence events. Replace only
 * their game-facing results, before the game's replay override. */
void wnet_on_beat(struct rt_wnet_context* context, uint8_t* small_data) {
    struct rt_wnet_state* state = (struct rt_wnet_state*)(uintptr_t)context->state;
    uint16_t* tempo = (uint16_t*)(small_data + state->tempo_offset);
    uint8_t* beat = small_data + state->beat_offset;
    const uint32_t agreed = state->cur_slot.seats[0].music;
    if (context->role == WNET_ROLE_HOST) {
        state->pending_music = ((uint32_t)*tempo << 16) | ((uint32_t)beat[0] << 8) | beat[1];
    }
    *tempo = agreed ? (uint16_t)(agreed >> 16) : 120u;
    beat[0] = (uint8_t)(agreed >> 8);
    beat[1] = (uint8_t)agreed;
}

uint32_t wnet_native_drop_addr(void);

/* A guest's physical Remote fires WPAD callbacks on its own channel number,
 * while the game's channel of that number is a remote seat (or another local
 * seat). Mute those native callbacks and remember the game's handlers so
 * netplay can drive every guest seat from the shared input alone. */
static void wnet_mute_native(const struct rt_wnet_context* c, struct rt_wnet_state* st) {
    const uint32_t drop = wnet_native_drop_addr();
    uint32_t chan;
    if (c->local_start == 0u) return;
    for (chan = 0u; chan < c->local_count && chan < WNET_MAX_SEATS; ++chan) {
        uint32_t slot, cur;
        if (c->kpad_connect != 0u) {
            slot = c->kpad_connect + chan * c->kpad_stride;
            cur = *(const volatile uint32_t*)(uintptr_t)slot;
            if (cur != drop) {
                st->native_connect_cb[chan] = cur; /* 0 when the game removed it */
                *(volatile uint32_t*)(uintptr_t)slot = drop;
            }
        }
        if (c->extension_table != 0u) {
            const uint32_t block = *(const volatile uint32_t*)(uintptr_t)(c->extension_table + chan * 4u);
            if (!wnet_in_ram(block)) continue;
            slot = block + c->extension_offset + 4u;
            if (c->kpad_connect == 0u) {
                cur = *(const volatile uint32_t*)(uintptr_t)slot;
                if (cur != drop) {
                    st->native_connect_cb[chan] = cur; /* 0 when the game removed it */
                    *(volatile uint32_t*)(uintptr_t)slot = drop;
                }
            }
            slot = block + c->extension_offset;
            cur = *(const volatile uint32_t*)(uintptr_t)slot;
            if (cur != drop) {
                st->native_ext_cb[chan] = cur;
                *(volatile uint32_t*)(uintptr_t)slot = drop;
            }
        }
    }
}

static uint32_t wnet_connect_cb(const struct rt_wnet_context* c, const struct rt_wnet_state* st, uint32_t seat) {
    uint32_t block;
    if (c->local_start != 0u && seat < c->local_count) return st->native_connect_cb[seat];
    if (c->kpad_connect != 0u)
        return *(const volatile uint32_t*)(uintptr_t)(c->kpad_connect + seat * c->kpad_stride);
    if (c->extension_table == 0u) return 0u;
    block = *(const volatile uint32_t*)(uintptr_t)(c->extension_table + seat * 4u);
    if (!wnet_in_ram(block)) return 0u;
    return *(const volatile uint32_t*)(uintptr_t)(block + c->extension_offset + 4u);
}

static uint32_t wnet_extension_cb(const struct rt_wnet_context* c, const struct rt_wnet_state* st, uint32_t seat) {
    uint32_t block;
    if (c->extension_table == 0u) return 0u;
    if (c->local_start != 0u && seat < c->local_count) return st->native_ext_cb[seat];
    block = *(const volatile uint32_t*)(uintptr_t)(c->extension_table + seat * 4u);
    if (!wnet_in_ram(block)) return 0u;
    return *(const volatile uint32_t*)(uintptr_t)(block + c->extension_offset);
}

/* Tell the game about seat connections and attachments. Some games register
 * their extension handler only after connection, and Galaxy 2 waits for that
 * handler even when both the probe and the sample report a Nunchuk; the first
 * Galaxy also checks them again minutes later and shows an error when player
 * one's Remote and Nunchuk do not match the other console's. A host's local
 * seats get their own WPAD events; a guest's do not reach the game (muted
 * above), so netplay announces every guest seat and every remote seat here. */
static void wnet_notify_seats(const struct rt_wnet_context* c, struct rt_wnet_state* st) {
    typedef void (*notify_fn)(int32_t, int32_t);
    uint32_t seat;
    wnet_mute_native(c, st);
    for (seat = 0u; seat < c->total_players && seat < WNET_MAX_SEATS; ++seat) {
        const uint8_t device = st->cur_slot.seats[seat].dev_type;
        const uint8_t kind = (uint8_t)(device + 1u); /* zero means disconnected */
        uint32_t callback;
        if (c->local_start == 0u && seat < c->local_count) continue;
        if (st->announced[seat] == kind) continue;
        if ((!kind || !st->announced[seat]) && (c->kpad_connect || c->extension_table)) {
            callback = wnet_connect_cb(c, st, seat);
            if (!wnet_in_ram(callback)) continue;
            ((notify_fn)(uintptr_t)callback)(seat, kind ? 0 : -1);
            /* A connect handler often registers the extension handler, so
             * take the game's new handlers before announcing the extension. */
            wnet_mute_native(c, st);
            st->announced[seat] = kind ? WNET_DEV_CORE + 1u : 0u;
        }
        if (kind && c->extension_table && (device != WNET_DEV_CORE || st->announced[seat] > 1u)) {
            callback = wnet_extension_cb(c, st, seat);
            if (!wnet_in_ram(callback)) continue;
            ((notify_fn)(uintptr_t)callback)(seat, device);
        }
        st->announced[seat] = kind;
    }
    wnet_mute_native(c, st);
}

static void wnet_send_to_watchers(struct rt_wnet_context* c, struct rt_wnet_state* st, uint32_t agreed_frame,
                                  int stop_flag) {
    uint32_t now_tb;
    uint32_t i;
    if (c->role != WNET_ROLE_HOST || c->watcher_count == 0u) return;
    now_tb = wnet_tb();
    for (i = 0u; i < WNET_MAX_WATCHERS; ++i) {
        struct wnet_watch_peer* w = &st->watchers[i];
        const struct wnet_ckpt* ck;
        size_t n;
        if (!w->active || w->dropped) continue;
        if (!stop_flag) {
            if ((w->ack_frame != WNET_NO_FRAME && w->ack_frame >= agreed_frame) || w->last_rx_tb == 0u) {
                w->last_rx_tb = now_tb;
            } else if ((uint32_t)(now_tb - w->last_rx_tb) > (4u * WNET_TICKS_PER_SEC)) {
                w->dropped = 1u;
                continue;
            }
            if (!wnet_watch_should_send(&st->sync, w, agreed_frame, now_tb, c->ticks_per_frame)) continue;
        }
        if (!wnet_wait_net_done(st)) return;
        ck = wnet_watch_checkpoint(st, w->ack_frame);
        n = wnet_encode_watch_packet(&st->sync, w, agreed_frame, st->tx_buf, WNET_MAX_PACKET_BYTES, ck, stop_flag);
        if (n > 0u) {
            wnet_udp_send_to(c, st, n, agreed_frame, w->ip, w->port, i + 1);
            w->last_tx_tb = now_tb;
        }
    }
}

static void wnet_send_watch_ack(struct rt_wnet_context* c, struct rt_wnet_state* st, uint32_t frame, uint32_t now_tb) {
    size_t n;
    if (!wnet_wait_net_done(st) || st->sync.remote_recv_frame == WNET_NO_FRAME) return;
    if ((uint32_t)(now_tb - st->watch_last_ack_tb) < (c->ticks_per_frame * 4u)) return;
    n = wnet_encode_watch_ack(&st->sync, (uint16_t)c->local_port, st->tx_buf, sizeof(st->tx_buf));
    if (n > 0u) {
        /* Do not acknowledge past a checkpoint still needed for replay. */
        const uint32_t next = st->last_ckpt_frame + RT_WNET_CKPT_INTERVAL;
        if (st->sync.remote_recv_frame >= next) wnet_put_be32(st->tx_buf + 4, next - 1u);
        wnet_udp_send(c, st, n, frame);
        st->watch_last_ack_tb = now_tb;
    }
}

static void wnet_advance_frame(struct rt_wnet_context* c, struct rt_wnet_state* st) {
    struct wnet_seat_input local_in[WNET_MAX_SEATS];
    const uint32_t frame = st->cur_frame;
    const uint32_t target = frame + c->delay;
    const int is_watch = c->role == WNET_ROLE_WATCH;
    const int need_ckpt = (frame > 0u && (frame % RT_WNET_CKPT_INTERVAL) == 0u);
    uint32_t i;
    uint32_t last_tx_tb;
    uint32_t wait_start_tb;

    if (!is_watch) {
        for (i = 0u; i < WNET_MAX_SEATS; ++i) {
            local_in[i].dev_type = WNET_DEV_NONE;
            local_in[i].wpad_err = -1;
        }

        wnet_sample_local(c, st, local_in);
        (void)wnet_sync_record_local(&st->sync, target, local_in,
                                     (st->local_reads_completed & WNET_READS_MASK) | (st->async_local << 24));

        if (need_ckpt && !st->has_pending_local_ckpt && wnet_sync_frame_ready(&st->sync, frame)) {
            wnet_capture_checkpoint(c, st, frame);
        }

        {
            const struct wnet_ckpt* send_ck = 0;
            if (st->has_pending_local_ckpt) {
                send_ck = &st->pending_local_ckpt;
            } else if (st->has_last_local_ckpt &&
                       (st->sync.peer_ack_frame == WNET_NO_FRAME ||
                        st->sync.peer_ack_frame < st->last_local_ckpt.frame + c->delay)) {
                send_ck = &st->last_local_ckpt;
            }
            if (wnet_sync_should_send(&st->sync, target, st->has_pending_local_ckpt)) {
                wnet_send_player_packet(c, st, frame, send_ck, 0);
            }
        }
    }

    wnet_poll_rx(c, st, frame);

    wait_start_tb = wnet_tb();
    last_tx_tb = wait_start_tb;
    while (!st->stopped && !st->desynced) {
        const int inputs_ready = wnet_sync_frame_ready(&st->sync, frame);
        uint32_t now_tb;
        int ckpt_ready;
        if (!is_watch && inputs_ready && need_ckpt && !st->has_pending_local_ckpt) {
            wnet_capture_checkpoint(c, st, frame);
            wnet_send_player_packet(c, st, frame, &st->pending_local_ckpt, 0);
            last_tx_tb = wnet_tb();
        }
        ckpt_ready = !need_ckpt || (st->has_pending_peer_ckpt && st->pending_peer_ckpt.frame == frame);
        if (st->test_hold && frame >= st->test_hold) {
            wait_start_tb = wnet_tb(); /* a harness's hold is not a dead peer */
        } else if (inputs_ready && ckpt_ready) {
            break;
        }

        ++st->stall_count;
        now_tb = wnet_tb();
        if ((uint32_t)(now_tb - last_tx_tb) >= (c->ticks_per_frame * 4u)) {
            if (is_watch) {
                wnet_send_watch_ack(c, st, frame, now_tb);
            } else {
                const struct wnet_ckpt* tx_ck = st->has_pending_local_ckpt
                                                    ? &st->pending_local_ckpt
                                                    : (st->has_last_local_ckpt ? &st->last_local_ckpt : 0);
                wnet_send_player_packet(c, st, frame, tx_ck, 0);
            }
            last_tx_tb = now_tb;
        }
        wnet_poll_rx(c, st, frame);

        /* 15 second hard timeout stops cleanly on dead peer. */
        if ((uint32_t)(now_tb - wait_start_tb) > (15u * WNET_TICKS_PER_SEC)) {
            st->stopped = 1u;
            break;
        }
    }

    if (!st->stopped && !st->desynced && need_ckpt && st->has_pending_peer_ckpt &&
        st->pending_peer_ckpt.frame == frame) {
        if (is_watch) wnet_capture_checkpoint(c, st, frame);
        wnet_check_checkpoint(c, st, frame);
    }

    if (st->stopped || st->desynced) {
        wnet_send_to_watchers(c, st, frame, 1);
        for (;;) {
        } /* freeze cleanly on desync or peer stop so screenshot/memory capture stays exact */
    }

    /* Update prev_seats, switch active cur_slot, and release agreed DI completions. */
    for (i = 0u; i < WNET_MAX_SEATS; ++i) st->prev_seats[i] = st->cur_slot.seats[i];
    {
        const struct wnet_frame_slot* ready_slot = wnet_sync_get_slot(&st->sync, frame);
        if (ready_slot != 0) {
            uint32_t min_reads;
            st->cur_slot = *ready_slot;
            wnet_notify_seats(c, st);
            min_reads = wnet_agreed_reads(st->cur_slot.local_reads, st->cur_slot.remote_reads) & WNET_READS_MASK;
            if (c->flags & RT_WNET_FLAG_DI_HOLD) wnet_release_di_reads(st, min_reads);
        }
    }
    if (is_watch) {
        wnet_send_watch_ack(c, st, frame, wnet_tb());
    } else {
        wnet_send_to_watchers(c, st, frame, 0);
    }

    if (frame - st->bw_window_start_frame >= 60u) {
        st->last_tx_pps = st->sync.tx_packets - st->bw_tx_pkts_prev;
        st->last_tx_bps = st->sync.tx_bytes - st->bw_tx_bytes_prev;
        st->last_rx_pps = st->sync.rx_packets - st->bw_rx_pkts_prev;
        st->last_rx_bps = st->sync.rx_bytes - st->bw_rx_bytes_prev;
        st->bw_tx_pkts_prev = st->sync.tx_packets;
        st->bw_tx_bytes_prev = st->sync.tx_bytes;
        st->bw_rx_pkts_prev = st->sync.rx_packets;
        st->bw_rx_bytes_prev = st->sync.rx_bytes;
        st->bw_window_start_frame = frame;
    }
}

static uint32_t wnet_read_vi_retrace(const struct rt_wnet_context* c) {
    if (c->retrace_count_ptr != 0u && wnet_in_ram(c->retrace_count_ptr)) {
        return *(const volatile uint32_t*)(uintptr_t)c->retrace_count_ptr;
    }
    return 0u;
}

/* Wait until the next retrace after the last update (or a frame's time when
 * the game has no retrace counter). */
typedef void (*wnet_sleep_thread_fn)(uint32_t queue);

static void wnet_wait_retrace(const struct rt_wnet_context* c, const struct rt_wnet_state* st) {
    if (c->retrace_count_ptr != 0u && c->retrace_queue != 0u && c->os_sleep_thread != 0u &&
        !wnet_in_interrupt_context()) {
        /* Sleep on the queue the retrace interrupt wakes, as the game's
         * own VIWaitForRetrace does (interrupts off around the check, so
         * the wakeup can't fall between it and the sleep). A busy wait at
         * the game thread's priority starves the threads below it:
         * Kirby's Return to Dream Land's movie player stopped on the
         * guest, whose game thread read the controller again before
         * every retrace during the opening movie. */
        const uint32_t msr = wnet_irq_off();
        while (wnet_read_vi_retrace(c) == st->gate_vi) {
            ((wnet_sleep_thread_fn)(uintptr_t)c->os_sleep_thread)(c->retrace_queue);
        }
        wnet_irq_restore(msr);
    } else if (c->retrace_count_ptr != 0u) {
        while (wnet_read_vi_retrace(c) == st->gate_vi) {
        }
    } else {
        while ((uint32_t)(wnet_tb() - st->last_gate_tb) < c->ticks_per_frame / 2u) {
        }
    }
}

int32_t wnet_on_kpad(struct rt_wnet_context* c, int32_t chan, uint8_t* status, uint32_t count, int32_t* err,
                     uint32_t caller_lr) {
    struct rt_wnet_state* st = wnet_st(c);
    int32_t* out_err;
    if (st == 0 || (c->flags & RT_WNET_FLAG_ACTIVE) == 0u) {
        return wnet_replay_kpad(chan, status, count, err, c != 0 ? c->kpad_takes_error : 0u);
    }
    out_err = c->kpad_takes_error ? err : 0;
    if (st->in_wnet || st->in_sampler) {
        return wnet_replay_kpad(chan, status, count, err, c->kpad_takes_error);
    }

    /* The thread first, so no clock read between the two sees the flag
     * with the last reader's thread; again after the setup, which clears it. */
    st->wnet_thread = *(const volatile uint32_t*)(uintptr_t)0x800000E4u;
    st->in_wnet = 1u;
    if (!st->initialized) {
        wnet_init_state(c, st);
        st->wnet_thread = *(const volatile uint32_t*)(uintptr_t)0x800000E4u;
    }

    if (chan >= 0 && chan < (int32_t)WNET_MAX_SEATS) {
        const uint32_t bit = 1u << (uint32_t)chan;
        const uint32_t vi = wnet_read_vi_retrace(c);
        int advance = 0;

        if (!st->gate_started) {
            st->gate_started = 1u;
            st->cur_frame = 0u;
            st->chan_seen_mask = bit;
            advance = 1;
        } else if ((st->chan_seen_mask & bit) != 0u) {
            int vi_changed = (c->retrace_count_ptr != 0u) ? (vi != st->gate_vi)
                                                          : ((uint32_t)(wnet_tb() - st->last_gate_tb) >=
                                                             (c->ticks_per_frame / 2u));
            /* A new sweep waits for the retrace (wnet_starts_sweep). Not with
             * interrupts off: the retrace count would never move. */
            if (!vi_changed && wnet_starts_sweep(st, (uint32_t)chan, caller_lr)) {
                /* The retrace only moves in an interrupt, so a main loop
                 * that keeps interrupts off (Mario Party 8) counts the
                 * sweep without waiting, as before. */
                if (wnet_msr() & RT_WNET_MSR_EE) wnet_wait_retrace(c, st);
                vi_changed = 1;
            }
            if (vi_changed) {
                ++st->cur_frame;
                st->chan_seen_mask = bit;
                advance = 1;
            }
        } else {
            st->chan_seen_mask |= bit;
        }

        if (advance) {
            st->sweep_caller = chan == 0 ? caller_lr : 0u;
            st->main_thread = *(const volatile uint32_t*)(uintptr_t)0x800000E4u;
            wnet_advance_frame(c, st);
            st->clock_reads = 0u;
            st->gate_vi = wnet_read_vi_retrace(c);
            st->last_gate_tb = wnet_tb();
        }
    }

    st->in_wnet = 0u;
    if (chan < 0 || chan >= (int32_t)c->total_players || status == 0 || count == 0u) {
        if (out_err != 0) *out_err = -1;
        return 0;
    }
    return wnet_input_to_kpad(&st->cur_slot.seats[chan], &st->prev_seats[chan], status, c->kpad_status_bytes,
                              out_err);
}

int32_t wnet_on_probe(struct rt_wnet_context* c, int32_t chan, uint32_t* type) {
    struct rt_wnet_state* st = wnet_st(c);
    if (st == 0 || (c->flags & RT_WNET_FLAG_ACTIVE) == 0u || st->in_sampler) {
        return wnet_replay_probe(chan, type);
    }
    /* WPAD's interrupt handlers configure the physical remote, not the
     * network seat that the game sees on this channel. A main loop that keeps
     * interrupts off still runs in its own context, not an interrupt's. */
    if (!st->gate_started) {
        if (wnet_in_interrupt_context()) return wnet_replay_probe(chan, type);
        if (!st->initialized) wnet_init_state(c, st);
        return wnet_probe_seat(&st->cur_slot, c->total_players, chan, type);
    }
    if ((wnet_msr() & 0x8000u) == 0u && wnet_in_interrupt_context()) {
        return wnet_replay_probe(chan, type);
    }
    return wnet_probe_seat(&st->cur_slot, c->total_players, chan, type);
}

int32_t wnet_on_unified(struct rt_wnet_context* c, int32_t chan, uint8_t* status, uint32_t count) {
    struct rt_wnet_state* st = wnet_st(c);
    (void)count;
    if (st == 0 || (c->flags & RT_WNET_FLAG_ACTIVE) == 0u || st->in_sampler || !st->gate_started) {
        return wnet_replay_unified(chan, status, count);
    }
    if (chan < 0 || chan >= (int32_t)c->total_players || status == 0 || count == 0u) return -1;
    {
        const struct wnet_seat_input* seat = &st->cur_slot.seats[chan];
        if (seat->dev_type == WNET_DEV_NONE || seat->wpad_err != 0) return -1;
        wnet_unified_sample(status, c->unified_bytes, seat);
    }
    return 1;
}

static __attribute__((noinline)) uint32_t wnet_map_seat(const struct rt_wnet_context* c, int32_t chan) {
    struct wnet_seat_map map;
    if (chan < 0 || !wnet_seat_map_init(&map, c->role, c->total_players, c->local_count, c->local_start)) {
        return 0xFFu;
    }
    return wnet_seat_to_phys(&map, (uint32_t)chan);
}

/* The game rumbles a channel, which netplay made a seat: the rumble goes to
 * the Wii Remote that plays that seat on this console, and a seat another
 * console plays rumbles nothing here. Without this a guest playing as
 * player 2 holds Wii Remote 1, so player 1's rumble shook it (testers on two
 * real Wiis, New Super Mario Bros. Wii). WPADControlMotor returns nothing and
 * takes no callback, so dropping a call leaves the game nothing to wait for. */
void wnet_on_motor(struct rt_wnet_context* c, int32_t chan, uint32_t command) {
    uint32_t phys;
    if ((c->flags & RT_WNET_FLAG_ACTIVE) == 0u) {
        wnet_replay_motor(chan, command);
        return;
    }
    phys = wnet_map_seat(c, chan);
    if (phys == 0xFFu) return;
    wnet_replay_motor((int32_t)phys, command);
}

/* Route Wii Remote speaker calls per seat, matching rumble. A seat played on
 * another console answers just as WPAD does when no Wii Remote is connected
 * on that channel: WPADControlSpeaker invokes cb(seat, -1) synchronously and
 * returns -1; WPADSendStreamData returns -1; WPADCanSendStreamData and
 * WPADIsSpeakerEnabled return 0. For a local seat, WPADControlSpeaker passes
 * our callback wrapper so the game's callback receives the seat back rather
 * than the physical channel. */
void wnet_on_speaker_done(struct rt_wnet_context* c, int32_t phys, int32_t result) {
    uint32_t cb;
    int32_t seat = phys;
    if (c == 0) return;
    {
        const uint32_t msr = wnet_irq_off();
        cb = wnet_speaker_take(c->speaker_cb, c->speaker_seat, phys, &seat);
        wnet_irq_restore(msr);
    }
    if (cb != 0u) ((wnet_speaker_cb_fn)(uintptr_t)cb)(seat, result);
}

int32_t wnet_on_speaker_control(struct rt_wnet_context* c, int32_t chan, uint32_t command, uint32_t cb) {
    uint32_t phys;
    if ((c->flags & RT_WNET_FLAG_ACTIVE) == 0u) {
        return wnet_replay_spkctrl(chan, command, cb);
    }
    phys = wnet_map_seat(c, chan);
    if (phys == 0xFFu) {
        if (cb != 0u) ((wnet_speaker_cb_fn)(uintptr_t)cb)(chan, -1);
        return -1;
    }
    if (cb == 0u) {
        return wnet_replay_spkctrl((int32_t)phys, command, 0u);
    }
    {
        const uint32_t msr = wnet_irq_off();
        wnet_speaker_save(c->speaker_cb, c->speaker_seat, phys, (uint32_t)chan, cb);
        wnet_irq_restore(msr);
    }
    return wnet_replay_spkctrl((int32_t)phys, command, c->complete_speaker);
}

int32_t wnet_on_send_stream(struct rt_wnet_context* c, int32_t chan, const void* buf, uint32_t len) {
    uint32_t phys;
    if ((c->flags & RT_WNET_FLAG_ACTIVE) == 0u) {
        return wnet_replay_sendstream(chan, buf, len);
    }
    phys = wnet_map_seat(c, chan);
    if (phys == 0xFFu) return -1;
    return wnet_replay_sendstream((int32_t)phys, buf, len);
}

int32_t wnet_on_can_stream(struct rt_wnet_context* c, int32_t chan) {
    uint32_t phys;
    if ((c->flags & RT_WNET_FLAG_ACTIVE) == 0u) {
        return wnet_replay_canstream(chan);
    }
    phys = wnet_map_seat(c, chan);
    if (phys == 0xFFu) return 0;
    return wnet_replay_canstream((int32_t)phys);
}

int32_t wnet_on_speaker_enabled(struct rt_wnet_context* c, int32_t chan) {
    uint32_t phys;
    if ((c->flags & RT_WNET_FLAG_ACTIVE) == 0u) {
        return wnet_replay_spkenabled(chan);
    }
    phys = wnet_map_seat(c, chan);
    if (phys == 0xFFu) return 0;
    return wnet_replay_spkenabled((int32_t)phys);
}

/* A free hand-over slot for a read (or a held load mark) that will
 * call cb(result, arg) once released, or RT_WNET_DI_SLOTS when all are
 * busy. */
static uint32_t wnet_take_di_slot(struct rt_wnet_state* st, uint32_t cb, uint32_t arg) {
    const uint32_t msr = wnet_irq_off();
    uint32_t i;
    for (i = 0u; i < RT_WNET_DI_SLOTS; ++i) {
        struct rt_wnet_di_slot* ds = &st->di_slots[i];
        if (ds->state == 0u) {
            ds->state = 1u;
            ds->cb = cb;
            ds->arg = arg;
            ds->result = 0;
            ds->seq = st->reads_started++;
            break;
        }
    }
    wnet_irq_restore(msr);
    return i;
}

int32_t wnet_on_ioctl(struct rt_wnet_context* c, uint32_t* args) {
    struct rt_wnet_state* st = wnet_st(c);
    uint32_t i;
    if (st == 0 || (c->flags & RT_WNET_FLAG_DI_HOLD) == 0u || !st->initialized || !st->gate_started) {
        return -1;
    }
    /* Match /dev/di DVDLowRead (cmd 0x71, in_len 32, non-null out & cb). */
    if (args[1] != WNET_DI_READ_CMD || args[3] != 0x20u || args[4] == 0u || args[5] == 0u || args[6] == 0u) {
        return -1;
    }
    if (!args[2] || (args[2] & 3u)) return -1;
    const uint32_t start_word = ((const uint32_t*)(uintptr_t)args[2])[2];
    if (wnet_music_read(st, start_word, args[5])) return -1;
    i = wnet_take_di_slot(st, args[6], args[7]);
    if (i < RT_WNET_DI_SLOTS) {
        args[6] = c->complete_di;
        args[7] = (uint32_t)(uintptr_t)&st->di_slots[i];
        return (int32_t)i;
    }
    return -1;
}

int32_t wnet_after_ioctl(struct rt_wnet_context* c, int32_t slot, int32_t result) {
    struct rt_wnet_state* st = wnet_st(c);
    if (st != 0 && slot >= 0 && (uint32_t)slot < RT_WNET_DI_SLOTS && result < 0) {
        st->di_slots[slot].state = 0u;
    }
    return result;
}

static void wnet_release_stale_di(const struct rt_wnet_context* c, struct rt_wnet_state* st);

void wnet_on_di_done(struct rt_wnet_context* c, int32_t result, void* arg) {
    struct rt_wnet_state* st = wnet_st(c);
    struct rt_wnet_di_slot* ds = (struct rt_wnet_di_slot*)arg;
    if (st == 0 || ds == 0) return;
    ds->result = result;
    ds->done_frame = st->cur_frame;
    ds->state = 2u;
    ++st->local_reads_completed;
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
 * (a level being built) gets its reads at its next gate, unless 2 seconds
 * pass without one: then it may be polling for the read itself, and a
 * mismatch the checkpoints report beats a game that never goes on. */
static void wnet_release_stale_di(const struct rt_wnet_context* c, struct rt_wnet_state* st) {
    if (st == 0 || (c->flags & RT_WNET_FLAG_DI_HOLD) == 0u || !st->initialized || !st->gate_started) return;
    if (st->in_wnet || st->in_sampler || c->retrace_count_ptr == 0u) return;
    {
        const uint32_t quiet = wnet_read_vi_retrace(c) - st->gate_vi;
        if (quiet < 4u || (quiet < 120u && !wnet_main_asleep(st))) return;
    }
    wnet_release_di_reads(st, 0xFFFFFFFFu); /* all of them, oldest first */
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
    if (wnet_msr() & RT_WNET_MSR_EE) wnet_wait_retrace(c, st);
    st->wnet_thread = *(const volatile uint32_t*)(uintptr_t)0x800000E4u;
    st->in_wnet = 1u;
    ++st->cur_frame;
    st->chan_seen_mask = (1u << WNET_MAX_SEATS) - 1u; /* the next read after a retrace is a new update */
    st->sweep_caller = 0u;
    wnet_advance_frame(c, st);
    st->gate_vi = wnet_read_vi_retrace(c);
    st->last_gate_tb = wnet_tb();
    ++st->spin_updates;
    st->spin_last_frame = st->cur_frame;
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
    uint32_t th, game, *reads, n = 0u, steps = 0u, msr;
    uint64_t startup;
    if (wnet_clock_may_hand_over(wnet_msr())) wnet_release_stale_di(c, st);
    if (st == 0 || (c->flags & RT_WNET_FLAG_CLOCK) == 0u) return 0;
    th = *(const volatile uint32_t*)(uintptr_t)0x800000E4u;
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
    /* Interrupts off, so no thread switch splits taking a slot from
     * counting the read, and the game thread is read once for both choices
     * below (another thread's update could change it in between). */
    msr = wnet_irq_off();
    game = st->main_thread;
    reads = wnet_pre_clock_reads(st->pre_clock, th, !st->gate_started);
    if (reads != 0) {
        steps = *reads;
        if (!st->gate_started || th != game) n = steps = ++*reads;
    }
    wnet_irq_restore(msr);
    startup = wnet_pre_gate_time(steps, c->ticks_per_frame);
    if (st->gate_started) {
        /* The game thread, outside the gate itself (the network wait
         * unmasks interrupts): its reads count toward an update. An
         * interrupt's callback is already kept out above; with interrupts off
         * the update doesn't wait for the retrace (see wnet_spin_update). */
        if (st->initialized && !st->in_wnet && th == game) {
            if (wnet_clock_read_updates(&st->clock_reads)) wnet_spin_update(c, st);
        } else if (n == 0u || !st->initialized) {
            return 0;
        }
        /* Another thread still steps once per read, so a thread that waits
         * on the clock while the game thread waits on it gets there. */
        const uint64_t elapsed = wnet_frame_time(st->cur_frame, c->ticks_per_frame);
        *out = th == game ? wnet_game_time(startup, elapsed, c->ticks_per_frame) : startup + elapsed;
    } else if (reads == 0) {
        return 0;
    } else {
        *out = startup;
    }
    return 1;
}

int32_t wnet_on_ostime(struct rt_wnet_context* c, uint64_t* out, uint32_t outer) {
    uint64_t t;
    if (out == 0 || !wnet_clock_value(c, &t, outer)) return 0;
    *out = wnet_clock_seed(c) + t;
    return 1;
}

/* The game thread asking whether a background job is done: the agreed
 * answer (wnet_async_answer). Other threads, and netplay's own wait, get the
 * game's answer. */
uint32_t wnet_on_async_end(struct rt_wnet_context* c, uint32_t done, uint32_t name) {
    struct rt_wnet_state* st = wnet_st(c);
    if (st == 0 || !st->initialized || st->in_wnet ||
        *(const volatile uint32_t*)(uintptr_t)0x800000E4u != st->main_thread)
        return done;
    {
        const uint32_t agreed = (st->cur_slot.local_reads & st->cur_slot.remote_reads) >> 24;
        if (c->role == WNET_ROLE_WATCH)
            return (uint32_t)wnet_async_answer_watch(st->async_names, &st->async_local, name, (int)done, agreed);
        return (uint32_t)wnet_async_answer(st->async_names, &st->async_local, name, (int)done, agreed);
    }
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
    if (st == 0 || (c->flags & RT_WNET_FLAG_DI_HOLD) == 0u || !st->initialized || !st->gate_started) return 0u;
    i = wnet_take_di_slot(st, finish, command);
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

int32_t wnet_on_ostick(struct rt_wnet_context* c, uint32_t* out) {
    uint64_t t;
    if (out == 0 || !wnet_clock_value(c, &t, 0u)) return 0;
    *out = c->clock_seed_lo + (uint32_t)t;
    return 1;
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
