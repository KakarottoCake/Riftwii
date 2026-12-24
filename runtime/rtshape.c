/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Samples as the Wii controller the game expects (rtshape.h). */
#ifndef RT_PAD_STANDIN
#define RT_PAD_STANDIN
#endif
#include "rtshape.h"

#include "rtgcad.h"
#include "rthome.h"

/* Ticks since a time noted with its low bit set (so 0 can mean "none"). */
static uint32_t rtshape_elapsed(uint32_t now, uint32_t noted) { return now - (noted & ~1u); }

/* A Wii Remote + Nunchuk's buttons in KPADStatus.hold. */
#define RTSHAPE_WR_LEFT 0x0001u
#define RTSHAPE_WR_RIGHT 0x0002u
#define RTSHAPE_WR_DOWN 0x0004u
#define RTSHAPE_WR_UP 0x0008u
#define RTSHAPE_WR_PLUS 0x0010u
#define RTSHAPE_WR_2 0x0100u
#define RTSHAPE_WR_1 0x0200u
#define RTSHAPE_WR_B 0x0400u
#define RTSHAPE_WR_A 0x0800u
#define RTSHAPE_WR_MINUS 0x1000u
#define RTSHAPE_NC_Z 0x2000u
#define RTSHAPE_WR_HOME 0x8000u
#define RTSHAPE_NC_C 0x4000u
/* Of 255: an analog L or R pushed about a fifth of the way counts as
 * pressed. A GameCube controller's trigger, measured from where it rests,
 * stops well short of 255 fully down (the click is at the bottom), so the
 * third of 255 this was took about half its travel ("I have to press it
 * halfway"). A USB pad's triggers and a Classic Controller's (rtsrc.c)
 * reach 255; for them it's a fifth. A finger resting on a trigger stays
 * under it. */
#define RTSHAPE_TRIGGER_ON 48u
#define RTSHAPE_STICK_PRESS 128  /* of RTHOME_AXIS_FULL: the control stick past half way is the D-pad */

/* A sample's GameCube buttons as the player's own: while a USB pad's HOME
 * is held with the whole combo, none of the combo's. (An Xbox 360 pad's
 * Guide also holds the combo in the GameCube status, for the way back and
 * the GameCube games; in a Wii controller's shape it is HOME alone. A
 * Switch Pro's HOME adds no combo, so its + held with HOME stays +,
 * in either shape.) */
static uint32_t rtshape_held(const struct rtsrc_sample* p) {
    return (p->extra & GCAD_EXTRA_HOME) && (p->buttons & RTSRC_COMBO) == RTSRC_COMBO ? p->buttons & ~RTSRC_COMBO
                                                                                     : p->buttons;
}

/* A USB pad's buttons beyond a GameCube controller's (rtsrc_sample.extra)
 * by name and position, as a Wii U Pro Controller's: with its shoulders
 * known, L, R, ZL and ZR are its own and the GameCube L, R and Z left out;
 * - and HOME either way. */
static uint32_t rtshape_classic_extras(uint32_t e) {
    uint32_t c = 0;
    if (e & GCAD_EXTRA_L) c |= RTHOME_CL_L;
    if (e & GCAD_EXTRA_R) c |= RTHOME_CL_R;
    if (e & GCAD_EXTRA_ZL) c |= RTHOME_CL_ZL;
    if (e & GCAD_EXTRA_ZR) c |= RTHOME_CL_ZR;
    if (e & GCAD_EXTRA_MINUS) c |= RTHOME_CL_MINUS;
    if (e & GCAD_EXTRA_HOME) c |= RTHOME_CL_HOME;
    return c;
}

/* The GameCube shoulders a USB pad's own stand for (L, R and Z: its ZL, ZR
 * and R) where its four are known, left out of the GameCube buttons read. */
static uint32_t rtshape_usb_shoulders(const struct rtsrc_sample* p) {
    return p->extra & GCAD_EXTRA_SHOULDERS ? RTSRC_L | RTSRC_R | RTSRC_Z : 0u;
}

uint32_t rtshape_classic_buttons(const struct rtsrc_sample* p) {
    return rthome_map_classic(rtshape_held(p) & ~rtshape_usb_shoulders(p), RTHOME_CL_PLUS) |
           rtshape_classic_extras(p->extra);
}

/* The Wii Remote forms: a USB pad's - and HOME as the Wii Remote's own. */
static uint32_t rtshape_remote_extras(const struct rtsrc_sample* p) {
    return (p->extra & GCAD_EXTRA_MINUS ? RTSHAPE_WR_MINUS : 0u) | (p->extra & GCAD_EXTRA_HOME ? RTSHAPE_WR_HOME : 0u);
}

uint32_t rtshape_nunchuk_buttons(const struct rtsrc_sample* p) {
    uint32_t b = rtshape_held(p), h = 0;
    if (p->trigger[0] >= RTSHAPE_TRIGGER_ON) b |= RTSRC_L;
    if (p->trigger[1] >= RTSHAPE_TRIGGER_ON) b |= RTSRC_R;
    if (b & RTSRC_A) h |= RTSHAPE_WR_A;
    if (b & RTSRC_B) h |= RTSHAPE_WR_B;
    if (b & RTSRC_Y) h |= RTSHAPE_WR_2;
    if (b & RTSRC_Z) h |= RTSHAPE_WR_MINUS;
    if (b & RTSRC_START) h |= RTSHAPE_WR_PLUS;
    if (b & RTSRC_L) h |= RTSHAPE_NC_Z;
    if (b & RTSRC_R) h |= RTSHAPE_NC_C;
    if (b & RTSRC_LEFT) h |= RTSHAPE_WR_LEFT;
    if (b & RTSRC_RIGHT) h |= RTSHAPE_WR_RIGHT;
    if (b & RTSRC_UP) h |= RTSHAPE_WR_UP;
    if (b & RTSRC_DOWN) h |= RTSHAPE_WR_DOWN;
    return h | rtshape_remote_extras(p);
}

uint32_t rtshape_pointing_buttons(const struct rtsrc_sample* p) {
    const uint32_t b = rtshape_held(p);
    uint32_t h = 0;
    if (b & RTSRC_A) h |= RTSHAPE_WR_A;
    if (b & RTSRC_B) h |= RTSHAPE_WR_B;
    if (b & RTSRC_X) h |= RTSHAPE_WR_1;
    if (b & RTSRC_Y) h |= RTSHAPE_WR_2;
    if (b & RTSRC_Z) h |= RTSHAPE_WR_MINUS;
    if (b & RTSRC_START) h |= RTSHAPE_WR_PLUS;
    if (b & RTSRC_LEFT) h |= RTSHAPE_WR_LEFT;
    if (b & RTSRC_RIGHT) h |= RTSHAPE_WR_RIGHT;
    if (b & RTSRC_UP) h |= RTSHAPE_WR_UP;
    if (b & RTSRC_DOWN) h |= RTSHAPE_WR_DOWN;
    return h | rtshape_remote_extras(p);
}

