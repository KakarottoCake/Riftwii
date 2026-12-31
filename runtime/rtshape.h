/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Shapes, the second of the stand-in's four layers (sources, shapes, slot
 * ownership, delivery; notes in #587): a controller's samples (rtsrc) as
 * the Wii controller the game expects. Each shape is a button layout plus
 * whatever motion the Wii controller has that the controller doesn't: the
 * shake (a button held), the pointer (the C-stick) and the sideways Wii
 * Remote's tilt. Only the shapes know a layout; ownership and delivery
 * never look at a controller's buttons. The build picks the shape today
 * (RT_PAD_FORM_NUNCHUK, RT_PAD_FORM_SIDEWAYS, else the Classic Controller);
 * a game's own layout (a stand-in pack's layout file, the player's own:
 * riftwii/padlayout.hpp) replaces the form's built-in one as a table, and
 * can swap the two sticks' jobs (struct rtshape's layout). Free of
 * the hardware, so the host tests run it. */
#ifndef RIFTWII_RTSHAPE_H
#define RIFTWII_RTSHAPE_H

#include <stdint.h>

#include "rtsrc.h"

#define RTSHAPE_PORTS RTSRC_PORTS

/* The shake: all three axes swing between +RTSHAPE_SHAKE_G and
 * -RTSHAPE_SHAKE_G as a trapezoid, moving every count: a ramp in odd sixths
 * of the peak (+-5, +-3, +-1), crossing zero between counts (so it comes
 * back below 3 g, as Donkey Kong Country Returns' "shake to start" wants,
 * but is never exactly at rest mid-shake: an all-zero raw sample reads as a
 * Nunchuk with no calibration), and a flat top of RTSHAPE_SHAKE_TOP counts
 * at each end (so
 * a frame's read always sees the peak: 3.4 g is past the 3.2 g Batman: The
 * Brave and the Bold checks for its heavy attacks, 2.0 g for the Nunchuk).
 * Moving every count, not held still between flips, is what Wario Land:
 * Shake It!'s earthquake punch checks for: acceleration and speed that
 * change frame after frame, as a hand's (and Dolphin's emulated) shake
 * does. The count advances every shake_flip / RTSHAPE_SHAKE_FLIP ticks (the
 * loader's 33-40 ms a flip, so a swing of RTSHAPE_SHAKE_PERIOD counts is
 * about 6-8 Hz), or every sample with no shake_flip. acc_speed is a
 * steady RTSHAPE_SHAKE_SPEED while shaking: the change from one count to
 * the next on the ramp. Numerators over RTHOME_AXIS_FULL (256: 1 g). */
#define RTSHAPE_SHAKE_G 870
#define RTSHAPE_SHAKE_VALUE 1508  /* |(3.4, 3.4, 3.4)| g */
#define RTSHAPE_SHAKE_FLIP 4u     /* counts a shake_flip */
#define RTSHAPE_SHAKE_PERIOD 18u  /* counts a whole swing: two tops and two ramps */
#define RTSHAPE_SHAKE_RAMP 6      /* the peak in ramp sixths */
#define RTSHAPE_SHAKE_TOP 3u      /* counts held at each peak */
#define RTSHAPE_SHAKE_SPEED 502   /* |(1.13, 1.13, 1.13)| g: one ramp step */
/* A game's own layout can tune the shake (#658 step 5, part 3: struct
 * rtshape's shake_burst and shake_peak): a burst plays shake_burst frames
 * of swing per press, then rests RTSHAPE_BURST_REST_FRAMES frames before
 * the next while the button stays held, each burst starting the other way
 * round (de Blob refuses the same direction every time); the peak is
 * shake_peak over RTHOME_AXIS_FULL instead of RTSHAPE_SHAKE_G. */
#define RTSHAPE_BURST_REST_FRAMES 8u
/* Full C-stick moves the pointer this much a sample (the screen is two
 * RTHOME_POINTER_FULL wide, so about a second across), and it stays inside
 * +-RTSHAPE_POINTER_EDGE, so the cursor never leaves the screen. */
