// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "netcrypt.h"

namespace riftwii {
void NetPublic(const uint8_t* secret, uint8_t* public_key);
int NetDerive(net_link* link, const uint8_t* secret, const void* hello, const void* welcome, int hosting);
}
