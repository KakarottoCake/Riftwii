/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* In-game screenshots: combo, picture and file (rtshot.h). */
#include "rtshot.h"

static struct rtshot_remote* rtshot_remote_for(struct rtshot_input* in, uint16_t handle) {
    const uint16_t connection = handle + 1u;
    uint32_t i;
    struct rtshot_remote* r;
    for (i = 0; i < RTSHOT_REMOTES; ++i) {
        if (in->remotes[i].connection == connection) return &in->remotes[i];
    }
    /* A new connection (or one that came back with another handle). */
    r = &in->remotes[in->next_remote % RTSHOT_REMOTES];
    in->next_remote = (in->next_remote + 1u) % RTSHOT_REMOTES;
    r->connection = connection;
    r->buttons = 0;
    r->masking = 0;
    return r;
}

int rtshot_acl(struct rtshot_input* in, uint8_t* acl, uint32_t size) {
    uint32_t l2cap_len, id;
    uint8_t* hid;
    uint8_t buttons, previous;
    struct rtshot_remote* r;
    int fired = 0;
    /* HCI ACL header (handle and flags, length), L2CAP header (length,
     * channel), then the HID transaction: 0xA1 (input data), report id,
     * two button bytes. */
    if (size < 12u) return 0;
    l2cap_len = (uint32_t)acl[4] | ((uint32_t)acl[5] << 8);
    if (((uint32_t)acl[2] | ((uint32_t)acl[3] << 8)) != l2cap_len + 4u || l2cap_len + 8u > size || l2cap_len < 4u)
        return 0;
    if (((uint32_t)acl[6] | ((uint32_t)acl[7] << 8)) < 0x40u) return 0;  /* a signalling channel, not data */
    hid = acl + 8;
    if (hid[0] != 0xA1u) return 0;
    id = hid[1];
    if (!((id >= 0x20u && id <= 0x22u) || (id >= 0x30u && id <= 0x37u) || id == 0x3Eu || id == 0x3Fu)) return 0;
    ++in->reports;
    r = rtshot_remote_for(in, (uint16_t)(((uint32_t)acl[0] | ((uint32_t)acl[1] << 8)) & 0x0FFFu));
    buttons = hid[3];
    previous = r->buttons;
    r->buttons = buttons;
    if (r->masking) {
        if (buttons & RTSHOT_REMOTE_HOME) hid[3] = (uint8_t)(buttons & ~RTSHOT_REMOTE_HOME);
        else r->masking = 0;
    } else if ((buttons & RTSHOT_REMOTE_HOME) && !(previous & RTSHOT_REMOTE_HOME) &&
               (buttons & RTSHOT_REMOTE_ONE) && (previous & RTSHOT_REMOTE_ONE)) {
        /* 1 was held before HOME went down. */
        r->masking = 1;
        hid[3] = (uint8_t)(buttons & ~RTSHOT_REMOTE_HOME);
        fired = 1;
    }
    return fired;
}

int rtshot_pads(struct rtshot_input* in, uint8_t* status) {
    return rtshot_pad_combo(in->pad_down, in->pad_masking, status, (1u << RTSHOT_PADS) - 1u);
}

int rtshot_frame(uint16_t vtr, uint16_t picture, uint32_t top_base, struct rtshot_frame* out) {
    const uint32_t active = ((uint32_t)vtr >> 4) & 0x3FFu;  /* lines a field */
    const uint32_t std = (uint32_t)picture & 0xFFu;         /* stride, 16-pixel words */
    const uint32_t wpl = ((uint32_t)picture >> 8) & 0x7Fu;  /* width, 16-pixel words */
    uint32_t address = top_base & 0x00FFFFFFu, step, bytes, end;
    if (top_base & 0x10000000u) address <<= 5;              /* page offset: in 32-byte units */
    if (active == 0 || wpl == 0 || std == 0) return 0;
    /* Both fields interleaved in one buffer (a stride of two lines), or
     * one line after the other. */
    if (std == wpl) step = 1;
    else if (std == wpl * 2u) step = 2;
    else return 0;
    out->address = address;
    out->width = wpl * 16u;
    out->stride = out->width * 2u;
    out->lines = active * step;
    /* 240 lines or so: a field-rendered or double-strike picture. */
    out->flags = out->lines <= 288u ? RTSHOT_DOUBLE_LINES : 0u;
    if (out->width > RTSHOT_MAX_WIDTH || out->lines > RTSHOT_MAX_LINES) return 0;
    bytes = out->stride * out->lines;
    end = address + bytes;
    if ((address & 31u) != 0) return 0;
    if (!(end <= 0x01800000u || (address >= 0x10000000u && end <= 0x14000000u))) return 0;
    return 1;
}