uint32_t rtshape_sideways_buttons(const struct rtsrc_sample* p) {
    uint32_t b = rtshape_held(p), h = 0;
    if (p->axes[0] <= -RTSHAPE_STICK_PRESS) b |= RTSRC_LEFT;
    if (p->axes[0] >= RTSHAPE_STICK_PRESS) b |= RTSRC_RIGHT;
    if (p->axes[1] >= RTSHAPE_STICK_PRESS) b |= RTSRC_UP;
    if (p->axes[1] <= -RTSHAPE_STICK_PRESS) b |= RTSRC_DOWN;
    if (b & RTSRC_A) h |= RTSHAPE_WR_2;
    if (b & RTSRC_B) h |= RTSHAPE_WR_1;
    if (b & RTSRC_X) h |= RTSHAPE_WR_A;
    if (b & RTSRC_Y) h |= RTSHAPE_WR_B;
    if (b & RTSRC_Z) h |= RTSHAPE_WR_MINUS;
    if (b & RTSRC_START) h |= RTSHAPE_WR_PLUS;
    /* Held sideways, D-pad on the left: the remote's Up points left. */
    if (b & RTSRC_LEFT) h |= RTSHAPE_WR_UP;
    if (b & RTSRC_RIGHT) h |= RTSHAPE_WR_DOWN;
    if (b & RTSRC_UP) h |= RTSHAPE_WR_RIGHT;
    if (b & RTSRC_DOWN) h |= RTSHAPE_WR_LEFT;
    return h | rtshape_remote_extras(p);
}

#ifndef RT_PAD_FORM_GAMECUBE
/* A game's own layout and its contexts, left out of the GameCube controller
 * choice's builds (that choice never has a layout). */

/* The GameCube buttons a layout reads from a sample, in its button word:
 * the buttons, with what this form's built-in layout counts too (the analog
 * L and R pulled past a third with a Nunchuk; held sideways, the control
 * stick past half way as the D-pad and the analog R; pointing, the analog
 * R), so a layout that names nothing presses what the built-in one does. */
static uint32_t rtshape_layout_word(const struct rtsrc_sample* p) {
    /* The player's own buttons (rtshape_held): an Xbox 360 pad's Guide holds
     * the whole combo in the GameCube status, which a layout must not read
     * as L, R, Z and Start pressed (CodeRabbit CLI). */
    uint32_t b = rtshape_held(p);
#if defined(RT_PAD_FORM_NUNCHUK)
    if (p->trigger[0] >= RTSHAPE_TRIGGER_ON) b |= RTSRC_L;
    if (p->trigger[1] >= RTSHAPE_TRIGGER_ON) b |= RTSRC_R;
#elif defined(RT_PAD_FORM_SIDEWAYS)
    if (p->axes[0] <= -RTSHAPE_STICK_PRESS) b |= RTSRC_LEFT;
    if (p->axes[0] >= RTSHAPE_STICK_PRESS) b |= RTSRC_RIGHT;
    if (p->axes[1] >= RTSHAPE_STICK_PRESS) b |= RTSRC_UP;
    if (p->axes[1] <= -RTSHAPE_STICK_PRESS) b |= RTSRC_DOWN;
    if (p->trigger[1] >= RTSHAPE_TRIGGER_ON) b |= RTSRC_R;
#elif defined(RT_PAD_FORM_POINTING)
    if (p->trigger[1] >= RTSHAPE_TRIGGER_ON) b |= RTSRC_R;
#endif
    return b;
}

/* The table that plays on `port`: the plain layout's, or its context's
 * (rtshape_pick). */
/* The context that plays on `port`, 0 for the plain layout. */
static const struct rtshape_context* rtshape_playing(const struct rtshape* sh, uint32_t port) {
    const uint32_t a = port < RTSHAPE_PORTS ? sh->active[port] : 0u;
    return a != 0 && sh->context != 0 && a <= sh->contexts && a <= RTSHAPE_CONTEXTS ? &sh->context[a - 1] : 0;
}

static const uint32_t* rtshape_table(const struct rtshape* sh, uint32_t port) {
    const struct rtshape_context* c = rtshape_playing(sh, port);
    return c != 0 ? c->layout : sh->layout;
}

static uint32_t rtshape_table_sticks(const struct rtshape* sh, uint32_t port) {
    const struct rtshape_context* c = rtshape_playing(sh, port);
    return c != 0 ? c->sticks : sh->layout_sticks;
}

/* What the game's layout presses on `port` for sample `p`: each held
 * button's Wii buttons (but those in `skip`), with RTSHAPE_LAYOUT_SHAKE
 * where one shakes. */
static uint32_t rtshape_layout_map(const struct rtshape* sh, uint32_t port, const struct rtsrc_sample* p,
                                   uint32_t skip) {
    const uint32_t* table = rtshape_table(sh, port);
    const uint32_t b = rtshape_layout_word(p) & ~skip;
    uint32_t h = 0, k;
    for (k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k)
        if ((b >> k) & 1u) h |= table[k];
    return h;
}

/* Whether `bytes` bytes at `address` lie in the game's memory as it sees it
 * (cached MEM1 or MEM2). */
static int rtshape_in_memory(uint32_t address, uint32_t bytes) {
    const uint32_t end = address + bytes;
    if (end <= address) return 0;
    return (address >= 0x80000000u && end <= 0x81800000u) || (address >= 0x90000000u && end <= 0x94000000u);
}

#ifdef RT_TARGET_PPC
/* `bytes` bytes at `address` in the game's memory (rtshape_in_memory,
 * aligned to their size), into `*out`; 0 for one outside. */
static int rtshape_peek(uint32_t address, uint32_t bytes, uint32_t* out) {
    if (!rtshape_in_memory(address, bytes) || (address & (bytes - 1u)) != 0) return 0;
    if (bytes == 1) *out = *(const volatile uint8_t*)(uintptr_t)address;
    else if (bytes == 2) *out = *(const volatile uint16_t*)(uintptr_t)address;
    else *out = *(const volatile uint32_t*)(uintptr_t)address;
    return 1;
}
#else
const uint8_t* rtshape_test_memory;
uint32_t rtshape_test_memory_at;
uint32_t rtshape_test_memory_bytes;

static int rtshape_peek(uint32_t address, uint32_t bytes, uint32_t* out) {
    uint32_t k, v = 0;
    if (!rtshape_in_memory(address, bytes)) return 0;
    if (rtshape_test_memory == 0 || address < rtshape_test_memory_at || (address & (bytes - 1u)) != 0 ||
        address - rtshape_test_memory_at > rtshape_test_memory_bytes ||
        rtshape_test_memory_bytes - (address - rtshape_test_memory_at) < bytes)
        return 0;
    for (k = 0; k < bytes; ++k) v = (v << 8) | rtshape_test_memory[address - rtshape_test_memory_at + k];
    *out = v;
    return 1;
}
#endif

/* Whether context `c`'s condition holds for sample `raw` (the controller's
 * own, before any stick swap). */
static int rtshape_holds(const struct rtshape_context* c, const struct rtsrc_sample* raw) {
    const uint32_t kind = c->when & RTSHAPE_WHEN_KIND;
    uint32_t v = 0, address = c->address;
    if (kind == RTSHAPE_WHEN_HELD) {
        /* The player's own buttons, as the layout reads them (rtshape_held:
         * an Xbox 360 pad's Guide holds no context; CodeRabbit CLI). */
        uint32_t b = rtshape_held(raw);
        if (raw->trigger[0] >= RTSHAPE_TRIGGER_ON) b |= RTSRC_L;
        if (raw->trigger[1] >= RTSHAPE_TRIGGER_ON) b |= RTSRC_R;
        if (raw->axes[0] <= -RTSHAPE_STICK_PRESS) b |= RTSHAPE_HELD_STICK_LEFT;
        if (raw->axes[0] >= RTSHAPE_STICK_PRESS) b |= RTSHAPE_HELD_STICK_RIGHT;
        if (raw->axes[1] >= RTSHAPE_STICK_PRESS) b |= RTSHAPE_HELD_STICK_UP;
        if (raw->axes[1] <= -RTSHAPE_STICK_PRESS) b |= RTSHAPE_HELD_STICK_DOWN;
        return (b & c->value) != 0;
    }
    if (kind != RTSHAPE_WHEN_EQUAL && kind != RTSHAPE_WHEN_NOT_EQUAL && kind != RTSHAPE_WHEN_ANY_BITS) return 0;
    if (c->bytes != 1 && c->bytes != 2 && c->bytes != 4) return 0;
    if (c->when & RTSHAPE_WHEN_POINTER) {
        uint32_t pointer = 0;
        /* A pointer of 0 (the game hasn't made the thing yet) or one outside
         * memory: no match, even where the offset would carry it back in
         * (0x7FFFFFFC + 4); nor where adding the offset wraps (CodeRabbit CLI). */
        if (!rtshape_peek(address, 4, &pointer) || !rtshape_in_memory(pointer, 1u)) return 0;
        if (pointer + c->offset < pointer) return 0;
        address = pointer + c->offset;
    }
    if (!rtshape_peek(address, c->bytes, &v)) return 0;
    if (kind == RTSHAPE_WHEN_EQUAL) return v == c->value;
    if (kind == RTSHAPE_WHEN_NOT_EQUAL) return v != c->value;
    return (v & c->value) != 0;
}

