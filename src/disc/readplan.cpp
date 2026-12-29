// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/readplan.hpp"

namespace riftwii {

void plan_read_test(const Fst& fst, ReadTestPart* out, std::uint32_t& big, std::uint32_t& small) {
    big = small = 0;
    std::uint64_t small_places = 0;
    for (const FstEntry& file : fst.entries()) {
        if (file.is_directory) continue;
        small_places += file.size / kReadTestSmallBytes;
        for (std::uint32_t i = 0; i < file.size / kReadTestBigBytes && big < kReadTestBigParts; ++i)
            out[big++].word_offset = static_cast<std::uint32_t>((file.offset + std::uint64_t(i) * kReadTestBigBytes) >> 2);
    }
    if (small_places == 0) return;
    for (; small < kReadTestSmallParts; ++small) {
        // Far apart, in an order that is always the same.
        std::uint64_t place = (std::uint64_t(small * 2654435761u) * small_places) >> 32;
        for (const FstEntry& file : fst.entries()) {
            if (file.is_directory) continue;
            const std::uint32_t here = file.size / kReadTestSmallBytes;
            if (place < here) {
                out[big + small].word_offset = static_cast<std::uint32_t>((file.offset + place * kReadTestSmallBytes) >> 2);
                break;
            }
            place -= here;
        }
    }
}

}  // namespace riftwii
