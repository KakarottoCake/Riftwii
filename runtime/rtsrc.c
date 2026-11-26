/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Each player's controller, one sample per report (rtsrc.h). */
#ifndef RT_PAD_STANDIN
#define RT_PAD_STANDIN
#endif
#include "rtsrc.h"

#include "rthome.h"


/* Ticks since a time noted with its low bit set (so 0 can mean "none"). */
static uint32_t rtsrc_elapsed(uint32_t now, uint32_t noted) { return now - (noted & ~1u); }

enum rtsrc_event rtsrc_port(struct rtsrc* s, uint32_t port, const uint8_t* status, uint32_t grace, uint32_t now) {
    uint32_t bit, k;
    if (port >= RTSRC_PORTS) return RTSRC_NOTHING;
    bit = 1u << port;
    if ((int8_t)status[RTSRC_PAD_ERR] == 0) {
        const int arrived = !(s->present & bit);
        for (k = 0; k < RTSRC_PAD_BYTES; ++k) s->pad[port][k] = status[k];
        s->seen[port] = now | 1u;
        ++s->samples[port];
        s->present |= bit;
        return arrived ? RTSRC_ARRIVED : RTSRC_REPORT;
    }
    if (!(s->present & bit)) return RTSRC_NOTHING;
    if (rtsrc_elapsed(now, s->seen[port]) >= grace) {
        s->present &= ~bit;
        s->seen[port] = 0;
        return RTSRC_GONE;
    }
    /* Within the grace period: the buttons stay as held, but it is a new
     * sample, so a press already given to the game isn't given again at
     * each read until a report comes. */
    ++s->samples[port];
    return RTSRC_REPEAT;
}

void rtsrc_decode(const uint8_t* status, struct rtsrc_sample* out) {
    out->buttons = ((uint32_t)status[0] << 8) | status[1];
    rthome_classic_axes(status, out->axes);
    out->trigger[0] = status[6];
    out->trigger[1] = status[7];
}

void rtsrc_latest(const struct rtsrc* s, uint32_t port, struct rtsrc_sample* out) {
    uint32_t k;
    if (port < RTSRC_PORTS && ((s->present >> port) & 1u)) {
        rtsrc_decode(s->pad[port], out);
        return;
    }
    /* No such port, or nothing in it (unplugged past the grace period):
     * nothing pressed, everything centred (no table: the blob has no data
     * section of its own to keep one in; CodeRabbit CLI). */
    out->buttons = 0;
    for (k = 0; k < 6; ++k) out->axes[k] = 0;
    out->trigger[0] = out->trigger[1] = 0;
}

/* --- A real Classic Controller as a source (the "GameCube controller" choice). */

/* The GameCube controller's ranges as rthome.c reads them (rthome_classic_axes:
 * the control stick full at 72 from centre, the C-stick at 59, a dead zone of
 * 10, the analog triggers full at 180): a sample is written back the same
 * way, so the game's PADRead sees a GameCube controller pushed as far as
 * the Classic Controller is. */
#define RTSRC_STICK_DEAD 10
#define RTSRC_STICK_FULL 72
#define RTSRC_CSTICK_FULL 59
#define RTSRC_TRIGGER_FULL 180

/* A stick's numerator as the GameCube controller's byte: past the dead
 * zone, rounded up, so a numerator read back with rthome's rounding down
 * comes out the same. */
static uint8_t rtsrc_stick_byte(int32_t numerator, int32_t full) {
    int32_t magnitude = numerator < 0 ? -numerator : numerator;
    int32_t raw;
    if (magnitude == 0) return 0;
    if (magnitude > RTHOME_AXIS_FULL) magnitude = RTHOME_AXIS_FULL;
    raw = RTSRC_STICK_DEAD + (magnitude * (full - RTSRC_STICK_DEAD) + RTHOME_AXIS_FULL - 1) / RTHOME_AXIS_FULL;
    return (uint8_t)(numerator < 0 ? -raw : raw);
}

