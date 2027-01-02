/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "rtstate.h"
#include "gc/gc_list.h"
#include "rtcipher.h"
#include "rthome.h"
#include "stateblock.h"

#define HID_INPUT 0xA1u
#define HID_OUTPUT 0xA2u
#define HID_SET_OUTPUT 0x52u     /* the same reports over the control channel */
#define OUT_WRITE 0x16u
#define OUT_READ 0x17u
#define REGISTER_SPACE 4u
#define CIPHER_LINK_USED 0x10000u

static struct rtstate_cipher_link* rtstate_cipher_link(struct rtstate_cipher* cipher, const uint8_t* data, int add) {
    const uint32_t handle = CIPHER_LINK_USED | data[0] | ((data[1] & 15u) << 8);
    struct rtstate_cipher_link* unused = 0;
    uint32_t i;
    for (i = 0; i < 4; ++i) {
        if (cipher->links[i].handle == handle) return &cipher->links[i];
        if (!cipher->links[i].handle && !unused) unused = &cipher->links[i];
    }
    if (!add || !unused) return 0;
    unused->handle = handle;
    return unused;
}

static int rtstate_cipher_scrambles(const struct rtstate_key* key) {
    return key->mode == RTSTATE_CIPHER_KEYED || key->mode == RTSTATE_CIPHER_FIXED;
}

static void rtstate_cipher_make(uintptr_t tables, struct rtstate_key* key) {
    uint32_t i;
    if (key->mode == RTSTATE_CIPHER_FIXED) {
        for (i = 0; i < 8; ++i) key->xor_table[i] = key->add_table[i] = 0x17u;
    } else if (key->mode == RTSTATE_CIPHER_KEYED &&
               (!tables || !rtcipher_tables((const uint8_t*)tables, key->written, key->xor_table,
                                            key->add_table))) {
        key->mode = RTSTATE_CIPHER_FAILED;
    }
}

static void rtstate_cipher_copy(struct rtstate_key* to, const struct rtstate_key* from) {
    const uint8_t* source = (const uint8_t*)from;
    uint8_t* target = (uint8_t*)to;
    uint32_t i;
    for (i = 0; i < sizeof(*to); ++i) target[i] = source[i];
}

/* A report on its way to the Wii Remote: an ACL packet with one HID output
 * report. Only reads and writes of registers matter here. */
void rtstate_cipher_sent(struct rtstate_cipher* cipher, const uint8_t* data, uint32_t bytes) {
    struct rtstate_cipher_link* link;
    struct rtstate_key* key;
    uint32_t address;
    uint32_t size;
    uint32_t i;
    int changed = 0;
    if (bytes < 15 || (data[8] != HID_OUTPUT && data[8] != HID_SET_OUTPUT) ||
        (data[9] != OUT_WRITE && data[9] != OUT_READ)) return;
    address = ((uint32_t)data[11] << 16) | ((uint32_t)data[12] << 8) | data[13];
    const int registers = (data[10] & REGISTER_SPACE) != 0;
    /* The Remote's bus ignores the lowest bit of 0xA4. */
    const int extension = registers && (address & 0xFE0000u) == 0xA40000u;
    link = rtstate_cipher_link(cipher, data, 1);
    if (!link) return;
    if (data[9] == OUT_READ) {
        link->reading = extension;
        return;
    }
    if (!registers) return;
    key = &link->live;
    size = data[14];
    if (size > 16 || bytes < 15 + size) return;
    if ((address & 0xFFFFFFu) == 0xA600FEu && size && data[15]) {
        /* A MotionPlus switched on sends everything unscrambled. */
        key->mode = RTSTATE_CIPHER_PLAIN;
        changed = 1;
    }
    if (extension) {
        /* A new key from its first byte on, even without the usual start. */
        if ((address & 0xFFFFu) == 0x40u && size > 1) {
            link->parts = 0;
            if (key->mode == RTSTATE_CIPHER_KEYED) key->mode = RTSTATE_CIPHER_ARMED;
        }
        for (i = 0; i < size; ++i) {
            const uint32_t at = (address + i) & 0xFFFFu;
            const uint8_t value = data[15 + i];
            if (at == 0xF0u && (value == 0xAAu || value == 0x55u)) {
                key->mode = value == 0xAAu ? RTSTATE_CIPHER_ARMED : RTSTATE_CIPHER_PLAIN;
                changed = 1;
            } else if (at >= 0x40u && at < 0x50u) {
                key->written[at - 0x40u] = value;
                link->parts |= 1u << (at - 0x40u);
                changed = 1;
            }
        }
        if ((address & 0xFFFFu) == 0x40u && size == 1 && !data[15] &&
            (key->mode == RTSTATE_CIPHER_PLAIN || key->mode == RTSTATE_CIPHER_UNKNOWN)) {
            key->mode = RTSTATE_CIPHER_FIXED;
            rtstate_cipher_make(cipher->tables, key);
        } else if (key->mode == RTSTATE_CIPHER_ARMED && link->parts == 0xFFFFu) {
            key->mode = RTSTATE_CIPHER_KEYED;
            rtstate_cipher_make(cipher->tables, key);
        }
    }
    /* The game wrote it, so the game reads with it from now on. Any other
     * register, such as the camera's sensitivity, leaves both as they are. */
    if (changed) rtstate_cipher_copy(&link->game, key);
}

static int rtstate_cipher_same(const struct rtstate_key* a, const struct rtstate_key* b) {
    uint32_t i;
    if (!rtstate_cipher_scrambles(a) && !rtstate_cipher_scrambles(b)) return 1;
    if (a->mode != b->mode) return 0;
    for (i = 0; i < 8; ++i) {
        if (a->xor_table[i] != b->xor_table[i] || a->add_table[i] != b->add_table[i]) return 0;
    }
    return 1;
}

void rtstate_cipher_reply(struct rtstate_cipher* cipher, uint32_t slot, uint8_t* data, uint32_t bytes) {
    struct rtstate_cipher_link* link;
    uint32_t at;
    uint32_t end;
    uint32_t address = 0;
    if (slot == 2) {
        /* A connection made or ended: the extension starts afresh. */
        if (bytes >= 5 && (data[0] == 3 || data[0] == 5) && !data[2]) {
            link = rtstate_cipher_link(cipher, data + 3, 0);
            if (link) {
                uint8_t* clear = (uint8_t*)link;
                for (at = 0; at < sizeof(*link); ++at) clear[at] = 0;
            }
            if (data[0] == 3 && bytes >= 11) {
                link = rtstate_cipher_link(cipher, data + 3, 1);
                if (link) {
                    link->known = 1;
                    for (at = 0; at < 6; ++at) link->address[at] = data[5 + at];
                }
            }
        }
        return;
    }
    if (slot != 1 || bytes < 11 || data[8] != HID_INPUT) return;
    link = rtstate_cipher_link(cipher, data, 0);
    if (!link || rtstate_cipher_same(&link->live, &link->game)) return;
    /* Where the extension's bytes start behind the report's number. */
    const uint32_t report = data[9];
    if (report == 0x21u) {
        if (!link->reading || bytes < 16 || (data[12] & 15u)) return;
        address = data[14];
        at = 15;
        end = at + (data[12] >> 4) + 1u;
    } else {
        uint32_t size;
        if (report == 0x32u) { at = 12; size = 8; }
        else if (report == 0x34u) { at = 12; size = 19; }
        else if (report == 0x35u) { at = 15; size = 16; }
        else if (report == 0x36u) { at = 22; size = 9; }
        else if (report == 0x37u) { at = 25; size = 6; }
        else if (report == 0x3Du) { at = 10; size = 21; }
        else return;
        end = at + size;
    }
    if (end > bytes) end = bytes;
    for (; at < end; ++at, ++address) {
        uint8_t value = data[at];
        if (rtstate_cipher_scrambles(&link->live))
            value = rtcipher_plain(link->live.xor_table, link->live.add_table, value, address);
        if (rtstate_cipher_scrambles(&link->game))
            value = rtcipher_scramble(link->game.xor_table, link->game.add_table, value, address);
        data[at] = value;
    }
}

static struct rtstate_cipher_link* rtstate_cipher_route(const struct rtstate_cipher* cipher, uint32_t route) {
    uint32_t i;
    for (i = 0; i < 4; ++i) {
        if (route && cipher->links[i].handle == (CIPHER_LINK_USED | (route >> 16)))
            return (struct rtstate_cipher_link*)&cipher->links[i];
    }
    return 0;
}

void rtstate_cipher_save(const struct rtstate_cipher* cipher, const struct rtstate_remote* remote,
                         struct rtstate_saved_keys* saved) {
    uint32_t i;
    uint32_t j;
    for (i = 0; i < 4; ++i) {
        const struct rtstate_cipher_link* link = rtstate_cipher_route(cipher, remote->links[i].route);
        saved->mode[i] = link ? link->game.mode : RTSTATE_CIPHER_UNKNOWN;
        for (j = 0; j < 16; ++j) saved->written[i][j] = link ? link->game.written[j] : 0;
        for (j = 0; j < 6; ++j) saved->address[i][j] = link ? link->address[j] : 0;
    }
}

int rtstate_same_remotes(const struct rtstate_cipher* cipher, const struct rtstate_remote* saved_remote,
                         const struct rtstate_saved_keys* saved) {
    uint32_t i;
    uint32_t j;
    for (i = 0; i < 4; ++i) {
        const struct rtstate_cipher_link* link;
        if (!saved_remote->links[i].route) continue;
        link = rtstate_cipher_route(cipher, saved_remote->links[i].route);
        if (!link || !link->known) return 0;
        for (j = 0; j < 6; ++j) {
            if (link->address[j] != saved->address[i][j]) return 0;
        }
    }
    return 1;
}

static int rtstate_cipher_known(const struct rtstate_key* key) {
    return key->mode == RTSTATE_CIPHER_PLAIN || rtstate_cipher_scrambles(key);
}

int rtstate_cipher_load(struct rtstate_cipher* cipher, const struct rtstate_remote* saved_remote,
                        const struct rtstate_saved_keys* saved, int restarted, int apply) {
    uint32_t i;
    uint32_t j;
    for (i = 0; i < 4; ++i) {
        struct rtstate_cipher_link* link;
        struct rtstate_key key;
        int same;
        if (!(saved_remote->links[i].status & 2u)) continue;
        link = rtstate_cipher_route(cipher, saved_remote->links[i].route);
        key.mode = saved->mode[i];
        for (j = 0; j < 3; ++j) key.padding[j] = 0;
        for (j = 0; j < 16; ++j) key.written[j] = saved->written[i][j];
        for (j = 0; j < 8; ++j) key.xor_table[j] = key.add_table[j] = 0;
        rtstate_cipher_make(cipher->tables, &key);
        if (!link) return 0;
        /* Without a restart nothing needs changing while the key is still
         * the same, even one RiftWii can't read. Never in the middle of
         * setting an extension up: its key would be half the new one. */
        same = !restarted && key.mode == link->live.mode && key.mode != RTSTATE_CIPHER_ARMED;
        for (j = 0; j < 16; ++j) same &= key.written[j] == link->live.written[j];
        if (!same && (!rtstate_cipher_known(&link->live) || !rtstate_cipher_known(&key))) return 0;
        if (apply) rtstate_cipher_copy(&link->game, &key);
    }
    return 1;
}