#define RTSHAPE_POINTER_STEP 143
#define RTSHAPE_POINTER_EDGE 3891
/* The sideways form's tilt: the C-stick held right turns the Wii Remote as
 * a wheel steering right, gravity from -Y towards -Z (Dolphin's emulated
 * sideways Wii Remote, Excite Truck's tutorial, 22 Nov): full C-stick is
 * sin 55 degrees of it, over RTHOME_AXIS_FULL. */
#define RTSHAPE_TILT_SIN 210

/* A layout's table (struct rtshape's layout): a word per GameCube button,
 * bits 0-12 of a sample's button word (bit 7 is none). */
#define RTSHAPE_LAYOUT_BUTTONS 13u
/* A button's shake: the Wii Remote's, the Nunchuk's, or both (a plain
 * `shake`; the forms without a Nunchuk shake on either bit). */
#define RTSHAPE_LAYOUT_SHAKE_REMOTE 0x80000000u
#define RTSHAPE_LAYOUT_SHAKE_NUNCHUK 0x40000000u
#define RTSHAPE_LAYOUT_SHAKE (RTSHAPE_LAYOUT_SHAKE_REMOTE | RTSHAPE_LAYOUT_SHAKE_NUNCHUK)
#define RTSHAPE_STICKS_SWAP 1u
/* A button's gesture (#658 step 5, part 4: a recorded motion a press plays
 * once): its number in struct rtshape's gesture table plus 1, in these
 * bits of its word; 0 for none. */
#define RTSHAPE_LAYOUT_GESTURE 0x0F000000u
#define RTSHAPE_LAYOUT_GESTURE_SHIFT 24u
#define RTSHAPE_GESTURES 8u

/* A gesture as the loader puts it beside the stand-in's state: `moments`
 * moments `ticks` apart (the time base's), each the Wii Remote's x, y, z
 * (RTSHAPE_GESTURE_REMOTE), the Nunchuk's (RTSHAPE_GESTURE_NUNCHUK) or the
 * Wii Remote's then the Nunchuk's (both), over RTHOME_AXIS_FULL; with
 * RTSHAPE_GESTURE_LOOP it plays again from the start while its button is
 * still held. */
#define RTSHAPE_GESTURE_REMOTE 1u
#define RTSHAPE_GESTURE_NUNCHUK 2u
#define RTSHAPE_GESTURE_LOOP 4u
/* A gesture that ended stays this many frames for KPAD's raw samples from
 * before its end, and a long loop keeps at least this much of its past
 * when its start moves on by whole rounds (once it's RTSHAPE_GESTURE_REBASE
 * ticks old, about 18 s); a moment within RTSHAPE_GESTURE_STILL of 1 g
 * (over RTHOME_AXIS_FULL) is still enough for KPAD's tilt reading. */
#define RTSHAPE_GESTURE_KEPT_FRAMES 8u
#define RTSHAPE_GESTURE_REBASE 0x40000000u
#define RTSHAPE_GESTURE_STILL 51
struct rtshape_gesture {
    uint32_t moments;
    uint32_t ticks;
    uint32_t flags;
    const int16_t* samples;
};

/* A layout's contexts (riftwii/padlayout.hpp: layouts by situation, and
 * chords, a layout while a button is held): at most RTSHAPE_CONTEXTS, each
 * with its condition and its whole table. `when` is one of RTSHAPE_WHEN_*
 * (the same numbers as GcWhen), with RTSHAPE_WHEN_POINTER where `address`
 * holds a pointer and the value is at it + `offset`. */