static uint8_t rtsrc_trigger_byte(int32_t numerator, int clicked) {
    int32_t raw;
    if (numerator < 0) numerator = 0;
    if (numerator > RTHOME_AXIS_FULL) numerator = RTHOME_AXIS_FULL;
    raw = (numerator * RTSRC_TRIGGER_FULL + RTHOME_AXIS_FULL - 1) / RTHOME_AXIS_FULL;
    if (clicked && raw < RTSRC_TRIGGER_FULL) raw = RTSRC_TRIGGER_FULL;
    return (uint8_t)raw;
}

void rtsrc_encode(const struct rtsrc_sample* sample, uint8_t* status) {
    status[0] = (uint8_t)(sample->buttons >> 8);
    status[1] = (uint8_t)sample->buttons;
    status[2] = rtsrc_stick_byte(sample->axes[0], RTSRC_STICK_FULL);
    status[3] = rtsrc_stick_byte(sample->axes[1], RTSRC_STICK_FULL);
    status[4] = rtsrc_stick_byte(sample->axes[2], RTSRC_CSTICK_FULL);
    status[5] = rtsrc_stick_byte(sample->axes[3], RTSRC_CSTICK_FULL);
    status[6] = rtsrc_trigger_byte(sample->axes[4], (sample->buttons & RTSRC_L) != 0);
    status[7] = rtsrc_trigger_byte(sample->axes[5], (sample->buttons & RTSRC_R) != 0);
    status[8] = 0;  /* the analog A and B: 0, as most GameCube controllers give */
    status[9] = 0;
    status[RTSRC_PAD_ERR] = 0;
    status[11] = 0;
}

int32_t rtsrc_float_numerator(uint32_t bits) {
    const uint32_t exponent = (bits >> 23) & 0xFFu;
    uint32_t mantissa, magnitude;
    int32_t shift;
    if (exponent == 0) return 0;  /* zero, or too small to count */
    if (exponent == 0xFFu) {
        /* Not a number counts as rest; infinity as the end it points to. */
        if (bits & 0x007FFFFFu) return 0;
        return (bits & 0x80000000u) ? -RTHOME_AXIS_FULL : RTHOME_AXIS_FULL;
    }
    /* value = 1.mantissa * 2^(exponent - 127), so value * 256 is the
     * 24-bit mantissa shifted by exponent - 142. */
    mantissa = (bits & 0x007FFFFFu) | 0x00800000u;
    shift = (int32_t)exponent - 142;
    if (shift >= 0) {
        magnitude = RTHOME_AXIS_FULL;  /* 2^23 or more: far past full */
    } else if (shift < -24) {
        magnitude = 0;
    } else {
        magnitude = (mantissa + (1u << (-shift - 1))) >> -shift;  /* rounded to nearest */
        if (magnitude > RTHOME_AXIS_FULL) magnitude = RTHOME_AXIS_FULL;
    }
    return (bits & 0x80000000u) ? -(int32_t)magnitude : (int32_t)magnitude;
}

void rtsrc_classic_decode(uint32_t hold, const uint32_t axes_bits[6], struct rtsrc_sample* out) {
    uint32_t buttons = 0, k;
    if (hold & RTHOME_CL_A) buttons |= RTSRC_A;
    if (hold & RTHOME_CL_B) buttons |= RTSRC_B;
    if (hold & RTHOME_CL_X) buttons |= RTSRC_X;
    if (hold & RTHOME_CL_Y) buttons |= RTSRC_Y;
    if (hold & RTHOME_CL_L) buttons |= RTSRC_L;
    if (hold & RTHOME_CL_R) buttons |= RTSRC_R;
    /* ZR and ZL are both Z (a Classic Controller Pro's natural shoulder is
     * ZL); + and - are both Start (- pauses in many Wii games). */
    if (hold & (RTHOME_CL_ZR | RTHOME_CL_ZL)) buttons |= RTSRC_Z;
    if (hold & (RTHOME_CL_PLUS | RTHOME_CL_MINUS)) buttons |= RTSRC_START;
    if (hold & RTHOME_CL_UP) buttons |= RTSRC_UP;
    if (hold & RTHOME_CL_DOWN) buttons |= RTSRC_DOWN;
    if (hold & RTHOME_CL_LEFT) buttons |= RTSRC_LEFT;
    if (hold & RTHOME_CL_RIGHT) buttons |= RTSRC_RIGHT;
    /* HOME: no GameCube button (rtsrc.h). */
    out->buttons = buttons;
    for (k = 0; k < 6; ++k) out->axes[k] = rtsrc_float_numerator(axes_bits[k]);
    /* The triggers run 0 to 1: a negative reading (none expected) is rest. */
    for (k = 4; k < 6; ++k)
        if (out->axes[k] < 0) out->axes[k] = 0;
    out->trigger[0] = (uint8_t)(out->axes[4] * 255 / RTHOME_AXIS_FULL);
    out->trigger[1] = (uint8_t)(out->axes[5] * 255 / RTHOME_AXIS_FULL);
}