void rtstate_remote_reply(struct rtstate_remote* remote, uint32_t slot, const uint8_t* data, uint32_t bytes) {
    uint32_t i;
    struct rtstate_route* link = 0;
    if (slot == 2) {
        /* A reconnect can reuse both the handle and the interrupt channel. */
        if (bytes >= 5 && (data[0] == 3 || data[0] == 5) && !data[2]) {
            const uint32_t handle = data[3] | ((data[4] & 15u) << 8);
            ++remote->generation;
            for (i = 0; i < 4; ++i) {
                if (remote->links[i].route >> 16 == handle) {
                    remote->links[i] = (struct rtstate_route){0};
                }
                /* Which player it was isn't known here. Those who are
                 * left come back with the game's next look at them. */
                remote->types[i] = 0;
            }
            remote->players = 0;
        }
        return;
    }
    if (slot != 1 || bytes < 10 || data[8] != 0xA1) return;
    const int status = data[9] == 0x20 && bytes >= 13;
    if (!status && (data[9] < 0x30 || data[9] > 0x3F)) return;
    const uint32_t handle = data[0] | ((data[1] & 15u) << 8);
    const uint32_t channel = data[6] | (data[7] << 8);
    const uint32_t route = (handle << 16) | channel;
    for (i = 0; i < 4; ++i) {
        struct rtstate_route* candidate = &remote->links[i];
        if (!candidate->route && !link) link = candidate;
        if (candidate->route && candidate->route >> 16 == handle) {
            link = candidate;
            break;
        }
    }
    if (!link || !channel) {
        remote->overflow = 1;
        return;
    }
    if (link->route && link->route != route) {
        ++remote->generation;
        link->report = 0;
        link->status = 0;
    }
    link->route = route;
    if (status) {
        /* Ignore the low battery bit. An unplug followed by a replug
         * invalidates the save even if the final type is identical. */
        if (link->status && ((link->status ^ data[12]) & 2)) ++remote->generation;
        link->status = 0x100u | (data[12] & 0xFEu);
    } else {
        link->report = (bytes << 8) | data[9];
    }
}

enum rtstate_log_result rtstate_remote_check(const struct rtstate_remote* live,
                                              const struct rtstate_remote* saved, int restarted, int keys_match,
                                              int same_remotes) {
    uint32_t i;
    uint32_t matched = 0;
    uint32_t players = live->players;
    /* The count of connections and accessory changes starts again with every
     * launch: it says nothing about a state from an earlier one. */
    if (!players || players != saved->players || live->overflow || saved->overflow ||
        (!restarted && live->generation != saved->generation)) return RTSTATE_REMOTE_CHANGED;
    /* With several players a connection must lead to the Remote it did at
     * the save, or the players would change places. */
    if (restarted && (players & (players - 1u)) && !same_remotes) return RTSTATE_REMOTE_PLAYERS;
    /* Within a continuous session the game keeps its player assignments.
     * Compare the player types separately from the unordered set of links. */
    for (i = 0; i < 4; ++i) {
        const struct rtstate_route* link = &live->links[i];
        uint32_t j;
        if (live->types[i] != saved->types[i]) return RTSTATE_REMOTE_CHANGED;
        if (!link->route) continue;
        if (!players || !link->report) return RTSTATE_REMOTE_CHANGED;
        players &= players - 1;
        for (j = 0; j < 4; ++j) {
            if (saved->links[j].route == link->route) break;
        }
        if (j == 4 || (matched & (1u << j)) || saved->links[j].report != link->report)
            return RTSTATE_REMOTE_CHANGED;
        matched |= 1u << j;
        if (saved->links[j].status != link->status) return RTSTATE_REMOTE_SETTINGS;
        const uint32_t mode = link->report & 255u;
        const int bare = !live->types[0] && !(link->status & 2) && (mode == 0x30 || mode == 0x31 || mode == 0x33);
        if (!bare && !keys_match) return RTSTATE_REMOTE_RESTART;
    }
    for (i = 0; i < 4; ++i) {
        if (saved->links[i].route && !(matched & (1u << i))) return RTSTATE_REMOTE_CHANGED;
    }
    return players ? RTSTATE_REMOTE_CHANGED : RTSTATE_FINISHED;
}

void rtstate_log(struct rtstate_history* history, const struct rtstate_record* record, int update) {
    uint32_t i;
    /* The launcher has already cleared unrecognised records. Replace
     * the in-progress entry in place so a load takes only one slot. */
    if (!update) {
        for (i = 0; i < 7; ++i) history->recent[i] = history->recent[i + 1];
    }
    history->magic = RTSTATE_MAGIC;
    history->recent[7] = *record;
}

int rtstate_place(struct rtstate_layout* layout, uint32_t low, uint32_t high,
                  uint32_t code_bytes, uint32_t free_jumps) {
    uint32_t work;
    if (free_jumps < RTSTATE_JUMPS || !code_bytes || code_bytes > RTSTATE_CODE_BYTES) return 0;
    if (low < 0x90000000u || low >= high || high > 0x94000000u) return 0;
    low = (low + 31u) & ~31u;
    work = (low + code_bytes + 31u) & ~31u;
    if (work + RTSTATE_WORK_BYTES > high) return 0;
    layout->code = low;
    layout->work = work;
    layout->arena_low = work + RTSTATE_WORK_BYTES;
    return 1;
}

enum rtstate_action rtstate_buttons(struct rtstate_hold* hold, uint32_t now, uint32_t buttons, int classic) {
    const uint32_t chord = classic ? RTHOME_CL_PLUS | RTHOME_CL_MINUS : 0x1010u;
    const uint32_t up = classic ? RTHOME_CL_UP : RTHOME_WR_UP;
    const uint32_t down = classic ? RTHOME_CL_DOWN : RTHOME_WR_DOWN;
    const uint32_t direction = buttons & (up | down);
    if ((buttons & chord) != chord) {
        hold->held = 0;
        hold->fired = 0;
    } else if (!hold->held) {
        hold->start = now;
        hold->held = 1;
    } else if (!hold->fired && now - hold->start >= RTSTATE_SECOND &&
               (direction == up || direction == down)) {
        hold->fired = 1;
        return direction == up ? RTSTATE_LOAD : RTSTATE_SAVE;
    }
    return RTSTATE_NONE;
}

static int rtstate_sound_quiet(const struct rtstate_sample* s) {
    const uint32_t control = s->dsp_control;
    if (control & 0x200u) return 0;
    if (control & 0xA8u & ((control & 0x150u) >> 1)) return 0;
    if ((s->audio_control & 12u) == 12u) return 0;
    if ((s->mail_to | s->mail_from) & 0x8000u) return 0;
    return !(s->playing & 0x8000u) || s->left <= (s->playing & 0x7FFFu) / 2u;
}

enum rtstate_result rtstate_moment(struct rtstate_wait* wait, const struct rtstate_sample* sample) {
    if (sample->now - wait->started >= 4u * RTSTATE_SECOND) return RTSTATE_TIMEOUT;
    if (!sample->disc_idle || !sample->graphics_idle || !sample->requests_ready ||
        !rtstate_sound_quiet(sample)) {
        wait->quiet = 0;
        return RTSTATE_WAIT;
    }
    if (!wait->quiet) {
        wait->quiet_since = sample->now;
        wait->quiet = 1;
    }
    if (sample->now - wait->quiet_since < RTSTATE_SECOND / 1000u) return RTSTATE_WAIT;
    if (!sample->ring || sample->ring_bytes > 0x04000000u ||
        !(gc_list_at_rest(sample->ring, sample->ring_bytes, sample->read, 0) == GC_LIST_WHOLE ||
          (sample->now - wait->started >= RTSTATE_PICTURE_WAIT &&
           gc_list_at_rest(sample->ring, sample->ring_bytes, sample->read, 1) == GC_LIST_WHOLE))) return RTSTATE_WAIT;
    return RTSTATE_READY;
}

int rtstate_submit(struct rtstate_pending* p, uint32_t command, uint32_t number,
                   const struct rtstate_request* request, int bluetooth_input) {
    uint32_t slot;
    if (command == 6 && number == 0x1000u && request->fd == 1 && request->bytes == 32 && request->output)
        slot = RTSTATE_SYSTEM;
    else if (command == 7 && bluetooth_input && (number == 1 || number == 2) &&
             request->bytes && request->bytes <= RTSTATE_REPLY_BYTES && request->output)
        slot = number;
    else
        slot = RTSTATE_REQUESTS;
    if (slot == RTSTATE_REQUESTS || (p->open & (1u << slot))) {
        ++p->other;
        return -1;
    }
    p->request[slot] = *request;
    p->open |= 1u << slot;
    return (int)slot;
}

int rtstate_other_done(struct rtstate_pending* p) {
    if (!p->other) return 0;
    --p->other;
    return 1;
}

uint32_t rtstate_next_reply(struct rtstate_replies* queue) {
    const uint32_t reply = queue->count ? queue->blocks[0] : 0;
    uint32_t i;
    if (!reply) return 0;
    --queue->count;
    for (i = 0; i < queue->count; ++i) queue->blocks[i] = queue->blocks[i + 1];
    /* The game has them all now: none stands in the way of a later load. */
    if (!queue->count) queue->unknown = 0;
    return reply;
}

int rtstate_own_answer(uint32_t card, uint32_t answer) {
    return card && (answer == card || answer == card + RTSTATE_NUDGE_OFFSET);
}

/* IOS answers the wait for the Reset and Power buttons with 0 and leaves
 * the button in the buffer. The other answers are a number of bytes. */
static uint32_t rtstate_reply_bytes(uint32_t slot, int32_t result, uint32_t room) {
    if (result < 0) return 0;
    return slot == RTSTATE_SYSTEM || (uint32_t)result > room ? room : (uint32_t)result;
}

int rtstate_hold_reply(struct rtstate_pending* p, uint32_t slot, int32_t result, const uint8_t* data) {
    uint32_t i;
    uint32_t bytes;
    if (slot >= RTSTATE_REQUESTS || !(p->open & (1u << slot)) || (p->held & (1u << slot))) return 0;
    bytes = rtstate_reply_bytes(slot, result, p->request[slot].bytes);
    if (bytes && (!data || (result > 0 && (uint32_t)result > p->request[slot].bytes))) return 0;
    for (i = 0; i < bytes; ++i) p->data[slot][i] = data[i];
    p->result[slot] = (uint32_t)result;
    p->held |= 1u << slot;
    p->order[p->count++] = slot;
    return 1;
}

static int rtstate_writable(const struct rtstate_pending* p, uint32_t start, uint32_t bytes) {
    uint32_t i;
    if (!start || (start & 31u) || !bytes || start > UINT32_MAX - bytes) return 0;
    for (i = 0; i < 3; ++i) {
        const struct rtstate_range* range = &p->writable[i];
        if (start >= range->start && start + bytes <= range->end) return 1;
    }
    return 0;
}

/* Check aliases too, including an output that covers another request. */
int rtstate_pairs(const struct rtstate_pending* p, const struct rtstate_request* saved) {
    uint32_t start[6];
    uint32_t size[6];
    uint32_t i;
    uint32_t j;
    if (p->other || p->open != 7u) return 0;
    if (saved[1].fd != saved[2].fd) return 0;
    for (i = 0; i < RTSTATE_REQUESTS; ++i) {
        if (saved[i].fd != p->request[i].fd || !saved[i].bytes || saved[i].bytes > RTSTATE_REPLY_BYTES) return 0;
        start[i] = saved[i].header;
        size[i] = 64;
        start[i + 3] = saved[i].output;
        size[i + 3] = saved[i].bytes;
    }
    for (i = 0; i < 6; ++i) {
        if (!rtstate_writable(p, start[i], size[i])) return 0;
        for (j = 0; j < i; ++j) {
            if (start[i] < start[j] + size[j] && start[j] < start[i] + size[i]) return 0;
        }
    }
    return 1;
}

int rtstate_retarget(struct rtstate_pending* p, const struct rtstate_request* saved) {
    uint32_t i;
    if (!rtstate_pairs(p, saved)) return 0;
    for (i = 0; i < RTSTATE_REQUESTS; ++i) p->request[i] = saved[i];
    return 1;
}

/* Dispatch the oldest reply once. Only IOS's three reply words change.
 * The loaded game's callback, vector pointers and user data remain its own. */
int rtstate_deliver(struct rtstate_pending* p, uint32_t* header, uint8_t* output, uint32_t room) {
    uint32_t i;
    uint32_t slot;
    int32_t result;
    if (!p->count || !header) return 0;
    slot = p->order[0];
    result = (int32_t)p->result[slot];
    {
        const uint32_t bytes = rtstate_reply_bytes(slot, result, p->request[slot].bytes);
        if (bytes && (!output || room < bytes)) return 0;
        for (i = 0; i < bytes; ++i) output[i] = p->data[slot][i];
    }
    header[0] = 8;
    header[1] = p->result[slot];
    header[2] = slot == RTSTATE_SYSTEM ? 6 : 7;
    p->open &= ~(1u << slot);
    p->held &= ~(1u << slot);
    --p->count;
    for (i = 0; i < p->count; ++i) p->order[i] = p->order[i + 1];
    return 1;
}