#define RTSHAPE_CONTEXTS 4u
#define RTSHAPE_WHEN_NONE 0u
#define RTSHAPE_WHEN_HELD 1u      /* any of `value`'s buttons held (a sample's bits, RTSHAPE_HELD_STICK_*) */
#define RTSHAPE_WHEN_EQUAL 2u     /* the memory value == `value` */
#define RTSHAPE_WHEN_NOT_EQUAL 3u /* the memory value != `value` */
#define RTSHAPE_WHEN_ANY_BITS 4u  /* the memory value & `value` not 0 */
#define RTSHAPE_WHEN_KIND 0xFFu
#define RTSHAPE_WHEN_POINTER 0x100u
/* The held condition's bits beside a sample's buttons: the control stick
 * past half way. */
#define RTSHAPE_HELD_STICK_LEFT (1u << 16)
#define RTSHAPE_HELD_STICK_RIGHT (1u << 17)
#define RTSHAPE_HELD_STICK_UP (1u << 18)
#define RTSHAPE_HELD_STICK_DOWN (1u << 19)

struct rtshape_context {
    uint32_t when;     /* RTSHAPE_WHEN_*, | RTSHAPE_WHEN_POINTER */
    uint32_t bytes;    /* a memory value's size: 1, 2 or 4 */
    uint32_t address;  /* the value's (or the pointer's) address */
    uint32_t offset;   /* added to the pointer */
    uint32_t value;    /* the value, the mask, or the held buttons */
    uint32_t layout[RTSHAPE_LAYOUT_BUTTONS];
    uint32_t sticks;   /* RTSHAPE_STICKS_SWAP */
};

/* The hands that shake, each on its own: slot i's Wii Remote is hand i, its
 * Nunchuk hand RTSHAPE_NUNCHUK_HAND(i). A layout can put each on a button of
 * its own (`shake remote`, `shake nunchuk`), and one can start while the
 * other still swings. */
#define RTSHAPE_HANDS (2u * RTSHAPE_PORTS)
#define RTSHAPE_NUNCHUK_HAND(i) (RTSHAPE_PORTS + (i))