void rtshape_pick(struct rtshape* sh, uint32_t port, const struct rtsrc_sample* raw) {
    uint32_t i, n = sh->contexts < RTSHAPE_CONTEXTS ? sh->contexts : RTSHAPE_CONTEXTS;
    if (port >= RTSHAPE_PORTS) return;
    sh->active[port] = 0;
    if (!sh->layout_on || sh->context == 0) return;
    for (i = 0; i < n; ++i) {
        if (rtshape_holds(&sh->context[i], raw)) {
            sh->active[port] = i + 1u;
            return;
        }
    }
}
#else
void rtshape_pick(struct rtshape* sh, uint32_t port, const struct rtsrc_sample* raw) {
    (void)raw;
    if (port < RTSHAPE_PORTS) sh->active[port] = 0;
}
#endif

uint32_t rtshape_buttons(const struct rtshape* sh, uint32_t port, const struct rtsrc_sample* p) {
#ifdef RT_PAD_FORM_GAMECUBE
    (void)sh;
    (void)port;
#else
    if (sh->layout_on) {
        /* A layout names GameCube buttons only: a USB pad's - and HOME,
         * which a GameCube controller hasn't got, stay its own, so the
         * HOME Menu still opens with a layout on (CodeRabbit CLI). */
#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
        return (rtshape_layout_map(sh, port, p, 0) & ~(RTSHAPE_LAYOUT_SHAKE | RTSHAPE_LAYOUT_GESTURE)) |
               rtshape_remote_extras(p);
#else
        /* Its four shoulders, where known, stay its own too, as in the
         * built-in layout (rtshape_classic_buttons): the GameCube has three,
         * and its top L none at all, which a layout lost (CodeRabbit CLI). */
        const uint32_t mapped = rtshape_layout_map(sh, port, p, rtshape_usb_shoulders(p));
        return (mapped & ~(RTSHAPE_LAYOUT_SHAKE | RTSHAPE_LAYOUT_GESTURE)) | rtshape_classic_extras(p->extra);
#endif
    }
#endif
#if defined(RT_PAD_FORM_NUNCHUK)
    return rtshape_nunchuk_buttons(p);
#elif defined(RT_PAD_FORM_SIDEWAYS)
    return rtshape_sideways_buttons(p);
#elif defined(RT_PAD_FORM_POINTING)
    return rtshape_pointing_buttons(p);
#else
    return rtshape_classic_buttons(p);
#endif
}

void rtshape_layout_sticks(const struct rtshape* sh, uint32_t port, struct rtsrc_sample* p) {
#ifdef RT_PAD_FORM_GAMECUBE
    (void)sh;
    (void)port;
    (void)p;
#else
    uint32_t k;
    if (!sh->layout_on || !(rtshape_table_sticks(sh, port) & RTSHAPE_STICKS_SWAP)) return;
    for (k = 0; k < 2; ++k) {
        const int32_t a = p->axes[k];
        p->axes[k] = p->axes[k + 2];
        p->axes[k + 2] = a;
    }
#endif
}

#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
/* Whether sample `p` holds the shake: the game's layout's shake buttons, or
 * the form's built-in one (X with a Nunchuk; R, also from its analog
 * trigger, sideways and pointing). */
static uint32_t rtshape_shaking(const struct rtshape* sh, uint32_t port, const struct rtsrc_sample* p) {
    if (sh->layout_on) return (rtshape_layout_map(sh, port, p, 0) & RTSHAPE_LAYOUT_SHAKE) != 0;
#if defined(RT_PAD_FORM_NUNCHUK)
    return (p->buttons & RTSRC_X) != 0;
#else
    return (p->buttons & RTSRC_R) || p->trigger[1] >= RTSHAPE_TRIGGER_ON;
#endif
}

/* A burst begins on slot `i` at `now`: from the swing's first count (its
 * count restarts even where no sample saw the rest, CodeRabbit CLI), the
 * other way round from the last. */
static void rtshape_burst_begin(struct rtshape* sh, uint32_t i, uint32_t now) {
    const uint32_t bit = 1u << i;
    sh->burst_from[i] = now | 1u;
    sh->burst_up &= ~bit;
    sh->burst_again &= ~bit;
    sh->shake_sign ^= bit;
    sh->shake[i] = 0;
    sh->shake_from[i] = 0;
}

/* Whether the shake plays at `now` on slot `i` with its button `held`:
 * the held wave as it is, or, with a layout's burst (shake_burst), a burst
 * of that many frames per press that plays out even after a quick tap and,
 * held, comes again after RTSHAPE_BURST_REST_FRAMES frames' rest, each one
 * starting the other way round (shake_sign). A button let go during a burst
 * (burst_up) and pressed again is a new press: its burst begins as soon as
 * the last one ends, with no rest, even where it was let go again before
 * then (burst_again: a second tap inside the first's burst; CodeRabbit CLI).
 * At most that one press waits: more taps inside the same burst add nothing,
 * so mashing the button never queues a chain of shakes (GitHub CodeRabbit on
 * fork #30 asked about a third; one shake per move is what the burst is for). */
static uint32_t rtshape_burst(struct rtshape* sh, uint32_t i, uint32_t held, uint32_t now) {
    const uint32_t bit = 1u << i;
    uint32_t length, rest, since;
    if (sh->shake_burst == 0) return held;
    length = sh->shake_burst * RTSHAPE_TICKS_PER_FRAME;
    rest = RTSHAPE_BURST_REST_FRAMES * RTSHAPE_TICKS_PER_FRAME;
    if (sh->burst_from[i] == 0) {
        if (!held) return 0;
        rtshape_burst_begin(sh, i, now);  /* a press: a burst begins */
        return 1;
    }
    if (!held) sh->burst_up |= bit;
    else if (sh->burst_up & bit) sh->burst_again |= bit;
    since = rtshape_elapsed(now, sh->burst_from[i]);
    if (since < length) return 1;
    if (!held && !(sh->burst_again & bit)) {
        sh->burst_from[i] = 0;  /* let go after the burst: the next press starts one at once */
        sh->burst_up &= ~bit;
        return 0;
    }
    if (!(sh->burst_again & bit) && !(sh->burst_up & bit) && since < length + rest) return 0;
    rtshape_burst_begin(sh, i, now);  /* pressed again, or still held after the rest: the next burst */
    /* A waiting tap's burst begins with the button up already: a press
     * during it waits in its turn (GitHub CodeRabbit on fork #30). */
    if (!held) sh->burst_up |= bit;
    return 1;
}

