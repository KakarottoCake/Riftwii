// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <network.h>

// libogc's IPC calls, as the menu's socket sends use them (netsock.cpp's
// ios_send_once): /dev/net/ip/top opens, and a SENDTO takes every byte, as
// the net_send stand-in in network.h does.
struct ioctlv {
    void* data;
    u32 len;
};

inline s32 IOS_Open(const char*, u32) { return 1; }
inline s32 IOS_Close(s32) { return 0; }
inline s32 IOS_Ioctlv(s32, s32, u32, u32, ioctlv* vectors) { return static_cast<s32>(vectors[0].len); }
