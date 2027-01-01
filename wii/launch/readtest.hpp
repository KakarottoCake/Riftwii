// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

#include "usbcatalog.hpp"

namespace riftwii::wii {

// Autorun's `readtest` (test builds only, docs/OWN_IOS.md): opens the picked game as
// a launch would, times the same reads of its files three times over, and ends
// without starting it. Logs the speeds and a sum of the data, and keeps the sum in
// sd:/riftwii/readtest.txt. False when a read failed, when the three rounds read
// different data, or when an earlier line there for the same game has other data.
bool RunReadTest(const LaunchSource& source, std::string& error);

}  // namespace riftwii::wii
