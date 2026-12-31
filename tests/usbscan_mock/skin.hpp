// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>

#include "riftwii/mem2ledger.hpp"

namespace riftwii::wii::skin {
using riftwii::Mem2Part;
unsigned char* Mem2Alloc(std::size_t size, Mem2Part part = Mem2Part::NotNamed);
}
