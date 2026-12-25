/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* GameCube controllers as Classic Controllers' decisions (rtgcwii.h). */
/* The Wii controller stand-ins' own file: linked only into the pad builds
 * with them (RT_PAD_STANDIN, Makefile.runtime), and compiled, unused, with
 * the DOL's and the host library's runtime sources; it takes rthome.h's
 * stand-in declarations in each. */
#ifndef RT_PAD_STANDIN
#define RT_PAD_STANDIN
#endif
#include "rtgcwii.h"
#include "rtgcad.h"
#include "rtshape.h"

#include "rthome.h"

/* Ticks since a time noted with its low bit set (so 0 can mean "none"). */
static uint32_t rtgcwii_elapsed(uint32_t now, uint32_t noted) { return now - (noted & ~1u); }

uint32_t rtgcwii_map_nunchuk(const uint8_t* pad) {
    struct rtsrc_sample p;
    rtsrc_decode(pad, &p);
    return rtshape_nunchuk_buttons(&p);
}

uint32_t rtgcwii_map_sideways(const uint8_t* pad) {
    struct rtsrc_sample p;
    rtsrc_decode(pad, &p);
    return rtshape_sideways_buttons(&p);
}

uint32_t rtgcwii_map_pointing(const uint8_t* pad) {
    struct rtsrc_sample p;
    rtsrc_decode(pad, &p);
    return rtshape_pointing_buttons(&p);
}

/* `channel`'s latest sample as the shapes read it: the source's, with the
 * sticks of the game's own layout that plays there applied
 * (rtshape_layout_sticks; the context was picked at the sample, rtgcwii_pads). */
static void rtgcwii_sample(const struct rtgcwii* w, uint32_t channel, struct rtsrc_sample* p) {
    rtsrc_latest(&w->src, channel, p);
    rtshape_layout_sticks(&w->shape, channel, p);
}

void rtgcwii_pads(struct rtgcwii* w, const uint8_t* status, uint32_t now) {
    /* Connected only (rtslot.inputless): a connected controller's sample is
     * all at rest (buttons up, sticks centred, no motion); it still comes
     * and goes as usual. */
    uint8_t at_rest[RTGCWII_PAD_BYTES];  /* (on the stack: the blob has no .rodata) */
#if RTGCWII_USB_ONLY
    uint8_t none[RTGCWII_PAD_BYTES]; /* Default's number with no USB pad: no controller */
#endif
    uint32_t i;
#if RTGCWII_USB_ONLY
    for (i = 0; i < RTGCWII_PAD_BYTES; ++i) at_rest[i] = none[i] = 0;
    none[RTSRC_PAD_ERR] = 0xFF; /* PAD_ERR_NO_CONTROLLER */
#else
    for (i = 0; i < RTGCWII_PAD_BYTES; ++i) at_rest[i] = 0;
#endif
    for (i = 0; i < RTGCWII_CHANNELS; ++i) {
        const uint32_t bit = 1u << i;
        uint32_t port = i; /* the port this number plays */
#if RTGCWII_USB_ONLY
        /* Default: the USB pad rtgcwii_usb_place gave this number. */
        if (w->usb_only) port = rtgcwii_usb_port(w, i);
        const uint8_t* s = port < RTGCWII_CHANNELS ? status + port * RTGCWII_PAD_BYTES : none;
#else
        const uint8_t* s = status + i * RTGCWII_PAD_BYTES;
#endif
        const enum rtsrc_event event = rtsrc_port(
            &w->src, i, w->slot.inputless && (int8_t)s[RTSRC_PAD_ERR] == 0 ? at_rest : s, w->slot.grace, now);
        if (event == RTSRC_ARRIVED || event == RTSRC_REPORT) {
            struct rtsrc_sample p;
            /* The context first, from the controller's own sample (a held
             * button, a memory value), then that layout's sticks and buttons. */
            if (!w->slot.inputless) rtsrc_extra(&w->src, i, w->extra[port]);
            rtsrc_latest(&w->src, i, &p);
            rtshape_pick(&w->shape, i, &p);
            rtshape_layout_sticks(&w->shape, i, &p);
#if defined(RT_PAD_FORM_SIDEWAYS)
            w->hold[i] = rtshape_sideways_menu(&w->shape, i, rtshape_buttons(&w->shape, i, &p));
#else
            w->hold[i] = rtshape_buttons(&w->shape, i, &p);
#endif
            /* Newly plugged in: what it holds already isn't newly pressed,
             * nor is an L held already a tap of the pointer switch
             * (CodeRabbit on #651). */
            if (event == RTSRC_ARRIVED) rtshape_arrived(&w->shape, i, &p);
            rtshape_step(&w->shape, i, &p, now);
            if (event == RTSRC_ARRIVED) rtdeliver_arrived(&w->deliver, i, w->hold[i]);
            w->slot.present |= bit;
        } else if (event == RTSRC_REPEAT) {
            rtshape_gesture_tick(&w->shape, i, now);
        } else if (event == RTSRC_GONE) {
            w->slot.present &= ~bit;
            w->hold[i] = 0;
            rtdeliver_gone(&w->deliver, i);
            rtshape_reset(&w->shape, i);
        }
    }
}

