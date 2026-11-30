/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Sources, the first of the stand-in's four layers (sources, shapes, slot
 * ownership, delivery; notes in #587): what each player's controller is
 * doing, one sample per report, whatever the controller is. Today the
 * GameCube controllers' PADStatus (the adapter's and the Wii's own ports,
 * merged before the game's PADRead returns); a USB pad or a real Classic
 * Controller later fills the same sample. The shapes (rtshape) read only
 * samples, never a controller's own report. Free of the hardware, so the
 * host tests run it. */
#ifndef RIFTWII_RTSRC_H
#define RIFTWII_RTSRC_H

#include <stdint.h>

#define RTSRC_PORTS 4u
#define RTSRC_PAD_BYTES 12u  /* a PADStatus */
#define RTSRC_PAD_ERR 10u    /* PADStatus' error byte: 0, a report */

/* A sample's buttons, in the GameCube controller's own bits (PADStatus'
 * word); a source with other buttons maps them onto these. */
#define RTSRC_LEFT 0x0001u
#define RTSRC_RIGHT 0x0002u
#define RTSRC_DOWN 0x0004u
#define RTSRC_UP 0x0008u
#define RTSRC_Z 0x0010u
#define RTSRC_R 0x0020u
#define RTSRC_L 0x0040u
#define RTSRC_A 0x0100u
#define RTSRC_B 0x0200u
#define RTSRC_X 0x0400u
#define RTSRC_Y 0x0800u
#define RTSRC_START 0x1000u
/* L, R, Z and Start held together: RiftWii's combo (rtleave.h, rthome.h). */
#define RTSRC_COMBO (RTSRC_L | RTSRC_R | RTSRC_Z | RTSRC_START)

/* One controller at one moment. */
struct rtsrc_sample {
    uint32_t buttons;    /* RTSRC_* bits */
    /* The control stick (0, 1), the C-stick (2, 3) and the analog L and R
     * (4, 5), numerators over RTHOME_AXIS_FULL, centred and dead-zoned as
     * rthome_classic_axes has them. */
    int32_t axes[6];
    uint8_t trigger[2];  /* the analog L and R as the controller gave them, 0..255 */
};

/* Each port's controller as the last report had it. */
struct rtsrc {
    uint32_t present;                             /* ports with a controller, one bit each */
    uint32_t seen[RTSRC_PORTS];                   /* when each last reported (low bit set), 0: gone */
    uint32_t samples[RTSRC_PORTS];                /* samples taken (a report, or a dropped one within grace) */
    uint8_t pad[RTSRC_PORTS][RTSRC_PAD_BYTES];    /* each port's PADStatus as its last report had it */
};

/* What a port's report meant. */
enum rtsrc_event {
    RTSRC_NOTHING,  /* no controller, as before */
    RTSRC_ARRIVED,  /* a report from a port that had no controller: plugged in */
    RTSRC_REPORT,   /* a report from a controller that was there */
    RTSRC_REPEAT,   /* no report, within `grace` of the last: the same sample again (a wireless pad's dropped report) */
    RTSRC_GONE      /* no report for `grace` ticks: unplugged */
};

/* The game's PADRead gave `status` (one PADStatus) for `port` at `now`. A
 * short gap (a wireless pad's dropped report) never unplugs the player. */
enum rtsrc_event rtsrc_port(struct rtsrc* s, uint32_t port, const uint8_t* status, uint32_t grace, uint32_t now);

/* A PADStatus as a sample. */
void rtsrc_decode(const uint8_t* status, struct rtsrc_sample* out);

/* `port`'s latest sample: its last report while a controller is there (a
 * dropped report within grace included); all zero for a port with nothing. */
void rtsrc_latest(const struct rtsrc* s, uint32_t port, struct rtsrc_sample* out);

/* --- A real Classic Controller as a source: the "GameCube controller"
 * choice, for a game that reads GameCube controllers but not a Classic
 * Controller. Each Classic Controller plays as the GameCube controller in
 * the first free port (rtsrc_classic_fill), read from WPAD itself
 * (rtsrc_classic_raw), or, where the game's WPADRead isn't found, from the
 * game's own KPAD reads (rtsrc_classic_decode), and given to the game's
 * PADRead, as the adapter's controllers are. */

