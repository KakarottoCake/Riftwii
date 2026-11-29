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

/* Each port's command while polled: read the controller, analog mode 3
 * (sticks, C-stick, both triggers in full), its motor off. */
#define RTNATIVE_POLL_COMMAND 0x00400300u
/* The serial interface's polling: every 0xF7 lines, twice a frame, all four
 * channels on (bits 7-4), no copy at the vertical blank (the SDK's NTSC
 * setting, as libogc's PAD_Init leaves it). */
#define RTNATIVE_SIPOLL 0x00F702F0u
#define RTNATIVE_SIPOLL_CHANNELS 0x000000F0u  /* the polling's channel bits */

/* The return value's bits. */
#define RTNATIVE_PRESENT 1  /* a controller answered: `status` holds its reading */
#define RTNATIVE_MOVED 2    /* a button changed, or a stick or trigger moved a player's step */

struct rtnative_port {
    uint8_t origin[6];   /* stick x, y, substick x, y, L, R at rest */
    uint8_t last[6];     /* the last reading's raw values, for the steadiness and the movement */
    uint16_t last_buttons;
    uint8_t has_origin;  /* 0: still waiting for one */
    uint8_t steady;      /* readings at rest in a row, each close to the last */
    uint32_t since;      /* when the wait for a reading at rest began (low bit set), 0: not waiting */
    uint32_t recal_since; /* when X+Y+Start began to be held (low bit set), 0: not held */
    uint32_t recal_done; /* this hold has taken its new origin already */
};

struct rtnative {
    uint32_t on;      /* loader-filled: the game has no PADRead, so the pad code reads the ports */
    uint32_t polling; /* the serial interface's polling has been set up */
    struct rtnative_port port[RTNATIVE_PORTS];
};

/* One port's polled input words (`high`, `low`, its SI input buffer) read at
 * `now` (the time base's low word; `ticks_per_ms` its rate): fills `status`
 * (RTNATIVE_STATUS_BYTES) with a PADStatus and returns RTNATIVE_PRESENT
 * (with RTNATIVE_MOVED when the player did something), or, with no
 * controller answering, the status says so (error -1) and 0 is returned. */
int rtnative_port(struct rtnative_port* p, uint32_t high, uint32_t low, uint32_t now, uint32_t ticks_per_ms,
                  uint8_t* status);

#endif
