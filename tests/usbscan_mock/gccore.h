// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <ctime>

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using s32 = std::int32_t;
using lwp_t = u32;
using syswd_t = u32;
using usbcallback = s32 (*)(s32, void*);
using alarmcallback = void (*)(syswd_t, void*);
constexpr lwp_t LWP_THREAD_NULL = 0xffffffff;
constexpr u8 USB_REQ_CLEARFEATURE = 1;
constexpr u8 USB_REQ_GETCONFIG = 8;
constexpr u8 USB_REQ_SETCONFIG = 9;
constexpr u8 USB_REQ_SETINTERFACE = 11;

extern "C" lwp_t LWP_GetSelf();
extern "C" std::uint64_t gettime();
#define ticks_to_microsecs(ticks) (ticks)
