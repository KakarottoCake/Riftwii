// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <gccore.h>

#define ISFS_OPEN_READ 1
s32 ISFS_Open(const char* path, u8 mode);
s32 ISFS_Read(s32 fd, void* buffer, u32 length);
s32 ISFS_Close(s32 fd);
