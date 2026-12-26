// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/picturepick.hpp"

#include <algorithm>

#include "riftwii/checkedalloc.hpp"
#include "riftwii/emulatorart.hpp"
#include "riftwii/sha256.hpp"

namespace riftwii {
namespace {

// GameTDB's folder for each of its cover sets; "" for other sources.
const char* gametdb_folder(PictureSource source) {
    switch (source) {
        case PictureSource::GameTDB:
        case PictureSource::GameTDBMod: return "cover";
        case PictureSource::GameTDBSecond: return "coverB";
        case PictureSource::GameTDBThird: return "cover2";
        case PictureSource::GameTDBFourth: return "coverB2";
        default: return "";
    }
}

bool gametdb_source(PictureSource source) { return gametdb_folder(source)[0] != 0; }

bool gametdb_id(const std::string& id) {
    if (id.size() != 4 && id.size() != 6) return false;
    return std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); });
}

// Two capitals ("US"), or four for GameTDB's Chinese sets ("ZHTW", "ZHCN").
bool gametdb_region(const std::string& region) {
    return (region.size() == 2 || region.size() == 4) && std::all_of(region.begin(), region.end(), [](char c) { return c >= 'A' && c <= 'Z'; });
}

constexpr const char* kGameTDBArt = "https://art.gametdb.com/wii/";

std::size_t source_count(const std::vector<PictureCandidate>& candidates, PictureSource source) {
    return static_cast<std::size_t>(std::count_if(candidates.begin(), candidates.end(), [&](const PictureCandidate& item) {
        return item.source == source;
    }));
}

}  // namespace

std::string picture_libretro_url(PictureSource source, const std::string& system, const std::string& name) {
    std::string url = libretro_cover_url(system, name);
    const auto folder = url.find("/Named_Boxarts/");
    if (folder == std::string::npos) return "";
    switch (source) {
        case PictureSource::Title:
            url.replace(folder, 15, "/Named_Titles/");
            break;
        case PictureSource::Screenshot:
            url.replace(folder, 15, "/Named_Snaps/");
            break;
        case PictureSource::Boxart: break;
        case PictureSource::SteamGrid:
        case PictureSource::GameTDB:
        case PictureSource::GameTDBSecond:
        case PictureSource::GameTDBMod:
        case PictureSource::GameTDBThird:
        case PictureSource::GameTDBFourth: return "";
        default: return "";
    }
    return url;
}

namespace {
bool add_candidate(std::vector<PictureCandidate>& candidates, PictureCandidate candidate) {
    if (candidate.url.empty() || candidate.url.size() > 2048) return false;
    const auto duplicate = std::find_if(candidates.begin(), candidates.end(), [&](const PictureCandidate& item) {
        return item.url == candidate.url;
    });
    if (duplicate != candidates.end()) return true;
    const std::size_t per_source = gametdb_source(candidate.source) ? kPictureGameTDBPerSet : kPictureCandidatesPerSource;
    if (candidates.size() >= kPictureCandidatesMax || source_count(candidates, candidate.source) >= per_source) return true;
    return try_push_back(candidates, std::move(candidate));
}
}  // namespace

bool picture_add_libretro(std::vector<PictureCandidate>& candidates, PictureSource source,
                          const std::string& system, const std::string& game,
                          const std::vector<std::string>& names) {
    if (candidates.size() > kPictureCandidatesMax || names.size() > kEmulatorIndexNamesMax ||
        picture_libretro_url(source, system).empty()) return false;
    if (source_count(candidates, source) >= kPictureCandidatesPerSource || candidates.size() == kPictureCandidatesMax) return true;
    std::vector<std::string> remaining;
    if (!try_reserve(remaining, names.size())) return false;
    for (const auto& name : names) {
        if (name.size() > kEmulatorArtNameMax) return false;
        remaining.push_back(name);
    }
    // Prefer the game's exact filename, then keep the automatic lookup's
    // sequel and region rules. Identical downloads are removed later.
    for (std::size_t i = 0; i < kPictureCandidatesPerSource; ++i) {
        const std::string exact = game + ".png";
        const bool exact_present = std::find(remaining.begin(), remaining.end(), exact) != remaining.end();
        const std::string name = exact_present ? exact : match_emulator_cover(game, remaining);
        if (name.empty()) break;
        if (!add_candidate(candidates, {picture_libretro_url(source, system, name), source})) return false;
        remaining.erase(std::remove(remaining.begin(), remaining.end(), name), remaining.end());
    }
    return true;
}