/* The shake's count at a sample: by time (every shake_flip ticks a step),
 * else by samples; shake_jump notes a step until a read (rtshape_nunchuk,
 * rtshape_sideways) takes it, so samples between two reads can't lose it
 * (CodeRabbit CLI, #610). */
static void rtshape_count_shake(struct rtshape* sh, uint32_t i, uint32_t held, uint32_t now) {
    const uint32_t bit = 1u << i;
    const uint32_t shaking = rtshape_burst(sh, i, held, now);
    uint32_t quarter;
    if (!shaking) {
        /* A step no read has taken yet stays (shake_jump): the next read
         * still gets its jump in speed (CodeRabbit, fork #23). */
        sh->shake[i] = 0;
        sh->shake_from[i] = 0;
        return;
    }
    if (sh->shake_flip == 0) {
        /* Every count is a step a read takes, the first too: a press of one
         * sample let go before a read still gives that read its speed
         * (CodeRabbit CLI, #610). */
        ++sh->shake[i];
        sh->shake_jump |= bit;
        return;
    }
    if (sh->shake_from[i] == 0) sh->shake_from[i] = now | 1u;
    /* RTSHAPE_SHAKE_FLIP counts a shake_flip, so the swing moves between
     * flips too (rtshape.h), never 0 while held. */
    quarter = sh->shake_flip / RTSHAPE_SHAKE_FLIP;
    if (quarter == 0) quarter = 1;
    {
        const uint32_t count = rtshape_elapsed(now, sh->shake_from[i]) / quarter + 1u;
        if (count != sh->shake[i]) sh->shake_jump |= bit;
        sh->shake[i] = count;
    }
}
#endif

#ifdef RT_PAD_FORM_POINTING
/* The pointing form's motion, once a sample: R (or its analog trigger)
 * shakes it; while the game has the camera on, the control stick moves the
 * pointer by time, not by sample (a game's reads take one to three samples
 * a frame: Battle Revolution about one, Wii Sports two or more),
 * RTSHAPE_POINTER_STEP a frame at full push, counted from when the camera
 * came on, a gap counting for at most RTSHAPE_POINTER_GAP_FRAMES frames;
 * with the camera off the stick does nothing. */
static void rtshape_pointing_step(struct rtshape* sh, uint32_t i, const struct rtsrc_sample* s, uint32_t now) {
    const uint32_t gap = RTSHAPE_POINTER_GAP_FRAMES * RTSHAPE_TICKS_PER_FRAME;
    const int32_t whole_step = RTHOME_AXIS_FULL * 16;  /* a full push for a frame, in the sums below */
    uint32_t dt, at;
    int32_t k, sixteenths;
    rtshape_count_shake(sh, i, rtshape_shaking(sh, i, s), now);
    if (!((sh->camera >> i) & 1u)) {
        /* Camera off: nothing counts until it's on again. */
        sh->pointer_at[i] = 0;
        sh->pointer_rest[i][0] = sh->pointer_rest[i][1] = 0;
        return;
    }
    at = sh->pointer_at[i];
    if (at == 0) {
        /* The first sample since the camera came on (or since plugged in):
         * a frame's worth, never the time before. */
        dt = RTSHAPE_TICKS_PER_FRAME;
        at = now - dt;
    } else {
        dt = rtshape_elapsed(now, at);
        if (dt > gap) {
            dt = gap;
            at = now - gap;
        }
    }
    sixteenths = (int32_t)(dt * 16u / RTSHAPE_TICKS_PER_FRAME);  /* in whole sixteenths of a frame */
    /* What wasn't a whole sixteenth stays to be counted at the next sample. */
    sh->pointer_at[i] = (at + (uint32_t)sixteenths * RTSHAPE_TICKS_PER_FRAME / 16u) | 1u;
    for (k = 0; k < 2; ++k) {
        /* Up on the stick is up on the screen (KPAD's y grows downward). */
        const int32_t push = (k == 0 ? s->axes[0] : -s->axes[1]) * RTSHAPE_POINTER_STEP * sixteenths +
                             sh->pointer_rest[i][k];
        const int32_t step = push / whole_step;
        int32_t p = sh->pointer[i][k] + step;
        sh->pointer_rest[i][k] = push - step * whole_step;
        if (p > RTSHAPE_POINTER_EDGE) p = RTSHAPE_POINTER_EDGE;
        if (p < -RTSHAPE_POINTER_EDGE) p = -RTSHAPE_POINTER_EDGE;
        sh->pointer[i][k] = p;
    }
}
#endif

#ifdef RT_PAD_FORM_SIDEWAYS
/* The sideways form's pointer switch: L (its click, or the analog trigger
 * pushed about a fifth of the way) tapped alone turns it on or off as it
 * is let go. Anything else pressed while L is down (the GameCube combo: L,
 * R, Z and Start) leaves it as it was. */
static int rtshape_l_down(const struct rtsrc_sample* s) {
    return (s->buttons & RTSRC_L) || s->trigger[0] >= RTSHAPE_TRIGGER_ON;
}

static void rtshape_pointer_switch(struct rtshape* sh, uint32_t i, const struct rtsrc_sample* s) {
    const uint32_t bit = 1u << i;
    const int l = rtshape_l_down(s);
    const int other = (s->buttons & ~RTSRC_L) != 0 || s->trigger[1] >= RTSHAPE_TRIGGER_ON;
    if (l) {
        if (!(sh->pointer_l & bit)) {
            sh->pointer_l |= bit;
            sh->pointer_l_spoiled &= ~bit;
        }
        if (other) sh->pointer_l_spoiled |= bit;
        return;
    }
    if (sh->pointer_l & bit) {
        sh->pointer_l &= ~bit;
        if (!(sh->pointer_l_spoiled & bit) && !other) sh->pointer_on ^= bit;
    }
}
#endif

/* The gesture player (part 4) is the pad builds' last droppable segment
 * (.seg.gesture, runtime/pad/pad.ld): a launch whose layout names no gesture
 * leaves it out of the copy the game gets (padhook.cpp's segments_to_drop),
 * which saves its 1.5 to 1.6 KB in every other launch of a Wii Remote form.
 * Its three entries, rtshape_gesture_step, rtshape_gesture_motion and
 * rtshape_gesture_at, are called only where the loader gave the stand-in
 * gestures (rtshape.gesture not 0, which it does only with the segment
 * kept): tools/pad_segments.py allows those calls into the segment and no
 * others. Everything else here is called only from them. */
#ifdef RT_TARGET_PPC
#define RTSHAPE_GESTURE_CODE __attribute__((section(".seg.gesture")))
#define RTSHAPE_GESTURE_ENTRY __attribute__((noinline, section(".seg.gesture")))
#else
#define RTSHAPE_GESTURE_CODE
#define RTSHAPE_GESTURE_ENTRY
#endif

/* Gesture `n` (its number + 1) on slot `i`: its table, 0 for none usable. */
RTSHAPE_GESTURE_CODE static const struct rtshape_gesture* rtshape_gesture_numbered(const struct rtshape* sh, uint32_t n) {
    if (n == 0 || sh->gesture == 0 || n > sh->gestures || n > RTSHAPE_GESTURES) return 0;
    return sh->gesture[n - 1u].moments != 0 && sh->gesture[n - 1u].ticks != 0 ? &sh->gesture[n - 1u] : 0;
}

#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
/* The gesture playing on slot `i` becomes the one before (it ended, or a
 * new press cut it short), with its start and rounds, for raw samples from
 * before then (a cut-short one's later rounds are never read: samples from
 * the new press on get the new one). */
