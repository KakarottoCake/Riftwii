/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The HOME Menu from a GameCube controller's decisions (rthome.h). */
#include "rthome.h"

/* PADStatus: buttons (big-endian), stick x/y, C-stick x/y, analog L/R,
 * analog A/B, the error byte. Its button bits (the SDK's PAD_BUTTON_*). */
#define RTHOME_PAD_STATUS_BYTES 12u
#define RTHOME_PAD_ERR 10u
#define RTHOME_GC_LEFT 0x0001u
#define RTHOME_GC_RIGHT 0x0002u
#define RTHOME_GC_DOWN 0x0004u
#define RTHOME_GC_UP 0x0008u
#define RTHOME_GC_Z 0x0010u
#define RTHOME_GC_R 0x0020u
#define RTHOME_GC_L 0x0040u
#define RTHOME_GC_A 0x0100u
#define RTHOME_GC_B 0x0200u
#define RTHOME_GC_X 0x0400u
#define RTHOME_GC_Y 0x0800u
#define RTHOME_GC_START 0x1000u
#define RTHOME_COMBO (RTHOME_GC_START | RTHOME_GC_L | RTHOME_GC_R | RTHOME_GC_Z)

/* A GameCube stick rests a few units off centre, which the HOME Menu's
 * pointer creeps on (the Kamen Rider: Super Climax Heroes pad pack, on
 * hardware, 19 Oct): inside this it reads 0. Then full tilt, and a fully
 * pressed analog trigger. */
#define RTHOME_STICK_DEAD 10
#define RTHOME_STICK_FULL 72
#define RTHOME_CSTICK_FULL 59
#define RTHOME_TRIGGER_FULL 180

static uint32_t pad_buttons(const uint8_t* s) { return ((uint32_t)s[0] << 8) | s[1]; }

/* Ticks since a time noted with its low bit set (so 0 can mean "none"):
 * the bit comes off first, or a time noted at an even tick would be one
 * tick in the future, and the unsigned difference would wrap to the
 * largest there is (the stand-in ended at once in Dolphin). */
static uint32_t elapsed(uint32_t now, uint32_t noted) { return now - (noted & ~1u); }

/* The first port, with no error, holding the combo; RTHOME_CHANNELS: none.
 * With the stand-in, not a port `map` marks RTHOME_PORT_NO_COMBO. */