/* The motion each slot's shape keeps between samples. */
struct rtshape {
    uint32_t pointer_show;                  /* ticks the pointer stays shown after the C-stick (loader-filled) */
    int32_t pointer[RTSHAPE_PORTS][2];      /* each slot's pointer, x and y over RTHOME_POINTER_FULL */
    uint32_t pointer_moved[RTSHAPE_PORTS];  /* when the C-stick last moved it (low bit set), 0: never */
    uint32_t shake[RTSHAPE_HANDS];          /* each hand's shake's count while its button is held, 0: not held */
    /* The shake's rhythm by time, not by samples (a game that reads more
     * often would shake faster): when its button went down (low bit set),
     * which hands stepped since a read last took it (one bit each), and the
     * ticks between steps (loader-filled; 0: every RTSHAPE_SHAKE_FLIP
     * samples). */
    uint32_t shake_from[RTSHAPE_HANDS];
    uint32_t shake_jump;
    uint32_t shake_flip;
    uint32_t camera;  /* slots whose Wii Remote camera the game wants on (KPAD's switch), one bit each */
    /* The pointing form moves its pointer by time: when its motion was last
     * counted up to (low bit set, 0: not since the camera came on or the
     * controller was plugged in), and the part of a step not moved yet on
     * each axis, so neither close samples nor a slight push lose movement.
     * In every build, so the state's layout is the same for all of them. */
    uint32_t pointer_at[RTSHAPE_PORTS];
    int32_t pointer_rest[RTSHAPE_PORTS][2];
    /* The sideways form's pointer: a real sideways Wii Remote isn't aimed
     * at the screen, so with the camera on its pointer is off screen unless
     * the player wants it (Super Paper Mario's Tippi and Metroid: Other M's
     * first person come on whenever the pointer is seen). L tapped alone
     * turns it on to stay (pointer_on) and off again; the C-stick shows it
     * for pointer_show ticks after it moves. pointer_l: L is down, and
     * pointer_l_spoiled: something else was pressed with it (the GameCube
     * combo), so letting go doesn't turn it. One bit each. In every build. */
    uint32_t pointer_on;
    uint32_t pointer_l;
    uint32_t pointer_l_spoiled;
    /* The game's HOME Menu runs (set by the pad code before each sample,
     * from rthome_menu_runs): the Nunchuk and sideways forms' pointer
     * follows the control stick, not the C-stick, so every player's hand
     * in that menu moves with the same stick as the hand of whoever opened
     * it (the HOME Menu's own stand-in has its pointer there; Grant, 5 Dec
     * console run, Mario Kart Wii). In every build, as above. */
    uint32_t menu;
    /* The sideways form's A and B (its 2 and 1) as the Wii Remote's A and
     * B while that menu runs (rtshape_sideways_menu): two bits a slot (A,
     * then B, at slot * 2), ab_down for held, ab_menu for a press that
     * began while the menu ran. In every build, as above. */
    uint32_t ab_down;
    uint32_t ab_menu;
    /* The game's own layout (#658 step 5: a stand-in pack's layout file and
     * the player's own, riftwii/padlayout.hpp), loader-filled. layout_on 0:
     * the form's built-in layout. Otherwise, for each GameCube button by its
     * bit in a sample's button word, the Wii buttons it presses in this
     * build's form, RTSHAPE_LAYOUT_SHAKE's bits where it shakes; and
     * layout_sticks's RTSHAPE_STICKS_SWAP: the control stick does the
     * C-stick's built-in job and the C-stick the control stick's. The
     * layout that plays on a slot is this one or the context rtshape_pick
     * chose for it. */
    uint32_t layout_on;
    uint32_t layout[RTSHAPE_LAYOUT_BUTTONS];
    uint32_t layout_sticks;
    /* Its contexts, in the file's order, and which plays on each slot now:
     * 0 the plain layout, n context n - 1 (rtshape_pick, once a sample).
     * Loader-filled: `context` points at `contexts` entries the loader
     * puts after the stand-in's state, only for a layout that has some, so
     * every other launch spends no memory on them (0 and none). */
    uint32_t contexts;
    const struct rtshape_context* context;
    uint32_t active[RTSHAPE_PORTS];
    /* The layout's shake (part 3), loader-filled: shake_burst frames of
     * swing per press (0: the held wave, as without a layout), the peak
     * (0: RTSHAPE_SHAKE_G). Its speed is shake_flip's, set by the loader.
     * Per hand: when the burst began (low bit set, 0: none playing), which
     * way the latest one started, whether its button was let go since it
     * began, and whether it was pressed again after that (one bit each). */
    uint32_t shake_burst;
    uint32_t shake_peak;
    uint32_t burst_from[RTSHAPE_HANDS];
    uint32_t shake_sign;
    uint32_t burst_up;
    uint32_t burst_again;
    /* The layout's gestures (part 4), loader-filled: `gesture` points at
     * `gestures` tables the loader puts beside the state with their samples,
     * only for a layout that names some. Per slot: the gesture playing (its
     * number + 1, 0: none), when it began (low bit set; a long loop moves
     * it on by whole rounds), its moment at the latest sample, the GameCube
     * buttons held then (a press is a button held now and not then), how
     * many rounds it plays (a looping one held at a round's end plays
     * another), and the one before it (the one that ended, or the one a new
     * press cut short) with its own start and rounds, for KPAD's raw samples
     * from before then. In every build. */
    uint32_t gestures;
    const struct rtshape_gesture* gesture;
    uint32_t gesture_play[RTSHAPE_PORTS];
    uint32_t gesture_from[RTSHAPE_PORTS];
    uint32_t gesture_at[RTSHAPE_PORTS];
    uint32_t gesture_down[RTSHAPE_PORTS];
    uint32_t gesture_rounds[RTSHAPE_PORTS];
    uint32_t gesture_ended[RTSHAPE_PORTS];
    uint32_t gesture_ended_from[RTSHAPE_PORTS];
    uint32_t gesture_ended_rounds[RTSHAPE_PORTS];
};

