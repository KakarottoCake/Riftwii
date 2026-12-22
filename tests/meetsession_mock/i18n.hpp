// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <initializer_list>
#include <string>

namespace riftwii::wii {

const char* tr(const char* english);
std::string tr(const char* english, std::initializer_list<std::string> args);

}  // namespace riftwii::wii
