// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stdint.h>

struct net_link;
typedef struct rwp_net_crypto {
    void (*generate)(uint8_t* secret, uint8_t* public_key);
    int (*derive)(struct net_link*, const uint8_t* secret, const void* hello, const void* welcome, int hosting);
    uint32_t (*seal)(struct net_link*, uint8_t*, uint32_t, uint32_t);
    uint32_t (*open)(struct net_link*, uint8_t*, uint32_t);
    void (*install)(unsigned slot, uint32_t ip, uint16_t port, const struct net_link*);
} rwp_net_crypto;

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
    rwp_net_crypto crypto;
#if defined(RIFTWII_TEST_BUILD) || defined(RT_TEST_BUILD)
    uint16_t local_port;
    uint16_t host_port;
    uint32_t host_ip;
    uint8_t joining;
    char code[10]; /* a guest's room code; for a host, anything asks for one */
    void (*pause_frame)(void);
#endif
} rwp_netplay_request;