/* Only the Menu's daily play log is independent of game progress. */
static int rtstate_play_log(const char* path) {
#define RTSTATE_PLAY_LOG "/title/00000001/00000002/data/play_rec.dat"
#ifdef RTSTATE_WII
    /* Keep the literal beside the code. The blob has no fixed address. */
    const char* log;
    __asm__ volatile("bl 1f\n.asciz \"" RTSTATE_PLAY_LOG "\"\n.balign 4\n1: mflr %0"
                     : "=r"(log) : : "lr");
#else
    const char* log = RTSTATE_PLAY_LOG;
#endif
    uint32_t i;
    for (i = 0; i < sizeof(RTSTATE_PLAY_LOG); ++i) {
        if (path[i] != log[i]) return 0;
    }
#undef RTSTATE_PLAY_LOG
    return 1;
}

void rtstate_file_reply(struct rtstate_files* files, uint32_t command, uint32_t fd, int32_t result,
                        const char* path, uint32_t mode) {
    struct rtstate_file* file;
    uint32_t i;
    if (result < 0 || files->lost) return;
    if (command == 1) fd = (uint32_t)result;
    if (fd >= RTSTATE_FILES) {
        files->lost = 1;
        return;
    }
    file = &files->file[fd];
    if (command == 1 && path && !file->opened) {
        file->mode = mode;
        file->position = 0;
        for (i = 0; i < RTSTATE_PATH; ++i) {
            file->path[i] = path[i];
            if (!path[i]) {
                /* Ordinary IOS files cannot shrink or be replaced while
                 * held open. A reused number and path alone prove nothing.
                 * The Menu log is reopened independently of progress. */
                file->opened = 1;
                if (i >= 5 && path[0] == '/' && path[1] == 'd' && path[2] == 'e' &&
                    path[3] == 'v' && path[4] == '/') {
                    file->opened = i == 7 && path[5] == 'f' && path[6] == 's' ? 2 : 3;
                } else if (!rtstate_play_log(path)) {
                    file->opened = 3 + ++files->next_open;
                    if (file->opened <= 3) files->lost = 1;
                }
                return;
            }
        }
    } else if (command == 2) {
        file->opened = 0;
        return;
    } else if (file->opened == 3) {
        return;
    } else if (file->opened) {
        if (command == 6 || command == 7) return;
        if (command == 5) {
            file->position = (uint32_t)result;
            return;
        }
        if ((command == 3 || command == 4) && (uint32_t)result <= UINT32_MAX - file->position) {
            file->position += (uint32_t)result;
            return;
        }
    } else if (command == 6 || command == 7) {
        /* System devices inherited at boot (including the event hook)
         * have no game open request. */
        return;
    }
    files->lost = 1;
}

int rtstate_same_files(const struct rtstate_files* live, const struct rtstate_files* saved) {
    uint32_t fd;
    if (live->lost || saved->lost) return 0;
    for (fd = 0; fd < RTSTATE_FILES; ++fd) {
        const struct rtstate_file* a = &live->file[fd];
        const struct rtstate_file* b = &saved->file[fd];
        uint32_t i;
        if (a->opened != b->opened) return 0;
        if (!a->opened) continue;
        if (a->mode != b->mode || a->position != b->position) return 0;
        for (i = 0; i < RTSTATE_PATH; ++i) {
            if (a->path[i] != b->path[i]) return 0;
            if (!a->path[i]) break;
        }
        if (i == RTSTATE_PATH) return 0;
    }
    return 1;
}

int rtstate_map(const struct rtstate_run* runs, uint32_t count, uint32_t card_sectors) {
    uint32_t left = RTSTATE_FILE_BYTES / 512u;
    uint32_t i;
    if (!count || count > RTSTATE_RUNS) return 0;
    for (i = 0; i < count; ++i) {
        uint32_t j;
        const uint32_t start = runs[i].sector;
        const uint32_t length = runs[i].count;
        if (!start || !length || length > left || start >= card_sectors || length > card_sectors - start) return 0;
        for (j = 0; j < i; ++j) {
            if (start < runs[j].sector + runs[j].count && runs[j].sector < start + length) return 0;
        }
        left -= length;
    }
    return !left;
}

uint32_t rtstate_transfer(const struct rtstate_run* runs, uint32_t count, uint32_t logical,
                          uint32_t wanted, uint32_t* sector) {
    uint32_t i;
    if (count > RTSTATE_RUNS) return 0;
    if (wanted > 64) wanted = 64;
    for (i = 0; i < count; ++i) {
        if (logical < runs[i].count) {
            const uint32_t available = runs[i].count - logical;
            *sector = runs[i].sector + logical;
            return wanted < available ? wanted : available;
        }
        logical -= runs[i].count;
    }
    return 0;
}

#define RTSTATE_STREAM_MAGIC 0x52575331u

struct rtstate_header {
    uint32_t magic;
    uint32_t bytes;
    uint32_t end;
    struct rtstate_identity identity;
};

struct rtstate_scratch {
    union {
        struct rtstate_header header;
        uint32_t words[RTSTATE_HEADER_BYTES / 4];
    } first;
    struct gc_state_block block;
    uint32_t payload[GC_PACK_BLOCK_WORDS];
    uint32_t plain[GC_PACK_BLOCK_WORDS];
    uint16_t table[GC_PACK_TABLE_ENTRIES];
    uint32_t sums[RTSTATE_BLOCKS];
};

/* Keep the two reads within the allocation even when every block is raw.
 * The extra word at the end of the header covers all preceding words. */
typedef char rtstate_header_fits[sizeof(struct rtstate_header) + 4u <= RTSTATE_HEADER_BYTES ? 1 : -1];
typedef char rtstate_file_fits[RTSTATE_HEADER_BYTES + RTSTATE_BLOCKS * GC_STATE_STORED_MAX <= RTSTATE_FILE_BYTES ? 1 : -1];
typedef char rtstate_work_fits[sizeof(struct rtstate_scratch) + sizeof(struct rtstate_pending) +
                               sizeof(struct rtstate_identity) + RTSTATE_RUNS * sizeof(struct rtstate_run) +
                               16384u + 4096u + 32768u <= RTSTATE_WORK_BYTES ? 1 : -1];

uint32_t rtstate_scratch_bytes(void) {
    return sizeof(struct rtstate_scratch);
}

static int rtstate_block(struct rtstate_scratch* w, const struct rtstate_io* io,
                         uint32_t number, uint32_t bytes, uint32_t offset, int saving) {
    struct gc_state_block* block = &w->block;
    const uint32_t words = bytes / 4u;
    const uint32_t address = number * GC_STATE_BLOCK_BYTES;
    uint32_t i;
    if (saving) {
        uint32_t packed;
        if (!io->memory(io->context, 0, address, w->plain, bytes)) return 0;
        packed = gc_pack_words(w->plain, words, w->payload, words - 1, w->table);
        if (!packed) {
            for (i = 0; i < words; ++i) w->payload[i] = w->plain[i];
            packed = words;
        }
        block->number = number;
        block->bytes = bytes;
        block->stored = packed * 4u;
        block->sum = gc_state_block_sum(block);
        return io->card(io->context, 1, offset, block, sizeof(*block) + block->stored);
    }
    if (!io->card(io->context, 0, offset, block, sizeof(*block))) return 0;
    if (block->number != number || block->bytes != bytes || !block->stored ||
        (block->stored & 3u) || block->stored > bytes) return 0;
    if (!io->card(io->context, 0, offset + sizeof(*block), w->payload, block->stored)) return 0;
    if (gc_state_block_sum(block) != block->sum) return 0;
    if (block->stored < bytes) return gc_unpack_words(w->payload, block->stored / 4u, w->plain, words);
    for (i = 0; i < words; ++i) w->plain[i] = w->payload[i];
    return 1;
}

enum rtstate_status rtstate_stream(struct rtstate_scratch* w, const struct rtstate_io* io,
                                   const struct rtstate_identity* live, uint32_t bytes, int saving) {
    struct rtstate_header* h = &w->first.header;
    const uint32_t last = RTSTATE_HEADER_BYTES / 4u - 1u;
    uint32_t pass;
    uint32_t i;
    int replaced = 0;
    if (!bytes || (bytes & 3u) || bytes > RTSTATE_BLOCKS * GC_STATE_BLOCK_BYTES ||
        live->files.lost) return RTSTATE_REFUSED;
    if (saving) {
        for (i = 0; i <= last; ++i) w->first.words[i] = 0;
        if (!io->card(io->context, 1, 0, w->first.words, RTSTATE_HEADER_BYTES)) return RTSTATE_REFUSED;
        h->magic = RTSTATE_STREAM_MAGIC;
        h->bytes = bytes;
        for (i = 0; i < sizeof(*live); ++i)
            ((uint8_t*)&h->identity)[i] = ((const uint8_t*)live)[i];
    } else {
        if (!io->card(io->context, 0, 0, w->first.words, RTSTATE_HEADER_BYTES)) return RTSTATE_REFUSED;
        if (h->magic != RTSTATE_STREAM_MAGIC || h->bytes != bytes || h->end > RTSTATE_FILE_BYTES ||
            w->first.words[last] != gc_pack_sum(GC_PACK_SUM_START, w->first.words, last)) return RTSTATE_REFUSED;
        for (i = 0; i < 8; ++i) {
            if (h->identity.launch[i] != live->launch[i]) return RTSTATE_REFUSED;
        }
        if (!rtstate_same_files(&live->files, &h->identity.files)) return RTSTATE_REFUSED;
    }
    for (pass = 0; pass < 2; ++pass) {
        uint32_t offset = RTSTATE_HEADER_BYTES;
        uint32_t remaining = bytes;
        if (pass && !io->ready(io->context, h->identity.request)) return RTSTATE_REFUSED;
        for (i = 0; remaining; ++i) {
            const uint32_t chunk = remaining < GC_STATE_BLOCK_BYTES ? remaining : GC_STATE_BLOCK_BYTES;
            if (!rtstate_block(w, io, i, chunk, offset, saving) || (pass && w->sums[i] != w->block.sum))
                return replaced ? RTSTATE_INTERRUPTED : RTSTATE_REFUSED;
            w->sums[i] = w->block.sum;
            if (pass) {
                replaced = 1;
                if (!io->memory(io->context, 1, bytes - remaining, w->plain, chunk)) return RTSTATE_INTERRUPTED;
            }
            remaining -= chunk;
            offset += sizeof(w->block) + w->block.stored;
        }
        if (saving) {
            h->end = offset;
            w->first.words[last] = gc_pack_sum(GC_PACK_SUM_START, w->first.words, last);
            return io->card(io->context, 1, 0, w->first.words, RTSTATE_HEADER_BYTES) ? RTSTATE_DONE : RTSTATE_REFUSED;
        }
        if (offset != h->end) return replaced ? RTSTATE_INTERRUPTED : RTSTATE_REFUSED;
    }
    return RTSTATE_DONE;
}

int rtstate_card_bytes(struct rtstate_card* card, int writing, uint32_t offset, void* data, uint32_t bytes) {
    uint8_t* cursor = (uint8_t*)data;
    if (offset > RTSTATE_FILE_BYTES || bytes > RTSTATE_FILE_BYTES - offset) return 0;
    while (bytes) {
        const uint32_t skip = offset % 512u;
        const uint32_t wanted = skip || bytes < 512u ? 1 : bytes / 512u;
        uint32_t first;
        uint32_t chunk;
        uint32_t i;
        const uint32_t count = rtstate_transfer(card->runs, card->count, offset / 512u, wanted, &first);
        if (!count) return 0;
        chunk = count * 512u - skip;
        if (chunk > bytes) chunk = bytes;
        /* Adjacent blocks can share a sector. Preserve the preceding block
         * even when the following one is only a few bytes long. */
        if (!writing || skip || chunk < 512u) {
            if (!card->sectors(card->context, 0, first, count, card->buffer)) return 0;
        }
        if (writing) {
            for (i = 0; i < chunk; ++i) card->buffer[skip + i] = cursor[i];
            if (!card->sectors(card->context, 1, first, count, card->buffer)) return 0;
        } else {
            for (i = 0; i < chunk; ++i) cursor[i] = card->buffer[skip + i];
        }
        cursor += chunk;
        offset += chunk;
        bytes -= chunk;
    }
    return 1;
}

