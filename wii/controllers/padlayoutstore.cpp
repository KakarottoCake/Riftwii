// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "padlayoutstore.hpp"

#include <vector>

#include "log.hpp"
#include "textfile.hpp"

namespace riftwii::wii {
namespace {

constexpr std::size_t kPadLayoutCap = 16 * 1024;  // a few dozen lines: far more than any layout needs

const char* shape_name(GcShape shape) {
    switch (shape) {
    case GcShape::Classic: return "Classic Controller";
    case GcShape::Nunchuk: return "Wii Remote + Nunchuk";
    case GcShape::Sideways: return "sideways Wii Remote";
    case GcShape::Pointing: return "pointing Wii Remote";
    }
    return "";
}

// One file's section over `layout`, logged: what it gave, and each line skipped.
void read_over(const std::string& path, const std::string& text, GcShape shape, const char* whose, GcLayout& layout) {
    std::vector<std::string> notes;
    const bool had = layout.present;
    layout.present = false;
    layout = parse_gc_layout_over(text, shape, layout, notes);
    for (const std::string& note : notes) logf("GameCube controller layout: %s, %s (skipped)\n", path.c_str(), note.c_str());
    if (layout.present)
        logf("GameCube controller layout: %s (%s) gives the %s form its layout\n", path.c_str(), whose, shape_name(shape));
    else
        logf("GameCube controller layout: %s (%s) has no section for the %s form\n", path.c_str(), whose,
             shape_name(shape));
    layout.present = layout.present || had;
}

}  // namespace

GcLayout LoadPadLayout(const std::string& game_id, GcShape shape, const std::string& pack_file, bool& sticks_swapped) {
    GcLayout layout = default_gc_layout(shape);
    sticks_swapped = false;
    std::string text;
    if (!pack_file.empty()) {
        if (ReadReplacedFile(pack_file, text, kPadLayoutCap))
            read_over(pack_file, text, shape, "the pack's", layout);
        else
            logf("GameCube controller layout: %s (the pack's) can't be read; the built-in layout stays\n",
                 pack_file.c_str());
    }
    // The player's own: the full game ID first, then its first four
    // characters, so a mod that changes the last two (its own maker code or
    // a region swap) keeps the game's layout, and a file can cover every
    // region of a game at once.
    if (game_id.size() == 6) {
        std::string path = "sd:/riftwii/layouts/" + game_id + ".txt";
        bool found = ReadReplacedFile(path, text, kPadLayoutCap);
        if (!found) {
            path = "sd:/riftwii/layouts/" + game_id.substr(0, 4) + ".txt";
            found = ReadReplacedFile(path, text, kPadLayoutCap);
        }
        if (found) read_over(path, text, shape, "the player's", layout);
    }
    if (layout.present) {
        std::vector<std::string> notes;
        sticks_swapped = gc_layout_sticks_swapped(layout, notes);
        for (const std::string& note : notes) logf("GameCube controller layout: %s (skipped)\n", note.c_str());
        if (sticks_swapped) logf("GameCube controller layout: the control stick and the C-stick trade jobs\n");
    }
    return layout;
}

}  // namespace riftwii::wii