#ifdef RT_PAD_STANDIN
static uint32_t combo_port(const uint8_t* status, uint32_t map) {
#else
static uint32_t combo_port(const uint8_t* status) {
#endif
    uint32_t i;
    for (i = 0; i < RTHOME_CHANNELS; ++i) {
        const uint8_t* s = status + i * RTHOME_PAD_STATUS_BYTES;
#ifdef RT_PAD_STANDIN
        if (((map >> (i * 4u)) & 0xFu) == RTHOME_PORT_NO_COMBO) continue;
#endif
        if ((int8_t)s[RTHOME_PAD_ERR] == 0 && (pad_buttons(s) & RTHOME_COMBO) == RTHOME_COMBO) return i;
    }
    return RTHOME_CHANNELS;
}

#ifdef RT_PAD_STANDIN
/* The lowest empty channel, else the lowest the game never asked about. */
static uint32_t free_channel(const struct rthome* h, uint32_t port, uint32_t own, uint32_t real, uint32_t map) {
    uint32_t i;
    const uint32_t mine = (map >> (port * 4u)) & 0xFu; /* the channel this port's controller plays */
    if (mine < RTHOME_CHANNELS && ((own >> mine) & 1u)) return mine;
    /* Never another player's permanent stand-in's channel, nor one a real Wii
     * Remote holds, whatever the last probe there said (KPAD reads found it
     * since; CodeRabbit, fork #22). */
    for (i = 0; i < RTHOME_CHANNELS; ++i)
        if (((h->probed & h->free & ~own & ~real) >> i) & 1u) return i;
    for (i = 0; i < RTHOME_CHANNELS; ++i)
        if (!(((h->probed | own | real) >> i) & 1u)) return i;
    return RTHOME_NO_CHANNEL;
}
#else
/* The lowest empty channel, else the lowest the game never asked about. */
static uint32_t free_channel(const struct rthome* h) {
    uint32_t i;
    for (i = 0; i < RTHOME_CHANNELS; ++i)
        if (((h->probed & h->free) >> i) & 1u) return i;
    for (i = 0; i < RTHOME_CHANNELS; ++i)
        if (!((h->probed >> i) & 1u)) return i;
    return RTHOME_NO_CHANNEL;
}
#endif

static void keep_pad(struct rthome* h, const uint8_t* status) {
    const uint8_t* s = status + h->port * RTHOME_PAD_STATUS_BYTES;
    uint32_t i;
    for (i = 0; i < RTHOME_PAD_STATUS_BYTES; ++i) h->pad[i] = s[i];
    h->stale &= pad_buttons(s);  /* a combo button once let go counts again */
    ++h->samples;
}

#ifdef RT_PAD_STANDIN
void rthome_pads_map(struct rthome* h, const uint8_t* status, uint32_t now, uint32_t own, uint32_t real,
                     uint32_t map) {
#else
void rthome_pads(struct rthome* h, const uint8_t* status, uint32_t now) {
#endif
#ifdef RT_PAD_STANDIN
    const uint32_t port = combo_port(status, map);
#else
    const uint32_t port = combo_port(status);
#endif
    if (h->phase == RTHOME_DONE) {
        if (port == RTHOME_CHANNELS) {
            h->phase = RTHOME_IDLE;
            h->since = 0;
        }
        return;
    }
    if (h->phase != RTHOME_IDLE) {
        keep_pad(h, status);
        return;
    }
    if (port == RTHOME_CHANNELS) {
        h->since = 0;
        return;
    }
    if (h->since == 0) {
        h->since = now | 1u;
        return;
    }
#ifdef RTHOME_NO_COMBO
    /* No combo at all (Settings > Leaving a game, HOME only: the loader's
     * RTHOME_NO_COMBO), however long it's held: the time base wraps in
     * about 70 s, so no hold time is out of reach. */
    if (h->hold == RTHOME_NO_COMBO) return;
#endif
    if (elapsed(now, h->since) < h->hold) return;
#ifdef RT_PAD_STANDIN
    h->channel = free_channel(h, port, own, real, map);
#else
    h->channel = free_channel(h);
#endif
    if (h->channel == RTHOME_NO_CHANNEL) {
        h->phase = RTHOME_DONE;  /* every channel has a controller: its own HOME works */
        return;
    }
    h->port = port;
    h->stale = pad_buttons(status + port * RTHOME_PAD_STATUS_BYTES);
    h->last = 0;
    h->samples = 0;
    h->worked = 0xFFFFFFFFu;  /* none yet */
    h->aside_home = 0;
    h->selected = RTHOME_NO_SELECTION;
    h->menu_seen = 0;
    h->remote_last = 0;
    h->pointer[0] = h->pointer[1] = 0;  /* the screen's centre */
    h->phase = RTHOME_PRESSING;
    h->since = now | 1u;
    keep_pad(h, status);
}

#ifdef RT_PAD_STANDIN
void rthome_pads_own(struct rthome* h, const uint8_t* status, uint32_t now, uint32_t own, uint32_t real) {
    rthome_pads_map(h, status, now, own, real, RTHOME_PORT_MAP_SAME);
}
void rthome_pads(struct rthome* h, const uint8_t* status, uint32_t now) { rthome_pads_own(h, status, now, 0u, 0u); }
#endif

#if defined(RT_PAD_FORM_GAMECUBE) || defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || \
    defined(RT_PAD_FORM_POINTING)
/* As rthome_pads_own starts the stand-in once the combo has been held, on
 * the channel and port given (kept apart from it so the builds that read no
 * Classic Controllers stay as they were). */
int rthome_ask(struct rthome* h, uint32_t channel, uint32_t port, const uint8_t* pad, uint32_t stale, uint32_t now) {
    uint32_t i;
    if (channel >= RTHOME_CHANNELS || port >= RTHOME_CHANNELS) return 0;
    /* Done (the last menu closed, or the game refused): a new HOME press is
     * a fresh ask, as the combo's once let go is, not one to wait out
     * until the next check moves it on (CodeRabbit). */
    if (h->phase == RTHOME_DONE) h->phase = RTHOME_IDLE;
    if (h->phase != RTHOME_IDLE) return 0;
    h->channel = channel;
    h->port = port;
    h->stale = stale;
    h->last = 0;
    h->samples = 0;
    h->worked = 0xFFFFFFFFu;  /* none yet */
    h->aside_home = 0;
    h->selected = RTHOME_NO_SELECTION;
    h->menu_seen = 0;
    h->remote_last = 0;
    h->pointer[0] = h->pointer[1] = 0;  /* the screen's centre */
    h->phase = RTHOME_PRESSING;
    h->since = now | 1u;
    /* keep_pad's, from the pad given */
    for (i = 0; i < RTHOME_PAD_STATUS_BYTES; ++i) h->pad[i] = pad[i];
    h->stale &= pad_buttons(pad);
    ++h->samples;
    return 1;
}
#endif

void rthome_probed(struct rthome* h, uint32_t channel, int32_t result) {
    uint32_t bit;
    if (channel >= RTHOME_CHANNELS) return;
    bit = 1u << channel;
    h->probed |= bit;
    if (result == -1)
        h->free |= bit;
    else
        h->free &= ~bit;
}

void rthome_menu_frame(struct rthome* h, uint32_t now) {
    h->menu_seen = now | 1u;
    if (h->phase == RTHOME_ASIDE) h->selected = RTHOME_NO_SELECTION;  /* back in the menu from that screen */
    if (h->phase == RTHOME_WAITING || h->phase == RTHOME_ASIDE) h->phase = RTHOME_OPEN;
    h->aside_home = 0;
}

void rthome_selected(struct rthome* h, int32_t button) { h->selected = (uint32_t)button; }

uint32_t rthome_stand_in(struct rthome* h, uint32_t now) {
    /* The menu's last frame, once the linger has passed it: called at each
     * PADRead and probe, so well before the time base wraps round. */
    if (h->menu_seen != 0 && elapsed(now, h->menu_seen) >= h->linger) h->menu_over = h->menu_seen;
    if (h->phase == RTHOME_PRESSING && elapsed(now, h->since) >= h->announce + h->press) {
        h->phase = h->menu_seen != 0 ? RTHOME_OPEN : RTHOME_WAITING;
        h->since = now | 1u;
    }
    if (h->phase == RTHOME_WAITING && elapsed(now, h->since) >= h->wait) h->phase = RTHOME_DONE;  /* the game refused */
    if (h->phase == RTHOME_OPEN && elapsed(now, h->menu_seen) >= h->linger) {
        /* Closed (HBMGetSelectBtnNum answered 0, for Close and for HOME),
         * or gone to a screen of its own (any other answer: the Operations
         * Guide; Wii Menu and Reset leave the game anyway), which HOME
         * closes in its turn. No answer seen: closed. */
        const int closed = h->selected == RTHOME_NO_SELECTION || h->selected == 0;
        h->phase = closed ? RTHOME_DONE : RTHOME_ASIDE;
        h->aside_home = 0;
    }
    if (h->phase == RTHOME_ASIDE && h->aside_home != 0 && elapsed(now, h->aside_home) >= h->wait)
        h->phase = RTHOME_DONE;  /* HOME closed that screen, and the menu didn't come back */
    if (h->phase == RTHOME_PRESSING || h->phase == RTHOME_WAITING || h->phase == RTHOME_OPEN ||
        h->phase == RTHOME_ASIDE)
        return h->channel;
    return RTHOME_NO_CHANNEL;
}

int rthome_menu_open(const struct rthome* h) { return h->phase == RTHOME_OPEN; }

int rthome_menu_runs(const struct rthome* h, uint32_t now, uint32_t window) {
    return h->menu_seen != 0 && h->menu_seen != h->menu_over && elapsed(now, h->menu_seen) < window;
}

int rthome_reads_pads(const struct rthome* h, uint32_t now, uint32_t window) {
    if (h->phase == RTHOME_PRESSING || h->phase == RTHOME_WAITING || h->phase == RTHOME_OPEN ||
        h->phase == RTHOME_ASIDE)
        return 1;
    return rthome_menu_runs(h, now, window);
}

/* A stick's reading as a fraction of RTHOME_AXIS_FULL, past the dead zone. */
static int32_t stick(int32_t v, int32_t full) {
    int32_t out;
    if (v > -RTHOME_STICK_DEAD && v < RTHOME_STICK_DEAD) return 0;
    v += v > 0 ? -RTHOME_STICK_DEAD : RTHOME_STICK_DEAD;
    out = v * RTHOME_AXIS_FULL / (full - RTHOME_STICK_DEAD);
    if (out > RTHOME_AXIS_FULL) return RTHOME_AXIS_FULL;
    if (out < -RTHOME_AXIS_FULL) return -RTHOME_AXIS_FULL;
    return out;
}

static int32_t trigger(uint32_t v) {
    const int32_t out = (int32_t)v * RTHOME_AXIS_FULL / RTHOME_TRIGGER_FULL;
    return out > RTHOME_AXIS_FULL ? RTHOME_AXIS_FULL : out;
}

#ifdef RT_PAD_STANDIN
uint32_t rthome_map_classic(uint32_t b, uint32_t start) {
    uint32_t c = 0;
    if (b & RTHOME_GC_A) c |= RTHOME_CL_A;
    if (b & RTHOME_GC_B) c |= RTHOME_CL_B;
    if (b & RTHOME_GC_X) c |= RTHOME_CL_X;
    if (b & RTHOME_GC_Y) c |= RTHOME_CL_Y;
    if (b & RTHOME_GC_START) c |= start;
    if (b & RTHOME_GC_Z) c |= RTHOME_CL_ZR;
    if (b & RTHOME_GC_L) c |= RTHOME_CL_L;
    if (b & RTHOME_GC_R) c |= RTHOME_CL_R;
    if (b & RTHOME_GC_UP) c |= RTHOME_CL_UP;
    if (b & RTHOME_GC_DOWN) c |= RTHOME_CL_DOWN;
    if (b & RTHOME_GC_LEFT) c |= RTHOME_CL_LEFT;
    if (b & RTHOME_GC_RIGHT) c |= RTHOME_CL_RIGHT;
    return c;
}

/* The HOME Menu's stand-in: Start closes the menu, as HOME. */
static uint32_t mapped(uint32_t b) { return rthome_map_classic(b, RTHOME_CL_HOME); }

void rthome_classic_axes(const uint8_t* pad, int32_t axes[6]) {
    axes[0] = stick((int8_t)pad[2], RTHOME_STICK_FULL);
    axes[1] = stick((int8_t)pad[3], RTHOME_STICK_FULL);
    axes[2] = stick((int8_t)pad[4], RTHOME_CSTICK_FULL);
    axes[3] = stick((int8_t)pad[5], RTHOME_CSTICK_FULL);
    axes[4] = trigger(pad[6]);
    axes[5] = trigger(pad[7]);
}
#else
static uint32_t mapped(uint32_t b) {
    uint32_t c = 0;
    if (b & RTHOME_GC_A) c |= RTHOME_CL_A;
    if (b & RTHOME_GC_B) c |= RTHOME_CL_B;
    if (b & RTHOME_GC_X) c |= RTHOME_CL_X;
    if (b & RTHOME_GC_Y) c |= RTHOME_CL_Y;
    if (b & RTHOME_GC_START) c |= RTHOME_CL_HOME;
    if (b & RTHOME_GC_Z) c |= RTHOME_CL_ZR;
    if (b & RTHOME_GC_L) c |= RTHOME_CL_L;
    if (b & RTHOME_GC_R) c |= RTHOME_CL_R;
    if (b & RTHOME_GC_UP) c |= RTHOME_CL_UP;
    if (b & RTHOME_GC_DOWN) c |= RTHOME_CL_DOWN;
    if (b & RTHOME_GC_LEFT) c |= RTHOME_CL_LEFT;
    if (b & RTHOME_GC_RIGHT) c |= RTHOME_CL_RIGHT;
    return c;
}
#endif

/* The same buttons on the Wii Remote, upright: the ones a HOME Menu run
 * as a plain Remote acts on. */
static uint32_t mapped_remote(uint32_t b) {
    uint32_t r = 0;
    if (b & RTHOME_GC_A) r |= RTHOME_WR_A;
    if (b & RTHOME_GC_B) r |= RTHOME_WR_B;
    if (b & RTHOME_GC_START) r |= RTHOME_WR_HOME;
    if (b & RTHOME_GC_UP) r |= RTHOME_WR_UP;
    if (b & RTHOME_GC_DOWN) r |= RTHOME_WR_DOWN;
    if (b & RTHOME_GC_LEFT) r |= RTHOME_WR_LEFT;
    if (b & RTHOME_GC_RIGHT) r |= RTHOME_WR_RIGHT;
    return r;
}

/* The pointer's move for the time since its last one (struct rthome's
 * `frame`), the sticks at `axes[0]` and `axes[1]` (over RTHOME_AXIS_FULL):
 * full tilt goes RTHOME_POINTER_FULL / 32 a frame, so half the screen in
 * 16 frames and edge to edge in about 64, as when it moved a frame's step a
 * sample, so a read a frame moves it just as that did. Kept in
 * RTHOME_POINTER_FINE's finer units, so close reads and a slight push lose
 * nothing. A gap counts for at most RTHOME_POINTER_GAP_FRAMES frames: a
 * game that stopped reading for a while, or the time before this stand-in
 * (its first reads, while it presses HOME, have the sticks at rest anyway).
 * Kept on the screen; the stick's up is the screen's up (y grows down). */
static void pointer_move(struct rthome* h, uint32_t now, const int32_t axes[6]) {
    const int32_t edge = RTHOME_POINTER_FULL * RTHOME_POINTER_FINE;
    const uint32_t slice = h->slice;
    uint32_t dt = now - h->pointer_at;  /* no low bit to strip: the gap's cap covers a stale time */
    int32_t part = 256, k;              /* no slice given: a frame's move each read */
    if (dt > RTHOME_POINTER_GAP_FRAMES * 256u * slice) dt = RTHOME_POINTER_GAP_FRAMES * 256u * slice;
    if (slice != 0) {
        /* The time in 256ths of a frame, so tilt * part is the move in
         * RTHOME_POINTER_FINE's units; the ticks short of the next 256th
         * count at the next read, to the tick. */
        part = (int32_t)(dt / slice);
        dt -= (uint32_t)part * slice;
    }
    h->pointer_at = now - dt;
    for (k = 0; k < 2; ++k) {
        const int32_t tilt = k == 0 ? axes[0] : -axes[1];
        int32_t p = h->pointer[k] + tilt * part;
        if (p > edge) p = edge;
        if (p < -edge) p = -edge;
        h->pointer[k] = p;
    }
}

void rthome_classic(struct rthome* h, uint32_t now, uint32_t* hold, uint32_t* trig, uint32_t* release,
                    int32_t axes[6]) {
    uint32_t i, buttons, remote;
    if (h->phase == RTHOME_PRESSING) {
        /* Nothing pressed while it announces itself, then HOME. */
        const int announcing = elapsed(now, h->since) < h->announce;
        buttons = announcing ? 0u : RTHOME_CL_HOME;
        remote = announcing ? 0u : RTHOME_WR_HOME;
        for (i = 0; i < 6; ++i) axes[i] = 0;
    } else {
        buttons = mapped(pad_buttons(h->pad) & ~h->stale);
        remote = mapped_remote(pad_buttons(h->pad) & ~h->stale);
#ifdef RT_PAD_STANDIN
        rthome_classic_axes(h->pad, axes);
#else
        axes[0] = stick((int8_t)h->pad[2], RTHOME_STICK_FULL);
        axes[1] = stick((int8_t)h->pad[3], RTHOME_STICK_FULL);
        axes[2] = stick((int8_t)h->pad[4], RTHOME_CSTICK_FULL);
        axes[3] = stick((int8_t)h->pad[5], RTHOME_CSTICK_FULL);
        axes[4] = trigger(h->pad[6]);
        axes[5] = trigger(h->pad[7]);
#endif
    }
    if (h->worked != h->samples) {
        h->worked = h->samples;
        h->hold_now = buttons;
        h->trig_now = buttons & ~h->last;
        h->release_now = h->last & ~buttons;
        h->last = buttons;
        if (h->phase == RTHOME_ASIDE && (h->trig_now & RTHOME_CL_HOME)) h->aside_home = now | 1u;
        h->remote_hold = remote;
        h->remote_trig = remote & ~h->remote_last;
        h->remote_release = h->remote_last & ~remote;
        h->remote_last = remote;
    }
    /* By time, at every read, from the latest sample: samples come one or
     * two a frame in some games, at random, and a game may read twice a
     * frame (struct rthome's `frame`). */
    pointer_move(h, now, axes);
    *hold = h->hold_now;
    *trig = h->trig_now;
    *release = h->release_now;
}

void rthome_remote(const struct rthome* h, uint32_t* hold, uint32_t* trig, uint32_t* release, int32_t pointer[2]) {
    *hold = h->remote_hold;
    *trig = h->remote_trig;
    *release = h->remote_release;
    pointer[0] = h->pointer[0] / RTHOME_POINTER_FINE;
    pointer[1] = h->pointer[1] / RTHOME_POINTER_FINE;
}

int rthome_keep(struct rthome* h, int read_by_game) {
    if (h->channel == RTHOME_NO_CHANNEL) return 1;
    if (h->menu_seen != 0) {
        h->refusals = 0;
        return 1;
    }
    if (!read_by_game) return 0;
    ++h->refusals;
    return h->refusals < RTHOME_REFUSALS;
}

/* WPADCLStatus: the Remote's buttons at 0, its device type at 40 and error
 * at 41, the Classic's buttons at 42, its sticks (four halfwords) and
 * triggers (two bytes) after, then the data format at 54. */
#define RTHOME_WPAD_BUTTONS 0u
#define RTHOME_WPAD_DEV 40u
#define RTHOME_WPAD_CL_BUTTONS 42u
#define RTHOME_WPAD_FORMAT 54u
#define RTHOME_WPAD_DEV_CLASSIC 2u
#define RTHOME_WPAD_FORMAT_CLASSIC 7u  /* with acceleration, as KPAD reports the stand-in (PAD_FORMAT_CLASSIC) */

void rthome_wpad_status(uint8_t* entry, uint32_t remote_hold, uint32_t classic_hold) {
    uint32_t i;
    for (i = 0; i < RTHOME_WPAD_STATUS_BYTES; ++i) entry[i] = 0;  /* no error, sticks and triggers at rest */
    entry[RTHOME_WPAD_BUTTONS] = (uint8_t)(remote_hold >> 8);
    entry[RTHOME_WPAD_BUTTONS + 1] = (uint8_t)remote_hold;
    entry[RTHOME_WPAD_DEV] = RTHOME_WPAD_DEV_CLASSIC;
    entry[RTHOME_WPAD_CL_BUTTONS] = (uint8_t)(classic_hold >> 8);
    entry[RTHOME_WPAD_CL_BUTTONS + 1] = (uint8_t)classic_hold;
    entry[RTHOME_WPAD_FORMAT] = RTHOME_WPAD_FORMAT_CLASSIC;
}

uint32_t rthome_connect_change(uint32_t told, uint32_t now, uint32_t* leave, uint32_t* join) {
    *leave = RTHOME_NO_CHANNEL;
    *join = RTHOME_NO_CHANNEL;
    if (now == told) return told;
    if (told != RTHOME_NO_CHANNEL) *leave = told;
    if (now != RTHOME_NO_CHANNEL) *join = now;
    return now;
}

uint32_t rthome_float_bits(int32_t numerator) {
    uint32_t sign = 0, magnitude, top = 0;
    if (numerator == 0) return 0;
    if (numerator < 0) {
        sign = 0x80000000u;
        numerator = -numerator;
    }
    magnitude = (uint32_t)(numerator > RTHOME_AXIS_FULL ? RTHOME_AXIS_FULL : numerator);
    while ((magnitude >> (top + 1)) != 0) ++top;  /* its highest bit */
    /* magnitude / 256 = 1.mantissa * 2^(top - 8) */
    return sign | ((127u + top - 8u) << 23) | ((magnitude << (23u - top)) & 0x007FFFFFu);
}