enum rtsrc_event rtsrc_classic_read(struct rtsrc_classic* c, uint32_t channel, int found,
                                    const struct rtsrc_sample* sample, uint32_t now) {
    uint32_t bit;
    if (channel >= RTSRC_PORTS) return RTSRC_NOTHING;
    bit = 1u << channel;
    if (found > 0) {
        const int arrived = !(c->present & bit);
        rtsrc_encode(sample, c->pad[channel]);
        c->seen[channel] = now | 1u;
        ++c->taken[channel];
        c->present |= bit;
        return arrived ? RTSRC_ARRIVED : RTSRC_REPORT;
    }
    if (!(c->present & bit)) return RTSRC_NOTHING;
    if (found < 0) {
        c->present &= ~bit;
        c->seen[channel] = 0;
        return RTSRC_GONE;
    }
    return RTSRC_REPEAT;
}

uint32_t rtsrc_classic_fill(struct rtsrc_classic* c, uint8_t* status, uint32_t grace, uint32_t now) {
    uint32_t chan, port, k, mask = 0, given = 0;
    for (chan = 0; chan < RTSRC_PORTS; ++chan)
        if (c->port[chan] != 0) given |= 1u << (c->port[chan] - 1u);
    for (chan = 0; chan < RTSRC_PORTS; ++chan) {
        uint8_t* own;
        if (!(c->present & (1u << chan))) continue;
        if (c->port[chan] == 0) {
            /* First seen: the lowest port with no GameCube controller and
             * no other Classic Controller, kept for the session. */
            for (port = 0; port < RTSRC_PORTS; ++port)
                if (!(given & (1u << port)) && (int8_t)status[port * RTSRC_PAD_BYTES + RTSRC_PAD_ERR] != 0) break;
            if (port == RTSRC_PORTS) continue;  /* none free: looked for again at the next read */
            c->port[chan] = (uint8_t)(port + 1u);
            given |= 1u << port;
        }
        port = c->port[chan] - 1u;
        own = status + port * RTSRC_PAD_BYTES;
        /* A GameCube controller plugged in there since comes first. */
        if ((int8_t)own[RTSRC_PAD_ERR] == 0) continue;
        if (rtsrc_elapsed(now, c->seen[chan]) >= grace) {
            /* Stale: plugged in, nothing pressed (no error, all else 0). */
            for (k = 0; k < RTSRC_PAD_BYTES; ++k) own[k] = 0;
        } else {
            for (k = 0; k < RTSRC_PAD_BYTES; ++k) own[k] = c->pad[chan][k];
        }
        mask |= 1u << port;
        ++c->filled;
    }
    return mask;
}

uint32_t rtsrc_classic_format(struct rtsrc_classic* c, uint32_t channel, uint32_t format, uint32_t interval,
                              uint32_t now) {
    if (channel >= RTSRC_PORTS || format >= RTSRC_FORMAT_CLASSIC_OFFSET) return RTSRC_NO_FORMAT;
    if (c->asked[channel] != 0 && rtsrc_elapsed(now, c->asked[channel]) < interval) return RTSRC_NO_FORMAT;
    c->asked[channel] = now | 1u;
    return format + RTSRC_FORMAT_CLASSIC_OFFSET;
}