/* A sample as a GameCube controller's PADStatus (12 bytes, no error), from
 * its buttons and axes (its `trigger` bytes aren't read): read back with
 * rtsrc_decode, its buttons and axes are the ones given (within a step of
 * the stick's range). The analog L and R are written over rthome's range (a
 * full press at 180), and at least a full press while their click is held
 * (a Classic Controller Pro has the click alone). */
void rtsrc_encode(const struct rtsrc_sample* sample, uint8_t* status);

/* A KPAD float (its bits, as the status holds them) as a numerator over
 * RTHOME_AXIS_FULL, rounded, clamped to -RTHOME_AXIS_FULL..RTHOME_AXIS_FULL
 * (KPAD's sticks run -1 to 1, its triggers 0 to 1). No floating point: the
 * blob's code is integers only. */
int32_t rtsrc_float_numerator(uint32_t bits);

/* A Classic Controller as KPAD reads it, as a sample: `hold` its buttons
 * (KPAD's Classic Controller bits, RTHOME_CL_*), `axes_bits` its left stick
 * x and y, right stick x and y, L and R as KPAD's floats. A, B, X and Y as
 * themselves; L and R as L and R (digital and analog); ZR and ZL both as Z;
 * + and - both as Start; the D-pad as the D-pad; the left stick as the
 * control stick, the right stick as the C-stick. HOME has no GameCube
 * button: dropped here (it opens the game's HOME Menu, pad_hook.c). L, R, Z
 * and Start never come all at once (Start goes): that is the combo, which a
 * Classic Controller doesn't have. */
void rtsrc_classic_decode(uint32_t hold, const uint32_t axes_bits[6], struct rtsrc_sample* out);

/* Each channel's Classic Controller as the game's last KPAD read had it. */
struct rtsrc_classic {
    uint32_t present;                           /* channels with a Classic Controller, one bit each */
    uint32_t seen[RTSRC_PORTS];                 /* when its last sample came (low bit set), 0: none */
    uint32_t taken[RTSRC_PORTS];                /* samples taken from the game's KPAD reads */
    uint32_t filled;                            /* PADStatus ports filled from one */
    uint8_t pad[RTSRC_PORTS][RTSRC_PAD_BYTES];  /* each one's last sample as a PADStatus */
    uint32_t asked[RTSRC_PORTS];                /* when its Classic Controller data format was last asked for (low bit set), 0: never */
    uint8_t port[RTSRC_PORTS];                  /* the GameCube port it plays in, plus 1; 0: none given yet */
    /* Read from WPAD itself (rtsrc_classic_raw): */
    uint32_t hold[RTSRC_PORTS];   /* its buttons at the last read (RTHOME_CL_*), for what is newly pressed */
    uint8_t format[RTSRC_PORTS];  /* the channel's data format as last asked for (the game's, or ours); 0 at first */
    uint32_t due;                 /* channels whose Classic Controller's data format is to be asked for, one bit each */
    uint32_t home;                /* channels whose Classic Controller newly pressed HOME, for after the ports are filled */
    uint32_t playing;             /* channels whose Classic Controller filled its port at the last PADRead */
    uint32_t home_by;             /* the channel whose Classic Controller's HOME started the HOME Menu's stand-in, one bit */
};

/* A Wii Remote's newest report as WPADRead gives it (WPADCLStatus, with a
 * Classic Controller): the device at 40 and the error at 41, as every
 * WPAD status has them, then the Classic Controller's buttons (RTHOME_CL_*,
 * big-endian), its left and right sticks' x and y (signed big-endian words)
 * and its analog L and R (a byte each). */
#define RTSRC_RAW_DEVICE 40u
#define RTSRC_RAW_ERROR 41u
#define RTSRC_RAW_CL 42u
#define RTSRC_RAW_BYTES 54u
#define RTSRC_RAW_CLASSIC 2u        /* WPAD_DEV_CLASSIC */
#define RTSRC_RAW_WORKING_OUT 250u  /* device types from here up: not a device yet (WPAD still working it out) */
#define RTSRC_RAW_NO_CONTROLLER (-1)

