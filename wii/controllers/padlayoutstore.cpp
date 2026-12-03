// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "padlayoutstore.hpp"

#include <cstdio>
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

// One file's notes and outcome, logged.
void log_file(const std::string& path, const char* whose, GcShape shape, const GcLayoutFileResult& result) {
    for (const std::string& note : result.notes)
        logf("GameCube controller layout: %s, %s (skipped)\n", path.c_str(), note.c_str());
    if (result.had_section)
        logf("GameCube controller layout: %s (%s) gives the %s form its layout\n", path.c_str(), whose, shape_name(shape));
    else
        logf("GameCube controller layout: %s (%s) has no section for the %s form\n", path.c_str(), whose,
             shape_name(shape));
}

// A context's condition in words, for the log.
std::string describe(const GcLaunchContext& c) {
    char buf[96];
    if (c.when == GcWhen::Held) {
        // The buttons by name, as the file writes them ("while B is held").
        static const struct {
            std::uint32_t bit;
            const char* name;
        } kNames[] = {{1u << 8, "A"},     {1u << 9, "B"},      {1u << 10, "X"},     {1u << 11, "Y"},
                      {1u << 4, "Z"},     {1u << 6, "L"},      {1u << 5, "R"},      {1u << 12, "Start"},
                      {1u << 3, "up"},    {1u << 2, "down"},   {1u << 0, "left"},   {1u << 1, "right"},
                      {kGcHeldStickLeft, "the control stick left"},  {kGcHeldStickRight, "the control stick right"},
                      {kGcHeldStickUp, "the control stick up"},      {kGcHeldStickDown, "the control stick down"}};
        std::string names;
        for (const auto& n : kNames)
            if (c.value & n.bit) names += (names.empty() ? "" : " or ") + std::string(n.name);
        return "while " + (names.empty() ? std::string("nothing") : names) + " is held";
    }
    const char* op = c.when == GcWhen::Equal ? "==" : c.when == GcWhen::NotEqual ? "!=" : "&";
    if (c.pointer)
        std::snprintf(buf, sizeof(buf), "while u%u [0x%08x] + 0x%x %s 0x%x", 8u * c.bytes, static_cast<unsigned>(c.address),
                      static_cast<unsigned>(c.offset), op, static_cast<unsigned>(c.value));
    else
        std::snprintf(buf, sizeof(buf), "while u%u 0x%08x %s 0x%x", 8u * c.bytes, static_cast<unsigned>(c.address), op,
                      static_cast<unsigned>(c.value));
    return buf;
}

}  // namespace

GcLayout LoadPadLayout(const std::string& game_id, GcShape shape, const std::string& pack_file, bool& sticks_swapped,
                       std::vector<GcLaunchContext>& contexts) {
    sticks_swapped = false;
    contexts.clear();
    // The pack's file, then the player's own: the full game ID first, then
    // its first four characters (the game and its region, without the maker
    // code), so a mod that changes the last two keeps the game's layout.
    std::string pack_text, player_text, player_path;
    bool have_pack = false, have_player = false;
    if (!pack_file.empty()) {
        have_pack = ReadReplacedFile(pack_file, pack_text, kPadLayoutCap);
        if (!have_pack)
            logf("GameCube controller layout: %s (the pack's) can't be read; the built-in layout stays\n",
                 pack_file.c_str());
    }
    if (game_id.size() == 6) {
        player_path = "sd:/riftwii/layouts/" + game_id + ".txt";
        have_player = ReadReplacedFile(player_path, player_text, kPadLayoutCap);
        if (!have_player) {
            player_path = "sd:/riftwii/layouts/" + game_id.substr(0, 4) + ".txt";
            have_player = ReadReplacedFile(player_path, player_text, kPadLayoutCap);
        }
    }
    GcLayoutFileResult pack, player;
    GcLayout layout = gc_layout_from_files(shape, have_pack ? &pack_text : nullptr, have_player ? &player_text : nullptr,
                                           pack, player);
    if (have_pack) log_file(pack_file, "the pack's", shape, pack);
    if (have_player) log_file(player_path, "the player's", shape, player);
    if (layout.present) {
        std::vector<std::string> notes;
        sticks_swapped = gc_layout_sticks_swapped(layout, notes);
        for (const std::string& note : notes) logf("GameCube controller layout: %s (skipped)\n", note.c_str());
        if (sticks_swapped) logf("GameCube controller layout: the control stick and the C-stick trade jobs\n");
        if (layout.shake_burst != 0 || layout.shake_hz != 0 || layout.shake_tenths != 0)
            logf("GameCube controller layout: the shake plays %s%s at %u Hz, %u.%u g\n",
                 layout.shake_burst != 0 ? std::to_string(layout.shake_burst).c_str() : "as long as it's held",
                 layout.shake_burst != 0 ? " frames per press" : "",
                 layout.shake_hz != 0 ? static_cast<unsigned>(layout.shake_hz) : 6u,
                 (layout.shake_tenths != 0 ? layout.shake_tenths : 34u) / 10u,
                 (layout.shake_tenths != 0 ? layout.shake_tenths : 34u) % 10u);
        notes.clear();
        contexts = gc_layout_launch_contexts(layout, notes);
        for (const std::string& note : notes) logf("GameCube controller layout: %s (skipped)\n", note.c_str());
        for (const GcLaunchContext& c : contexts)
            logf("GameCube controller layout: context \"%s\" plays %s%s\n", c.name.c_str(), describe(c).c_str(),
                 c.table.sticks_swapped ? ", the sticks trading jobs" : "");
    }
    return layout;
}

}  // namespace riftwii::wii
