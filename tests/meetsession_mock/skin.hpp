// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

namespace riftwii::wii {

using u8 = std::uint8_t;

namespace skin {

enum class Mem2Part { NotNamed, MeetingRoom, Downloads };

u8* Mem2Alloc(std::size_t bytes, Mem2Part part = Mem2Part::NotNamed);
bool Mem2Release(u8* block, std::size_t bytes);

}  // namespace skin

}  // namespace riftwii::wii
