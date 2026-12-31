// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/playerorder.hpp"

namespace riftwii::wii {

// Reasserts the camera format for a channel that is sending IR reports.
void WpadRefreshCameraMode(int channel);

// The live controller's address in SYSCONF byte order, without waiting for
// libogc's asynchronous pairing-list save. False leaves an empty address.
bool WpadReadAddress(int channel, PlayerAddress& address);

}  // namespace riftwii::wii
