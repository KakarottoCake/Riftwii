// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

namespace riftwii::wii {

// Reads every installed IOS from the Wii's memory and logs whether RiftWii
// knows its kernel (riftwii/iosimage.hpp, docs/OWN_IOS.md). Only
// reads. False when the Wii's memory can't be opened.
bool LogInstalledIosImages(std::string& error);

}  // namespace riftwii::wii