#ifdef RTSTATE_WII
#include "rtppc.h"
#include "stateresident.h"
/* The SDK queues its own block and converts pointers to physical
 * addresses. Only the register writer sees the final wire format. */
struct rtstate_slot {
    uint32_t request[8];
    uint32_t vectors[8];
    uint8_t input[2][32];
    uint8_t output[RTSTATE_REPLY_BYTES];
    struct rtstate_request game;
    uint32_t sent;
    uint32_t answered;
    uint32_t padding[2];
};

static struct rtstate_slot* rtstate_slots(volatile uint32_t* state) {
    return (struct rtstate_slot*)(state[111] - 131072u);
}

static struct rtstate_replies* rtstate_queue(volatile uint32_t* state) {
    return (struct rtstate_replies*)(rtstate_slots(state) + 3);
}

static int rtstate_keep(volatile uint32_t* state, uint32_t answer) {
    struct rtstate_replies* queue = rtstate_queue(state);
    uint32_t i;
    if (queue->count >= 64) return 0;
    for (i = 0; i < 3; ++i) {
        struct rtstate_slot* slot = rtstate_slots(state) + i;
        if (answer == ((uint32_t)slot & 0x3FFFFFFFu) && slot->game.header) break;
    }
    if (i == 3) ++queue->unknown;
    queue->blocks[queue->count++] = answer;
    if (queue->count > queue->peak) queue->peak = queue->count;
    return 1;
}

static int rtstate_physical(uint32_t address, uint32_t bytes) {
    if (!bytes || address > UINT32_MAX - bytes) return 0;
    return (address >= 0x4000u && address + bytes <= 0x01800000u) ||
           (address >= 0x10000000u && address + bytes <= 0x14000000u);
}

/* In the same area, after the controls. */
static struct rtstate_cipher* rtstate_cipher_at(volatile uint32_t* state) {
    return (struct rtstate_cipher*)(state[111] - 131072u + RTSTATE_CIPHER_OFFSET);
}

static struct rtstate_tracker* rtstate_tracker_at(volatile uint32_t* state) {
    return (struct rtstate_tracker*)(state[111] - RTSTATE_FILES_OFFSET);
}

/* IOS replaces the command with REPLY. Retain its arguments before
 * handing it the block, including the name behind an open pointer. */
static void rtstate_file_sent(volatile uint32_t* state, uint32_t address, const uint32_t* block) {
    struct rtstate_tracker* tracker = rtstate_tracker_at(state);
    uint32_t i;
    for (i = 0; i < 64; ++i) {
        struct rtstate_file_io* io = &tracker->pending[i];
        if (io->address) continue;
        io->address = address;
        io->command = block[0];
        io->fd = block[2];
        io->argument = block[3];
        if (io->command == 1) {
            const char* path = (const char*)(block[3] | 0x80000000u);
            io->argument = block[4];
            for (i = 0; i < RTSTATE_PATH; ++i) {
                if (!rtstate_physical(block[3] + i, 1)) {
                    io->command = 0;
                    break;
                }
                io->path[i] = path[i];
                if (!path[i]) break;
            }
        }
        return;
    }
    tracker->live.files.lost = 1;
}

uint32_t rtstate_send(volatile uint32_t* state, uint32_t address) {
    const uint32_t* block = (const uint32_t*)(address | 0x80000000u);
    const uint32_t* vec = 0;
    uint32_t kind;
    uint32_t out;
    uint32_t size;
    uint32_t i;
    struct rtstate_slot* slot;
    uint32_t wire;
    if (!rtstate_physical(address, 32) || (address & 31u)) return address;
    /* Long-lived device requests move to new addresses on restore.
     * Only ISFS and ordinary files use the file ioctl namespace. */
    const struct rtstate_files* files = &rtstate_tracker_at(state)->live.files;
    if (block[0] <= 5 || (block[2] < RTSTATE_FILES && files->file[block[2]].opened &&
                          files->file[block[2]].opened != 3))
        rtstate_file_sent(state, address, block);
    if (block[0] == 6 && block[2] == 1 && block[3] == 4096) {
        kind = 0;
        out = block[6];
        size = block[7];
    } else if (block[0] == 7 && (block[3] == 1 || block[3] == 2) &&
               block[4] == 2 && block[5] == 1 && rtstate_physical(block[6], 24) && !(block[6] & 3u)) {
        const uint8_t* endpoint;
        vec = (const uint32_t*)(block[6] | 0x80000000u);
        if (vec[1] != 1 || vec[3] != 2 || !rtstate_physical(vec[0], 1)) return address;
        kind = block[3];
        endpoint = (const uint8_t*)(vec[0] | 0x80000000u);
        if (kind == 1 && *endpoint == 2) {
            if (rtstate_physical(vec[4], vec[5]))
                rtstate_cipher_sent(rtstate_cipher_at(state), (const uint8_t*)(vec[4] | 0x80000000u), vec[5]);
            return address;
        }
        if (*endpoint != (kind == 1 ? 0x82 : 0x81)) return address;
        out = vec[4];
        size = vec[5];
    } else return address;

    slot = rtstate_slots(state) + kind;
    if (size > RTSTATE_REPLY_BYTES || !rtstate_physical(out, size) || slot->game.header) {
        state[104] = size ? size : 1;
        if (size > RTSTATE_REPLY_BYTES && !state[5]) state[5] = 10;
        return address;
    }
    wire = (uint32_t)slot & 0x3FFFFFFFu;
    for (i = 0; i < 8; ++i) slot->request[i] = block[i];
    for (i = 0; i < (vec ? 2u : 1u); ++i) {
        const uint32_t from = vec ? vec[i * 2] : block[4];
        const uint32_t bytes = vec ? vec[i * 2 + 1] : block[5];
        const uint8_t* source = (const uint8_t*)(from | 0x80000000u);
        uint32_t j;
        if (bytes > 32 || !rtstate_physical(from, bytes)) {
            state[104] = 1;
            return address;
        }
        for (j = 0; j < bytes; ++j) slot->input[i][j] = source[j];
        slot->vectors[2 * i] = wire + 64u + 32u * i;
        slot->vectors[2 * i + 1] = bytes;
    }
    slot->vectors[4] = wire + 128u;
    slot->vectors[5] = size;
    if (!vec) slot->request[4] = wire + 64u;
    slot->request[6] = wire + (vec ? 32u : 128u);
    slot->game.header = address;
    slot->game.fd = block[2];
    slot->game.output = out;
    slot->game.bytes = size;
    ++slot->sent;
    rt_flush(slot, 128u + size);
    return wire;
}

/* Inside the cleared 8 KiB slot area, between the queue and controls. */
static struct rtstate_remote* rtstate_remote_at(volatile uint32_t* state) {
    return (struct rtstate_remote*)(state[111] - 131072u + 6912u);
}

struct rtstate_controls {
    uint32_t stride;
    uint32_t pending;
    uint32_t last_buttons;
    uint32_t started;
    uint32_t replacing;
    uint32_t logged;
    uint32_t sample;  /* last game buffer for checking held buttons in Dolphin */
    uint32_t nudged;  /* rtstate_nudge's request has no answer yet */
    struct rtstate_hold hold[8];
};

static struct rtstate_controls* rtstate_controls_at(volatile uint32_t* state) {
    return (struct rtstate_controls*)(state[111] - 131072u + 7168u);
}

/* An answer to a request of ours that was given up on can still come in with
 * the game's own interrupt. A kept reply goes to the game in its place. Without
 * one the game gets 0, for which its handler returns without acknowledging
 * anything, so that is done here. */
static uint32_t rtstate_late_answer(volatile uint32_t* state, uint32_t answer) {
    volatile uint32_t* ipc = (volatile uint32_t*)0xCD000000u;
    const uint32_t card = state[111] & 0x3FFFFFFFu;
    const uint32_t enabled = ipc[1] & 0x30u;
    uint32_t reply;
    if (!rtstate_own_answer(card, answer)) return answer;
    if (answer != card) rtstate_controls_at(state)->nudged = 0;
    reply = rtstate_next_reply(rtstate_queue(state));
    if (!reply) {
        ipc[1] = enabled | 4u;
        ipc[12] = 0x40000000u;
        ipc[1] = enabled | 8u;
    }
    return reply;
}

uint32_t rtstate_answer(uint32_t address, volatile uint32_t* state) {
    struct rtstate_slot* slots = rtstate_slots(state);
    uint32_t i;
    address = rtstate_late_answer(state, address);
    if (!address) return 0;
    for (i = 0; i < 3; ++i) {
        struct rtstate_slot* slot = &slots[i];
        uint32_t* header;
        uint8_t* output;
        uint32_t bytes;
        uint32_t j;
        if (((uint32_t)slot & 0x3FFFFFFFu) != address || !slot->game.header) continue;
        rt_invalidate(slot, 128u + slot->game.bytes);
        address = slot->game.header;
        header = (uint32_t*)(address | 0x80000000u);
        output = (uint8_t*)(slot->game.output | 0x80000000u);
        bytes = rtstate_reply_bytes(i, (int32_t)slot->request[1], slot->game.bytes);
        rtstate_remote_reply(rtstate_remote_at(state), i, slot->output, bytes);
        rtstate_cipher_reply(rtstate_cipher_at(state), i, slot->output, bytes);
        for (j = 0; j < bytes; ++j) output[j] = slot->output[j];
        if (bytes) rt_flush(output, bytes);
        for (j = 0; j < 3; ++j) header[j] = slot->request[j];
        rt_flush(header, 32);
        slot->game.header = 0;
        ++slot->answered;
        break;
    }
    struct rtstate_tracker* tracker = rtstate_tracker_at(state);
    for (i = 0; i < 64; ++i) {
        struct rtstate_file_io* io = &tracker->pending[i];
        if (!address || io->address != address) continue;
        const volatile int32_t* reply = (const volatile int32_t*)(address | 0xC0000000u);
        rtstate_file_reply(&tracker->live.files, io->command, io->fd, reply[1], io->path, io->argument);
        io->address = 0;
        break;
    }
    return address;
}

static uint32_t rtstate_ticks(void) {
    uint32_t ticks;
    __asm__ volatile("mftb %0" : "=r"(ticks));
    return ticks;
}

void rtstate_pad(volatile uint32_t* state, uint32_t channel, uint8_t* samples,
                 uint32_t count, uint32_t capacity) {
    struct rtstate_controls* controls = rtstate_controls_at(state);
    uint32_t device;
    if (!samples || channel >= 4 || !count || count > capacity || count > 16 ||
        controls->stride < 132 || controls->stride > 240) return;
    if (samples[92] != 0xFF && samples[93] == 0) {
        struct rtstate_remote* remote = rtstate_remote_at(state);
        remote->players |= 1u << channel;
        remote->types[channel] = samples[92];
        if (!channel) controls->sample = (uint32_t)samples;
    }
    for (device = 0; device < 2; ++device) {
        struct rtstate_hold* hold = controls->hold + channel * 2 + device;
        const uint32_t offset = device ? (controls->stride == 192 ? 112 : 96) : 0;
        const uint32_t chord = device ? 0x1400u : 0x1010u;
        const uint32_t mask = device ? 0x5401u : 0x101Cu;
        const uint32_t buttons = device && samples[92] != 2 ? 0 : *(uint32_t*)(samples + offset);
        const int was_held = hold->held;
        const enum rtstate_action action = rtstate_buttons(hold, rtstate_ticks(), buttons, device);
        uint32_t i;
        if (buttons) controls->last_buttons = buttons;
        if (action && !state[5]) {
            controls->pending = action;
            state[5] = action == RTSTATE_SAVE ? 5 : 7;
        }
        if ((buttons & chord) != chord && !was_held) continue;
        for (i = 0; i < count; ++i) {
            uint8_t* sample = samples + controls->stride * i;
            uint32_t* keys = (uint32_t*)(sample + offset);
            if (device && sample[92] != 2) continue;
            keys[0] &= ~mask;
            keys[1] &= ~mask;
            keys[2] &= ~mask;
        }
    }
}