static void put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

void rtshot_motion_acl(struct rtshot_motion* m, const struct rtshot_input* in, const uint8_t* acl, uint32_t size,
                       uint32_t time) {
    uint32_t l2cap_len, id, i, remote = RTSHOT_REMOTES;
    uint16_t connection;
    const uint8_t* hid;
    /* The same headers rtshot_acl checks. */
    if (size < 12u) return;
    l2cap_len = (uint32_t)acl[4] | ((uint32_t)acl[5] << 8);
    if (((uint32_t)acl[2] | ((uint32_t)acl[3] << 8)) != l2cap_len + 4u || l2cap_len + 8u > size || l2cap_len < 4u)
        return;
    if (((uint32_t)acl[6] | ((uint32_t)acl[7] << 8)) < 0x40u) return;
    hid = acl + 8;
    if (hid[0] != 0xA1u) return;
    id = hid[1];
    connection = (uint16_t)((((uint32_t)acl[0] | ((uint32_t)acl[1] << 8)) & 0x0FFFu) + 1u);
    for (i = 0; i < RTSHOT_REMOTES; ++i)
        if (in->remotes[i].connection == connection) remote = i;
    if (remote == RTSHOT_REMOTES) return;  /* rtshot_acl hasn't seen it */
    if (m->connection[remote] != connection) {
        /* The slot went to another connection: the calibration read before
         * was the last Wii Remote's (CodeRabbit CLI), and so were its
         * samples, which the new one's calibration would scale wrongly: the
         * window starts again (a recording is one Wii Remote's swing). */
        if (m->connection[remote] != 0) {
            m->next = 0;
            m->count = 0;
        }
        m->connection[remote] = connection;
        m->calibrated &= ~(1u << remote);
    }
    if (id == 0x31u || id == 0x33u || id == 0x35u || id == 0x37u) {
        struct rtshot_motion_sample* s;
        if (l2cap_len < 7u) return;
        s = &m->samples[m->next];
        s->time = time;
        s->axes[0] = (uint16_t)(((uint32_t)hid[4] << 2) | (((uint32_t)hid[2] >> 5) & 3u));
        s->axes[1] = (uint16_t)(((uint32_t)hid[5] << 2) | (((uint32_t)hid[3] >> 4) & 2u));
        s->axes[2] = (uint16_t)(((uint32_t)hid[6] << 2) | (((uint32_t)hid[3] >> 5) & 2u));
        s->remote = (uint8_t)remote;
        s->report = (uint8_t)id;
        m->next = (m->next + 1u) % RTSHOT_MOTION_SAMPLES;
        if (m->count < RTSHOT_MOTION_SAMPLES) ++m->count;
    } else if (id == 0x21u && l2cap_len >= 7u + RTSHOT_CALIBRATION_BYTES) {
        /* A memory read's answer: size - 1 and the error in one byte, the
         * address's low 16 bits, then the data. */
        const uint32_t bytes = ((uint32_t)hid[4] >> 4) + 1u;
        const uint32_t error = (uint32_t)hid[4] & 0x0Fu;
        const uint32_t address = ((uint32_t)hid[5] << 8) | hid[6];
        /* Any answer that holds all ten bytes from 0x0016: a game may read
         * the memory from 0x0000 in 16-byte answers rather than from 0x0016. */
        if (error == 0 && address <= 0x0016u && address + bytes >= 0x0016u + RTSHOT_CALIBRATION_BYTES &&
            l2cap_len >= 7u + (0x0016u - address) + RTSHOT_CALIBRATION_BYTES) {
            const uint8_t* data = hid + 7 + (0x0016u - address);
            for (i = 0; i < RTSHOT_CALIBRATION_BYTES; ++i) m->calibration[remote][i] = data[i];
            m->calibrated |= 1u << remote;
        }
    }
}

