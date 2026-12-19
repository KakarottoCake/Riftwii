// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stdint.h>

/* The screen group supplies the current theme and safe area on open. */
typedef struct rwp_netplay_request {
    uint32_t size;
    uint32_t mods;
    char game[7];
    char title[96];
    char build[65];
    char nickname[21];
    uint8_t revision;
    uint8_t cube;
    uint8_t start;
} rwp_netplay_request;
