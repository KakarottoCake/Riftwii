/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { NET_OVERHEAD = 20, NET_GAME_OVERHEAD = 16, NET_LOBBY = 2, NET_SETUP = 4, NET_GAME = 6 };

struct net_link {
    uint8_t key[32];
    uint32_t direction, sent, received, rejected;
};

uint32_t net_seal(struct net_link* link, uint8_t* data, uint32_t size, uint32_t capacity);
uint32_t net_open(struct net_link* link, uint8_t* data, uint32_t size);
uint32_t net_game_open(struct net_link* link, uint8_t* data, uint32_t size, uint32_t magic);

#ifdef __cplusplus
}
#endif