static uint32_t rtstate_fifo(uint32_t place) {
    volatile uint16_t* reg = (volatile uint16_t*)(0xCC000020u + 4u * place);
    return ((uint32_t)reg[1] << 16) | reg[0];
}

static void rtstate_bar(volatile uint32_t* state, uint32_t color, int feedback) {
    const volatile uint16_t* vi = (const volatile uint16_t*)0xCC002000u;
    const uint32_t lines = (vi[0] >> 4) & 1023u;
    const uint32_t picture = vi[36];
    const uint32_t stride = (picture & 255u) * 32u;
    const uint32_t words = ((picture >> 8) & 127u) * 8u;
    uint32_t field;
    if (lines < 40 || !words || words * 4u > stride) return;
    for (field = 14; field <= 18; field += 4) {
        const uint32_t reg = ((uint32_t)vi[field] << 16) | vi[field + 1];
        uint32_t base = reg & 0xFFFFFFu;
        uint32_t y;
        if (reg & 0x10000000u) base <<= 5;
        if ((base & 3u) || !rtstate_physical(base, lines * stride) ||
            (base >= 0x10000000u && base < state[111] + 4096u - 0x80000000u)) continue;
        for (y = lines - 32; y < lines - 24; ++y) {
            volatile uint32_t* row = (volatile uint32_t*)((base + y * stride) | 0xC0000000u);
            uint32_t x;
            for (x = words / 4; x < words * 3 / 4; ++x) row[x] = color;
        }
    }
    /* Keep the result visible across several display refreshes. The
     * bridge has its own release handshake for command-driven tests. */
    if (feedback) {
        const uint32_t start = rtstate_ticks();
        while (rtstate_ticks() - start < RTSTATE_SECOND / 5u) {}
    }
}

/* The crash recorder discards other answers.
 * A game that must run again needs its interrupt, so leave the last
 * answer asserted and let the SDK take the saved answer in its place. */
/* A reply to the game is kept. One to a request of ours that was given up
 * on goes nowhere: the game never sent it. */
static int rtstate_take(volatile uint32_t* state, uint32_t answer) {
    return rtstate_own_answer(state[111] & 0x3FFFFFFFu, answer) || rtstate_keep(state, answer);
}

/* Send the block at `physical` and take its answer. Replies to the game's
 * own requests are kept. With `last`, one of them goes out with this answer's
 * interrupt. `sent`: it went out earlier, only look whether it is answered.
 * 0: not sent or refused. -1: no answer, within a second if sent now. */
static int rtstate_exchange(volatile uint32_t* state, uint32_t physical, int last, int sent) {
    volatile uint32_t* ipc = (volatile uint32_t*)0xCD000000u;
    uint32_t start;
    if (!sent) {
        state[117] = ipc[1];
        if (state[117] & 3u) return 0;
        if (state[117] & 4u) {
            /* A game reply can arrive between two sectors, even if neither
             * call was interrupted. Keep it for the final card interrupt. */
            if (!rtstate_take(state, ipc[2])) return 0;
            ipc[1] = (state[117] & 0x30u) | 4u;
            ipc[12] = 0x40000000u;
            ipc[1] = (state[117] & 0x30u) | 8u;
        }
        ipc[0] = physical;
        ipc[1] = (ipc[1] & 0x30u) | 1u;
    }
    start = rtstate_ticks();
    for (;;) {
        uint32_t control = ipc[1];
        if (control & 2u) {
            ipc[1] = (control & 0x30u) | 2u;
            ipc[12] = 0x40000000u;
        }
        if (control & 4u) {
            const uint32_t answer = ipc[2];
            struct rtstate_replies* queue = rtstate_queue(state);
            if (answer == physical && last && queue->count) {
                state[114] = rtstate_next_reply(queue);
                break;
            }
            if (answer != physical && !rtstate_take(state, answer)) {
                state[112] = 4;
                return 0;
            }
            ipc[1] = (control & 0x30u) | 4u;
            ipc[12] = 0x40000000u;
            ipc[1] = (control & 0x30u) | 8u;
            if (answer == physical) break;
        }
        if (sent || rtstate_ticks() - start >= RTSTATE_SECOND) return -1;
    }
    return 1;
}

static int rtstate_sectors(volatile uint32_t* state, uint32_t sector, uint32_t count,
                           uint32_t* buffer, int writing, int last) {
    uint32_t* block = (uint32_t*)state[111];
    const uint32_t physical = state[111] & 0x3FFFFFFFu;
    int answered;
    if (state[109] == UINT32_MAX || !block) return 0;
    state[112] = 2;
    if (!count || count > 64 || (!state[110] && sector > UINT32_MAX / 512u)) return 0;
    rtstate_card_request(block, physical, state[109], state[110], sector, count, (uint32_t)buffer, writing);
    rt_flush(buffer, count * 512u);
    rt_flush(block, 192);
    answered = rtstate_exchange(state, physical, last, 0);
    if (answered < 0) {
        state[109] = UINT32_MAX;
        state[112] = 3;
    }
    if (answered <= 0) return 0;
    rt_invalidate(block, 192);
    if (!writing) rt_invalidate(buffer, count * 512u);
    state[113] = block[1];
    if (!writing) state[115] = buffer[127];
    state[112] = 5;
    return state[110] == RT_SD_D2X ? block[1] == 0 : (int32_t)block[1] >= 0;
}

/* The 20 sectors immediately before the image hold the saved slot
 * table and checksums. The last word below stays local to this boot. */
struct rtstate_check {
    uint32_t saved;
    uint32_t file_sum;
    uint32_t requests[3][5];
    uint32_t registers;
    uint32_t sums[1248];
    uint32_t sectors[1248];
    uint32_t attempts;
    uint32_t matches;
    uint32_t difference;
    struct rtstate_remote remote;
    struct rtstate_saved_keys keys;
    uint32_t launch;
    uint32_t handles;
    uint32_t resident_open;
    uint32_t reserved;
    uint32_t existing;
};
typedef char rtstate_table_layout[sizeof(struct rtstate_check) == 10244 ? 1 : -1];

static struct rtstate_check* rtstate_checks(volatile uint32_t* state) {
    return (struct rtstate_check*)(state[111] - 98304u);
}

static const struct rtstate_share* rtstate_share_at(volatile uint32_t* state) {
    return (const struct rtstate_share*)(state[111] - RTSTATE_SHARE_OFFSET);
}

static uint32_t rtstate_identity(volatile uint32_t* state) {
    const uint32_t* code = (const uint32_t*)(state + 120);
    return gc_pack_sum(GC_PACK_SUM_START, code, code[2] / 4);
}

/* Closing a handle that was never opened is refused at once. Its answer
 * brings the interrupt a kept reply needs, with the card at rest or lost. */
static void rtstate_nudge(volatile uint32_t* state) {
    uint32_t* block = (uint32_t*)(state[111] + RTSTATE_NUDGE_OFFSET);
    uint32_t* const nudged = &rtstate_controls_at(state)->nudged;
    uint32_t i;
    if (!*nudged) {
        for (i = 0; i < 16; ++i) block[i] = 0;
        block[0] = 2;
        block[2] = UINT32_MAX;
        rt_flush(block, 64);
    }
    *nudged = rtstate_exchange(state, (uint32_t)block & 0x3FFFFFFFu, 1, *nudged != 0) < 0;
}

/* A used card seldom has 80 MiB free in one piece. `at` counts the state
 * file's own sectors. Only the last transfer may end the whole operation. */
static int rtstate_file_sectors(volatile uint32_t* state, uint32_t at, uint32_t count, uint32_t* buffer,
                                int writing, int last) {
    const struct rtstate_run* runs = (const struct rtstate_run*)(state[111] - RTSTATE_RUNS_OFFSET);
    do {
        uint32_t sector;
        const uint32_t part = rtstate_transfer(runs, rtstate_share_at(state)->runs, at, count, &sector);
        if (!part || !rtstate_sectors(state, sector, part, buffer, writing, last && part == count)) return 0;
        at += part;
        count -= part;
        buffer += part * 128u;
    } while (count);
    return 1;
}

static int rtstate_match_card(volatile uint32_t* state, const struct rt_fs_state* st, int saving) {
    struct rtstate_check* check = rtstate_checks(state);
    const uint32_t launch = rtstate_share_at(state)->launch;
    const uint32_t handles = st ? rtstate_handles(&st->fs) : 0;
    struct rtstate_tracker* tracker = rtstate_tracker_at(state);
    struct rtstate_files* live = &tracker->live.files;
    const struct rtstate_files* saved = &tracker->saved.files;
    uint32_t open = 0;
    uint32_t i;
    if (live->lost) return RTSTATE_FILES_CHANGED;
    if (!saving && launch != check->launch) return RTSTATE_LAUNCH_CHANGED;
    if (st) {
        for (i = 0; i < RTFS_MAX_FDS; ++i) {
            const struct rtfs_file* file = st->fs.files + i;
            if (saving && file->in_use) {
                open |= 1u << i;
                live->resident[i].generation = file->generation;
                live->resident[i].first_cluster = file->fat.first_cluster;
                live->resident[i].size = file->fat.size;
            } else if (!saving && (check->resident_open & (1u << i)) &&
                       !rtstate_same_save(&saved->resident[i], file)) {
                return RTSTATE_FILE_REPLACED;
            }
        }
    }
    if (saving) {
        check->launch = launch;
        check->handles = handles;
        check->resident_open = open;
    } else {
        /* Descriptor generations are meaningful only in the same boot.
         * Closed saves have no references in the restored game. */
        for (i = 0; i < RTSTATE_FILES; ++i) {
            const uint32_t generation = saved->file[i].opened;
            if (generation > 3 && (check->existing || live->file[i].opened != generation))
                return RTSTATE_FILE_REPLACED;
        }
        if (check->resident_open && check->existing) return RTSTATE_FILE_REPLACED;
        if (handles != check->handles || !rtstate_same_files(live, saved)) return RTSTATE_FILES_CHANGED;
    }
    return RTSTATE_FINISHED;
}

static int rtstate_reopen(volatile uint32_t* state, struct rtstate_check* check) {
    uint32_t* buffer = (uint32_t*)(state[111] - 32768u);
    uint32_t sum;
    if (check->saved == RTSTATE_MAGIC) return 1;
    if (!state[118] || !check->existing || !rtstate_file_sectors(state, 0, 1, buffer, 0, 0)) return 0;
    if (buffer[0] != RTSTATE_MAGIC || buffer[1] > RTSTATE_FILE_BYTES / 512u ||
        buffer[2] != *(volatile uint32_t*)0x80000000u ||
        buffer[3] != *(volatile uint32_t*)0x80000004u ||
        buffer[4] != state[111] || buffer[5] != rtstate_identity(state)) return 0;
    sum = buffer[6];
    struct rtstate_tracker* tracker = rtstate_tracker_at(state);
    if (!rtstate_file_sectors(state, RTSTATE_TABLE_SECTOR, 20, (uint32_t*)check, 0, 0) ||
        gc_pack_sum(GC_PACK_SUM_START, (uint32_t*)check, 2560) != sum ||
        check->saved != RTSTATE_MAGIC ||
        !rtstate_file_sectors(state, RTSTATE_TABLE_SECTOR + 20, 5, tracker->saved.words, 0, 0) ||
        gc_pack_sum(GC_PACK_SUM_START, tracker->saved.words, 640) != check->file_sum) {
        check->saved = 0;
        return 0;
    }
    return 1;
}

