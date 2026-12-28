/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "rtnative.h"

#include "rtgcad.h"
#include "rtppc.h"

/* PADStatus' button bits, as the SI's first input word carries them in its
 * top two bytes (A, B, X, Y, Start; then L, R, Z and the D-pad), without
 * the always-set bit and the controller's "read my origin again" bit. */
#define RTNATIVE_BUTTONS 0x1F7Fu
#define RTNATIVE_RECAL_BUTTONS 0x1C00u  /* X, Y and Start */
#define RTNATIVE_ERRSTAT 0x80000000u    /* no answer from the port */
#define RTNATIVE_ALWAYS 0x00800000u     /* set in every controller's answer (its second byte's top bit) */

static void forget(struct rtnative_port* p) {
    uint32_t i;
    for (i = 0; i < 6; ++i) p->origin[i] = p->last[i] = p->active[i] = 0;
    p->last_buttons = 0;
    p->has_origin = 0;
    for (i = 0; i < 6; ++i) p->steady[i] = 0;
    p->since = p->recal_since = p->recal_done = 0;
}

static void no_controller(uint8_t* status) {
    uint32_t i;
    for (i = 0; i < RTNATIVE_STATUS_BYTES; ++i) status[i] = 0;
    status[10] = 0xFF;  /* PAD_ERR_NO_CONTROLLER */
}

int rtnative_port(struct rtnative_port* p, uint32_t high, uint32_t low, uint32_t now, uint32_t ticks_per_ms,
                  uint8_t* status) {
    uint8_t a[6];
    uint32_t i;
    uint16_t buttons;
    int all_steady = 1, moved = 0;
    /* No answer, or words no controller sends (all zeros): no controller. */
    if ((high & RTNATIVE_ERRSTAT) || !(high & RTNATIVE_ALWAYS)) {
        forget(p);
        no_controller(status);
        return 0;
    }
    buttons = (uint16_t)((high >> 16) & RTNATIVE_BUTTONS);
    a[0] = (uint8_t)(high >> 8);
    a[1] = (uint8_t)high;
    a[2] = (uint8_t)(low >> 24);
    a[3] = (uint8_t)(low >> 16);
    a[4] = (uint8_t)(low >> 8);
    a[5] = (uint8_t)low;
    for (i = 0; i < 6; ++i) {
        /* Movement against the reading last counted as one, so a stick
         * eased along a little each read still counts once it has gone
         * far enough, as the adapter's does. */
        const int32_t m = (int32_t)a[i] - (int32_t)p->active[i];
        /* Each axis's steady readings at rest in a row, as the adapter
         * counts them (rtgcad's count_steady): only an axis that settled
         * keeps its reading as the origin when the wait ends. */
        p->steady[i] = gcad_steady_reads(i, a[i], p->last[i], p->steady[i]);
        if (p->steady[i] < GCAD_ORIGIN_STEADY_READS) all_steady = 0;
        if (m >= GCAD_ACTIVE_STEP || m <= -GCAD_ACTIVE_STEP) moved = 1;
    }
    if (buttons != p->last_buttons) moved = 1;
    if (!p->has_origin) {
        /* A port that just answered: an origin from steady readings at
         * rest, or, after the wait, the middle for any axis never at rest. */
        if (p->since == 0) p->since = now | 1u;
        if (all_steady) {
            for (i = 0; i < 6; ++i) p->origin[i] = a[i];
            p->has_origin = 1;
        } else if (rt_elapsed(now, p->since) >= GCAD_ORIGIN_WAIT_MS * ticks_per_ms) {
            for (i = 0; i < 6; ++i)
                p->origin[i] = p->steady[i] >= GCAD_ORIGIN_STEADY_READS ? a[i] : (uint8_t)(i < 4 ? 128 : 0);
            p->has_origin = 1;
        }
        moved = 0;  /* a controller just plugged in isn't a player yet */
        for (i = 0; i < 6; ++i) p->active[i] = a[i];
    } else if ((buttons & RTNATIVE_RECAL_BUTTONS) == RTNATIVE_RECAL_BUTTONS) {
        /* X+Y+Start held: the sticks where they are now become the middle,
         * once per hold. */
        if (p->recal_since == 0) p->recal_since = now | 1u;
        if (!p->recal_done && rt_elapsed(now, p->recal_since) >= GCAD_RECAL_MS * ticks_per_ms) {
            for (i = 0; i < 6; ++i) p->origin[i] = a[i];
            p->recal_done = 1;
        }
    } else {
        p->recal_since = 0;
        p->recal_done = 0;
    }
    for (i = 0; i < 6; ++i) {
        p->last[i] = a[i];
        if (moved) p->active[i] = a[i];
    }
    p->last_buttons = buttons;
    for (i = 0; i < RTNATIVE_STATUS_BYTES; ++i) status[i] = 0;
    /* Until there's an origin the controller reads as at rest: no jump the
     * moment it's plugged in. */
    status[0] = (uint8_t)(buttons >> 8);
    status[1] = (uint8_t)buttons;
    if (p->has_origin) {
        status[2] = (uint8_t)gcad_relative(a[0], p->origin[0]);
        status[3] = (uint8_t)gcad_relative(a[1], p->origin[1]);
        status[4] = (uint8_t)gcad_relative(a[2], p->origin[2]);
        status[5] = (uint8_t)gcad_relative(a[3], p->origin[3]);
        status[6] = a[4] > p->origin[4] ? (uint8_t)(a[4] - p->origin[4]) : 0;
        status[7] = a[5] > p->origin[5] ? (uint8_t)(a[5] - p->origin[5]) : 0;
    }
    return RTNATIVE_PRESENT | (moved ? RTNATIVE_MOVED : 0);
}

int rtnative_ask(struct rtnative* n, uint32_t i, uint32_t now, uint32_t ticks_per_ms) {
    if ((n->high[i] & RTNATIVE_ALWAYS) && !(n->high[i] & RTNATIVE_ERRSTAT)) return 1;
    /* The wait starts only from a probe that was answered "no controller"
     * (rtnative_take): one the serial interface was too busy to send is
     * tried again at the next read. */
    return n->probe_at[i] == 0 || rt_elapsed(now, n->probe_at[i]) >= RTNATIVE_PROBE_MS * ticks_per_ms;
}

void rtnative_take(struct rtnative* n, uint32_t i, int result, uint32_t high, uint32_t low, uint32_t now) {
    if (result == RTNATIVE_ANSWERED) {
        n->high[i] = high;
        n->low[i] = low;
    } else if (result == RTNATIVE_NO_ANSWER) {
        n->high[i] = RTNATIVE_ERRSTAT;
        n->low[i] = 0;
        n->probe_at[i] = now | 1u;
    }
}

uint32_t rtnative_command(const struct rtnative* n, uint32_t i) {
    const int on = i < RTNATIVE_PORTS && ((n->motor >> i) & 1u);
    return RTNATIVE_READ_COMMAND | (on ? RTNATIVE_MOTOR_ON : 0u);
}
