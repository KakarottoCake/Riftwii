// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A dumped game program (a main.dol, or a channel's program, unpacked first
// when it is compressed) as ipcscan and finderscan search it.
#pragma once

#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "riftwii/dol.hpp"
#include "riftwii/nandchannel.hpp"
#include "riftwii/symsearch.hpp"

struct ProgramFile {
    std::vector<std::uint8_t> bytes;
    riftwii::DolHeader dol;
    std::string format = "DOL";
    std::vector<riftwii::CodeRange> text, all;  // into `bytes`
};

inline bool load_program(const std::string& path, ProgramFile& out, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "cannot open the file";
        return false;
    }
    out.bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (riftwii::channel_program_compressed(out.bytes.data(), out.bytes.size()) &&
        !riftwii::unpack_channel_program(out.bytes, error)) {
        error = "cannot unpack: " + error;
        return false;
    }
    if (!riftwii::parse_dol_header(out.bytes.data(), out.bytes.size(), out.dol, error) &&
        !riftwii::parse_channel_program(out.bytes.data(), out.bytes.size(), out.dol, out.format, error)) {
        error = "unreadable: " + error;
        return false;
    }
    for (std::size_t s = 0; s < riftwii::kDolSections; ++s) {
        const riftwii::DolSection& sec = out.dol.sections[s];
        if (!sec.used()) continue;
        // In 64 bits: a damaged DOL's offset near 4 GB would wrap a 32-bit
        // sum. The searches would miss the code of a section the file cuts
        // short, so such a program counts as not scanned (CodeRabbit CLI).
        if (std::uint64_t{sec.offset} + sec.size > out.bytes.size()) {
            error = "section " + std::to_string(s) + " runs past the end of the file";
            return false;
        }
        const riftwii::CodeRange range{sec.address, out.bytes.data() + sec.offset, sec.size};
        out.all.push_back(range);
        if (s < riftwii::kDolTextSections) out.text.push_back(range);
    }
    return true;
}