static int rtstate_game_range(volatile uint32_t* state, uint32_t address, uint32_t bytes) {
    const struct rtstate_share* share = rtstate_share_at(state);
    if (address + 0x80000000u < share->end && address + 0x80000000u + bytes > share->first) return 0;
    return rtstate_physical(address, bytes) &&
           (address < 0x01800000u || (address >= state[111] + 4096u - 0x80000000u &&
                                      address + bytes <= 0x13600000u));
}

static int rtstate_destinations(volatile uint32_t* state, struct rtstate_check* check) {
    uint32_t start[6];
    uint32_t size[6];
    uint32_t i;
    uint32_t j;
    for (i = 0; i < 3; ++i) {
        const uint32_t* entry = check->requests[i];
        if ((entry[0] & 0xC000001Fu) != 0x80000000u || entry[4] > RTSTATE_REPLY_BYTES) return 0;
        start[i] = entry[0] & 0x3FFFFFFFu;
        size[i] = 64;
        start[i + 3] = entry[3];
        size[i + 3] = entry[4];
    }
    for (i = 0; i < 6; ++i) {
        if (!rtstate_game_range(state, start[i], size[i])) return 0;
        for (j = 0; j < i; ++j) {
            if (start[i] < start[j] + size[j] && start[j] < start[i] + size[i]) return 0;
        }
    }
    return 1;
}

/* Slot index identifies the command and request number. IOS owns only
 * the private copy, so its partner can move between game allocations. */
static int rtstate_targets(volatile uint32_t* state, uint32_t entries[3][5], int saving) {
    struct rtstate_check* check = rtstate_checks(state);
    uint32_t i;
    uint32_t j;
    if (saving) {
        const uint8_t* remote = (const uint8_t*)rtstate_remote_at(state);
        uint8_t* snapshot = (uint8_t*)&check->remote;
        for (i = 0; i < sizeof(check->remote); ++i) snapshot[i] = remote[i];
        rtstate_cipher_save(rtstate_cipher_at(state), &check->remote, &check->keys);
        check->attempts = 0;
        check->matches = 0;
        check->difference = 0;
    } else {
        ++check->attempts;
        if (!rtstate_destinations(state, check)) {
            check->difference = 0x80000000u;
            return 0;
        }
    }
    for (i = 0; i < 3; ++i) {
        if (saving) {
            for (j = 0; j < 5; ++j) check->requests[i][j] = entries[i][j];
        } else if (check->requests[i][1] != entries[i][1]) {
            check->difference |= 1u << i;
            return 0;
        }
    }
    if (!saving) ++check->matches;
    return 1;
}

/* Keep both halves of the codec clear of the live slots, the checksum
 * table and the private stack. Short last sectors contain only zeros. */
struct rtstate_encoded {
    struct gc_state_block block;
    uint32_t payload[GC_PACK_BLOCK_WORDS + 124];
};

static int rtstate_image(volatile uint32_t* state, int writing, int replacing, int last) {
    struct rtstate_check* check = rtstate_checks(state);
    uint32_t* plain = (uint32_t*)(state[111] - 258048u);
    uint16_t* table = (uint16_t*)(state[111] - 192512u);
    struct rtstate_encoded* packet = (struct rtstate_encoded*)(state[111] - 87040u);
    struct gc_state_block* block = &packet->block;
    uint32_t offset = RTSTATE_TABLE_SECTOR + 25;
    uint32_t i;
    for (i = 0; i < 1248; ++i) {
        const uint32_t address = i < 384 ? 0x80000000u + i * 65536u : 0x90000000u + (i - 384) * 65536u;
        uint32_t* const target = (uint32_t*)address;
        const struct rtstate_share* share = rtstate_share_at(state);
        const uint32_t first = rtstate_boundary(address, share->first);
        const uint32_t end = rtstate_boundary(address, share->end);
        uint32_t begin = 0;
        uint32_t word;
        uint32_t count;
        if (address >= 0x90000000u && address < state[111] + 4096u) {
            begin = (state[111] + 4096u - address) / 4;
            if (begin > GC_PACK_BLOCK_WORDS) begin = GC_PACK_BLOCK_WORDS;
        }
        if (writing) {
            uint32_t packed;
            for (word = 0; word < begin; ++word) plain[word] = 0;
            for (; word < first; ++word) plain[word] = target[word];
            for (; word < end; ++word) plain[word] = 0;
            for (; word < GC_PACK_BLOCK_WORDS; ++word) plain[word] = target[word];
            packed = gc_pack_words(plain, GC_PACK_BLOCK_WORDS, packet->payload, GC_PACK_BLOCK_WORDS - 1, table);
            if (!packed) {
                for (word = 0; word < GC_PACK_BLOCK_WORDS; ++word) packet->payload[word] = plain[word];
                packed = GC_PACK_BLOCK_WORDS;
            }
            block->number = i;
            block->bytes = GC_STATE_BLOCK_BYTES;
            block->stored = packed * 4;
            block->sum = gc_state_block_sum(block);
            check->sums[i] = block->sum;
            check->sectors[i] = (packed + 131u) / 128u;
            for (word = packed; word < check->sectors[i] * 128u - 4; ++word) packet->payload[word] = 0;
        }
        count = check->sectors[i];
        state[115] = i;
        if (!count || count > 129 || offset + count > RTSTATE_FILE_BYTES / 512u) return 0;
        if (!rtstate_file_sectors(state, offset, count, (uint32_t*)packet, writing, last && i == 1247)) return 0;
        offset += count;
        if (writing) continue;
        if (block->number != i || block->bytes != GC_STATE_BLOCK_BYTES || !block->stored ||
            block->stored > GC_STATE_BLOCK_BYTES || (block->stored & 3u) ||
            (block->stored + 527u) / 512u != count || block->sum != check->sums[i] ||
            gc_state_block_sum(block) != block->sum) return 0;
        if (block->stored == GC_STATE_BLOCK_BYTES) {
            for (word = 0; word < GC_PACK_BLOCK_WORDS; ++word) plain[word] = packet->payload[word];
        } else if (!gc_unpack_words(packet->payload, block->stored / 4, plain, GC_PACK_BLOCK_WORDS)) return 0;
        if (!replacing || begin == GC_PACK_BLOCK_WORDS) continue;
        if (!i && rtstate_queue(state)->unknown) return 0;
        rtstate_controls_at(state)->replacing = 1;
        for (word = begin; word < first; ++word) target[word] = plain[word];
        if (word < end) word = end;
        for (; word < GC_PACK_BLOCK_WORDS; ++word) target[word] = plain[word];
        rt_flush(target + begin, GC_STATE_BLOCK_BYTES - begin * 4);
        for (word = begin; word < GC_PACK_BLOCK_WORDS; word += 8) {
            __asm__ volatile("icbi 0,%0" : : "r"(target + word) : "memory");
        }
    }
    state[115] = offset;
    return 1;
}

/* Only the last request may leave an interrupt for the game's reply.
 * A timed-out request still owns its buffers, including the header. */
static int rtstate_record_action(volatile uint32_t* state, uint32_t result, int final) {
    struct rtstate_controls* controls = rtstate_controls_at(state);
    struct rtstate_history* history = (struct rtstate_history*)(state[111] - RTSTATE_LOG_OFFSET);
    struct rtstate_record entry;
    const uint32_t status = state[112];
    const uint32_t reply = state[113];
    /* No card handle after a timeout: IOS may still read the history. */
    if (!state[118] || state[109] == UINT32_MAX || status == 3 || status == 4 || state[114]) return 0;
    entry.action = state[116] == 5 ? RTSTATE_SAVE : RTSTATE_LOAD;
    entry.result = result;
    entry.wait_ms = (controls->started - state[6]) / (RTSTATE_SECOND / 1000);
    entry.elapsed_ms = (rtstate_ticks() - controls->started) / (RTSTATE_SECOND / 1000);
    rtstate_log(history, &entry, controls->logged);
    controls->logged = 1;
    int ok = rtstate_file_sectors(state, RTSTATE_LOG_SECTOR, 1, (uint32_t*)history, 1, 0);
    if (ok && final) {
        const uint32_t progress = state[115];
        ok = rtstate_file_sectors(state, RTSTATE_LOG_SECTOR, 1, (uint32_t*)(state[111] + 192u), 0, 1);
        state[115] = progress;
    }
    state[112] = status;
    state[113] = reply;
    return ok;
}

/* After the first copy no SDK call or game instruction is safe. Only
 * now can we reclaim the homebrew return stub's normal low address. */
static void rtstate_leave(volatile uint32_t* state) {
    uint32_t* const stub = (uint32_t*)0x80001800u;
    const uint32_t* source = (const uint32_t*)(state[111] - RTSTATE_EXIT_OFFSET);
    uint32_t i;
    *(volatile uint16_t*)0xCC005036u = 0;
    for (i = 0; i < 768; ++i) stub[i] = source[i];
    rt_flush(stub, 3072);
    for (i = 0; i < 768; i += 8)
        __asm__ volatile("icbi 0,%0" : : "r"(stub + i) : "memory");
    __asm__ volatile("sync; isync" : : : "memory");
    __asm__ volatile("mtctr %0; bctr" : : "r"(stub) : "ctr", "memory");
    __builtin_unreachable();
}

/* The processor sends graphics commands 32 bytes at a time. What waits for
 * more stands in the register record: the count, then the bytes. */
#define RTSTATE_PIPE 205u
#define RTSTATE_PIPE_BYTES 32u
#define RTSTATE_PIPE_TICKS (RTSTATE_SECOND / 1000u)
#define RTSTATE_PI_FIFO ((volatile uint32_t*)0xCC00300Cu)
#define RTSTATE_PI_FIFO_WRAP 0x20000000u  /* read back with the write place, not part of it */

static void rtstate_put_pipe(const volatile uint32_t* regs) {
    const volatile uint8_t* bytes = (const volatile uint8_t*)(regs + RTSTATE_PIPE + 1);
    uint32_t i;
    for (i = 0; i < regs[RTSTATE_PIPE] && i < RTSTATE_PIPE_BYTES; ++i) *(volatile uint8_t*)0xCC008000u = bytes[i];
}

/* Numbers from `from` to 31 into the pipe, until 32 bytes arrive in `line`. */
static int rtstate_fill_pipe(volatile uint8_t* line, uint32_t from) {
    const uint32_t started = rtstate_ticks();
    line[RTSTATE_PIPE_BYTES - 1u] = 0xFF;
    rt_flush((void*)line, RTSTATE_PIPE_BYTES);
    for (; from < RTSTATE_PIPE_BYTES; ++from) *(volatile uint8_t*)0xCC008000u = (uint8_t)from;
    __asm__ volatile("sync" : : : "memory");
    do {
        rt_invalidate((void*)line, RTSTATE_PIPE_BYTES);
        if (line[RTSTATE_PIPE_BYTES - 1u] != 0xFF) return 1;
    } while (rtstate_ticks() - started < RTSTATE_PIPE_TICKS);
    return 0;
}

/* Nothing tells how much waits. As in the GameCube games' save states
 * (gc_state_take_pipe), the pipe is turned to a buffer of ours and filled up
 * with numbers: the last one to arrive tells how many bytes came before. As
 * many numbers stay behind, and are filled up and sent there too. */
static void rtstate_note_pipe(volatile uint32_t* state, volatile uint32_t* regs) {
    volatile uint16_t* const control = (volatile uint16_t*)0xCC000002u;
    volatile uint8_t* const line = (volatile uint8_t*)(state[111] - 32768u);
    volatile uint8_t* const bytes = (volatile uint8_t*)(regs + RTSTATE_PIPE + 1);
    uint32_t count = 0;
    uint32_t i;
    *control = regs[188] & ~0x10u;
    for (i = 0; i < 3; ++i) RTSTATE_PI_FIFO[i] = (uint32_t)line & 0x1FFFFFFFu;
    if (rtstate_fill_pipe(line, 0)) {
        count = RTSTATE_PIPE_BYTES - 1u - line[RTSTATE_PIPE_BYTES - 1u];
        if (count >= RTSTATE_PIPE_BYTES) count = 0;
        for (i = 0; i < count; ++i) bytes[i] = line[i];
        if (count) (void)rtstate_fill_pipe(line, count);
    }
    regs[RTSTATE_PIPE] = count;
    for (i = 0; i < 3; ++i) RTSTATE_PI_FIFO[i] = regs[200 + i];
    *control = regs[188];
    rtstate_put_pipe(regs);
}