#ifndef RT_PAD_FORM_GAMECUBE
void rtgcwii_share_ports(struct rtgcwii* w, uint8_t* status) {
    /* Entry 0 is an empty port, entry N port N, as shared_port has them. */
    uint8_t ports[(1u + RTGCWII_CHANNELS) * RTGCWII_PAD_BYTES];
    uint32_t c, k, port;
    uint32_t waiting = 0; /* ports whose controller has no number yet, one bit each */
#ifndef GCAD_ADAPTER_ONLY /* the adapter's controllers have no extra buttons */
    uint8_t extra[1u + RTGCWII_CHANNELS];
    extra[0] = 0;
    for (c = 0; c < RTGCWII_CHANNELS; ++c) extra[1u + c] = w->extra[c];
#endif
    for (k = 0; k < sizeof(ports); ++k) ports[k] = k < RTGCWII_PAD_BYTES ? 0u : status[k - RTGCWII_PAD_BYTES];
    ports[RTSRC_PAD_ERR] = 0xFF; /* PAD_ERR_NO_CONTROLLER */
    for (port = 1; port <= RTGCWII_CHANNELS; ++port)
        if (ports[port * RTGCWII_PAD_BYTES + RTSRC_PAD_ERR] == 0) waiting |= 1u << port;
    /* Who keeps a number: a controller still plugged in, or gone for less
     * than the grace period, unless a real one has taken the number. */
    for (c = 0; c < RTGCWII_CHANNELS; ++c) {
        port = w->shared_port[c];
        if (((w->slot.real >> c) & 1u) || !(((waiting >> port) | (w->slot.present >> c)) & 1u))
            w->shared_port[c] = 0;
        else
            waiting &= ~(1u << port);
    }
    for (c = 0; c < RTGCWII_CHANNELS; ++c) {
        port = w->shared_port[c];
        if (port == 0 && waiting != 0 && !((w->slot.real >> c) & 1u)) {
            while (!((waiting >> port) & 1u)) ++port;
            w->shared_port[c] = (uint8_t)port;
            waiting &= ~(1u << port);
        }
#ifndef GCAD_ADAPTER_ONLY
        w->extra[c] = extra[port];
#endif
        for (k = 0; k < RTGCWII_PAD_BYTES; ++k)
            status[c * RTGCWII_PAD_BYTES + k] = ports[port * RTGCWII_PAD_BYTES + k];
    }
}
#endif