bool picture_add_steamgrid(std::vector<PictureCandidate>& candidates, const std::vector<std::string>& urls) {
    if (candidates.size() > kPictureCandidatesMax || urls.size() > 256) return false;
    std::size_t added = 0;
    for (const auto& url : urls) {
        if (!steamgrid_image_url(url)) return false;
        const auto before = candidates.size();
        if (!add_candidate(candidates, {url, PictureSource::SteamGrid})) return false;
        if (candidates.size() != before && ++added == kPictureCandidatesPerSource) break;
    }
    return true;
}

std::string picture_gametdb_url(const std::string& game_id, const std::string& region, PictureSource source) {
    if (!gametdb_id(game_id) || !gametdb_region(region) || !gametdb_source(source)) return "";
    return std::string(kGameTDBArt) + gametdb_folder(source) + "/" + region + "/" + game_id + ".png";
}

bool picture_add_gametdb(std::vector<PictureCandidate>& candidates, const std::string& game_id,
                         const std::string& region, PictureSource source) {
    const std::string url = picture_gametdb_url(game_id, region, source);
    if (candidates.size() > kPictureCandidatesMax || url.empty()) return false;
    return add_candidate(candidates, {url, source});
}

std::size_t picture_record_thumbnail(std::vector<PictureCandidate>& candidates, std::size_t index,
                                     const Sha256Digest& digest) {
    if (candidates.size() > kPictureCandidatesMax || index >= candidates.size()) return kPictureCandidatesMax;
    auto& candidate = candidates[index];
    candidate.thumbnail_hash = digest;
    candidate.thumbnail_hashed = true;
    for (std::size_t other = 0; other < candidates.size(); ++other) {
        const auto& previous = candidates[other];
        // GameTDB's sets count as one source: a set may hold the same
        // picture as another (and the mod's entry the game's).
        const bool same_source = previous.source == candidate.source ||
                                 (gametdb_source(previous.source) && gametdb_source(candidate.source));
        if (other == index || !same_source || !previous.thumbnail_hashed || previous.thumbnail_hash != digest) continue;
        const std::size_t duplicate = std::max(index, other);
        candidates.erase(candidates.begin() + duplicate);
        return duplicate;
    }
    return kPictureCandidatesMax;
}

std::size_t picture_page_count(std::size_t candidates) {
    if (candidates > kPictureCandidatesMax) return 0;
    return std::max<std::size_t>(1, (candidates + kPicturePageSize - 1) / kPicturePageSize);
}

bool picture_save_path_valid(const std::string& path) {
    constexpr const char* prefix = "sd:/riftwii/";
    constexpr std::size_t start = 12;
    if (path.size() > 1024 || path.compare(0, start, prefix) != 0 || path.size() < start + 5 ||
        path.compare(path.size() - 4, 4, ".png") != 0) return false;
    std::size_t at = start;
    unsigned components = 0;
    while (at < path.size()) {
        const auto end = path.find('/', at);
        const auto length = end == std::string::npos ? std::string::npos : end - at;
        const std::string component = path.substr(at, length);
        if (++components > 8 || !emulator_art_component(component)) return false;
        if (end == std::string::npos) return true;
        at = end + 1;
    }
    return false;
}

std::string picture_pick_marker(const std::vector<std::uint8_t>& png) {
    if (png.empty() || png.size() > kEmulatorCoverMax) return "";
    const auto digest = sha256(png.data(), png.size());
    static constexpr char hex[] = "0123456789abcdef";
    std::string marker = "RIFTWII-PICTURE-1\n";
    for (const auto byte : digest) {
        marker += hex[byte >> 4];
        marker += hex[byte & 15];
    }
    return marker + "\n";
}

bool picture_pick_marker_matches(const std::vector<std::uint8_t>& png, const std::string& marker) {
    return !marker.empty() && marker == picture_pick_marker(png);
}

}  // namespace riftwii
