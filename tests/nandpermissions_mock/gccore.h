// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../installer_mock/gccore.h"
#include <gctypes.h>

// What wii/launch/nandpermissions.cpp asks of IOS after an opening.
constexpr u32 ISFS_OPEN_READ = 1;
s32 IOS_Open(const char* path, u32 mode);
s32 IOS_Close(s32 fd);
s32 ES_GetStoredTMDSize(u64 title, u32* size);
s32 ES_GetNumTitles(u32* count);