/* Further on in the register record: the last mark the graphics chip passed,
 * the picture's registers, five of the pixel engine's and its two signals,
 * mark and finished picture: bits 0 and 1 the game wants them, 2 and 3 they
 * wait for the game. The pixel engine's own bits 2 and 3 always read as 0. */
#define RTSTATE_MARK 214u
#define RTSTATE_VIDEO 215u
#define RTSTATE_VIDEO_WORDS 30u
#define RTSTATE_PIXELS 245u
#define RTSTATE_PIXELS_COUNT 5u
#define RTSTATE_SIGNALS 250u
#define RTSTATE_MARK_WAITS 4u
#define RTSTATE_FINISH_WAITS 8u
#define RTSTATE_PI_CAUSE ((volatile uint32_t*)0xCC003000u)  /* bits 9 and 10: the same two */
#define RTSTATE_VI ((volatile uint16_t*)0xCC002000u)
#define RTSTATE_PE ((volatile uint16_t*)0xCC001000u)
#define RTSTATE_CP ((volatile uint16_t*)0xCC000000u)

static void rtstate_note_picture(volatile uint32_t* regs) {
    uint32_t i;
    regs[RTSTATE_MARK] = RTSTATE_PE[7];
    regs[RTSTATE_SIGNALS] = (RTSTATE_PE[5] & 3u) | (*RTSTATE_PI_CAUSE >> 9 & 3u) << 2;
    for (i = 0; i < RTSTATE_VIDEO_WORDS; ++i)
        regs[RTSTATE_VIDEO + i] = (uint32_t)RTSTATE_VI[2u * i] << 16 | RTSTATE_VI[2u * i + 1u];
    for (i = 0; i < RTSTATE_PIXELS_COUNT; ++i) regs[RTSTATE_PIXELS + i] = RTSTATE_PE[i];
}

/* A register a game sets: not where the beam or the light gun is, nor the
 * cable. `r` counts half-words. */
static int rtstate_video_setting(uint32_t r) {
    return r != 0x16u && r != 0x17u && r != 0x37u && (r < 0x20u || r > 0x23u);
}

/* The frame shown and the picture's interrupts, and the whole mode only when
 * it is another one, as after VISetBlack: setting that up again makes a TV
 * lose the picture for a moment. */
static void rtstate_put_video(const uint32_t* regs) {
    const uint32_t* const kept = regs + RTSTATE_VIDEO;
    uint32_t from = 0x0Eu;
    uint32_t to = 0x20u;
    uint32_t r;
    for (r = 0; r < RTSTATE_VIDEO_WORDS * 2u; ++r) {
        const int is_frame = r >= 0x0Eu && r < 0x16u;
        const int is_interrupt = r >= 0x18u && r < 0x20u;
        if (is_frame || is_interrupt || !rtstate_video_setting(r)) continue;
        if (RTSTATE_VI[r] != (uint16_t)(kept[r / 2u] >> ((r & 1u) ? 0u : 16u))) to = RTSTATE_VIDEO_WORDS * 2u;
    }
    if (to != 0x20u) {
        const uint32_t started = rtstate_ticks();
        from = 0;
        RTSTATE_VI[1] = 2;  /* resets the picture's timing */
        while (rtstate_ticks() - started < 600u) {}
        RTSTATE_VI[1] = 0;
    }
    for (r = from; r < to; ++r) {
        uint32_t value = kept[r / 2u] >> ((r & 1u) ? 0u : 16u);
        if (r == 1u || !rtstate_video_setting(r)) continue;
        if (r >= 0x18u && r < 0x20u && !(r & 1u)) value &= 0x7FFFu;  /* no interrupt that waits */
        RTSTATE_VI[r] = (uint16_t)value;
    }
    if (from == 0) RTSTATE_VI[1] = (uint16_t)kept[0];
}

static void rtstate_put_list(const uint32_t* places) {
    uint32_t i;
    for (i = 0; i < 8; ++i) {
        RTSTATE_CP[16 + i * 2] = places[i];
        RTSTATE_CP[17 + i * 2] = places[i] >> 16;
    }
}

/* The chip still has textures of the scene before, its last mark and signals.
 * A list of RiftWii's own empties both halves of its texture cache (BP 0x66,
 * as GXInvalidateTexAll) and sets the state's mark again: a game may wait for
 * the next one. A signal that waited for the game at the save is given again
 * (BP 0x48 and 0x45), any other is taken back: New Super Mario Bros. Wii
 * shows its pictures on them and stood still with one too many or too few.
 * The chip stands between two commands here, and has this done in
 * microseconds. 0: it doesn't take commands any more. */
static int rtstate_settle_chip(volatile uint32_t* state, const uint32_t* regs) {
    uint32_t* const list = (uint32_t*)(state[111] - 32768u);
    const uint32_t at = (uint32_t)list & 0x1FFFFFFFu;
    const uint32_t mark = regs[RTSTATE_MARK] & 0xFFFFu;
    const uint32_t signals = regs[RTSTATE_SIGNALS];
    const uint32_t started = rtstate_ticks();
    uint32_t places[8];
    uint32_t i;
    RTSTATE_CP[1] = 0;
    /* Setting the pipe's address drops what the game before left in it. */
    __asm__ volatile("mtspr 921,%0; isync" : : "r"(0x0C008000u));
    RTSTATE_PE[5] = 12;  /* takes back both signals */
    for (i = 0; i < 4; ++i) list[i] = 0;
    if (signals & RTSTATE_FINISH_WAITS) {
        list[2] = 0x00000061u;
        list[3] = 0x45000002u;
    }
    list[4] = 0x00616600u;
    list[5] = 0x10006166u;
    list[6] = 0x00110061u;
    list[7] = (signals & RTSTATE_MARK_WAITS ? 0x48000000u : 0x47000000u) | mark;
    rt_flush(list, 32);
    /* Base, end, high and low mark, waiting, write, read, stop. */
    places[0] = places[6] = at;
    places[1] = places[5] = at + 32u;
    places[2] = 64;
    places[3] = places[7] = 0;
    places[4] = 32;
    RTSTATE_CP[2] = 3;
    rtstate_put_list(places);
    __asm__ volatile("sync" : : : "memory");
    RTSTATE_CP[1] = 1;
    while (RTSTATE_CP[24] || RTSTATE_CP[25] || (RTSTATE_CP[0] & 12u) != 12u)
        if (rtstate_ticks() - started >= RTSTATE_SECOND / 10u) return 0;
    RTSTATE_CP[1] = 0;
    return 1;
}

static void rtstate_restore(volatile uint32_t* state, struct rtstate_check* check) {
    uint32_t* const regs = (uint32_t*)(state[111] + 1024);
    const uint32_t* const saved = (const uint32_t*)(state[111] + 3072);
    uint32_t i;
    if (!rtstate_record_action(state, RTSTATE_REPLACING, 0)) {
        state[112] = 12;
        return;
    }
    if (!rtstate_image(state, 0, 1, 0) || !rtstate_settle_chip(state, saved)) {
        if (rtstate_controls_at(state)->replacing) {
            rtstate_record_action(state, RTSTATE_LOST_DATA, 1);
            rtstate_leave(state);
        }
        if (state[112] != 3) state[112] = 12;
        return;
    }
    __asm__ volatile("sync; isync" : : : "memory");
    for (i = 0; i < 64; ++i) state[40 + i] = 0;
    for (i = 0; i < 3; ++i) {
        struct rtstate_request* game = &rtstate_slots(state)[i].game;
        const uint32_t* entry = check->requests[i];
        state[40 + i] = entry[0];
        game->header = entry[0] & 0x3FFFFFFFu;
        game->output = entry[3];
        game->bytes = entry[4];
    }
    for (i = 0; i < 256; ++i) regs[i] = saved[i];
    rtstate_put_list(regs + 190);
    for (i = 0; i < 3; ++i) RTSTATE_PI_FIFO[i] = regs[200 + i];
    for (i = 0; i < RTSTATE_PIXELS_COUNT; ++i) RTSTATE_PE[i] = regs[RTSTATE_PIXELS + i];
    RTSTATE_PE[5] = regs[RTSTATE_SIGNALS] & 3u;
    __asm__ volatile("sync" : : : "memory");
    RTSTATE_CP[1] = regs[188];
    rtstate_put_pipe(regs);
    rtstate_put_video(regs);
    *(volatile uint16_t*)0xCC005030u = regs[203] >> 16;
    *(volatile uint16_t*)0xCC005032u = regs[203];
    *(volatile uint16_t*)0xCC005036u = regs[204] >> 16;
    rtstate_cipher_load(rtstate_cipher_at(state), &check->remote, &check->keys, check->existing, 1);
    state[112] = 11;
}

static void rtstate_verify(volatile uint32_t* state) {
    struct rtstate_check* check = rtstate_checks(state);
    uint32_t* const buffer = (uint32_t*)(state[111] - 32768u);
    uint32_t i;
    if (!state[118] || check->saved != RTSTATE_MAGIC) return;
    if (!rtstate_file_sectors(state, 0, 3, buffer, 0, 0)) return;
    const uint32_t* live = (const uint32_t*)(state[111] + 1024);
    if (buffer[0] != check->saved || buffer[1] > RTSTATE_FILE_BYTES / 512u ||
        buffer[128 + 12] != live[12] || buffer[128 + 32] != live[32] ||
        buffer[128 + 35] != live[35] ||
        gc_pack_sum(GC_PACK_SUM_START, buffer + 128, 256) != check->registers) {
        state[112] = 8;
        return;
    }
    for (i = 0; i < 256; ++i) ((uint32_t*)(state[111] + 3072))[i] = buffer[128 + i];
    const uint32_t end = buffer[1];
    if (!rtstate_image(state, 0, 0, state[116] != 7) || state[115] != end) {
        state[112] = 9;
        return;
    }
    state[112] = 10;
    if (state[116] == 7) rtstate_restore(state, check);
}

