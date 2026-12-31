// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/ctgpefa.hpp"

#include <cstring>
#include <deque>
#include <memory>

#include "riftwii/timetext.hpp"
#include "riftwii/wiicrypt.hpp"

namespace riftwii {
std::array<std::uint8_t, 16> ctgp_efa_chunk_iv(const CtgpChunkIv& iv, std::uint32_t sector) {
    std::array<std::uint8_t, 16> out{};
    const std::uint32_t words[4] = {iv.w0, iv.w1, sector, iv.w3};
    for (int w = 0; w < 4; ++w)
        for (int b = 0; b < 4; ++b) out[4 * w + b] = static_cast<std::uint8_t>(words[w] >> (24 - 8 * b));
    return out;
}

namespace {

struct EfaState {
    ByteReader raw;
    std::uint64_t size = 0;
    Aes128 aes;
    CtgpChunkIv iv;
    struct Chunk {
        std::uint32_t index;
        std::vector<std::uint8_t> bytes;
    };
    std::deque<Chunk> chunks;  // most recent first
    EfaState(ByteReader r, std::uint64_t s, const std::array<std::uint8_t, 16>& k, const CtgpChunkIv& v)
        : raw(std::move(r)), size(s), aes(k.data()), iv(v) {}

    const Chunk* chunk(std::uint32_t index) {
        for (const Chunk& c : chunks)
            if (c.index == index) return &c;
        const std::uint64_t start = std::uint64_t(index) * kCtgpEfaChunkBytes;
        if (start >= size) return nullptr;
        const std::uint32_t length = static_cast<std::uint32_t>(
            size - start < kCtgpEfaChunkBytes ? size - start : kCtgpEfaChunkBytes);
        Chunk c;
        c.index = index;
        c.bytes.resize(length);
        if (!raw(start, length, c.bytes.data())) return nullptr;
        const auto chunk_iv = ctgp_efa_chunk_iv(iv, index * kCtgpEfaChunkSectors);
        aes.cbc_decrypt(chunk_iv.data(), c.bytes.data(), c.bytes.data(), length & ~15u);
        chunks.push_front(std::move(c));
        if (chunks.size() > 4) chunks.pop_back();
        return &chunks.front();
    }
};

}  // namespace

BlockReader ctgp_efa_block_reader(ByteReader raw, std::uint64_t size, const std::array<std::uint8_t, 16>& key,
                                  const CtgpChunkIv& iv) {
    // Not make_shared: without RTTI (the ctgpr plugin) its deleter lookup
    // needs a libstdc++ function a plugin does not have.
    std::shared_ptr<EfaState> state(new EfaState(std::move(raw), size, key, iv));
    return [state](std::uint64_t lba, std::uint32_t count, std::uint8_t* out) {
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint64_t sector = lba + i;
            const std::uint64_t chunk_index = sector / kCtgpEfaChunkSectors;
            if (chunk_index > 0xFFFFFFFFull) return false;
            const EfaState::Chunk* c = state->chunk(static_cast<std::uint32_t>(chunk_index));
            if (!c) return false;
            const std::size_t at = static_cast<std::size_t>(sector % kCtgpEfaChunkSectors) * 512;
            if (at + 512 > c->bytes.size()) return false;
            std::memcpy(out + std::size_t(i) * 512, c->bytes.data() + at, 512);
        }
        return true;
    };
}


std::uint32_t ctgp_fat_seconds(std::uint16_t time, std::uint16_t date) {
    const int sec = (time & 0x1F) * 2, min = (time >> 5) & 0x3F, hour = time >> 11;
    const int day = date & 0x1F, month = (date >> 5) & 0xF, year = (date >> 9) + 1980;
    const long long days = days_since_1970(year, month, day);
    return static_cast<std::uint32_t>(days * 86400 + hour * 3600 + min * 60 + sec);
}

std::array<std::uint8_t, 16> ctgp_efb_key(const CtgpEfbKeyWords& words, std::uint16_t write_time, std::uint16_t write_date,
                                          std::uint16_t create_time, std::uint16_t create_date) {
    const std::uint32_t mtime = ctgp_fat_seconds(write_time, write_date);
    const std::uint32_t ctime = ctgp_fat_seconds(create_time, create_date);
    const std::uint32_t key_words[4] = {mtime, words.w1, ctime, words.w3};
    std::array<std::uint8_t, 16> key{};
    for (int w = 0; w < 4; ++w)
        for (int b = 0; b < 4; ++b) key[4 * w + b] = static_cast<std::uint8_t>(key_words[w] >> (24 - 8 * b));
    return key;
}

}  // namespace riftwii