#if RTGCWII_USB_ONLY
uint32_t rtgcwii_usb_port(const struct rtgcwii* w, uint32_t channel) {
    uint32_t p;
    if (w->usb_link[channel] == 0) return RTGCWII_CHANNELS;
    for (p = 0; p < RTGCWII_CHANNELS && w->port_link[p] != w->usb_link[channel]; ++p) {
    }
    return p;
}

void rtgcwii_usb_place(struct rtgcwii* w) {
    const uint32_t held = w->slot.real | w->slot.present;
    uint32_t c, p, placed = 0; /* links with a number, one bit each */
    /* Who keeps a number: a USB pad still plugged in, in whatever port, or
     * none (unplugged, or a dropped report) while its stand-in is still
     * present (the grace period). The grace period's end or a real
     * controller on the number ends it (then the pad moves, below). */
    for (c = 0; c < RTGCWII_CHANNELS; ++c) {
        const uint32_t link = w->usb_link[c];
        if (link == 0) continue;
        if ((w->slot.real >> c) & 1u) {
            /* A real controller took the number: the pad moves, and the
             * number's stand-in goes at once, not after the grace period,
             * so a real one that leaves soon after doesn't bring back the
             * pad's last report there while the pad plays another number
             * too (CodeRabbit). */
            const uint32_t bit = 1u << c;
            w->usb_link[c] = 0;
            w->src.present &= ~bit;
            w->src.seen[c] = 0;
            if (w->slot.present & bit) {
                w->slot.present &= ~bit;
                w->hold[c] = 0;
                rtdeliver_gone(&w->deliver, c);
                rtshape_reset(&w->shape, c);
            }
        } else if (rtgcwii_usb_port(w, c) == RTGCWII_CHANNELS && !((w->slot.present >> c) & 1u)) {
            w->usb_link[c] = 0;
        } else {
            placed |= 1u << link;
        }
    }
    /* A new one, or one that moves: the lowest number nobody holds, nor
     * still lets go of (a stand-in present there in its grace period). */
    c = 0;
    for (p = 0; p < RTGCWII_CHANNELS; ++p) {
        const uint32_t link = w->port_link[p];
        if (link == 0 || ((placed >> link) & 1u)) continue;
        while (c < RTGCWII_CHANNELS && (w->usb_link[c] != 0 || ((held >> c) & 1u))) ++c;
        if (c == RTGCWII_CHANNELS) break;
        w->usb_link[c] = (uint8_t)link;
    }
}

uint32_t rtgcwii_usb_ports(const struct rtgcwii* w, uint32_t channels) {
    uint32_t c, ports = 0;
    for (c = 0; c < RTGCWII_CHANNELS; ++c) {
        const uint32_t port = rtgcwii_usb_port(w, c);
        if (((channels >> c) & 1u) && port < RTGCWII_CHANNELS) ports |= 1u << port;
    }
    return ports;
}
#endif

int rtgcwii_should_read(struct rtgcwii* w, uint32_t now, uint32_t ticks_per_ms) {
    if (w->reading) return 0;
    if (w->game_read != 0) {
        if (rtgcwii_elapsed(now, w->game_read) <= 50u * ticks_per_ms) return 0;
        w->game_read = 0;
    }
    if (w->own_read != 0 && rtgcwii_elapsed(now, w->own_read) < 8u * ticks_per_ms) return 0;
    w->own_read = now | 1u;
    return 1;
}

void rtgcwii_read_by(struct rtgcwii* w, uint32_t now, int own) {
    if (!own) w->game_read = now | 1u;
}

void rtgcwii_classic(struct rtgcwii* w, uint32_t channel, uint32_t* hold, uint32_t* trig, uint32_t* release,
                     int32_t axes[6]) {
    uint32_t i;
    if (!rtgcwii_on(w, channel)) {
        *hold = *trig = *release = 0;
        for (i = 0; i < 6; ++i) axes[i] = 0;
        return;
    }
    *hold = w->hold[channel];
    rtdeliver_take(&w->deliver, channel, w->src.samples[channel], *hold, trig, release);
    rtgcwii_classic_axes(w, channel, axes);
}

