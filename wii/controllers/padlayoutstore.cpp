// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "padlayoutstore.hpp"

#include <sys/stat.h>

#include <cstdio>
#include <utility>
#include <vector>

#include "log.hpp"
#include "riftwii/imagevolume.hpp"
#include "textfile.hpp"
#include "usbcatalog.hpp"

namespace riftwii::wii {
namespace {

// All of a launch's gestures' samples in the stand-in's memory (MEM2 the
// game goes without): about 1 KB a gesture, at most kGcLayoutGestures.
constexpr std::size_t kGestureSampleBytes = 16 * 1024;

// A pack's file (its layout or one of its gestures), read where the pack
// is: a pack on a USB drive through the menu's own reader, which knows every
// partition the menu shows packs from ("usb2:/..." too, where the libc mount
// has only the first); one on the card as the card's files are. Never more
// than `cap` bytes.
bool read_pack_file(const std::string& path, std::string& out, std::size_t cap) {
    if (riftwii::is_usb_path(path)) return read_usb_text(path, out, cap);
    return ReadReplacedFile(path, out, cap);
}

// After a read of `path` failed: a file that is there all the same (bigger
// than `cap`, or the read failed) is logged, so the player learns why the
// file they wrote isn't used.
void log_unreadable(const std::string& path, std::size_t cap) {
    struct stat st;
    if (stat(path.c_str(), &st) == 0)
        logf("GameCube controller layout: %s can't be read (over %u bytes, or the read failed): skipped\n",
             path.c_str(), static_cast<unsigned>(cap));
}

// One player's layout file, `path`, into `text`.
bool read_player_file(const std::string& path, std::string& text) {
    if (ReadReplacedFile(path, text, kPadLayoutCap)) return true;
    log_unreadable(path, kPadLayoutCap);
    return false;
}

// The player's own layout for `game_id`: sd:/riftwii/layouts/<game ID>.txt,
// else <its first four characters>.txt.
bool read_player_layout(const std::string& game_id, std::string& text, std::string& path) {
    if (game_id.size() != 6) return false;
    path = "sd:/riftwii/layouts/" + game_id + ".txt";
    if (read_player_file(path, text)) return true;
    path = "sd:/riftwii/layouts/" + game_id.substr(0, 4) + ".txt";
    return read_player_file(path, text);
}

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

// The gestures `layout` names, each from the pack's folder (beside
// `pack_file`) or RiftWii's shared set, logged.
std::vector<GcGesture> load_gestures(const GcLayout& layout, GcShape shape, const std::string& pack_file) {
    std::vector<GcGesture> gestures;
    std::size_t sample_bytes = 0;
    std::string pack_dir;
    const std::size_t slash = pack_file.rfind('/');
    if (slash != std::string::npos) pack_dir = pack_file.substr(0, slash + 1);
    for (const std::string& name : layout.gestures) {
        GcGesture g;
        std::string text, path, why;
        bool read = false;
        if (!pack_dir.empty()) {
            path = pack_dir + "gestures/" + name + ".txt";
            read = read_pack_file(path, text, kGestureFileCap);
            if (!read) log_unreadable(path, kGestureFileCap);
        }
        if (!read) {
            path = "sd:/riftwii/gestures/" + name + ".txt";
            read = ReadReplacedFile(path, text, kGestureFileCap);
            if (!read) log_unreadable(path, kGestureFileCap);
        }
        if (!read) {
            logf("GameCube controller layout: gesture \"%s\" has no file it can read (the pack's gestures/%s.txt or "
                 "sd:/riftwii/gestures/%s.txt): its buttons play none\n",
                 name.c_str(), name.c_str(), name.c_str());
        } else if (!parse_gc_gesture(text, g, why)) {
            logf("GameCube controller layout: %s, %s: the gesture skipped, its buttons play none\n", path.c_str(),
                 why.c_str());
            g = GcGesture();
        } else if (g.device == kGcGestureNunchuk && shape != GcShape::Nunchuk) {
            logf("GameCube controller layout: %s is a Nunchuk's motion, and the %s form has no Nunchuk: the gesture "
                 "skipped\n",
                 path.c_str(), shape_name(shape));
            g = GcGesture();
        } else if (sample_bytes + g.samples.size() * sizeof(std::int16_t) > kGestureSampleBytes) {
            logf("GameCube controller layout: %s goes past the gestures' %u bytes: the gesture skipped\n", path.c_str(),
                 static_cast<unsigned>(kGestureSampleBytes));
            g = GcGesture();
        } else {
            sample_bytes += g.samples.size() * sizeof(std::int16_t);
            logf("GameCube controller layout: gesture \"%s\" from %s: %u moments at %u a second (%u ms)%s%s\n",
                 name.c_str(), path.c_str(), g.moments(), g.rate, g.moments() * 1000u / g.rate,
                 g.device == (kGcGestureRemote | kGcGestureNunchuk) ? ", the Wii Remote and the Nunchuk"
                 : g.device == kGcGestureNunchuk                   ? ", the Nunchuk"
                                                                    : "",
                 g.loop ? ", looping while held" : "");
            if (g.device != kGcGestureRemote && shape != GcShape::Nunchuk)
                logf("GameCube controller layout: %s: the %s form has no Nunchuk, the Wii Remote's part plays alone\n",
                     path.c_str(), shape_name(shape));
        }
        gestures.push_back(std::move(g));  // its samples moved, not copied (GitHub CodeRabbit on #837)
    }
    return gestures;
}

}  // namespace

GcLayout LoadPadLayout(const std::string& game_id, GcShape shape, const std::string& pack_file, bool& sticks_swapped,
                       std::vector<GcLaunchContext>& contexts, std::vector<GcGesture>& gestures) {
    sticks_swapped = false;
    contexts.clear();
    gestures.clear();
    // The pack's file, then the player's own: the full game ID first, then
    // its first four characters (the game and its region, without the maker
    // code), so a mod that changes the last two keeps the game's layout.
    std::string pack_text, player_text, player_path;
    bool have_pack = false, have_player = false;
    if (!pack_file.empty()) {
        have_pack = read_pack_file(pack_file, pack_text, kPadLayoutCap);
        if (!have_pack)
            logf("GameCube controller layout: %s (the pack's) can't be read; the built-in layout stays\n",
                 pack_file.c_str());
    }
    have_player = read_player_layout(game_id, player_text, player_path);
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
        // No pack layout read, no pack gestures: a network pack's folder can
        // hold gestures from a copy that stopped before its layout
        // (CodeRabbit on GitHub, 17 Dec).
        gestures = load_gestures(layout, shape, have_pack ? pack_file : std::string());
    }
    return layout;
}

std::vector<std::string> PadLayoutGestureNames(const std::string& game_id, GcShape shape,
                                               const std::string& pack_text) {
    std::string player_text, player_path;
    const bool have_player = read_player_layout(game_id, player_text, player_path);
    GcLayoutFileResult pack, player;
    const GcLayout layout =
        gc_layout_from_files(shape, &pack_text, have_player ? &player_text : nullptr, pack, player);
    return layout.present ? layout.gestures : std::vector<std::string>();
}

}  // namespace riftwii::wii
