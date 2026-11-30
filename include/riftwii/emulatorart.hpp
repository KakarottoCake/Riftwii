// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace riftwii {

constexpr std::size_t kEmulatorCoverMax = 2u << 20;
constexpr std::size_t kEmulatorIndexMax = 2u << 20;
constexpr std::size_t kEmulatorIndexNamesMax = 16384;
constexpr std::size_t kEmulatorArtNameMax = 255;
constexpr std::size_t kSteamGridJsonMax = 512u << 10;
constexpr std::int64_t kEmulatorArtWeek = 7 * 24 * 60 * 60;

// A single folder/file component, never a relative path. Used for local
// covers and for the optional libretro system folder in the manifest.
bool emulator_art_component(const std::string& name);
bool emulator_cover_id(const std::string& id);
// Persistent paths use the scanned game's stable ID, never a catalog index
// or a download session. Banner shapes share source misses, not pictures.
std::string emulator_art_cache_path(const std::string& id);
std::string emulator_art_miss_path(const std::string& id, const std::string& source);
std::string libretro_cover_name(const std::string& game);
std::string libretro_cover_url(const std::string& system, const std::string& name = "");

// libretro keeps the same pictures in its libretro-thumbnails repositories
// on GitHub, one per system ("Nintendo - Nintendo 64" is
// Nintendo_-_Nintendo_64). When thumbnails.libretro.com has no answer
// (on 2026-11-30 it served an empty library), covers come from there.
// The repository name, or "" for a system name GitHub could not hold.
std::string libretro_mirror_repo(const std::string& system);
// A picture's raw.githubusercontent.com address (`titles`: the title
// screens a banner is made from, else the box art), or "" if invalid.
std::string libretro_mirror_url(const std::string& system, const std::string& name, bool titles = false);
// The GitHub API address listing that folder's files, or "".
std::string libretro_mirror_list_url(const std::string& system, bool titles = false);
// The largest folder listing taken: PlayStation's box art was 3.1 MB
// (about 9,500 files) in 2026-11.
constexpr std::size_t kEmulatorMirrorListMax = 6u << 20;
// Reads that listing (a GitHub git tree): the PNG files' names, sorted.
// A truncated, malformed or oversized listing leaves no partial result.
bool parse_libretro_mirror_list(std::string_view json, std::vector<std::string>& names);
// How asking for one picture ended.
enum class ArtAnswer { Found, Missing, Unanswered };
// One picture asked of libretro's server (`own`) and of its GitHub copy
// (`mirror`, Unanswered when it was not asked or could not be): found if
// either has it. Otherwise the source whose cover list was read decides,
// so a failure of one never turns into a week-long miss on the other's
// word: with libretro's own list (its server works), its answer stands
// exactly as before the copy existed; with the copy's list (libretro's
// server gave none, as on 2026-11-30), the copy's answer does.
ArtAnswer libretro_answer(ArtAnswer own, ArtAnswer mirror, bool list_from_mirror);

// Some pictures are links to another (git symlinks); raw.githubusercontent
// then answers with the target's file name, not a PNG. Returns that name
// when `body` is such an answer: a lone PNG name in the same folder.
bool libretro_mirror_link(const std::vector<std::uint8_t>& body, std::string& target);

// Only relative, percent-encoded PNG links from the directory listing are
// accepted. A malformed/oversized list leaves no partial result.
bool parse_libretro_index(const std::string& html, std::vector<std::string>& names);
bool serialize_emulator_index(const std::vector<std::string>& names, std::string& text);
bool parse_emulator_index(const std::string& text, std::vector<std::string>& names);
// Returns a PNG filename. Close sequels and ambiguous loose matches are
// refused; equivalent region variants prefer the game's region, then US/EU/JP.
std::string match_emulator_cover(const std::string& game, const std::vector<std::string>& names);

// Separate miss files for each source mean enabling a fallback (or changing
// its system/key) does not inherit a miss from another source.
bool emulator_art_miss_fresh(const std::string& text, const std::string& source, std::int64_t now);
std::string emulator_art_miss(const std::string& source, std::int64_t now);

struct SteamGridGame {
    std::uint32_t id = 0;
    std::string name;
};
bool steamgrid_key_valid(const std::string& key);
bool steamgrid_image_url(const std::string& url);
bool parse_steamgrid_search(const std::string& json, std::vector<SteamGridGame>& games);
bool parse_steamgrid_grids(const std::string& json, std::vector<std::string>& urls, bool wide = false);
std::uint32_t match_steamgrid_game(const std::string& game, const std::vector<SteamGridGame>& games);

}  // namespace riftwii