void rtgcwii_classic_axes(const struct rtgcwii* w, uint32_t channel, int32_t axes[6]) {
    struct rtsrc_sample p;
    uint32_t i;
    rtgcwii_sample(w, channel, &p);
    for (i = 0; i < 6; ++i) axes[i] = p.axes[i];
    /* A USB pad with its shoulders known: L and R are its top shoulder
     * buttons (rtshape_classic_buttons), so the analog L and R are those,
     * all the way or not, as a Wii U Pro Controller's are (rtpro.c), not
     * its lower triggers'. */
    if (p.extra & GCAD_EXTRA_SHOULDERS) {
        axes[4] = p.extra & GCAD_EXTRA_L ? RTHOME_AXIS_FULL : 0;
        axes[5] = p.extra & GCAD_EXTRA_R ? RTHOME_AXIS_FULL : 0;
    }
}

/* The shape (sideways or with a Nunchuk) whatever the build's: the host
 * tests take each. Inlined into each caller with `sideways` fixed, so a pad
 * build links only its own form's shape (the other is dropped). */
static inline __attribute__((always_inline)) void rtgcwii_shape(struct rtgcwii* w, uint32_t channel, uint32_t now, struct rtshape_out* out, uint32_t takes,
                          int sideways) {
    struct rtsrc_sample p;
    rtshape_rest(out);
    out->hold = out->trig = out->release = 0;
    if (!rtgcwii_on(w, channel)) return;
    out->hold = w->hold[channel];
    if (takes & RTGCWII_TAKE_WORDS)
        rtdeliver_take(&w->deliver, channel, w->src.samples[channel], out->hold, &out->trig, &out->release);
    rtgcwii_sample(w, channel, &p);
#ifdef RT_PAD_FORM_POINTING
    (void)sideways;
    (void)now;
    rtshape_pointing(&w->shape, channel, &p, out);
#else
    if (sideways) {
        rtshape_sideways(&w->shape, channel, &p, now, out);
    } else {
        rtshape_nunchuk(&w->shape, channel, &p, now, out);
    }
#endif
    /* A gesture playing (part 4) over the form's own motion; only with
     * gestures, whose code is left out of every other launch (rtshape.c). */
    if (w->shape.gesture != 0 && !(takes & RTGCWII_NO_GESTURE)) rtshape_gesture_motion(&w->shape, channel, out);
    if (takes & RTGCWII_TAKE_STEP) rtshape_take_step(&w->shape, channel);
}

void rtgcwii_nunchuk(struct rtgcwii* w, uint32_t channel, uint32_t now, struct rtshape_out* out) {
    rtgcwii_shape(w, channel, now, out, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP, 0);
}

void rtgcwii_sideways(struct rtgcwii* w, uint32_t channel, uint32_t now, struct rtshape_out* out) {
    rtgcwii_shape(w, channel, now, out, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP, 1);
}

#ifdef RT_PAD_FORM_POINTING
void rtgcwii_pointing(struct rtgcwii* w, uint32_t channel, struct rtshape_out* out) {
    rtgcwii_shape(w, channel, 0, out, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP, 0);
}
#endif

void rtgcwii_wii_remote(struct rtgcwii* w, uint32_t channel, uint32_t now, struct rtshape_out* out, uint32_t takes) {
#if defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
    rtgcwii_shape(w, channel, now, out, takes, 1);
#else
    rtgcwii_shape(w, channel, now, out, takes, 0);
#endif
}

void rtgcwii_camera(struct rtgcwii* w, uint32_t channel, uint32_t mode) { rtshape_camera(&w->shape, channel, mode); }

uint32_t rtgcwii_hold(const struct rtgcwii* w, uint32_t channel) {
    return rtgcwii_on(w, channel) ? w->hold[channel] : 0u;
}

