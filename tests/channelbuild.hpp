// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "riftwii/sha1.hpp"

// A small channel installer for the tests, laid out as
// tools/make_channel.py's packages are, with no real program in it.
namespace channeltest {

constexpr char kForwarderLine[] = "apps/riftwii/boot.dol is not on the SD card or the USB drive.";

inline void put32(std::vector<std::uint8_t>& v, std::size_t at, std::uint32_t value) {
    v[at] = std::uint8_t(value >> 24);
    v[at + 1] = std::uint8_t(value >> 16);
    v[at + 2] = std::uint8_t(value >> 8);
    v[at + 3] = std::uint8_t(value);
}

// A DOL with one text section at 0x80100000 holding the forwarder's line
// (or not).
inline std::vector<std::uint8_t> small_dol(bool with_line) {
    std::vector<std::uint8_t> dol(0x100 + 0x80, 0);
    put32(dol, 0x00, 0x100);       // text 0: file offset
    put32(dol, 0x48, 0x80100000);  // text 0: address
    put32(dol, 0x90, 0x80);        // text 0: size
    put32(dol, 0xD8, 0x80200000);  // BSS address
    put32(dol, 0xDC, 0x20);        // BSS size
    put32(dol, 0xE0, 0x80100000);  // entry
    if (with_line) std::memcpy(dol.data() + 0x110, kForwarderLine, sizeof kForwarderLine - 1);
    return dol;
}

// The TMD of a package with `contents` contents, the last one `last`.
inline std::vector<std::uint8_t> small_tmd(std::uint32_t contents, const std::vector<std::uint8_t>& last) {
    std::vector<std::uint8_t> out(0x1E4 + 36 * contents, 0);
    out[0x1DF] = static_cast<std::uint8_t>(contents);
    for (std::uint32_t i = 0; i < contents; ++i) {
        const std::size_t record = 0x1E4 + 36 * i;
        out[record + 3] = out[record + 5] = static_cast<std::uint8_t>(i);
        out[record + 7] = 1;
        if (i + 1 < contents) continue;
        put32(out, record + 12, static_cast<std::uint32_t>(last.size()));
        const riftwii::Sha1Digest digest = riftwii::sha1(last.data(), last.size());
        std::copy(digest.begin(), digest.end(), out.begin() + static_cast<std::ptrdiff_t>(record + 16));
    }
    return out;
}

// A channel package as tools/make_channel.py writes one, its parts filled
// with their index except the last, which is `last`.
inline std::vector<std::uint8_t> package(std::uint32_t parts, const std::vector<std::uint8_t>& last) {
    std::vector<std::uint8_t> out(0x20 + 8 * parts, 0);
    out.resize((out.size() + 31) & ~std::size_t(31));
    std::memcpy(out.data(), "RWCH", 4);
    put32(out, 4, 1);
    put32(out, 0x10, 12);
    put32(out, 0x14, parts);
    for (std::uint32_t i = 0; i < parts; ++i) {
        const std::vector<std::uint8_t> part = i + 1 == parts ? last
                                               : i == 0       ? small_tmd(parts - 2, last)
                                                              : std::vector<std::uint8_t>(0x40, std::uint8_t(i));
        put32(out, 0x18 + 8 * i, static_cast<std::uint32_t>(out.size()));
        put32(out, 0x1C + 8 * i, static_cast<std::uint32_t>(part.size()));
        out.insert(out.end(), part.begin(), part.end());
        out.resize((out.size() + 31) & ~std::size_t(31));
    }
    return out;
}

// An installer: some program, a stray "RWCH", the vWii package, the Wii one.
inline std::vector<std::uint8_t> installer(const std::vector<std::uint8_t>& forwarder) {
    std::vector<std::uint8_t> file(0x300, 0x60);
    const char stray[] = "RWCH....";
    std::memcpy(file.data() + 0x40, stray, sizeof stray - 1);
    const std::vector<std::uint8_t> vwii = package(5, forwarder);
    const std::vector<std::uint8_t> wii = package(4, forwarder);
    file.insert(file.end(), vwii.begin(), vwii.end());
    file.insert(file.end(), wii.begin(), wii.end());
    return file;
}

}  // namespace channeltest
