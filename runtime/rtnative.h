/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The Wii's own GameCube controller ports in a game with no GameCube
 * controller code (no PADRead to hook): the pad code polls the serial
 * interface itself and turns each port's two input words into a PADStatus,
 * as the SDK's PAD library would, against an origin taken from the
 * controller at rest (the adapter's rules, rtgcad.h's GCAD_ORIGIN_*), with
 * X+Y+Start held taking a new one, as the GameCube pad itself does. The
 * decisions are kept free of the hardware so the host tests can run them;
 * the pad blob (runtime/pad) reads the registers. */
#ifndef RIFTWII_RTNATIVE_H
#define RIFTWII_RTNATIVE_H

#include <stdint.h>

#define RTNATIVE_PORTS 4u
#define RTNATIVE_STATUS_BYTES 12u  /* PADStatus: buttons, sticks, triggers, analog A/B, err, pad */

/* Each channel is asked directly: a transfer, the read command out and
 * eight bytes back, as libogc's SI_Transfer asks a controller for its type
 * and origin, and nothing is left to the serial interface's own polling,
 * which is turned off. Set up three ways, that polling lagged and missed
 * presses on a tester's Wii every time (29 Nov), while Dolphin polls
 * whatever it is told, so the difference never showed there. */
#define RTNATIVE_READ_COMMAND 0x40030000u  /* its three bytes: read, analog mode 3, motor off */
#define RTNATIVE_MOTOR_ON 0x00000100u      /* the third byte's low bit: the motor on */
#define RTNATIVE_SIPOLL_OFF 0x00F70200u     /* the polling's timing (the SDK's NTSC setting), every channel off */
/* An empty port is asked again after this long, so a controller plugged in
 * mid-game is found. */
#define RTNATIVE_PROBE_MS 500u
/* rtnative_take's result: what the transfer brought. */
#define RTNATIVE_ANSWERED 1   /* the controller's eight bytes */
#define RTNATIVE_NO_ANSWER 0  /* no controller in the port */
#define RTNATIVE_NOT_ASKED (-1) /* busy or no reply in time: the last reading stands */

/* The return value's bits. */
#define RTNATIVE_PRESENT 1  /* a controller answered: `status` holds its reading */
#define RTNATIVE_MOVED 2    /* a button changed, or a stick or trigger moved a player's step */

struct rtnative_port {
    uint8_t origin[6];   /* stick x, y, substick x, y, L, R at rest */
    uint8_t last[6];     /* the last reading's raw values, for the steadiness */
    uint8_t active[6];   /* the reading last counted as a player's move, for the screen's dimming */
    uint16_t last_buttons;
    uint8_t has_origin;  /* 0: still waiting for one */
    uint8_t steady[6];   /* each axis's readings at rest in a row, each close to the last (as rtgcad's) */
    uint32_t since;      /* when the wait for a reading at rest began (low bit set), 0: not waiting */
    uint32_t recal_since; /* when X+Y+Start began to be held (low bit set), 0: not held */
    uint32_t recal_done; /* this hold has taken its new origin already */
};

struct rtnative {
    uint32_t on;      /* loader-filled: the game has no PADRead, so the pad code reads the ports */
    uint32_t polling; /* the serial interface's polling has been turned off */
    struct rtnative_port port[RTNATIVE_PORTS];
    /* Each channel's eight bytes as last brought (0: no controller yet). */
    uint32_t high[RTNATIVE_PORTS];
    uint32_t low[RTNATIVE_PORTS];
    /* When an empty port last answered "no controller" (low bit set), 0: not yet. */
    uint32_t probe_at[RTNATIVE_PORTS];
    /* Each port's PADStatus from its last fresh answer (or "no controller"),
     * given again when a read brings nothing new, so a reading kept from an
     * earlier transfer never counts as a new one (an X+Y+Start hold's
     * recentring, the origin's steady readings; CodeRabbit CLI). */
    uint8_t status[RTNATIVE_PORTS][RTNATIVE_STATUS_BYTES];
    uint32_t has_status;  /* ports whose `status` is filled, one bit each */
    /* Ports whose motor is on, one bit each (the stand-in's rumble, #658):
     * the read command carries it (rtnative_command), as the SDK's PAD
     * library's polling command does. */
    uint32_t motor;
};

/* The command sent to channel `i`: a read in analog mode 3, its motor on or
 * off as `motor` has it. */
uint32_t rtnative_command(const struct rtnative* n, uint32_t i);

/* Whether channel `i` is asked at this read (`now`): a port with a
 * controller every read, an empty one every RTNATIVE_PROBE_MS. */
int rtnative_ask(struct rtnative* n, uint32_t i, uint32_t now, uint32_t ticks_per_ms);

/* Channel `i`'s words after a transfer (`result`, RTNATIVE_ANSWERED with
 * `high` and `low`), kept in n->high/low for rtnative_port. */
void rtnative_take(struct rtnative* n, uint32_t i, int result, uint32_t high, uint32_t low, uint32_t now);

/* One port's polled input words (`high`, `low`, its SI input buffer) read at
 * `now` (the time base's low word; `ticks_per_ms` its rate): fills `status`
 * (RTNATIVE_STATUS_BYTES) with a PADStatus and returns RTNATIVE_PRESENT
 * (with RTNATIVE_MOVED when the player did something), or, with no
 * controller answering, the status says so (error -1) and 0 is returned. */
int rtnative_port(struct rtnative_port* p, uint32_t high, uint32_t low, uint32_t now, uint32_t ticks_per_ms,
                  uint8_t* status);

#endif
