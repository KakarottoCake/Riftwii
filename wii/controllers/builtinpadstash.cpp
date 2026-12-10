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
#include "riftwii/checkedalloc.hpp"
#include "stash.hpp"

namespace riftwii {

bool builtin_pad_text(const BuiltinPad& pad, std::string& text, bool* no_memory) {
    if (no_memory != nullptr) *no_memory = false;
    std::string all;
    bool unpack_no_memory = false;
    if (!wii::stash::UnpackText("builtinpads.zst", all, &unpack_no_memory)) {
        if (unpack_no_memory) {
            if (no_memory != nullptr) *no_memory = true;
            wii::logf("USB controllers: RiftWii's own layouts were not unpacked: there is not enough memory\n");
        } else {
            wii::logf("USB controllers: RiftWii's own layouts could not be unpacked from the start-up data\n");
        }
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
    // The layout's own copy is asked for too, while the whole text is held
    // (and its terminating zero).
    if (!riftwii::can_allocate(static_cast<std::size_t>(pad.text_bytes) + 1)) {
        if (no_memory != nullptr) *no_memory = true;
        wii::logf("USB controllers: RiftWii's own layout was not copied: there is not enough memory\n");
        return false;
    }
    text.assign(all, pad.text_offset, pad.text_bytes);
    return true;
}

}  // namespace riftwii