/* Leave the completion sector blank until the last block and its index are on the card. */
static void rtstate_save(volatile uint32_t* state) {
    uint32_t* const buffer = (uint32_t*)(state[111] - 32768u);
    struct rtstate_check* check = rtstate_checks(state);
    uint32_t offset = 0;
    uint32_t i;
    check->saved = 0;
    state[112] = 1;
    if (!state[118]) return;
    volatile uint32_t* const regs = (volatile uint32_t*)(state[111] + 1024);
    uint32_t upper;
    uint32_t lower;
    uint32_t next;
    do {
        __asm__ volatile("mftbu %0; mftbl %1; mftbu %2" : "=r"(upper), "=r"(lower), "=r"(next));
    } while (upper != next);
    regs[185] = upper;
    regs[186] = lower;
    __asm__ volatile("mfdec %0" : "=r"(lower));
    regs[187] = lower;
    regs[188] = *(volatile uint16_t*)0xCC000002u;
    for (i = 0; i < 8; ++i) regs[190 + i] = rtstate_fifo(i);
    for (i = 0; i < 3; ++i) regs[200 + i] = RTSTATE_PI_FIFO[i] & ~RTSTATE_PI_FIFO_WRAP;
    rtstate_note_picture(regs);
    rtstate_note_pipe(state, regs);
    regs[203] = state[107];
    regs[204] = state[108];
    for (i = 0; i < 8192; ++i) buffer[i] = 0;
    if (!rtstate_file_sectors(state, 0, 1, buffer, 1, 0)) return;
    for (i = 0; i < 256; ++i) buffer[i] = regs[i];
    check->registers = gc_pack_sum(GC_PACK_SUM_START, buffer, 256);
    if (!rtstate_file_sectors(state, 1, 2, buffer, 1, 0)) return;
    if (!rtstate_image(state, 1, 0, 0)) return;
    offset = state[115];
    for (i = 0; i < 128; ++i) buffer[i] = 0;
    {
        struct rtstate_tracker* tracker = rtstate_tracker_at(state);
        for (i = 0; i < 640; ++i) tracker->saved.words[i] = tracker->live.words[i];
        check->file_sum = gc_pack_sum(GC_PACK_SUM_START, tracker->saved.words, 640);
        if (!rtstate_file_sectors(state, RTSTATE_TABLE_SECTOR + 20, 5, tracker->saved.words, 1, 0)) return;
        check->saved = RTSTATE_MAGIC;
        if (!rtstate_file_sectors(state, RTSTATE_TABLE_SECTOR, 20, (uint32_t*)check, 1, 0)) {
            check->saved = 0;
            return;
        }
        buffer[0] = RTSTATE_MAGIC;
        buffer[1] = offset;
        buffer[2] = *(volatile uint32_t*)0x80000000u;
        buffer[3] = *(volatile uint32_t*)0x80000004u;
        buffer[4] = state[111];
        buffer[5] = rtstate_identity(state);
        buffer[6] = gc_pack_sum(GC_PACK_SUM_START, (uint32_t*)check, 2560);
        check->saved = 0;
    }
    if (state[112] == 3 || state[112] == 4) return;
    if (!rtstate_file_sectors(state, 0, 1, buffer, 1, 0) || !rtstate_file_sectors(state, 0, 1, buffer, 0, 0)) return;
    state[115] = buffer[0];
    if (buffer[0] == RTSTATE_MAGIC) {
        const uint32_t started = rtstate_ticks();
        check->saved = buffer[0];
        check->existing = 0;
        if (rtstate_controls_at(state)->pending) return;
        state[5] = 6;
        while (state[5] == 6 && rtstate_ticks() - started < RTSTATE_SECOND * 20u) {}
    }
}

/* The test probe layout is relative to the address printed in boot.log.
 * Words 1-4 count idle, KPAD, register reads and submits. Words 5-7
 * carry the command, start tick and gate reached. The four trampolines
 * precede 64 request addresses (40-103). Word 104 latches overflow.
 * 105-108 report request and audio samples and the file operation count.
 * 109-111 describe the card and workspace. 112-119 report I/O, retain a
 * reply, track the pending action and record the file sector and retries.
 *
 * The first cache line is shared with the observers.
 * Do not block idle for four seconds with interrupts masked. Only the
 * quiet interval is sampled continuously within a single idle visit. */
void rtstate_poll(volatile uint32_t* state) {
    volatile uint16_t* dsp = (volatile uint16_t*)0xCC005000u;
    const uint32_t start = rtstate_ticks();
    uint32_t seen = 0;
    uint32_t i;
    uint32_t base;
    uint32_t end;
    uint32_t read;
    uint32_t entries[3][5];
    const struct rt_context* ctx = (const struct rt_context*)rtstate_share_at(state)->context;
    const struct rt_fs_state* fs = ctx ? (const struct rt_fs_state*)ctx->fs_state : 0;
    const struct rt_rvz_state* rvz = ctx ? (const struct rt_rvz_state*)ctx->rvz_state : 0;
    const int at_rest = rtstate_at_rest(ctx, fs, rvz);
    /* A timed-out transfer may still own the packet or the log sector.
     * Do not even prepare another header in that memory. */
    if (state[109] == UINT32_MAX && state[5] >= 4 && state[5] != 9) {
        rtstate_bar(state, 0x515A51F0u, rtstate_controls_at(state)->pending);
        rtstate_controls_at(state)->pending = 0;
        state[5] = rtstate_queue(state)->count ? 9 : 0;
        return;
    }
    /* One card interrupt can deliver one SDK reply. Supply another
     * interrupt from idle only after the previous one has been taken. */
    if (state[5] == 10) {
        /* This record is outside the image and its completion header.
         * Never touch another file already present on a test card. */
        if (at_rest && state[118]) {
            uint32_t* note = (uint32_t*)(state[111] + 192u);
            for (i = 0; i < 128; ++i) note[i] = 0;
            note[0] = RTSTATE_MAGIC;
            note[1] = state[104];
            rtstate_file_sectors(state, 4, 1, note, 1, 1);
        }
        state[5] = rtstate_queue(state)->count ? 9 : 0;
        return;
    }
    if (state[5] == 9) {
        if (state[114]) return;
        if (rtstate_queue(state)->count) rtstate_nudge(state);
        if (!rtstate_queue(state)->count) state[5] = 0;
        return;
    }
    if (state[5] == 4 || state[5] == 5 || state[5] == 7 || state[5] == 8) {
        state[116] = state[5];
        state[5] = 1;
    }
    if (state[5] == 1) {
        state[7] = 0;
        rtstate_controls_at(state)->replacing = 0;
        rtstate_controls_at(state)->logged = 0;
        state[112] = 0;
        state[6] = start;
        state[106] = 0;
        state[5] = 2;
    }
    if (start - state[6] >= RTSTATE_SECOND * 4) {
        if (at_rest && (state[116] == 5 || state[116] == 7)) {
            rtstate_controls_at(state)->started = start;
            rtstate_record_action(state, RTSTATE_BUSY, 1);
        }
        state[116] = 0;
        rtstate_bar(state, 0x515A51F0u, rtstate_controls_at(state)->pending);
        rtstate_controls_at(state)->pending = 0;
        state[5] = rtstate_queue(state)->count ? 9 : 0;
        return;
    }
    state[7] = 1;
    state[105] = 0;
    if (!at_rest || state[104]) return;
    for (i = 40; i < 104; ++i) {
        const uint32_t address = state[i];
        volatile uint32_t* block = (volatile uint32_t*)address;
        uint32_t bit;
        if (!address) continue;
        if (block[0] == 6 && block[2] == 1 && block[3] == 0x1000u) bit = 1;
        else if (block[0] == 7 && block[4] == 2 && block[5] == 1 &&
                 (block[3] == 1 || block[3] == 2)) bit = 1u << block[3];
        else return;
        if (seen & bit) return;
        {
            const uint32_t slot = bit == 1 ? 0 : block[3];
            uint32_t* entry = entries[slot];
            entry[0] = address;
            entry[1] = block[2];
            entry[2] = block[6];
            if (slot) {
                const uint32_t vec = block[6];
                volatile uint32_t* vectors;
                if (vec < 0x10000000u || vec > 0x135FFFE8u || (vec & 3u)) return;
                vectors = (volatile uint32_t*)(vec | 0x80000000u);
                entry[3] = vectors[4];
                entry[4] = vectors[5];
            } else {
                entry[3] = block[6];
                entry[4] = block[7];
            }
            /* A queued SDK request may not have reached PPCMSG yet. */
            const struct rtstate_request* game = &rtstate_slots(state)[slot].game;
            if (game->header != (address & 0x3FFFFFFFu) || game->fd != entry[1] ||
                game->output != entry[3] || game->bytes != entry[4]) return;
        }
        seen |= bit;
        state[105] = seen;
    }
    state[7] = 2;
    if (seen != 7) return;
    ++state[106];
    state[7] = 3;
    if ((*(volatile uint16_t*)0xCC000000u & 12u) != 12u || (*(volatile uint32_t*)0xCD00601Cu & 1u)) return;
    base = rtstate_fifo(0);
    end = rtstate_fifo(1) + 32u;
    read = rtstate_fifo(6);
    state[7] = 4;
    if (end <= base || read < base || read >= end ||
        !(end <= 0x01800000u || (base >= 0x10000000u && end <= 0x14000000u))) return;
    state[7] = 5;
    {
        const uint8_t* const list = (const uint8_t*)(base | 0xC0000000u);
        /* The rest of a command that is only half taken waits in the pipe.
         * Look again later: the chip could not take it up after a load. */
        if (gc_list_at_rest(list, end - base, read - base, 0) != GC_LIST_WHOLE &&
            (start - state[6] < RTSTATE_PICTURE_WAIT ||
             gc_list_at_rest(list, end - base, read - base, 1) != GC_LIST_WHOLE)) return;
    }
    state[7] = 6;
    base = rtstate_ticks();
    do {
        struct rtstate_sample sample;
        sample.dsp_control = dsp[5];
        sample.audio_control = *(volatile uint32_t*)0xCD006C00u;
        sample.mail_to = dsp[0];
        sample.mail_from = dsp[2];
        sample.playing = dsp[27];
        sample.left = dsp[29];
        if (!rtstate_sound_quiet(&sample)) return;
    } while (rtstate_ticks() - base < RTSTATE_SECOND / 1000u);
    if (state[116]) {
        int failure = RTSTATE_FAILED;
        /* Leave a pending send or acknowledgement to the game. */
        if (*(volatile uint32_t*)0xCD000004u & 3u) return;
        state[115] = 0;
        rtstate_controls_at(state)->started = rtstate_ticks();
        if (state[116] == 5) {
            /* What does not even match itself, as with a Remote that has
             * just gone, could never be loaded: keep the older state. */
            const struct rtstate_remote* const remote = rtstate_remote_at(state);
            int result = rtstate_remote_check(remote, remote, 0, 1, 1);
            if (result == RTSTATE_FINISHED) result = rtstate_match_card(state, fs, 1);
            if (result == RTSTATE_FINISHED) {
                rtstate_targets(state, entries, 1);
                rtstate_save(state);
            } else if (state[112] != 3 && state[112] != 4) {
                failure = result;
                state[112] = 16;
            }
        } else if (state[116] == 7 || state[116] == 8) {
            struct rtstate_check* check = rtstate_checks(state);
            const int opened = rtstate_reopen(state, check);
            enum rtstate_log_result result = RTSTATE_MISMATCH;
            if (opened) {
                const int keys = rtstate_cipher_load(rtstate_cipher_at(state), &check->remote, &check->keys, check->existing, 0);
                const int same = rtstate_same_remotes(rtstate_cipher_at(state), &check->remote, &check->keys);
                result = rtstate_remote_check(rtstate_remote_at(state), &check->remote, check->existing, keys, same);
                const int card = rtstate_match_card(state, fs, 0);
                if (card != RTSTATE_FINISHED) result = card;
            }
            if (result != RTSTATE_FINISHED) {
                rtstate_record_action(state, result, 1);
                state[112] = 16;
                rtstate_bar(state, 0x515A51F0u, rtstate_controls_at(state)->pending);
                rtstate_controls_at(state)->pending = 0;
                state[116] = 0;
                state[5] = rtstate_queue(state)->count ? 9 : 0;
                return;
            }
            if (state[116] == 7 && !rtstate_targets(state, entries, 0)) {
                state[7] = 8;
                return;
            }
            rtstate_verify(state);
        } else rtstate_sectors(state, 0, 1, (uint32_t*)(state[111] + 192u), 0, 1);
        if (state[112] == 2 && !state[115] && !state[114]) {
            ++state[119];
            return;
        }
        if (state[116] == 5 || state[116] == 7) {
            const int done = state[116] == 5 ? state[112] == 5 && state[115] == RTSTATE_MAGIC :
                                              state[112] == 11;
            rtstate_record_action(state, done ? RTSTATE_FINISHED : failure, 1);
        }
        state[116] = 0;
    }
    const uint32_t action = rtstate_controls_at(state)->pending;
    const int success = !action || (action == RTSTATE_SAVE ?
        state[112] == 5 && state[115] == RTSTATE_MAGIC : state[112] == 11);
    rtstate_controls_at(state)->pending = 0;
    rtstate_bar(state, success ? 0x91569136u : 0x515A51F0u, action);
    state[7] = 7;
    state[5] = 3;
    while (!action && state[5] == 3 && rtstate_ticks() - start < RTSTATE_SECOND / 4u) {}
    state[5] = rtstate_queue(state)->count ? 9 : 0;
    if (state[112] == 11) {
        state[112] = 14;
        ((uint32_t*)(state[111] + 1024))[189] = 1;
    }
}
#endif