#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
/* The raw report on `channel` in data format `report_format` (its length),
 * the camera as the game set it (KPAD's switch, `kpad_camera`, or the format
 * the game asked for), and the form's tilt in `tilt` for the raw samples'
 * shake to turn with: the pointing form keeps it; the sideways form tilts
 * about X alone, so acc_vertical's (|y|, -z) is its tilt (1 g long); the
 * Nunchuk form never tilts (left as it is). */
static uint32_t rtgcwii_report(struct rtgcwii* w, uint32_t channel, uint8_t* out, uint32_t now, int kpad_camera,
                               uint32_t report_format, uint32_t takes, int32_t tilt[3]) {
    struct rtshape_out f;
    if (channel >= RTGCWII_CHANNELS || !rtgcwii_on(w, channel)) return 0;
    rtgcwii_camera(w, channel, kpad_camera || rtdeliver_format_has_camera(w->format[channel]));
    /* A look: the report has only the buttons held, so what the game's KPAD
     * reads were last given (and what is new at its next one) and the
     * shake's step stay for that read, as for the HOME Menu's stand-in. */
    rtgcwii_wii_remote(w, channel, now, &f, takes);
#if defined(RT_PAD_FORM_POINTING)
    tilt[0] = f.tilt[0];
    tilt[1] = f.tilt[1];
    tilt[2] = f.tilt[2];
#elif defined(RT_PAD_FORM_SIDEWAYS)
    tilt[0] = 0;
    tilt[1] = -f.vertical[0];
    tilt[2] = -f.vertical[1];
#else
    (void)tilt;
#endif
#ifdef RT_PAD_FORM_NUNCHUK
    return rtdeliver_wpad(&f, report_format, (int)((w->shape.camera >> channel) & 1u), 1, out);
#else
    return rtdeliver_wpad(&f, report_format, (int)((w->shape.camera >> channel) & 1u), 0, out);
#endif
}

uint32_t rtgcwii_wpad_status(struct rtgcwii* w, uint32_t channel, uint8_t* out, uint32_t now, int kpad_camera,
                             uint32_t format) {
    /* WPADRead copies the format the game's buffer was sized for: exactly
     * that long, whatever the game has asked for since. */
    int32_t tilt[3];
    return rtgcwii_report(w, channel, out, now, kpad_camera, format, 0, tilt);
}

uint32_t rtgcwii_read_format(const struct rtgcwii* w, uint32_t channel) {
    uint32_t format, asking;
    if (channel >= RTGCWII_CHANNELS || channel >= RTSLOT_SLOTS) return 0;
    format = w->format[channel];
    /* The game's WPADSetDataFormat calls under way, as rtslot_game_asks
     * notes them (pad_on_format_ask, before WPAD's own runs): the game may
     * have sized its buffer for the shortest of them already (CodeRabbit on
     * #680). A later device's format (its size not known) leaves it. Sizes
     * are the real reports' (rtslot_report_bytes), the ones the read copies
     * by: the stand-in's own count a Classic Controller's format as the
     * bare 42 bytes, so an ask for one while the game has a Nunchuk's would
     * look shorter and let 54 bytes into its 50-byte buffer (CodeRabbit on
     * #680). */
    asking = w->classic_wpad.asking[channel];
    if (w->classic_wpad.pending[channel] != 0 && asking <= RTSLOT_FORMAT_KNOWN_LAST &&
        rtslot_report_bytes(asking) < rtslot_report_bytes(format))
        format = asking;
    return format;
}