RTSHAPE_GESTURE_CODE static void rtshape_gesture_keep(struct rtshape* sh, uint32_t i) {
    sh->gesture_ended[i] = sh->gesture_play[i];
    sh->gesture_ended_from[i] = sh->gesture_from[i];
    sh->gesture_ended_rounds[i] = sh->gesture_rounds[i];
}

/* The one before goes RTSHAPE_GESTURE_KEPT_FRAMES after its end (an old
 * start would read as recent once the time base wraps). */
RTSHAPE_GESTURE_CODE static void rtshape_gesture_forget(struct rtshape* sh, uint32_t i, uint32_t now) {
    const struct rtshape_gesture* g = rtshape_gesture_numbered(sh, sh->gesture_ended[i]);
    if (sh->gesture_ended[i] == 0) return;
    if (g == 0 || rtshape_elapsed(now, sh->gesture_ended_from[i]) >=
                      RTSHAPE_GESTURE_KEPT_FRAMES * RTSHAPE_TICKS_PER_FRAME + sh->gesture_ended_rounds[i] * g->moments * g->ticks)
        sh->gesture_ended[i] = 0;
}

/* The gestures, once a sample (part 4): a GameCube button newly pressed
 * whose word in the layout playing names a gesture starts it from its
 * first moment (the last such button, where several are pressed at once);
 * a playing one moves on by time, and at its end stops, or starts again
 * while a button naming it is held where it loops. */
RTSHAPE_GESTURE_ENTRY static void rtshape_gesture_step(struct rtshape* sh, uint32_t i, uint32_t word, uint32_t now) {
    const uint32_t pressed = word & ~sh->gesture_down[i];
    const uint32_t* table;
    const struct rtshape_gesture* g;
    uint32_t k, n, start = 0, held = 0, since, moment, duration, keep;
    sh->gesture_down[i] = word;
    if (!sh->layout_on || sh->gesture == 0) return;
    table = rtshape_table(sh, i);
    for (k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k) {
        n = (table[k] & RTSHAPE_LAYOUT_GESTURE) >> RTSHAPE_LAYOUT_GESTURE_SHIFT;
        if (rtshape_gesture_numbered(sh, n) == 0) continue;
        if ((pressed >> k) & 1u) start = n;
        if (((word >> k) & 1u) && n == sh->gesture_play[i]) held = 1;
    }
    if (start != 0) {
        /* The one playing, cut short, stays for raw samples from before now
         * (CodeRabbit CLI); else the one that ended keeps its place. */
        if (sh->gesture_play[i] != 0) rtshape_gesture_keep(sh, i);
        sh->gesture_play[i] = start;
        sh->gesture_from[i] = now | 1u;
        sh->gesture_rounds[i] = 1;
        sh->gesture_at[i] = 0;
        return;
    }
    /* The one that ended stays for raw samples from before its end, a few
     * frames, then goes (an old start would read as recent once the time
     * base wraps). */
    rtshape_gesture_forget(sh, i, now);
    if (sh->gesture_play[i] == 0) return;
    g = &sh->gesture[sh->gesture_play[i] - 1u];
    duration = g->moments * g->ticks;
    since = rtshape_elapsed(now, sh->gesture_from[i]);
    /* A looping one held at the end of its rounds: another round. */
    if ((g->flags & RTSHAPE_GESTURE_LOOP) && held && since >= sh->gesture_rounds[i] * duration)
        sh->gesture_rounds[i] = since / duration + 1u;
    if (since >= sh->gesture_rounds[i] * duration) {
        rtshape_gesture_keep(sh, i);
        sh->gesture_play[i] = 0;
        return;
    }
    /* A long loop: its start moves on by whole rounds, keeping enough of
     * them for the raw samples' past (RTSHAPE_GESTURE_KEPT_FRAMES; one
     * round of a short gesture can be shorter than that, CodeRabbit CLI),
     * so the time base's wrap (about 70 s) never reaches it. */
    keep = (RTSHAPE_GESTURE_KEPT_FRAMES * RTSHAPE_TICKS_PER_FRAME) / duration + 2u;
    if (since >= RTSHAPE_GESTURE_REBASE && since / duration > keep) {
        const uint32_t whole = since / duration - keep;
        sh->gesture_from[i] = ((sh->gesture_from[i] & ~1u) + whole * duration) | 1u;
        sh->gesture_rounds[i] -= whole;
        since -= whole * duration;
    }
    moment = (since % duration) / g->ticks;
    sh->gesture_at[i] = moment;
}
#endif

void rtshape_step(struct rtshape* sh, uint32_t i, const struct rtsrc_sample* s, uint32_t now) {
#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
    /* Only with gestures: the gesture player's segment is left out of every
     * other launch (rtshape_gesture_numbered). */
    if (i < RTSHAPE_PORTS && sh->gesture != 0) rtshape_gesture_step(sh, i, rtshape_layout_word(s), now);
#endif
#if defined(RT_PAD_FORM_POINTING)
    if (i < RTSHAPE_PORTS) rtshape_pointing_step(sh, i, s, now);
#elif defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS)
    /* The pointer's stick: the C-stick (axes 2 and 3), or the control stick
     * (0 and 1) while the game's HOME Menu runs (rtshape.menu). */
    const int32_t* aim = s->axes + (sh->menu ? 0 : 2);
    int32_t k;
    uint32_t shaking;
    if (i >= RTSHAPE_PORTS) return;
    shaking = rtshape_shaking(sh, i, s);
#ifdef RT_PAD_FORM_SIDEWAYS
    rtshape_count_shake(sh, i, shaking, now);
    if (!((sh->camera >> i) & 1u)) {
        /* Camera off: L's tap counts for nothing (no half-pressed switch
         * waits for the camera; an L still down when it comes back on
         * counts only once let go and pressed again, CodeRabbit on #651),
         * and an old C-stick move's mark still expires, so it can't read as
         * recent once the time base wraps and show the pointer when the
         * camera comes back on (CodeRabbit CLI). */
        if (rtshape_l_down(s)) {
            sh->pointer_l |= 1u << i;
            sh->pointer_l_spoiled |= 1u << i;
        } else {
            sh->pointer_l &= ~(1u << i);
        }
        if (sh->pointer_moved[i] != 0 && rtshape_elapsed(now, sh->pointer_moved[i]) >= sh->pointer_show)
            sh->pointer_moved[i] = 0;
        return;
    }
    rtshape_pointer_switch(sh, i, s);
#endif
    for (k = 0; k < 2; ++k) {
        /* Up on the stick is up on the screen (KPAD's y grows downward). */
        const int32_t step = (k == 0 ? aim[0] : -aim[1]) * RTSHAPE_POINTER_STEP / RTHOME_AXIS_FULL;
        int32_t p = sh->pointer[i][k] + step;
        if (p > RTSHAPE_POINTER_EDGE) p = RTSHAPE_POINTER_EDGE;
        if (p < -RTSHAPE_POINTER_EDGE) p = -RTSHAPE_POINTER_EDGE;
        sh->pointer[i][k] = p;
    }
    if (aim[0] != 0 || aim[1] != 0) {
        sh->pointer_moved[i] = now | 1u;
    } else if (sh->pointer_moved[i] != 0 && rtshape_elapsed(now, sh->pointer_moved[i]) >= sh->pointer_show) {
        /* Hidden for good until the C-stick moves again: the time base
         * wraps (about every 70 s), and an old mark would read as recent. */
        sh->pointer_moved[i] = 0;
    }
#ifndef RT_PAD_FORM_SIDEWAYS
    rtshape_count_shake(sh, i, shaking, now);
#endif
#else
    (void)sh;
    (void)i;
    (void)s;
    (void)now;
#endif
}

