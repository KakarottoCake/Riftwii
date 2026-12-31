// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

std::uint32_t IRQ_Disable();
void IRQ_Restore(std::uint32_t level);
