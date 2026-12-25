/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* GameCube controllers as Wii controllers (#587): with the game's own
 * setting on (off by default), each GameCube controller in port N stands in
 * on Wii Remote channel N-1, as a Classic Controller, a Wii Remote + Nunchuk
 * or a sideways Wii Remote (the build's form), for as long as it is plugged
 * in. The HOME Menu's stand-in (rthome.h) does the same for a moment; this
 * one stays.
 *
 * The stand-in is four layers (notes in #587): sources (rtsrc.h: each
 * controller, one sample per report), shapes (rtshape.h: a sample as the
 * Wii controller the game expects), slot ownership (rtslot.h: who holds
 * each slot, what the game was told) and delivery (rtdeliver.h: what the
 * game asked for, in its library's layout). This file joins them: the one
 * state the loader places, and the calls the pad blob's hooks make. Free of
 * the hardware, so the host tests run it. The state lives in MEM2 next to
 * the adapter driver's (the blob's context has no room for four ports), and
 * the context holds its address. */
#ifndef RIFTWII_RTGCWII_H
#define RIFTWII_RTGCWII_H

#include <stdint.h>

#include "rtslot.h"
#include "rtsrc.h"
#include "rtshape.h"
#include "rtdeliver.h"
#include "rtnative.h"

#define RTGCWII_CHANNELS 4u
/* Default's USB pads as Classic Controllers (rtgcwii.usb_only): the
 * Classic Controller form's builds with USB pads, where the pad code
 * fills rtgcwii.port_link. */
#if defined(RT_PAD_STANDIN) && !defined(RT_PAD_FORM_NUNCHUK) && !defined(RT_PAD_FORM_SIDEWAYS) && \
    !defined(RT_PAD_FORM_POINTING) && !defined(RT_PAD_FORM_GAMECUBE) && !defined(GCAD_ADAPTER_ONLY)
#define RTGCWII_USB_ONLY 1
#else
#define RTGCWII_USB_ONLY 0
#endif
#define RTGCWII_PAD_BYTES 12u

/* rtgcwii.info_answers: what the hooked WPADGetInfo(Async) gets on the
 * stand-in's channel. */
#define RTGCWII_INFO_BUSY 0u
#define RTGCWII_INFO_ANSWER 1u
#define RTGCWII_INFO_BLOCKING 2u

struct rtgcwii {
    struct rtslot slot;        /* who holds each Wii Remote slot, and what the game was told (rtslot.h) */
    struct rtsrc src;          /* each player's controller, one sample per report (rtsrc.h) */
    uint32_t hold[RTGCWII_CHANNELS];  /* each channel's Wii buttons now, in its shape */
    /* Each port's USB pad buttons beyond a GameCube controller's this read
     * (gcad_pad.extra), 0 for any other controller: pad_on_read's, for
     * rtgcwii_pads (the game's PADStatus has no room for them). */
    uint8_t extra[RTGCWII_CHANNELS];
    struct rtdeliver deliver;  /* what the game's KPAD read last got on each slot (rtdeliver.h) */
    /* Many games that take a Classic Controller never call PADRead (Kamen
     * Rider: Dragon Knight reads only through KPAD), so the adapter would
     * never be read: the blob then calls the game's PADRead itself, once a
     * frame, as that game's pack did. */
    uint32_t game_read;  /* when the game itself last called PADRead (low bit set), 0: never */
    uint32_t own_read;   /* when the blob last called it (low bit set), 0: never */
    uint32_t reading;    /* the blob's own PADRead call is under way */
    struct rtshape shape;  /* each slot's shape's motion: shake, pointer, camera (rtshape.h) */
    /* Where KPAD keeps each channel's camera switch (KPADEnableDPD's
     * code): the byte at kpad_dpd + channel * kpad_dpd_stride +
     * kpad_dpd_offset, 0: not found (the 2006 KPAD has none: the camera
     * counts as on in the pointing and Nunchuk forms, off in the sideways
     * form). Loader-filled. */
    uint32_t kpad_dpd, kpad_dpd_stride, kpad_dpd_offset;
    /* A 2006 KPAD game's WPADGetInfoAsync callback, answered for the
     * stand-in and told at the game's next KPAD read on that channel (as a
     * real Wii Remote's answer comes later), 0: none waiting. */
    uint32_t info_callback[RTGCWII_CHANNELS];
    /* RTGCWII_INFO_ANSWER: a 2006 KPAD game, whose WPADGetInfoAsync on the
     * stand-in's channel gets the stand-in's info (pad_on_info);
     * RTGCWII_INFO_BUSY: a later game, where it is busy (-2), so a blocking
     * WPADGetInfo (Mario Strikers Charged's, after its title) returns at once
     * instead of sleeping for a reply only a real Wii Remote sends; the game
     * skips its battery check. RTGCWII_INFO_BLOCKING: the hooked function is
     * a blocking WPADGetInfo with the request built in (Scarface: The World
     * Is Yours), which sleeps even with no Wii Remote there: busy before the
     * original runs (pad_info_first). Loader-filled. */
    uint32_t info_answers;
    /* The 2006 WPAD's connect callbacks (its games have no KPAD-level
     * one): the table of the channels' control blocks and the callback's
     * place in one, 0: none. Loader-filled. */
    uint32_t wpad_connect_table, wpad_connect_offset;
    /* The stand-in below KPAD (the Wii Remote forms), for a game that reads
     * WPAD itself (Punch-Out!!: WPADRead into its own pad manager): the data
     * format the game last asked for on each channel (WPADSetDataFormat,
     * answered for the stand-in), 0 until it asks. */
    uint32_t format[RTGCWII_CHANNELS];
    /* wpad_connect_table is the later WPAD's (find_wpad_connect_later): the
     * game's sleeps read the pads for the stand-in only while the game
     * itself is quiet (rtslot_quiet_due, pad_hook.c's pad_reads_at_sleep).
     * Loader-filled. */
    uint32_t wpad_connect_later;
    /* WPAD's extension callbacks (the game's, WPADSetExtensionCallback):
     * the table of the channels' control blocks and the callback's place in
     * one (just before the connect callback's), 0: none. Told the stand-in's
     * attachment after its "connected" (pad_tell_extension). Loader-filled. */
    uint32_t wpad_ext_table, wpad_ext_offset;
    /* The Wii's own GameCube ports in a game with no PADRead: the pad code
     * polls them itself (rtnative.h; `native.on` loader-filled). */
    struct rtnative native;
    /* The "GameCube controller" choice (#658, RT_PAD_FORM_GAMECUBE): each
     * channel's real Classic Controller, the source its port's PADStatus
     * comes from (rtsrc.h); in the Wii Remote forms, each one that plays as
     * a Wii Remote (pad_classic_place). Unused in the Classic Controller form. */
    struct rtsrc_classic classic;
    /* And the game's WPADSetDataFormat, called for a Classic Controller
     * reporting in a bare Wii Remote's format (rtslot_reconcile). 0: the
     * pad code doesn't read Classic Controllers in this game at all
     * (classic_route found no way to, or a hook it needs didn't go in), and
     * they stay the game's own (pad_classic_on). Loader-filled in the
     * GameCube controller and Wii Remote forms; 0 in the Classic Controller
     * form. */
    uint32_t classic_set_format;
    /* And the game's WPADRead, which the blob reads each Classic Controller
     * from itself (pad_classic_poll), 0: not used (then through the game's
     * KPAD read, classic_kpad, or not at all). Loader-filled as
     * classic_set_format is. */
    uint32_t classic_wpad_read;
    /* Where WPADRead isn't found: 1 when the pad code reads each Classic
     * Controller the game is shown nothing on through the game's own KPAD
     * read instead (its original, through the hook's replay slot, from the
     * game's thread: pad_classic_kpad_poll), 0: not. Loader-filled. When it
     * last did (low bit set), whether it is doing so now, and the room for
     * the one status it asks for (KPAD's biggest is 240 bytes, 2009-2010:
     * hbmsearch). */
    uint32_t classic_kpad;
    uint32_t classic_kpad_at;
    uint32_t classic_kpad_busy;  /* the thread doing that read (OSThread), 0: none */
    /* When that read last also looked at the channels the game doesn't
     * KPAD-read itself for a Classic Controller not yet known (low bit
     * set), 0: never (pad_classic_kpad_poll; CodeRabbit on #680). */
    uint32_t classic_discover_at;
    /* When the game's own KPAD read last read each channel (low bit set),
     * 0: never; a Classic Controller playing in a port the game is shown
     * its Wii Remote on is read by the pad code too once these stop
     * (pad_classic_kpad_poll; CodeRabbit on #670). */
    uint32_t classic_game_kpad[4];
    /* Each channel's data format, who set it and what the game asked for
     * (slot ownership's rules for slots RiftWii reads itself: rtslot.h). */
    struct rtslot_wpad classic_wpad;
    uint8_t classic_kpad_status[240];
    /* Rumble (#658 step 3, rtgcwii_motor): the game's Wii Remote rumble on a
     * slot the stand-in holds goes to the controller playing it. Loader-
     * filled: the console's rumble setting, WPAD's own small-data word
     * (nonzero while rumble is on; the loader hooks WPADControlMotor only
     * where it found that word, so 0 means no rumble hook), and the
     * game's PADControlMotor, which tells the Wii's own GameCube ports (0:
     * none; a game with no PADRead has the pad code's own polling carry the
     * motor bit, rtnative.motor). */
    uint32_t rumble_setting;
    uint32_t pad_control_motor;
    /* Settings > GameCube rumble Off: no GameCube controller rumbles, the
     * stand-in's included (loader-filled; 0: they may). */
    uint32_t ports_motor_off;
    /* Where each slot's rumble went (RTGCWII_MOTOR_*), 0: nowhere (off). */
    uint8_t motor_to[RTGCWII_CHANNELS];
    /* "Controllers act as" on Default (the Classic Controller form): the
     * stand-in plays USB pads only (port_link), each on the lowest
     * free Wii Remote number (rtgcwii_usb_place); every other port counts as
     * empty to it, so the game keeps that controller as a GameCube
     * controller. 0: every port, port N as Wii Remote N, as a chosen form or
     * a pack's.
     * Loader-filled; read only where RTGCWII_USB_ONLY (in every build's
     * struct, so the loader's layout is each build's). */
    uint32_t usb_only;
    /* With usb_only, by port: the USB link of the pad there (gcad's
     * port_source past the adapter's ports, 1 to 4), 0: none or not a USB
     * pad; filled at each PADRead. A USB pad is followed by its link, which
     * stays as the ports move (one that came before the adapter's controller
     * moves up a port when that one is ready). */
    uint8_t port_link[RTGCWII_CHANNELS];
    /* With usb_only, by Wii Remote number: the USB link it plays, 0: none
     * (rtgcwii_usb_place). */
    uint8_t usb_link[RTGCWII_CHANNELS];
    /* RiftPlay (Wii netplay): the stand-in only feeds this console's shared
     * Wii Remotes, which netplay reads through the pad code's hooks and
     * sends to every console. A console shares its first Wii Remotes, so a
     * controller in any port plays the lowest number that is free
     * (rtgcwii_share_ports), and the game's own PADRead and SIProbe find
     * every port empty, as another console's game knows nothing of them.
     * The loader also leaves out the game's connect and extension callbacks
     * (netplay tells every console's game the same). Loader-filled. */
    uint32_t shared;
    /* With shared, by Wii Remote number: the port it plays, plus one, 0:
     * none (rtgcwii_share_ports). */
    uint8_t shared_port[RTGCWII_CHANNELS];
};

/* At each PADRead, the four ports' statuses (12 bytes each) as the game
 * will see them (the adapter's already in): a port with a controller keeps
 * its status and its buttons move on one sample; a port with none for
 * `grace` ticks loses its channel's stand-in. A short gap (a wireless pad's
 * dropped report) never unplugs the player. */
void rtgcwii_pads(struct rtgcwii* w, const uint8_t* status, uint32_t now);

/* RiftPlay (rtgcwii.shared), before anything reads the ports: the four
 * ports' statuses and w->extra put in the order of the Wii Remote numbers
 * they play, so from here on port N is Wii Remote N as always. A controller
 * keeps its number while it plays (a dropped report included); a new one
 * takes the lowest number that no real controller and no other port holds.
 * One with no number left is dropped. */
void rtgcwii_share_ports(struct rtgcwii* w, uint8_t* status);

#if RTGCWII_USB_ONLY
/* Default's USB pads (usb_only), before rtgcwii_pads, which then plays
 * each number's USB pad (rtgcwii.usb_link) and nothing else, from
 * port_link. A USB pad keeps its number while it plays
 * (a dropped report and a move to another port included); a
 * new one takes the lowest number no other USB pad and no real controller
 * holds, and one whose number a real controller takes moves to the lowest
 * free one. None free: it waits, and the game sees it as a GameCube
 * controller meanwhile. */
void rtgcwii_usb_place(struct rtgcwii* w);
/* The port whose USB pad plays `channel` now, RTGCWII_CHANNELS: none. */
uint32_t rtgcwii_usb_port(const struct rtgcwii* w, uint32_t channel);
/* The ports of the USB pads playing the numbers in `channels` (one bit
 * each): what the game's PADRead and SIProbe are shown empty. */
uint32_t rtgcwii_usb_ports(const struct rtgcwii* w, uint32_t channels);
#endif

/* The Wii Remote + Nunchuk and sideways forms' buttons for a PADStatus
 * (rtshape_nunchuk_buttons, rtshape_sideways_buttons): in every build;
 * the forms' builds take theirs. */
uint32_t rtgcwii_map_nunchuk(const uint8_t* pad);
uint32_t rtgcwii_map_sideways(const uint8_t* pad);
uint32_t rtgcwii_map_pointing(const uint8_t* pad);

/* The game wants `channel`'s Wii Remote camera on (`mode` not 0) or off,
 * as KPAD's switch says (KPADEnableDPD, KPADDisableDPD): a game turns it on
 * for its pointer menus (Batman: The Brave and the Bold from its title
 * screen on), so the stand-in's pointer is shown while it is on, as well as
 * after the C-stick moves. */
void rtgcwii_camera(struct rtgcwii* w, uint32_t channel, uint32_t mode);

/* The stand-in's Wii Remote on `channel` in the build's shape (with a
 * Nunchuk, or sideways) at `now`, into `out`. The game's own KPAD read
 * takes the words (RTGCWII_TAKE_WORDS: newly pressed and let go against
 * what it last got) and the shake's step (RTGCWII_TAKE_STEP: its jump in
 * speed); a look takes neither and leaves them for that read: a raw report
 * (it has neither) takes 0, and the HOME Menu's stand-in's status in this
 * shape, whose buttons are its own, takes the step alone. Where the
 * stand-in isn't on, the buttons, stick and pointer are 0 (pointer hidden)
 * and both accelerometers read a still controller: 1 g along -Y. */
#define RTGCWII_TAKE_WORDS 1u
#define RTGCWII_TAKE_STEP 2u
/* Not a take: the form's own motion without a gesture playing over it, for
 * KPAD's raw samples, which put each sample's gesture in at its own time. */
#define RTGCWII_NO_GESTURE 4u
void rtgcwii_wii_remote(struct rtgcwii* w, uint32_t channel, uint32_t now, struct rtshape_out* out, uint32_t takes);

/* The same as the game's KPAD read takes them, in the Nunchuk shape
 * (rtshape_nunchuk) or the sideways one (rtshape_sideways), whatever the
 * build's form: the host tests take each. */
void rtgcwii_nunchuk(struct rtgcwii* w, uint32_t channel, uint32_t now, struct rtshape_out* out);
void rtgcwii_sideways(struct rtgcwii* w, uint32_t channel, uint32_t now, struct rtshape_out* out);
#ifdef RT_PAD_FORM_POINTING
/* The pointing Wii Remote on `channel` for the game's KPAD read (the words
 * taken, the shake's step too): rtshape_pointing's state, all 0 where the
 * stand-in isn't on. Built only with RT_PAD_FORM_POINTING. */
void rtgcwii_pointing(struct rtgcwii* w, uint32_t channel, struct rtshape_out* out);
#endif

/* The stand-in's Classic Controller on `channel`, for the game's KPAD read:
 * its hold, trig (newly pressed since the game last got it) and release
 * words, the same for every read until the next sample, and its sticks and
 * triggers as numerators over RTHOME_AXIS_FULL (rthome_classic_axes), in
 * #587's default layout (rtshape_classic_buttons). */
void rtgcwii_classic(struct rtgcwii* w, uint32_t channel, uint32_t* hold, uint32_t* trig, uint32_t* release,
                     int32_t axes[6]);

/* Its buttons alone, for a raw status (KPADGetUnifiedWpadStatus), which
 * moves nothing on; 0 where the stand-in doesn't answer. */
uint32_t rtgcwii_hold(const struct rtgcwii* w, uint32_t channel);

/* Its sticks and triggers alone, as rtgcwii_classic gives them, for a raw
 * status too (moving nothing on). Only where the stand-in answers
 * (rtgcwii_on): the caller checks. */
void rtgcwii_classic_axes(const struct rtgcwii* w, uint32_t channel, int32_t axes[6]);

/* At a KPAD read or WPADProbe: whether the blob should call the game's
 * PADRead now (and, if so, notes the time it does). Only when the game
 * hasn't called it itself within 50 ms, and at most every 8 ms (about once
 * a frame). Times are compared unsigned, and a read by the game that has
 * gone stale is forgotten: the time base's low word passes its halfway
 * mark every 35 s, and a signed difference from a read that long ago
 * turned negative and looked recent (Dragon Knight called PADRead once at
 * start-up, and its save screens then took no presses). */
int rtgcwii_should_read(struct rtgcwii* w, uint32_t now, uint32_t ticks_per_ms);

/* PADRead ran at `now`; `own`: the blob's own call (rtgcwii_should_read),
 * else the game's. */
void rtgcwii_read_by(struct rtgcwii* w, uint32_t now, int own);

/* The stand-in's raw status on `channel` (the Wii Remote forms) into `out`,
 * for a game that reads WPAD itself: its form's buttons and acceleration
 * and, while the camera is on (KPAD's switch, `kpad_camera`, or a data
 * format with the camera that the game asked for), the pointer as the two
 * dots; exactly as long as `format`, the data format the game's buffer was
 * sized for (WPADRead copies that format's size). The caller takes it
 * (rtgcwii_read_format) before anything in the read can run the game's
 * code: a connect or extension callback there may ask for a longer format,
 * which counts from the next read. Returns the bytes written, 0 (none) where the
 * stand-in isn't on. In the Classic Controller form it writes nothing. */
uint32_t rtgcwii_wpad_status(struct rtgcwii* w, uint32_t channel, uint8_t* out, uint32_t now, int kpad_camera,
                             uint32_t format);

/* The data format a game's WPADRead on `channel` is sized for, for
 * rtgcwii_wpad_status: the one the stand-in has (w->format), or a shorter
 * one the game is still asking for (its WPADSetDataFormat under way, as
 * the Classic Controllers' slot state notes it: rtslot_game_asks). Taken
 * as WPADRead starts, before WPAD's own read (pad_wread_format), with
 * interrupts off. */
uint32_t rtgcwii_read_format(const struct rtgcwii* w, uint32_t channel);

/* KPADGetUnifiedWpadStatus's raw samples for the stand-in's channel, newest
 * first: `count` entries of `entry_bytes` (the raw report, then its data
 * format in the entry's last-but-one byte), each `sample_ticks` older than
 * the one before, so a shake swings through them as a real Wii Remote's
 * samples do (Donkey Kong Country Returns' "shake to start" reads these,
 * not KPAD's statuses). In the Nunchuk form they always carry the
 * Nunchuk's part, as a real one's do. 0 when the channel isn't the
 * stand-in's (nothing written). */
uint32_t rtgcwii_unified(struct rtgcwii* w, uint32_t channel, uint8_t* out, uint32_t entry_bytes, uint32_t count,
                         uint32_t now, uint32_t sample_ticks, int kpad_camera);

/* --- Rumble (#658 step 3): the stand-in's output direction. A game
 * rumbles a Wii Remote with WPADControlMotor (on or off; a game that wants
 * it weaker turns it on and off quickly, and those pulses go through as
 * they are). On a slot the stand-in holds, that reaches the controller
 * playing it: the GameCube controller in the slot's port, on the adapter, a
 * USB pad or the Wii's own port (a WaveBird has no motor, and the adapter
 * drives its motors only with its second plug in: gcad_rumble). A real Wii
 * Remote holding the slot rumbles itself (the original runs); the HOME
 * Menu's stand-in and an empty slot rumble nothing. */
#define RTGCWII_MOTOR_NONE 0u
#define RTGCWII_MOTOR_PORT(port) (1u + (port))            /* the GameCube controller in a port */
#define RTGCWII_MOTOR_REMOTE(channel) (5u + (channel))    /* the Wii Remote on a channel (a Classic Controller's own) */
#define RTGCWII_MOTOR_IS_PORT(to) ((to) >= RTGCWII_MOTOR_PORT(0) && (to) < RTGCWII_MOTOR_PORT(RTGCWII_CHANNELS))
#define RTGCWII_MOTOR_IS_REMOTE(to) ((to) >= RTGCWII_MOTOR_REMOTE(0) && (to) < RTGCWII_MOTOR_REMOTE(RTGCWII_CHANNELS))

/* The motor that plays `slot` now (RTGCWII_MOTOR_*): a real Classic
 * Controller placed on it (the Wii Remote choices, pad_classic_place) has
 * none of its own, so its Wii Remote's where `classic_remote`, else none;
 * otherwise the GameCube controller in the slot's port, while one is
 * there and GameCube rumble isn't off (ports_motor_off). */
uint32_t rtgcwii_motor_source(const struct rtgcwii* w, uint32_t slot, int classic_remote);

/* What to do with motors: turn `stop` off, then `start` on (RTGCWII_MOTOR_*,
 * 0: nothing). */
struct rtgcwii_motor_steps {
    uint8_t stop;
    uint8_t start;
};

/* The game's WPADControlMotor(`slot`, `command`), nonzero for on. On goes
 * only to the stand-in's own controller (`owner` RTSLOT_STANDIN, its motor
 * `source`: rtgcwii_motor_source) while the console's rumble setting is on
 * (`allowed`), and is told again at every call (the game's own
 * PADControlMotor may have stopped it meanwhile). Off goes wherever the
 * slot's rumble went, whoever holds the slot now, so nothing is left
 * rumbling; a slot whose rumble went nowhere has nothing to turn off. */
struct rtgcwii_motor_steps rtgcwii_motor(struct rtgcwii* w, uint32_t slot, uint32_t command, int allowed,
                                   enum rtslot_owner owner, uint32_t source);

/* At each PADRead, for each slot: its rumble's motor where that no longer
 * plays the slot (the stand-in gave it up to a real Wii Remote, its
 * controller was pulled out or moved, the console's rumble setting went
 * off), to be turned off (and forgotten); 0: none. */
uint32_t rtgcwii_motor_check(struct rtgcwii* w, uint32_t slot, enum rtslot_owner owner, uint32_t source, int allowed);

/* --- The layers' names as the hooks and tests knew them before the
 * restructure. */
#define RTGCWII_NO_ERROR RTSLOT_NO_ERROR
#define RTGCWII_EMPTY_READS RTSLOT_EMPTY_READS
#define RTGCWII_RETELLS RTSLOT_RETELLS
#define rtgcwii_probed(w, channel, result) rtslot_probed(&(w)->slot, (channel), (result))
#define rtgcwii_probe_count(w, channel) rtslot_probe_count(&(w)->slot, (channel))
#define rtgcwii_real_check_due(w, now, ticks_per_ms) rtslot_real_check_due(&(w)->slot, (now), (ticks_per_ms))
#define rtgcwii_on(w, channel) rtslot_on(&(w)->slot, (channel))
#define rtgcwii_shaped(w) rtslot_shaped(&(w)->slot)
#define rtgcwii_home_took(w, channel) rtslot_home_took(&(w)->slot, (channel))
#define rtgcwii_home_keeps_shape(w, channel) rtslot_home_keeps_shape(&(w)->slot, (channel))
#define rtgcwii_connect_change(w, leave, join) rtslot_connect_change(&(w)->slot, (leave), (join))
#define rtgcwii_not_told(w, channel) rtslot_not_told(&(w)->slot, (channel))
#define rtgcwii_still_told(w, channel) rtslot_still_told(&(w)->slot, (channel))
#define rtgcwii_next_change(w, skip, keep, channel, reason) rtslot_next_change(&(w)->slot, (skip), (keep), (channel), (reason))
#define rtgcwii_kpad_read(w, channel, result, error, now) rtslot_kpad_read(&(w)->slot, (channel), (result), (error), (now))
#define rtgcwii_heard(w, channel) rtslot_heard(&(w)->slot, (channel))
#define rtgcwii_wii_read(w, now) rtslot_wii_read(&(w)->slot, (now))
#define rtgcwii_quiet_due(w, now, ticks_per_ms) rtslot_quiet_due(&(w)->slot, (now), (ticks_per_ms))
#define rtgcwii_retell(w, now) rtslot_retell(&(w)->slot, (now))
#define RTGCWII_SHAKE_G RTSHAPE_SHAKE_G
#define RTGCWII_SHAKE_VALUE RTSHAPE_SHAKE_VALUE
#define RTGCWII_SHAKE_FLIP RTSHAPE_SHAKE_FLIP
#define RTGCWII_SHAKE_PERIOD RTSHAPE_SHAKE_PERIOD
#define RTGCWII_SHAKE_SPEED RTSHAPE_SHAKE_SPEED
#define RTGCWII_SHAKE_TOP RTSHAPE_SHAKE_TOP
#define RTGCWII_POINTER_STEP RTSHAPE_POINTER_STEP
#define RTGCWII_POINTER_EDGE RTSHAPE_POINTER_EDGE
#define RTGCWII_TILT_SIN RTSHAPE_TILT_SIN
#define RTGCWII_TICKS_PER_FRAME RTSHAPE_TICKS_PER_FRAME
#define RTGCWII_POINTER_GAP_FRAMES RTSHAPE_POINTER_GAP_FRAMES
#define rtgcwii_float_bits rtdeliver_float_bits
#define RTGCWII_WPAD_CORE_BYTES RTDELIVER_WPAD_CORE_BYTES
#define RTGCWII_WPAD_FS_BYTES RTDELIVER_WPAD_FS_BYTES
#define RTGCWII_WPAD_ERR RTDELIVER_WPAD_ERR
#define RTGCWII_ACC_G RTDELIVER_ACC_G
#define RTGCWII_FS_STICK_FULL RTDELIVER_FS_STICK_FULL
#define RTGCWII_DOT_RANGE_X RTDELIVER_DOT_RANGE_X
#define RTGCWII_DOT_RANGE_Y RTDELIVER_DOT_RANGE_Y
#define RTGCWII_DOT_APART RTDELIVER_DOT_APART
#define RTGCWII_DOT_SIZE RTDELIVER_DOT_SIZE

#endif