/* A Wii controller at one moment, in the Wii's own terms: the buttons,
 * the Nunchuk's stick, both accelerometers and the pointer, all
 * numerators over RTHOME_AXIS_FULL but the pointer's (over
 * RTHOME_POINTER_FULL). The words (hold, trig, release) are delivery's:
 * newly pressed is against what the game last got. */
struct rtshape_out {
    uint32_t hold, trig, release;
    int32_t stick[2];
    int32_t acc[3], acc_value, acc_speed;           /* the Wii Remote's */
    int32_t fs_acc[3], fs_acc_value, fs_acc_speed;  /* the Nunchuk's */
    int32_t pointer[2];
    int pointer_shown;  /* the game has the camera on, or the C-stick moved it within pointer_show ticks */
    /* The Wii Remote's tilt as the 2007 and later KPAD reports it beside
     * acc (KPADStatus' acc_vertical), cos and sin over RTHOME_AXIS_FULL:
     * KPAD works it out from acc as (sqrt(x^2 + y^2), -z) over acc's length,
     * so a game that reads it (New Super Mario Bros. Wii's tilting platforms,
     * Fluidity) sees the tilt acc has. From the tilt alone, not the shake:
     * KPAD skips samples far from 1 g. Level: (RTHOME_AXIS_FULL, 0). */
    int32_t vertical[2];
#ifdef RT_PAD_FORM_POINTING
    /* The Wii Remote's acc before any shake (its tilt, at rest
     * (0, -RTHOME_AXIS_FULL, 0)): the raw samples' shake at other moments
     * turns with it (rtshape_shake_at). The sideways form tilts about X
     * alone, so vertical holds its tilt; the Nunchuk form never tilts. */
    int32_t tilt[3];
    /* The pointing form's roll as the camera sees it (KPAD's horizon: the
     * line between the sensor bar's lights), cos and sin over
     * RTHOME_AXIS_FULL: a game with the pointer may read its twist there. */
    int32_t horizon[2];
#endif
};

/* The buttons in each shape's default layout (#587), as KPADStatus' hold
 * word has them. Classic: the control stick and C-stick as the two
 * sticks, A B X Y as a b x y, L and R as themselves, Z as ZR, Start as +,
 * the D-pad as the D-pad. Wii Remote + Nunchuk: A and B as A and B, Y as
 * 2, Z as -, Start as +, the D-pad as the D-pad, L as the Nunchuk's Z and
 * R as its C (each also from its analog trigger, pushed about a fifth of
 * the way, as a Nunchuk's buttons need no hard press); X is the shake.
 * Sideways: A as 2, B as 1, X as A, Y as B, Z as -, Start as +, and the
 * D-pad and the control stick (past half way) as the Wii Remote's D-pad
 * turned as the screen shows it held sideways (D-pad on the left: screen
 * left is the remote's Up, right its Down, up its Right, down its Left);
 * R is the shake, L the pointer's switch (rtshape_step; no Wii Remote
 * button). */
uint32_t rtshape_classic_buttons(const struct rtsrc_sample* p);
uint32_t rtshape_nunchuk_buttons(const struct rtsrc_sample* p);
uint32_t rtshape_sideways_buttons(const struct rtsrc_sample* p);
#ifdef RT_PAD_FORM_SIDEWAYS
/* Slot `port`'s sideways buttons `hold` (rtshape_sideways_buttons) with
 * the game's HOME Menu in mind: a press of A or B that began while the
 * menu runs (rtshape.menu) is the Wii Remote's A or B, the buttons that
 * menu takes, not 2 or 1, until it is let go (Grant, 13 Dec console run:
 * a DualSense's Circle, the GameCube A, picked nothing in Super Paper
 * Mario's HOME Menu). A press that began outside it keeps its 2 or 1 until
 * let go, so the press that closes the menu doesn't reach the game as a 2,
 * nor one held from the game pick in the menu. */
