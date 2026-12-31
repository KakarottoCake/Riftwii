// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <gccore.h>

s32 CONF_Init();
s32 CONF_GetLength(const char* name);
s32 CONF_Get(const char* name, void* buffer, u32 length);