void rtshape_gesture_tick(struct rtshape* sh, uint32_t i, uint32_t now) {
#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
    /* The buttons as last read: nothing newly pressed. */
    if (i < RTSHAPE_PORTS && sh->gesture != 0) rtshape_gesture_step(sh, i, sh->gesture_down[i], now);
#else
    (void)sh;
    (void)i;
    (void)now;
#endif
}

void rtshape_arrived(struct rtshape* sh, uint32_t i, const struct rtsrc_sample* s) {
#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
    /* What it holds already presses no gesture (rtshape_gesture_step). */
    if (i < RTSHAPE_PORTS) sh->gesture_down[i] = rtshape_layout_word(s);
#endif
#ifdef RT_PAD_FORM_SIDEWAYS
    if (i < RTSHAPE_PORTS && rtshape_l_down(s)) {
        sh->pointer_l |= 1u << i;
        sh->pointer_l_spoiled |= 1u << i;
    }
#elif defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_POINTING)
    (void)s;
#else
    (void)sh;
    (void)i;
    (void)s;
#endif
}

void rtshape_reset(struct rtshape* sh, uint32_t i) {
    if (i < RTSHAPE_PORTS) sh->active[i] = 0;
#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
    if (i >= RTSHAPE_PORTS) return;
    sh->pointer_at[i] = 0;
    sh->pointer_rest[i][0] = sh->pointer_rest[i][1] = 0;
    sh->shake[i] = 0;
    sh->shake_from[i] = 0;
    sh->burst_from[i] = 0;
    sh->burst_up &= ~(1u << i);
    sh->burst_again &= ~(1u << i);
    sh->gesture_play[i] = 0;
    sh->gesture_from[i] = 0;
    sh->gesture_at[i] = 0;
    sh->gesture_down[i] = 0;
    sh->gesture_rounds[i] = 0;
    sh->gesture_ended[i] = 0;
    sh->gesture_ended_from[i] = 0;
    sh->gesture_ended_rounds[i] = 0;
    sh->shake_jump &= ~(1u << i);
    sh->pointer_moved[i] = 0;
    sh->pointer_on &= ~(1u << i);
    sh->pointer_l &= ~(1u << i);
    sh->pointer_l_spoiled &= ~(1u << i);
    sh->ab_down &= ~(3u << (i * 2u));
    sh->ab_menu &= ~(3u << (i * 2u));
#else
    (void)sh;
    (void)i;
#endif
}

#ifdef RT_PAD_FORM_SIDEWAYS
uint32_t rtshape_sideways_menu(struct rtshape* sh, uint32_t i, uint32_t h) {
    uint32_t k;
    if (i >= RTSHAPE_PORTS) return h;
    for (k = 0; k < 2; ++k) {
        const uint32_t game = k ? RTSHAPE_WR_1 : RTSHAPE_WR_2;  /* B, A as they play sideways */
        const uint32_t bit = 1u << (i * 2u + k);
        if (!(h & game)) {
            sh->ab_down &= ~bit;
            sh->ab_menu &= ~bit;
            continue;
        }
        if (!(sh->ab_down & bit)) {
            sh->ab_down |= bit;
            if (sh->menu) sh->ab_menu |= bit;
        }
        if (sh->ab_menu & bit) h = (h & ~game) | (k ? RTSHAPE_WR_B : RTSHAPE_WR_A);
    }
    return h;
}
#endif

void rtshape_camera(struct rtshape* sh, uint32_t port, uint32_t mode) {
    if (port >= RTSHAPE_PORTS) return;
    if (mode != 0) {
        /* Turned on: the pointing form's pointer counts its motion from
         * here, not over the time the camera was off. */
        if (!((sh->camera >> port) & 1u)) {
            sh->pointer_at[port] = 0;
            sh->pointer_rest[port][0] = sh->pointer_rest[port][1] = 0;
        }
        sh->camera |= 1u << port;
    } else {
        /* Turned off: an L hold under way counts for nothing, even if the
         * camera is back on before the next report (CodeRabbit on #651). */
        if ((sh->camera >> port) & 1u) sh->pointer_l_spoiled |= sh->pointer_l & (1u << port);
        sh->camera &= ~(1u << port);
    }
}

/* A controller held still: gravity along -Y, as KPAD reports a real one at
 * rest (both the Wii Remote's and the Nunchuk's accelerometers). */
static void rtshape_still(int32_t acc[3], int32_t* value, int32_t* speed) {
    acc[0] = 0;
    acc[1] = -RTHOME_AXIS_FULL;
    acc[2] = 0;
    *value = RTHOME_AXIS_FULL;
    *speed = 0;
}

void rtshape_rest(struct rtshape_out* out) {
    rtshape_still(out->acc, &out->acc_value, &out->acc_speed);
    rtshape_still(out->fs_acc, &out->fs_acc_value, &out->fs_acc_speed);
    out->stick[0] = out->stick[1] = 0;
    out->pointer[0] = out->pointer[1] = 0;
    out->pointer_shown = 0;
    out->vertical[0] = RTHOME_AXIS_FULL;  /* level */
    out->vertical[1] = 0;
#ifdef RT_PAD_FORM_POINTING
    out->horizon[0] = RTHOME_AXIS_FULL;  /* level */
    out->horizon[1] = 0;
    out->tilt[0] = 0;
    out->tilt[1] = -RTHOME_AXIS_FULL;
    out->tilt[2] = 0;
#endif
}

/* The speed of one ramp step at the layout's peak (shake_peak), else at
 * RTSHAPE_SHAKE_G: a step let go before a read took it gives that read the
 * same speed as the steps before it (CodeRabbit CLI). */
static int32_t rtshape_shake_speed(const struct rtshape* sh) {
    return sh->shake_peak != 0 ? RTSHAPE_SHAKE_SPEED * (int32_t)sh->shake_peak / RTSHAPE_SHAKE_G : RTSHAPE_SHAKE_SPEED;
}

/* The shake at count `shake` (1 on: rtshape_count_shake) on slot `port`:
 * the trapezoid (rtshape.h), starting on its negative top, or its positive
 * one where the slot's latest burst starts the other way (shake_sign), at
 * the layout's peak (shake_peak) or RTSHAPE_SHAKE_G; (v, v, -v) held level,
 * turned with the tilt `acc` comes in with: the shortest turn that takes
 * level gravity (-Y) onto the tilt, so tilted, the shake keeps its place
 * against up (u, the tilt's opposite), as a player's lift does. Unturned,
 * the sideways form's shake tilted right lay almost across up, and
 * Fluidity took no jump from it while tilted left it jumped (awesome,
 * console 14 Dec; Dolphin, 15 Dec). Rodrigues' turn of (1, 1, -1) about
 * Y x u, worked out once per form so each build carries only its own: the
 * sideways form tilts about X alone; the Nunchuk form never tilts. */
