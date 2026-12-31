// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/ctgpefa.hpp"
#include "riftwii/wiicrypt.hpp"

#include <array>
#include <cstdint>
#include <vector>

// The volume as the pack holds it: every 32 KiB chunk encrypted on its own.
inline std::vector<std::uint8_t> encrypt_pack(const std::vector<std::uint8_t>& plain,
                                              const std::array<std::uint8_t, 16>& key,
                                              const riftwii::CtgpChunkIv& initial) {
    constexpr auto kChunk = riftwii::kCtgpEfaChunkBytes;
    std::vector<std::uint8_t> out(plain.size());
    const riftwii::Aes128 aes(key.data());
    for (std::size_t at = 0; at < plain.size(); at += kChunk) {
        const auto iv = riftwii::ctgp_efa_chunk_iv(initial, std::uint32_t(at / 512));
        aes.cbc_encrypt(iv.data(), plain.data() + at, out.data() + at, kChunk);
    }
    return out;
}
