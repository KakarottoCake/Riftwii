// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <network.h>
#include "netcrypt.h"
#include "riftwii/plugin_netplay.h"

namespace riftwii::wii {
rwp_net_crypto RoomCrypto();
#ifdef RIFTWII_TEST_BUILD
void LogRoomSetup();
#endif
bool TakeGameLink(uint32_t ip, uint16_t port, net_link& result);
// A few bytes to every console of the room, which drops them: this
// console's router then lets their packets in again after the launch's
// gap. For those the caller doesn't send to first.
void RoomOpenWays(s32 socket);
s32 RoomSend(s32 socket, const void* data, s32 size, u32 flags, sockaddr* address, socklen_t length);
// Below 0: nothing left to read (or a socket error). 0: a datagram was read
// but dropped (too long, not from a room peer, or failed its check); keep
// reading. Above 0: the bytes of a checked datagram.
s32 RoomReceive(s32 socket, void* data, s32 capacity, u32 flags, sockaddr* address, socklen_t* length,
                bool cube_input = false);
// For a setup that failed: what was sent and what arrived since the room
// closed, so a report shows whether the other console was silent or its
// packets came and were dropped. Nothing when there was no traffic at all.
void LogRoomTraffic();
}
