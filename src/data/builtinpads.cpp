// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/builtinpads.hpp"

namespace riftwii {

const BuiltinPad* find_builtin_pad(std::uint32_t vid_pid) {
    for (std::size_t i = 0; i < kBuiltinPadCount; ++i) {
        if (kBuiltinPads[i].vid_pid == vid_pid) return &kBuiltinPads[i];
    }
    return nullptr;
}

#ifndef GEKKO
// The host build's text is in its program (src/data/builtinpads_text.cpp).
// The Wii's builtin_pad_text unpacks it from the start-up stash instead
// (wii/controllers/builtinpadstash.cpp), and Makefile.wii leaves that file
// out.
extern const char kBuiltinPadText[];

bool builtin_pad_text(const BuiltinPad& pad, std::string& text, bool* no_memory) {
    // The host's copy is in the program, so it never needs memory to read.
    if (no_memory != nullptr) *no_memory = false;
    if (pad.text_offset > kBuiltinPadTextBytes || pad.text_bytes > kBuiltinPadTextBytes - pad.text_offset) {
        return false;
    }
    text.assign(kBuiltinPadText + pad.text_offset, pad.text_bytes);
    return true;
}
#endif

}  // namespace riftwii
