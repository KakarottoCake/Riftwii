// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stdint.h>

// The Wii's newlib and native Windows have no glibc endian.h. Keep this
// header private to the vendor build, so it cannot shadow app headers.
#ifndef htole16
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define htole16(value) __builtin_bswap16((uint16_t)(value))
#define htole32(value) __builtin_bswap32((uint32_t)(value))
#define htole64(value) __builtin_bswap64((uint64_t)(value))
#else
#define htole16(value) ((uint16_t)(value))
#define htole32(value) ((uint32_t)(value))
#define htole64(value) ((uint64_t)(value))
#endif
#endif
#ifndef le16toh
#define le16toh(value) htole16(value)
#define le32toh(value) htole32(value)
#define le64toh(value) htole64(value)
#endif
