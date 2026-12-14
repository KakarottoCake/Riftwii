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
        s->pad[port][RTSRC_PAD_EXTRA] = 0;  /* the game's padding, not ours */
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

void rtsrc_extra(struct rtsrc* s, uint32_t port, uint8_t extra) {
    if (port < RTSRC_PORTS) s->pad[port][RTSRC_PAD_EXTRA] = extra;
}

void rtsrc_decode(const uint8_t* status, struct rtsrc_sample* out) {
    out->buttons = ((uint32_t)status[0] << 8) | status[1];
    rthome_classic_axes(status, out->axes);
    out->trigger[0] = status[6];
    out->trigger[1] = status[7];
    out->extra = status[RTSRC_PAD_EXTRA];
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
    out->extra = 0;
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

/* A Classic Controller's buttons (RTHOME_CL_*) as a GameCube controller's
 * (rtsrc.h, rtsrc_classic_decode). */
static uint32_t rtsrc_classic_buttons(uint32_t hold) {
    uint32_t buttons = 0;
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
    /* HOME: no GameCube button (rtsrc.h). And never L, R, Z and Start all
     * at once: that is RiftWii's combo (the HOME Menu, the way back), which
     * a Classic Controller doesn't have; its HOME does that job. */
    if ((buttons & RTSRC_COMBO) == RTSRC_COMBO) buttons &= ~RTSRC_START;
    return buttons;
}

void rtsrc_classic_decode(uint32_t hold, const uint32_t axes_bits[6], struct rtsrc_sample* out) {
    uint32_t k;
    out->buttons = rtsrc_classic_buttons(hold);
    for (k = 0; k < 6; ++k) out->axes[k] = rtsrc_float_numerator(axes_bits[k]);
    /* The triggers run 0 to 1: a negative reading (none expected) is rest. */
    for (k = 4; k < 6; ++k)
        if (out->axes[k] < 0) out->axes[k] = 0;
    out->trigger[0] = (uint8_t)(out->axes[4] * 255 / RTHOME_AXIS_FULL);
    out->trigger[1] = (uint8_t)(out->axes[5] * 255 / RTHOME_AXIS_FULL);
}

/* WPAD's Classic Controller sticks come centred, the left stick from -512
 * to 496 and the right from -512 to 480, its analog triggers from 0 to 248
 * (Dolphin, Mario Kart Wii, 30 Nov). KPAD reads a stick as 0 up to 60 from
 * the centre and 1 at 308, the pair kept inside the circle, and a trigger
 * as 0 up to 30 and 1 at 180: read the same way here, a sample comes out as
 * the one the game's own KPAD read gives (rtsrc_classic_decode). */
#define RTSRC_CL_STICK_DEAD 60
#define RTSRC_CL_STICK_SPAN 248
#define RTSRC_CL_TRIGGER_REST 30
#define RTSRC_CL_TRIGGER_SPAN 150

/* `value` past `rest` over `span`, as a numerator over RTHOME_AXIS_FULL,
 * rounded, signed as `value` (not clamped: rtsrc_raw_stick keeps a pair in
 * the circle). */
static int32_t rtsrc_raw_axis(int32_t value, int32_t rest, int32_t span) {
    int32_t magnitude = value < 0 ? -value : value;
    if (magnitude <= rest) return 0;
    magnitude = ((magnitude - rest) * RTHOME_AXIS_FULL + span / 2) / span;
    return value < 0 ? -magnitude : magnitude;
}

/* The integer square root, rounded down. */
static uint32_t rtsrc_isqrt(uint32_t value) {
    uint32_t root = 0, bit = 1u << 30;
    while (bit > value) bit >>= 2;
    while (bit != 0) {
        if (value >= root + bit) {
            value -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return root;
}

/* A stick's x and y (two big-endian signed words at `p`) as two numerators,
 * kept inside the circle KPAD keeps it in. */
static void rtsrc_raw_stick(const uint8_t* p, int32_t* out) {
    int32_t x = rtsrc_raw_axis((int16_t)(((uint32_t)p[0] << 8) | p[1]), RTSRC_CL_STICK_DEAD, RTSRC_CL_STICK_SPAN);
    int32_t y = rtsrc_raw_axis((int16_t)(((uint32_t)p[2] << 8) | p[3]), RTSRC_CL_STICK_DEAD, RTSRC_CL_STICK_SPAN);
    const uint32_t length2 = (uint32_t)(x * x + y * y);
    if (length2 > (uint32_t)(RTHOME_AXIS_FULL * RTHOME_AXIS_FULL)) {
        /* The root rounded up, so the pair lands inside: (308, 61) reads
         * as (256, 1), whose root rounds down to 256 (CodeRabbit on #680). */
        uint32_t root = rtsrc_isqrt(length2);
        if (root * root < length2) ++root;
        const int32_t length = (int32_t)root;
        x = x * RTHOME_AXIS_FULL / length;
        y = y * RTHOME_AXIS_FULL / length;
    }
    out[0] = x;
    out[1] = y;
}

static int32_t rtsrc_raw_trigger(uint8_t value) {
    const int32_t numerator = rtsrc_raw_axis(value, RTSRC_CL_TRIGGER_REST, RTSRC_CL_TRIGGER_SPAN);
    return numerator > RTHOME_AXIS_FULL ? RTHOME_AXIS_FULL : numerator;
}

/* A numerator over RTHOME_AXIS_FULL as the raw reading rtsrc_raw_axis takes
 * back to it: 0 at rest, else `rest` plus its share of `span`. */
static int32_t rtsrc_raw_value(int32_t numerator, uint32_t rest, uint32_t span) {
    uint32_t magnitude = (uint32_t)(numerator < 0 ? -numerator : numerator);
    if (magnitude == 0) return 0;
    magnitude = rest + ((magnitude * span + RTHOME_AXIS_FULL / 2) >> 8);  /* over RTHOME_AXIS_FULL, 256 */
    return numerator < 0 ? -(int32_t)magnitude : (int32_t)magnitude;
}

void rtsrc_classic_put(uint8_t* cl, const int32_t* axes) {
    uint32_t k;
    for (k = 0; k < 4; ++k) {
        const uint32_t v = (uint32_t)rtsrc_raw_value(axes[k], RTSRC_CL_STICK_DEAD, RTSRC_CL_STICK_SPAN);
        cl[2u + 2u * k] = (uint8_t)(v >> 8);
        cl[3u + 2u * k] = (uint8_t)v;
    }
    cl[10] = (uint8_t)rtsrc_raw_value(axes[4], RTSRC_CL_TRIGGER_REST, RTSRC_CL_TRIGGER_SPAN);
    cl[11] = (uint8_t)rtsrc_raw_value(axes[5], RTSRC_CL_TRIGGER_REST, RTSRC_CL_TRIGGER_SPAN);
}

int rtsrc_classic_raw(const uint8_t* status, struct rtsrc_sample* out, uint32_t* hold) {
    const uint8_t device = status[RTSRC_RAW_DEVICE];
    const int8_t error = (int8_t)status[RTSRC_RAW_ERROR];
    if (error == RTSRC_RAW_NO_CONTROLLER) return -1;
    /* Any other error says nothing about the device (its byte may be stale
     * or unwritten then): nothing new. */
    if (error != 0) return 0;
    if (device >= RTSRC_RAW_WORKING_OUT) return 0;
    if (device != RTSRC_RAW_CLASSIC) return -1;
    *hold = ((uint32_t)status[RTSRC_RAW_CL] << 8) | status[RTSRC_RAW_CL + 1];
    out->buttons = rtsrc_classic_buttons(*hold);
    rtsrc_raw_stick(status + RTSRC_RAW_CL + 2, &out->axes[0]);
    rtsrc_raw_stick(status + RTSRC_RAW_CL + 6, &out->axes[2]);
    out->axes[4] = rtsrc_raw_trigger(status[RTSRC_RAW_CL + 10]);
    out->axes[5] = rtsrc_raw_trigger(status[RTSRC_RAW_CL + 11]);
    out->trigger[0] = (uint8_t)(out->axes[4] * 255 / RTHOME_AXIS_FULL);
    out->trigger[1] = (uint8_t)(out->axes[5] * 255 / RTHOME_AXIS_FULL);
    return 1;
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

/* Whether the Classic Controller on `chan` needs a port this read: it has
 * none yet, or a real Wii Remote (`taken`) or a GameCube controller turned
 * up in its own (which come first). */
static int rtsrc_classic_needs_port(const struct rtsrc_classic* c, const uint8_t* status, uint32_t chan,
                                    uint32_t taken) {
    const uint32_t port = c->port[chan];
    return port == 0 || ((taken >> (port - 1u)) & 1u) || (int8_t)status[(port - 1u) * RTSRC_PAD_BYTES + RTSRC_PAD_ERR] == 0;
}

uint32_t rtsrc_classic_fill(struct rtsrc_classic* c, uint8_t* status, uint32_t grace, uint32_t now, int own_first,
                            uint32_t taken) {
    uint32_t chan, port, k, mask = 0, given = 0, kept = 0, own = 0;
    c->playing = 0;
    /* Ports held by Classic Controllers that are here (`given`), and by ones
     * taken off (`kept`): one taken off keeps its port to come back to
     * while another Classic Controller finds a port nobody holds; with none
     * such, it gives its up (CodeRabbit CLI: it had kept a free port from
     * another for good). */
    for (chan = 0; chan < RTSRC_PORTS; ++chan) {
        if (c->port[chan] == 0) continue;
        if ((c->present >> chan) & 1u)
            given |= 1u << (c->port[chan] - 1u);
        else
            kept |= 1u << (c->port[chan] - 1u);
    }
    /* The Wii Remote choices: each Classic Controller that needs a number
     * this read and whose own is free keeps that one for itself before any
     * other takes a number, so one that came in the same read on a lower
     * channel doesn't take it as its first free (CodeRabbit on #670). */
    if (own_first)
        for (chan = 0; chan < RTSRC_PORTS; ++chan)
            if (((c->present >> chan) & 1u) && rtsrc_classic_needs_port(c, status, chan, taken) &&
                !(((given | kept | taken) >> chan) & 1u) && (int8_t)status[chan * RTSRC_PAD_BYTES + RTSRC_PAD_ERR] != 0)
                own |= 1u << chan;
    for (chan = 0; chan < RTSRC_PORTS; ++chan) {
        uint8_t* out;
        if (!(c->present & (1u << chan))) continue;
        /* Stale (no sample for `grace`): the sample kept and its raw buttons
         * (its HOME, - and +) are cleared now, whether or not it gets a port
         * this read, so a port freed after the clock wraps back to the old
         * sample's time can't bring them back (CodeRabbit on #670). */
        if (rtsrc_elapsed(now, c->seen[chan]) >= grace) {
            for (k = 0; k < RTSRC_PAD_BYTES; ++k) c->pad[chan][k] = 0;
            c->hold[chan] = 0;
        }
        /* First seen, or a GameCube controller in its port (which comes
         * first): the lowest port with no GameCube controller and no other
         * Classic Controller. Kept for the session otherwise. A GameCube
         * controller can turn up after the Classic Controller has its port:
         * the adapter starts after the game's Wii Remotes (Dolphin, Mario
         * Kart Wii: the Classic Controller took port 1, then the adapter's
         * controller came up there and it never played). */
        if (rtsrc_classic_needs_port(c, status, chan, taken)) {
            /* Its own number first where asked (the Wii Remote choices), then
             * the lowest nobody holds or keeps as its own, then one a Classic
             * Controller taken off held; never one in `taken`. */
            const uint32_t others = own & ~(1u << chan);
            port = RTSRC_PORTS;
            if ((own >> chan) & 1u) port = chan;
            if (port == RTSRC_PORTS)
                for (port = 0; port < RTSRC_PORTS; ++port)
                    if (!((given | kept | taken | others) & (1u << port)) &&
                        (int8_t)status[port * RTSRC_PAD_BYTES + RTSRC_PAD_ERR] != 0)
                        break;
            if (port == RTSRC_PORTS)
                for (port = 0; port < RTSRC_PORTS; ++port)
                    if (!((given | taken | others) & (1u << port)) &&
                        (int8_t)status[port * RTSRC_PAD_BYTES + RTSRC_PAD_ERR] != 0)
                        break;
            if (port == RTSRC_PORTS) continue;  /* none free: looked for again at the next read */
            kept &= ~(1u << port);
            if (c->port[chan] != 0) given &= ~(1u << (c->port[chan] - 1u));
            /* A Classic Controller taken off that held this port loses it
             * (put back, it gets a free one). */
            for (k = 0; k < RTSRC_PORTS; ++k)
                if (k != chan && c->port[k] == port + 1u) c->port[k] = 0;
            c->port[chan] = (uint8_t)(port + 1u);
            given |= 1u << port;
        }
        port = c->port[chan] - 1u;
        out = status + port * RTSRC_PAD_BYTES;
        if (rtsrc_elapsed(now, c->seen[chan]) >= grace) {
            /* Stale: plugged in, nothing pressed (no error, all else 0; its
             * kept sample was cleared above, CodeRabbit). */
            for (k = 0; k < RTSRC_PAD_BYTES; ++k) out[k] = 0;
        } else {
            for (k = 0; k < RTSRC_PAD_BYTES; ++k) out[k] = c->pad[chan][k];
        }
        mask |= 1u << port;
        c->playing |= 1u << chan;
        ++c->filled;
    }
    return mask;
}