uint32_t rtshape_sideways_menu(struct rtshape* sh, uint32_t port, uint32_t hold);
#endif
/* Pointing (#587, 22 Nov: a Wii Remote held upright, pointed at the
 * screen, no Nunchuk): A as A, B as B, X as 1, Y as 2, Z as -, Start as +,
 * the D-pad as the D-pad (not turned); the control stick is the pointer,
 * the C-stick tilts it, R shakes it, L nothing (rtshape_pointing). */
uint32_t rtshape_pointing_buttons(const struct rtsrc_sample* p);

/* The buttons this build's form presses for sample `p`: the game's own
 * layout where the loader gave one (layout_on), else the form's built-in
 * one above (the Classic Controller's without a Wii Remote form). */
uint32_t rtshape_buttons(const struct rtshape* sh, uint32_t port, const struct rtsrc_sample* p);

/* Once a sample, from `port`'s sample as its controller gave it (before any
 * stick swap): which of the layout's contexts plays (the first whose
 * condition holds, else the plain layout). Nothing without contexts. */
void rtshape_pick(struct rtshape* sh, uint32_t port, const struct rtsrc_sample* raw);

#if !defined(RT_TARGET_PPC) && !defined(RT_PAD_FORM_GAMECUBE)
/* Host tests: the game's memory a context reads, a buffer standing for the
 * `rtshape_test_memory_bytes` bytes from `rtshape_test_memory_at` (big-endian,
 * as the Wii's). Outside it, nothing matches. */
extern const uint8_t* rtshape_test_memory;
extern uint32_t rtshape_test_memory_at;
extern uint32_t rtshape_test_memory_bytes;
#endif

/* The game's own layout's sticks on sample `p`, before anything reads it:
 * with RTSHAPE_STICKS_SWAP the control stick and the C-stick trade places,
 * so each does the other's built-in job (Excite Truck's tilt on the main
 * stick). The triggers stay as they are. */
void rtshape_layout_sticks(const struct rtshape* sh, uint32_t port, struct rtsrc_sample* p);

/* The pointing form's pointer moves by time: a frame (1/60 s) of the Wii's
 * time base (60.75 MHz), and the longest gap between two samples that
 * still counts in full. */
#define RTSHAPE_TICKS_PER_FRAME 1012500u
#define RTSHAPE_POINTER_GAP_FRAMES 4u

/* Once a sample, the build's shape's motion on `port`: the pointer follows
 * the C-stick (in the sideways shape only while the game has the camera
 * on: else the C-stick tilts, and L tapped alone switches the pointer on
 * and off), and the shake counts while its button is held. Nothing in the
 * Classic shape. */
void rtshape_step(struct rtshape* sh, uint32_t port, const struct rtsrc_sample* p, uint32_t now);

/* A repeated sample (a wireless pad's dropped report, rtsrc's
 * RTSRC_REPEAT): only the gesture playing moves on by time, so a short one
 * ends when it should; the buttons, as held
 * already, press nothing new. Nothing without gestures. */
void rtshape_gesture_tick(struct rtshape* sh, uint32_t port, uint32_t now);

/* `port`'s controller unplugged: its shake and pointer's last move are
 * forgotten (an old mark never reads as recent after the time base wraps). */
/* A controller newly plugged in on `port`, its first sample `s`: in the
 * sideways form, an L already held is no tap of the pointer switch. */
void rtshape_arrived(struct rtshape* sh, uint32_t port, const struct rtsrc_sample* s);
void rtshape_reset(struct rtshape* sh, uint32_t port);

/* The game wants `port`'s Wii Remote camera on (`mode` not 0) or off, as
 * KPAD's switch says (KPADEnableDPD, KPADDisableDPD): a game turns it on
 * for its pointer menus (Batman: The Brave and the Bold from its title
 * screen on), so the pointer is shown while it is on, as well as after the
 * C-stick moves. */
