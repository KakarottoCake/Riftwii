// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <ctime>

namespace riftwii {

// A date and time as text, like strftime but for the number fields
// RiftWii prints: %Y (the year, four digits at least), %m, %d, %H, %M and
// %S (two digits each) and %% (a percent sign); any other character is
// copied. strftime itself is not used on the Wii: newlib's brings a second
// printf engine of 13 KiB with it, for formats RiftWii never asks for.
//
// Returns the text's length without its terminating zero, or 0 when it
// doesn't fit in `size` bytes with that zero, or the format asks for a
// field not listed above (as strftime returns 0 when the text doesn't fit).
std::size_t format_time(char* out, std::size_t size, const char* format, const std::tm& time);

}  // namespace riftwii
