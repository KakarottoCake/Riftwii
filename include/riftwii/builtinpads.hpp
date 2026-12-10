// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace riftwii {

// A USB controller layout RiftWii knows without a file on the SD card:
// one of Nintendont's controller.ini files (vendor-nintendont-controllers),
// read with parse_hid_config like a file the player put there.
struct BuiltinPad {
    std::uint32_t vid_pid;      // VID << 16 | PID
    const char* name;           // the file's [section] name, for the log
    const char* file;           // the file it came from
    std::uint32_t text_offset;  // where the file starts in the layouts' text
    std::uint32_t text_bytes;   // and its size
};

// Made by tools/make_builtin_pads.py (src/data/builtinpads_data.cpp),
// sorted by vid_pid.
extern const BuiltinPad kBuiltinPads[];
extern const std::size_t kBuiltinPadCount;
// All the files' text, one after another, as the script writes it: the
// table's offsets point into it.
extern const std::size_t kBuiltinPadTextBytes;

// The layout for a controller's VID and PID, or nullptr.
const BuiltinPad* find_builtin_pad(std::uint32_t vid_pid);

// The layout's file, as Nintendont has it. The host build has the text in
// its program (src/data/builtinpads_text.cpp); the Wii build keeps it in
// the start-up stash instead, so its 17 KiB take no MEM1 below the 16 MiB
// line, and unpacks it when a controller needs it
// (wii/controllers/builtinpadstash.cpp). False when it can't be read;
// `no_memory`, when given, says whether that was only for lack of memory,
// so the caller can try again later.
bool builtin_pad_text(const BuiltinPad& pad, std::string& text, bool* no_memory = nullptr);

}  // namespace riftwii