void rtshape_camera(struct rtshape* sh, uint32_t port, uint32_t mode);

/* A controller held still with nothing pressed: both accelerometers 1 g
 * along -Y (as KPAD reports a real one at rest), stick and pointer centred,
 * the pointer hidden. The words are left alone. */
void rtshape_rest(struct rtshape_out* out);

/* The Wii Remote + Nunchuk's motion on `port` from sample `p` at `now`
 * into `out` (the words are left alone): the Nunchuk's stick, the pointer,
 * and each accelerometer shaking while its shake's button is held (both
 * together for a plain shake), a new step of it a jump in speed until a
 * read takes it (rtshape_take_step). */
void rtshape_nunchuk(const struct rtshape* sh, uint32_t port, const struct rtsrc_sample* p, uint32_t now,
                     struct rtshape_out* out);

/* The sideways Wii Remote's on `port` at `now`: while the game has the
 * camera on, the pointer the C-stick moves, seen only while L's switch has
 * it on or for pointer_show ticks after the C-stick moved it (off screen
 * otherwise); with the camera off, the tilt the C-stick gives; the shake
 * while its button is held. The Nunchuk's fields stay at rest. */
void rtshape_sideways(const struct rtshape* sh, uint32_t port, const struct rtsrc_sample* p, uint32_t now,
                      struct rtshape_out* out);

#ifdef RT_PAD_FORM_POINTING
/* The pointing Wii Remote on `port`: at rest, tilted any way by the C-stick
 * (up dips its nose, right rolls it right; a diagonal no further than a
 * full push one way, the acceleration staying 1 g), the horizon turning
 * with the roll, shaking while R is held, and with the camera on the
 * pointer the control stick moves (rtshape_step, by time). Built only with
 * RT_PAD_FORM_POINTING. */
void rtshape_pointing(const struct rtshape* sh, uint32_t port, const struct rtsrc_sample* p, struct rtshape_out* out);
#endif

/* The game's KPAD read got `port`'s shake step (its jump in speed): the
 * next read's has none until the shake steps again. A raw report, which has
 * no speed, leaves it. */
void rtshape_take_step(struct rtshape* sh, uint32_t port);

/* Hand `hand`'s acceleration (a slot's number for its Wii Remote,
 * RTSHAPE_NUNCHUK_HAND for its Nunchuk) `ago` ticks before `now`, for a
 * delivery that needs past moments (KPAD's raw samples, each at its own
 * time). `acc` comes in as the form's tilt (rtgcwii_report): 0 when no
 * time-kept shake is held (nothing written); 1 when one is but that moment
 * was before it began (`acc` left at the tilt); 2 with `acc` at the
 * shake's step then, turned with the tilt. */
int rtshape_shake_at(const struct rtshape* sh, uint32_t hand, uint32_t now, uint32_t ago, int32_t acc[3]);

/* The gesture playing on `port` (part 4) over `out`'s motion, after the
 * form's own (rtshape_nunchuk, rtshape_sideways, rtshape_pointing): its
 * moment at the latest sample, for the Wii Remote, the Nunchuk or both, with
 * the acceleration's length and its change from the moment before. Nothing
 * when none plays. */
void rtshape_gesture_motion(const struct rtshape* sh, uint32_t port, struct rtshape_out* out);

/* The gesture's moment `ago` ticks before `now`, for KPAD's raw samples
 * (each at its own time), into `acc` (the Wii Remote's) and `fs` (the
 * Nunchuk's): its RTSHAPE_GESTURE_* device bits, 0 when none plays then
 * (before it began, after its end, or none at all). Only the devices in
 * the bits returned are written: the caller's own motion (the form's, or a
 * shake held then) stays for the rest. */
uint32_t rtshape_gesture_at(const struct rtshape* sh, uint32_t port, uint32_t now, uint32_t ago, int32_t acc[3],
                            int32_t fs[3]);

#endif
