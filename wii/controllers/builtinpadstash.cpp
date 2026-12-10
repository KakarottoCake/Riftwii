// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The Wii's builtin_pad_text (riftwii/builtinpads.hpp): the layouts' text
// is in the start-up stash as builtinpads.zst (Makefile.wii, made by
// tools/make_builtin_pads.py --text), not in the program, so its 17 KiB
// take no MEM1 below the 16 MiB line. A layout is wanted only when a USB
// controller with no file of the player's is plugged in, so the text is
// unpacked then and freed again at once.
#include "riftwii/builtinpads.hpp"

#include "log.hpp"
#include "stash.hpp"

namespace riftwii {

bool builtin_pad_text(const BuiltinPad& pad, std::string& text) {
    std::string all;
    if (!wii::stash::UnpackText("builtinpads.zst", all)) {
        wii::logf("USB controllers: RiftWii's own layouts could not be unpacked from the start-up data\n");
        return false;
    }
    // The table and the text come from the same script; a stash from
    // another build is caught by its version check, and a size that
    // doesn't match is not trusted.
    if (all.size() != kBuiltinPadTextBytes || pad.text_offset > all.size() ||
        pad.text_bytes > all.size() - pad.text_offset) {
        wii::logf("USB controllers: RiftWii's own layouts in the start-up data are %u bytes, not the %u this "
                  "program expects\n",
                  static_cast<unsigned>(all.size()), static_cast<unsigned>(kBuiltinPadTextBytes));
        return false;
    }
    text.assign(all, pad.text_offset, pad.text_bytes);
    return true;
}

}  // namespace riftwii
