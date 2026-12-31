// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/padfeatures.hpp"

namespace riftwii {

void PadFeatureHooks::add(PadFeature feature, const CodeLedger& ledger,
                          std::initializer_list<std::uint32_t> functions) {
    const unsigned which = static_cast<unsigned>(feature);
    if (which >= kPadFeatures) return;
    Row& row = rows_[which];
    row.on = true;
    for (const std::uint32_t function : functions) {
        if (function == 0) continue;
        const int index = ledger.find(CodeOwner::Pad, function);
        if (index < 0) continue;
        if (row.count == kMaxHooks) {
            row.too_many = true;
            continue;
        }
        row.hooks[row.count++] = static_cast<std::int8_t>(index);
    }
}

bool PadFeatureHooks::lost(PadFeature feature, const CodeSettled& settled) const {
    const unsigned which = static_cast<unsigned>(feature);
    if (which >= kPadFeatures) return false;
    const Row& row = rows_[which];
    if (!row.on) return false;
    if (row.too_many) return true;
    for (unsigned n = 0; n < row.count; ++n)
        if (!settled.ours(row.hooks[n])) return true;
    return false;
}

}  // namespace riftwii