uint32_t rtshot_motion_file(const struct rtshot_motion* m, uint8_t* out, const uint8_t* game_id,
                            uint32_t ticks_per_second) {
    uint32_t i, k, at;
    const uint32_t count = m->count < RTSHOT_MOTION_SAMPLES ? m->count : RTSHOT_MOTION_SAMPLES;
    const uint32_t first = (m->next + RTSHOT_MOTION_SAMPLES - count) % RTSHOT_MOTION_SAMPLES;
    for (i = 0; i < RTSHOT_MOTION_HEADER_BYTES; ++i) out[i] = 0;
    put32(out, RTSHOT_MOTION_MAGIC);
    put32(out + 4, RTSHOT_MOTION_VERSION);
    put32(out + 8, count);
    put32(out + 12, ticks_per_second);
    for (i = 0; i < 6u; ++i) out[16 + i] = game_id[i];
    put32(out + 24, m->calibrated);
    for (i = 0; i < RTSHOT_REMOTES; ++i)
        for (k = 0; k < RTSHOT_CALIBRATION_BYTES; ++k) out[28 + i * RTSHOT_CALIBRATION_BYTES + k] = m->calibration[i][k];
    at = RTSHOT_MOTION_HEADER_BYTES;
    for (i = 0; i < count; ++i) {
        const struct rtshot_motion_sample* s = &m->samples[(first + i) % RTSHOT_MOTION_SAMPLES];
        put32(out + at, s->time);
        for (k = 0; k < 3u; ++k) {
            out[at + 4 + k * 2] = (uint8_t)(s->axes[k] >> 8);
            out[at + 5 + k * 2] = (uint8_t)s->axes[k];
        }
        out[at + 10] = s->remote;
        out[at + 11] = s->report;
        at += RTSHOT_MOTION_SAMPLE_BYTES;
    }
    return at;
}

void rtshot_header(uint8_t* out, const struct rtshot_frame* f, const uint8_t* game_id, uint32_t index,
                   uint32_t time) {
    uint32_t i;
    for (i = 0; i < RTSHOT_HEADER_BYTES; ++i) out[i] = 0;
    put32(out, RTSHOT_MAGIC);
    put32(out + 4, RTSHOT_VERSION);
    put32(out + 8, f->width);
    put32(out + 12, f->lines);
    put32(out + 16, f->flags);
    for (i = 0; i < 6u; ++i) out[20 + i] = game_id[i];
    put32(out + 28, index);
    put32(out + 32, time);
}

/* Character by character: the blob has no constant data. */
static char* put_dir(char* p) {
    *p++ = '/'; *p++ = 's'; *p++ = 'h'; *p++ = 'a'; *p++ = 'r'; *p++ = 'e'; *p++ = 'd'; *p++ = '2';
    *p++ = '/'; *p++ = 'r'; *p++ = 'i'; *p++ = 'f'; *p++ = 't'; *p++ = 'w'; *p++ = 'i'; *p++ = 'i';
    return p;
}

static char* put_part(char* p) {
    *p++ = '/'; *p++ = 'p'; *p++ = 'a'; *p++ = 'r'; *p++ = 't';
    return p;
}

void rtshot_dir(char* out) {
    *put_dir(out) = 0;
}

void rtshot_part_dir(char* out) {
    *put_part(put_dir(out)) = 0;
}

static void shot_name(char* out, uint32_t number, int temp) {
    char* p = put_dir(out);
    if (temp) p = put_part(p);
    uint32_t n = number % 10000u, place;
    *p++ = '/'; *p++ = 's'; *p++ = 'h'; *p++ = 'o'; *p++ = 't';
    for (place = 1000u; place != 0; place /= 10u) {
        *p++ = (char)('0' + n / place);
        n %= place;
    }
    *p++ = '.'; *p++ = 'r'; *p++ = 'a'; *p++ = 'w';
    *p = 0;
}

void rtshot_path(char* out, uint32_t number) { shot_name(out, number, 0); }

void rtshot_temp_path(char* out, uint32_t number) { shot_name(out, number, 1); }

void rtshot_fs_attr(uint8_t* out, const char* path) {
    uint32_t i;
    for (i = 0; i < RTSHOT_FS_ATTR_BYTES; ++i) out[i] = 0;
    /* owner id (4), group id (2): IOS fills them in. */
    for (i = 0; i < 63u && path[i]; ++i) out[6 + i] = (uint8_t)path[i];
    out[70] = 3;  /* owner: read and write */
    out[71] = 3;  /* group */
    out[72] = 3;  /* others */
}