/* A Classic Controller read from WPAD itself (the newest report, `status`
 * as above), so it plays whether or not the game reads its Wii Remotes: as
 * rtsrc_classic_decode, the sticks and triggers read as KPAD reads them.
 * Returns what rtsrc_classic_read takes: 1, a sample (`out`, and its
 * buttons as they came, `hold`); 0, nothing new (a report with an error, or
 * a device WPAD is still working out); -1, no Classic Controller (no
 * controller, or another device). */
int rtsrc_classic_raw(const uint8_t* status, struct rtsrc_sample* out, uint32_t* hold);

/* What the game's KPAD read on `channel` found: `found` 1, a Classic
 * Controller's sample (`sample`); 0, nothing new (no sample this read, or
 * an error other than "no controller"): the last one stands; -1, no Classic
 * Controller there (no controller, or another device). */
enum rtsrc_event rtsrc_classic_read(struct rtsrc_classic* c, uint32_t channel, int found,
                                    const struct rtsrc_sample* sample, uint32_t now);

/* The Wii Remote on `channel` has a Classic Controller attached but reports
 * in a bare Wii Remote's data format (`format` 0 to 2: buttons, with
 * acceleration, with the camera too), so its reports carry none of the
 * Classic Controller's data. A game asks for that format when it sees no
 * Classic Controller (Mario Kart Wii, once the KPAD read shows it a bare Wii
 * Remote), and a game made without Classic Controller support may ask for it
 * anyway. Returns the matching Classic Controller format (6 to 8: the same
 * with the Classic Controller's data) to ask WPAD for, at most once every
 * `interval` ticks per channel; RTSRC_NO_FORMAT when there is nothing to
 * ask (a format that has it already, or asked too lately). */
#define RTSRC_NO_FORMAT 0xFFFFFFFFu
#define RTSRC_FORMAT_CLASSIC_OFFSET 6u
/* The Classic Controller's data format matching `format`: a bare Wii
 * Remote's (0 to 2) or a Nunchuk's (3 to 5), buttons, with acceleration,
 * with the camera too, as 6 to 8; RTSRC_NO_FORMAT for any other (one of
 * its own already, or a later device's, which isn't changed). */
uint32_t rtsrc_classic_format_for(uint32_t format);
uint32_t rtsrc_classic_format(struct rtsrc_classic* c, uint32_t channel, uint32_t format, uint32_t interval,
                              uint32_t now);

/* At PADRead: each Classic Controller plays in its port. A channel's port
 * is given the first time its Classic Controller is there at a PADRead: the
 * lowest port with no controller of its own (its error byte not 0: nothing
 * in the console's port, nothing from the adapter or a USB pad) and no
 * other Classic Controller, so a GameCube controller and a Classic
 * Controller can play together (`playing` has a bit for each channel that
 * filled one this time). It is kept for the session (taken off and
 * put back, it comes back to the same port), unless a GameCube controller
 * turns up in that port, which comes first: the Classic Controller moves to
 * the lowest free port; or, while it is taken off, another Classic
 * Controller with no other port free takes it (put back, it gets a free
 * one). None free: the next PADRead looks again.
 * `own_first`: a Classic Controller's own Wii Remote's number is its first
 * choice where free (the Wii Remote choices, where port N plays as Wii
 * Remote N); `taken`: ports it may never take, one bit each (a real Wii
 * Remote plays on that number), and leaves if one turns up there.
 * One whose last sample is `grace`
 * ticks old or more (the game has paused its Wii Remote reads, as Mario Kart
 * Wii does between screens) stays plugged in with nothing pressed and its
 * sticks at rest: its buttons let go rather than stay held, and the game
 * doesn't see its GameCube controller pulled out (Mario Kart Wii then stops
 * with "Communication with the controller has been interrupted"). Only
 * rtsrc_classic_read's "none" takes it away. Returns the ports filled, one
 * bit each. */
uint32_t rtsrc_classic_fill(struct rtsrc_classic* c, uint8_t* status, uint32_t grace, uint32_t now, int own_first,
                            uint32_t taken);

#endif