uint32_t rtgcwii_unified(struct rtgcwii* w, uint32_t channel, uint8_t* out, uint32_t entry_bytes, uint32_t count,
                         uint32_t now, uint32_t sample_ticks, int kpad_camera) {
    uint8_t first[RTGCWII_WPAD_FS_BYTES];
    int32_t tilt[3];
    uint32_t i, k, n, report_format;
    if (channel >= RTGCWII_CHANNELS || entry_bytes < RTGCWII_WPAD_FS_BYTES + 2u || count == 0) return 0;
    {
        /* KPAD's raw samples: a real Wii Remote + Nunchuk's always carry the
         * Nunchuk's part (KPAD sets a Nunchuk data format itself once one is
         * plugged in), and the entries say so, so the Nunchuk form gives it
         * whatever format the stand-in saw the game ask for. Donkey Kong
         * Country Returns never asks, and read the Nunchuk's part as zeros
         * (a hard pull, never a shake): its Nunchuk play never started. */
        report_format = w->format[channel];
#ifdef RT_PAD_FORM_NUNCHUK
        if (report_format < RTDELIVER_FMT_FS_FIRST || report_format > RTDELIVER_FMT_FS_ACC_DPD)
            report_format = RTDELIVER_FMT_FS_ACC_DPD;
#endif
        /* Without the gesture playing now: each sample gets the one
         * playing at its own time below, so an older sample never carries
         * a gesture that began after it (CodeRabbit CLI). */
        n = rtgcwii_report(w, channel, first, now, kpad_camera, report_format, RTGCWII_NO_GESTURE, tilt);
    }
    if (n == 0) return 0;
    for (i = 0; i < count; ++i) {
        uint8_t* e = out + i * entry_bytes;
        for (k = 0; k < entry_bytes; ++k) e[k] = 0;
        for (k = 0; k < n; ++k) e[k] = first[k];
        e[entry_bytes - 2u] = (uint8_t)report_format;  /* the format the entry is in (CodeRabbit CLI) */
        /* The shake at each sample's own time: a step every shake_flip
         * ticks from when it began, turned with the tilt; a sample from
         * before it, the tilt alone. */
        {
#ifdef RT_PAD_FORM_NUNCHUK
            int32_t acc[3], fs[3], shake[3] = {0, -RTHOME_AXIS_FULL, 0};  /* never tilted */
            (void)tilt;
#else
            int32_t acc[3], fs[3], shake[3] = {tilt[0], tilt[1], tilt[2]};
#endif
            /* A gesture playing (part 4) at that sample's time, over the
             * shake on the device it moves only (a Wii Remote gesture keeps
             * the Nunchuk's shake; CodeRabbit CLI). */
            const uint32_t gesture =
                w->shape.gesture != 0 ? rtshape_gesture_at(&w->shape, channel, now, i * sample_ticks, acc, fs) : 0u;
            const int shaking = rtshape_shake_at(&w->shape, channel, now, i * sample_ticks, shake);
            if (gesture & RTSHAPE_GESTURE_REMOTE) rtdeliver_put_acc(e + 2, acc);
            else if (shaking != 0) rtdeliver_put_acc(e + 2, shake);
            /* The Nunchuk's part, where the sample has it: zeros, except
             * while the shake swings it with the Wii Remote (rtshape_nunchuk).
             * The stand-in's slot never had a real Nunchuk, so the game has
             * no calibration for one: any other steady value reads as the
             * Nunchuk moving. Batman: The Brave and the Bold's heavy attack
             * (a Wii Remote shake) fails against a steady 1 g there, and
             * Donkey Kong Country Returns' Nunchuk play still needs the
             * swing (Dolphin, 25 Nov). */
#ifdef RT_PAD_FORM_NUNCHUK
            if (n == RTGCWII_WPAD_FS_BYTES) {
                for (k = 42; k < 48; ++k) e[k] = 0;
                if (gesture & RTSHAPE_GESTURE_NUNCHUK) rtdeliver_put_acc(e + 42, fs);
                else if (shaking == 2) rtdeliver_put_acc(e + 42, shake);
            }
#else
            (void)fs;
#endif
        }
    }
    return count;
}
#else
uint32_t rtgcwii_unified(struct rtgcwii* w, uint32_t channel, uint8_t* out, uint32_t entry_bytes, uint32_t count,
                         uint32_t now, uint32_t sample_ticks, int kpad_camera) {
    (void)w;
    (void)channel;
    (void)out;
    (void)entry_bytes;
    (void)count;
    (void)now;
    (void)sample_ticks;
    (void)kpad_camera;
    return 0;
}
uint32_t rtgcwii_wpad_status(struct rtgcwii* w, uint32_t channel, uint8_t* out, uint32_t now, int kpad_camera,
                             uint32_t format) {
    (void)w;
    (void)channel;
    (void)out;
    (void)now;
    (void)kpad_camera;
    (void)format;
    return 0;
}
#endif