static void rtshape_shake(const struct rtshape* sh, uint32_t port, uint32_t shake, int32_t acc[3], int32_t* value,
                          int32_t* speed) {
    const int32_t peak = sh->shake_peak != 0 ? (int32_t)sh->shake_peak : RTSHAPE_SHAKE_G;
    const uint32_t half = RTSHAPE_SHAKE_PERIOD / 2u;
    const uint32_t t = shake % RTSHAPE_SHAKE_PERIOD;
    const uint32_t h = t % half; /* where in this half: its top, then its ramp */
    /* Rising half: the bottom held, then -5, -3, -1, 1, 3, 5 sixths;
     * falling half the same, mirrored. */
    int32_t level = h < RTSHAPE_SHAKE_TOP ? -RTSHAPE_SHAKE_RAMP : 2 * (int32_t)(h - RTSHAPE_SHAKE_TOP) - (RTSHAPE_SHAKE_RAMP - 1);
    int32_t v;
    if (t >= half) level = -level;
    if (port < RTSHAPE_PORTS && ((sh->shake_sign >> port) & 1u) && sh->shake_burst != 0) level = -level;
    v = level * peak / RTSHAPE_SHAKE_RAMP;
#if defined(RT_PAD_FORM_POINTING)
    {
        /* Over F (F + uy), with F = RTHOME_AXIS_FULL: the tilt keeps uy
         * above 0 (RTSHAPE_TILT_SIN), so it never reaches 0. With F 256 and
         * the tilt at most RTSHAPE_TILT_SIN (210), each numerator stays
         * under 327,000 times |v|, and |v| is at most 5 g (1,280): under
         * 2^31 (CodeRabbit CLI asked). */
        const int32_t ux = -acc[0], uy = -acc[1], uz = -acc[2];
        const int32_t d = RTHOME_AXIS_FULL + uy, fd = RTHOME_AXIS_FULL * d;
        acc[0] = v * (fd + ux * d + ux * (uz - ux)) / fd;
        acc[1] = v * (uy + uz - ux) / RTHOME_AXIS_FULL;
        acc[2] = v * (uz * d + uz * (uz - ux) - fd) / fd;
    }
#elif defined(RT_PAD_FORM_SIDEWAYS)
    {
        const int32_t uy = -acc[1], uz = -acc[2];
        acc[0] = v;
        acc[1] = v * (uy + uz) / RTHOME_AXIS_FULL;
        acc[2] = v * (uz - uy) / RTHOME_AXIS_FULL;
    }
#else
    acc[0] = v;
    acc[1] = v;
    acc[2] = -v;
#endif
    *value = (v < 0 ? -v : v) * RTSHAPE_SHAKE_VALUE / RTSHAPE_SHAKE_G;
    *speed = rtshape_shake_speed(sh);
}