/* Rumble (#658 step 3). The GameCube controller choice has no stand-in Wii
 * Remote to rumble: its game rumbles the ports itself (PADControlMotor). */
#ifndef RT_PAD_FORM_GAMECUBE
uint32_t rtgcwii_motor_source(const struct rtgcwii* w, uint32_t slot, int classic_remote) {
    uint32_t channel;
    if (slot >= RTGCWII_CHANNELS) return RTGCWII_MOTOR_NONE;
    /* A real Classic Controller playing as this slot's Wii Remote (its port
     * in the merged statuses, pad_classic_place). */
    for (channel = 0; channel < RTSRC_PORTS; ++channel) {
        if (!((w->classic.playing >> channel) & 1u) || w->classic.port[channel] != slot + 1u) continue;
        return classic_remote ? RTGCWII_MOTOR_REMOTE(channel) : RTGCWII_MOTOR_NONE;
    }
    if (w->ports_motor_off) return RTGCWII_MOTOR_NONE;
#if RTGCWII_USB_ONLY
    /* Default's USB pads: the port of the one playing this number. */
    if (w->usb_only) {
        const uint32_t port = rtgcwii_usb_port(w, slot);
        return ((w->src.present >> slot) & 1u) && port < RTGCWII_CHANNELS ? RTGCWII_MOTOR_PORT(port) : RTGCWII_MOTOR_NONE;
    }
#endif
    if (!((w->src.present >> slot) & 1u)) return RTGCWII_MOTOR_NONE;
    /* RiftPlay: the port that plays this number (none any more: no motor). */
    return w->shared ? RTGCWII_MOTOR_PORT(0u) + w->shared_port[slot] - 1u : RTGCWII_MOTOR_PORT(slot);
}

struct rtgcwii_motor_steps rtgcwii_motor(struct rtgcwii* w, uint32_t slot, uint32_t command, int allowed,
                                   enum rtslot_owner owner, uint32_t source) {
    struct rtgcwii_motor_steps out = {RTGCWII_MOTOR_NONE, RTGCWII_MOTOR_NONE};
    uint32_t to;
    if (slot >= RTGCWII_CHANNELS) return out;
    to = command != 0 && allowed && owner == RTSLOT_STANDIN ? source : RTGCWII_MOTOR_NONE;
    /* Wherever it went before, if not here now (off, or another motor). */
    if (w->motor_to[slot] != RTGCWII_MOTOR_NONE && w->motor_to[slot] != to) out.stop = w->motor_to[slot];
    out.start = (uint8_t)to;
    w->motor_to[slot] = (uint8_t)to;
    return out;
}

uint32_t rtgcwii_motor_check(struct rtgcwii* w, uint32_t slot, enum rtslot_owner owner, uint32_t source, int allowed) {
    uint32_t went;
    if (slot >= RTGCWII_CHANNELS) return RTGCWII_MOTOR_NONE;
    went = w->motor_to[slot];
    if (went == RTGCWII_MOTOR_NONE || (allowed && owner == RTSLOT_STANDIN && went == source)) return RTGCWII_MOTOR_NONE;
    w->motor_to[slot] = RTGCWII_MOTOR_NONE;
    return went;
}
#endif