/* The integer square root of `v` (rounded down). */
static int32_t rtshape_isqrt(int32_t v) {
    int32_t r = 0, bit = 1 << 30;
    if (v <= 0) return 0;
    while (bit > v) bit >>= 2;
    while (bit != 0) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

/* KPAD's acc_vertical from the Wii Remote's acc as it stands (the tilt, before
 * any shake): (sqrt(x^2 + y^2), -z) over acc's length, as the 2007 and later
 * KPAD works it out (Super Mario Galaxy 2's KPAD, 0x805487b0). Without it a
 * game that reads acc_vertical sees a level Wii Remote whatever the tilt
 * (New Super Mario Bros. Wii's tilting platforms; awesome, console 29 Nov).
 * The pointing form keeps the tilt too (tilt), for the raw samples' shake
 * to turn with. */
static void rtshape_vertical(struct rtshape_out* out) {
    const int32_t x = out->acc[0], y = out->acc[1], z = out->acc[2];
    const int32_t len = rtshape_isqrt(x * x + y * y + z * z);
#ifdef RT_PAD_FORM_POINTING
    out->tilt[0] = x;
    out->tilt[1] = y;
    out->tilt[2] = z;
#endif
    if (len == 0) return;
    out->vertical[0] = rtshape_isqrt(x * x + y * y) * RTHOME_AXIS_FULL / len;
    out->vertical[1] = -z * RTHOME_AXIS_FULL / len;
}

void rtshape_nunchuk(const struct rtshape* sh, uint32_t port, const struct rtsrc_sample* p, uint32_t now,
                     struct rtshape_out* out) {
    uint32_t shake;
    rtshape_rest(out);
    if (port >= RTSHAPE_PORTS) return;
    out->stick[0] = p->axes[0];
    out->stick[1] = p->axes[1];
    out->pointer[0] = sh->pointer[port][0];
    out->pointer[1] = sh->pointer[port][1];
    out->pointer_shown = ((sh->camera >> port) & 1u) ||
                         (sh->pointer_moved[port] != 0 && rtshape_elapsed(now, sh->pointer_moved[port]) < sh->pointer_show);
    shake = sh->shake[port];
    if (shake != 0) {
        /* Both hands: Donkey Kong Country Returns' Nunchuk play starts a
         * level only when the Nunchuk shakes too (Dolphin, a real Wii Remote
         * and Nunchuk shaken together). */
        rtshape_shake(sh, port, shake, out->acc, &out->acc_value, &out->acc_speed);
        rtshape_shake(sh, port, shake, out->fs_acc, &out->fs_acc_value, &out->fs_acc_speed);
    } else if ((sh->shake_jump >> port) & 1u) {
        /* The last step, let go before a read took it: both hands' speed. */
        out->acc_speed = rtshape_shake_speed(sh);
        out->fs_acc_speed = rtshape_shake_speed(sh);
    }
}

void rtshape_sideways(const struct rtshape* sh, uint32_t port, const struct rtsrc_sample* p, uint32_t now,
                      struct rtshape_out* out) {
    int32_t s;
    rtshape_rest(out);
    if (port >= RTSHAPE_PORTS) return;
    if ((sh->camera >> port) & 1u) {
        /* The camera on: the C-stick is the pointer (no tilt), seen only
         * while L's switch has it on or just after the C-stick moved it; a
         * sideways Wii Remote isn't aimed at the screen (rtshape.h). */
        out->pointer[0] = sh->pointer[port][0];
        out->pointer[1] = sh->pointer[port][1];
        out->pointer_shown =
            ((sh->pointer_on >> port) & 1u) ||
            (sh->pointer_moved[port] != 0 && rtshape_elapsed(now, sh->pointer_moved[port]) < sh->pointer_show);
    } else {
        /* Tilt: the C-stick held right steers right, gravity turning from
         * -Y towards -Z, its length staying 1 g. */
        s = -p->axes[2] * RTSHAPE_TILT_SIN / RTHOME_AXIS_FULL;
        out->acc[2] = s;
        out->acc[1] = -rtshape_isqrt(RTHOME_AXIS_FULL * RTHOME_AXIS_FULL - s * s);
        rtshape_vertical(out);
    }
    if (sh->shake[port] == 0 && ((sh->shake_jump >> port) & 1u)) out->acc_speed = rtshape_shake_speed(sh);
    if (sh->shake[port] != 0) {
        rtshape_shake(sh, port, sh->shake[port], out->acc, &out->acc_value, &out->acc_speed);
    }
}

#ifdef RT_PAD_FORM_POINTING
void rtshape_pointing(const struct rtshape* sh, uint32_t port, const struct rtsrc_sample* p, struct rtshape_out* out) {
    int32_t x, z, r2, r;
    rtshape_rest(out);
    if (port >= RTSHAPE_PORTS) return;
    if ((sh->camera >> port) & 1u) {
        out->pointer[0] = sh->pointer[port][0];
        out->pointer[1] = sh->pointer[port][1];
        out->pointer_shown = 1;
    }
    /* Tilt, any way: the C-stick right rolls it right (gravity towards +X),
     * up dips its nose (towards +Z); a diagonal goes no further than a full
     * push one way, and the length stays 1 g. */
    x = p->axes[2] * RTSHAPE_TILT_SIN / RTHOME_AXIS_FULL;
    z = p->axes[3] * RTSHAPE_TILT_SIN / RTHOME_AXIS_FULL;
    r2 = x * x + z * z;
    if (r2 > RTSHAPE_TILT_SIN * RTSHAPE_TILT_SIN) {
        /* Rounded up, so the result stays within the limit (a floor root
         * can leave it a little over; CodeRabbit, fork #23). */
        r = rtshape_isqrt(r2);
        if (r * r < r2) ++r;
        x = x * RTSHAPE_TILT_SIN / r;
        z = z * RTSHAPE_TILT_SIN / r;
        r2 = x * x + z * z;
    }
    out->acc[0] = x;
    out->acc[2] = z;
    out->acc[1] = -rtshape_isqrt(RTHOME_AXIS_FULL * RTHOME_AXIS_FULL - r2);
    rtshape_vertical(out);
    /* The roll alone (the nose's dip doesn't turn the lights' line): rolled
     * right, the line turns the same way. */
    r = rtshape_isqrt(x * x + out->acc[1] * out->acc[1]);
    out->horizon[0] = -out->acc[1] * RTHOME_AXIS_FULL / r;
    out->horizon[1] = x * RTHOME_AXIS_FULL / r;
    if (sh->shake[port] != 0)
        rtshape_shake(sh, port, sh->shake[port], out->acc, &out->acc_value, &out->acc_speed);
    else if ((sh->shake_jump >> port) & 1u)
        out->acc_speed = rtshape_shake_speed(sh);
}
#endif

int rtshape_shake_at(const struct rtshape* sh, uint32_t port, uint32_t now, uint32_t ago, int32_t acc[3]) {
    uint32_t since, quarter;
    int32_t value, speed;
    if (port >= RTSHAPE_PORTS || sh->shake[port] == 0 || sh->shake_flip == 0 || sh->shake_from[port] == 0) return 0;
    since = rtshape_elapsed(now, sh->shake_from[port]);
    /* Before the shake began: the tilt `acc` came in with. */
    if (ago > since) return 1;
    /* The count as rtshape_count_shake keeps it, at that moment. */
    quarter = sh->shake_flip / RTSHAPE_SHAKE_FLIP;
    if (quarter == 0) quarter = 1;
    rtshape_shake(sh, port, (since - ago) / quarter + 1u, acc, &value, &speed);
    return 2;
}

/* The gesture playing on `port`, or 0. */
RTSHAPE_GESTURE_CODE static const struct rtshape_gesture* rtshape_playing_gesture(const struct rtshape* sh, uint32_t port) {
    return port < RTSHAPE_PORTS ? rtshape_gesture_numbered(sh, sh->gesture_play[port]) : 0;
}

/* Gesture `g`'s moment `m` (clamped to its last) for one device: `part`
 * 0 the first three values, 1 the next three (the Nunchuk's with both). */
RTSHAPE_GESTURE_CODE static void rtshape_gesture_moment(const struct rtshape_gesture* g, uint32_t m, uint32_t part, int32_t out[3]) {
    const uint32_t per = (g->flags & (RTSHAPE_GESTURE_REMOTE | RTSHAPE_GESTURE_NUNCHUK)) ==
                                 (RTSHAPE_GESTURE_REMOTE | RTSHAPE_GESTURE_NUNCHUK)
                             ? 6u
                             : 3u;
    const int16_t* s;
    if (m >= g->moments) m = g->moments - 1u;
    s = g->samples + m * per + part * 3u;
    out[0] = s[0];
    out[1] = s[1];
    out[2] = s[2];
}

/* `acc` at moment `m` of `g`'s `part`, its length and its change from the
 * moment before (0 at the first). */
RTSHAPE_GESTURE_CODE static void rtshape_gesture_put(const struct rtshape_gesture* g, uint32_t m, uint32_t part, int32_t acc[3],
                                int32_t* value, int32_t* speed) {
    int32_t before[3], dx, dy, dz;
    rtshape_gesture_moment(g, m, part, acc);
    rtshape_gesture_moment(g, m != 0 ? m - 1u : 0u, part, before);
    dx = acc[0] - before[0];
    dy = acc[1] - before[1];
    dz = acc[2] - before[2];
    *value = rtshape_isqrt(acc[0] * acc[0] + acc[1] * acc[1] + acc[2] * acc[2]);
    *speed = rtshape_isqrt(dx * dx + dy * dy + dz * dz);
}

RTSHAPE_GESTURE_ENTRY void rtshape_gesture_motion(const struct rtshape* sh, uint32_t port, struct rtshape_out* out) {
    const struct rtshape_gesture* g = rtshape_playing_gesture(sh, port);
    if (g == 0) return;
    if (g->flags & RTSHAPE_GESTURE_REMOTE) {
        rtshape_gesture_put(g, sh->gesture_at[port], 0, out->acc, &out->acc_value, &out->acc_speed);
        /* KPAD's tilt reading from that acceleration, where it's near 1 g
         * (KPAD skips the samples far from it, as rtshape_vertical says;
         * CodeRabbit CLI). */
        if (out->acc_value >= RTHOME_AXIS_FULL - RTSHAPE_GESTURE_STILL && out->acc_value <= RTHOME_AXIS_FULL + RTSHAPE_GESTURE_STILL)
            rtshape_vertical(out);
    }
    if (g->flags & RTSHAPE_GESTURE_NUNCHUK)
        rtshape_gesture_put(g, sh->gesture_at[port], (g->flags & RTSHAPE_GESTURE_REMOTE) ? 1u : 0u, out->fs_acc,
                            &out->fs_acc_value, &out->fs_acc_speed);
}

RTSHAPE_GESTURE_ENTRY uint32_t rtshape_gesture_at(const struct rtshape* sh, uint32_t port, uint32_t now, uint32_t ago,
                                                  int32_t acc[3], int32_t fs[3]) {
    const struct rtshape_gesture* g;
    uint32_t since, rounds;
    if (port >= RTSHAPE_PORTS) return 0;
    /* The one playing, from its start; a sample from before that (or with
     * none playing) gets the one before, where it covers it. */
    g = rtshape_gesture_numbered(sh, sh->gesture_play[port]);
    since = g != 0 ? rtshape_elapsed(now, sh->gesture_from[port]) : 0u;
    rounds = sh->gesture_rounds[port];
    if (g == 0 || ago > since) {
        const struct rtshape_gesture* before = rtshape_gesture_numbered(sh, sh->gesture_ended[port]);
        if (before != 0 && ago <= rtshape_elapsed(now, sh->gesture_ended_from[port])) {
            g = before;
            since = rtshape_elapsed(now, sh->gesture_ended_from[port]);
            rounds = sh->gesture_ended_rounds[port];
        }
    }
    /* Before it began, or after its end: the form's own motion, or the
     * shake held then (KPAD's raw samples start from the form's own motion
     * without the gesture, rtgcwii_unified; CodeRabbit CLI: a sample from
     * before had been put at rest, over a shake held then). */
    if (g == 0 || ago > since || since - ago >= rounds * g->moments * g->ticks) return 0;
    {
        const uint32_t m = ((since - ago) % (g->moments * g->ticks)) / g->ticks;
        if (g->flags & RTSHAPE_GESTURE_REMOTE) rtshape_gesture_moment(g, m, 0, acc);
        if (g->flags & RTSHAPE_GESTURE_NUNCHUK)
            rtshape_gesture_moment(g, m, (g->flags & RTSHAPE_GESTURE_REMOTE) ? 1u : 0u, fs);
    }
    return g->flags & (RTSHAPE_GESTURE_REMOTE | RTSHAPE_GESTURE_NUNCHUK);
}

void rtshape_take_step(struct rtshape* sh, uint32_t port) {
    if (port < RTSHAPE_PORTS) sh->shake_jump &= ~(1u << port);
}
