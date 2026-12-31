// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "discart.hpp"

#include <malloc.h>
#include <ogc/cache.h>
#include <sys/stat.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

#include "log.hpp"
#include "memlimits.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/coverart.hpp"
#include "riftwii/loaderfiles.hpp"

namespace riftwii::wii {
namespace {

constexpr const char* kDir = "sd:/riftwii/discs";
constexpr std::time_t kRetryAfter = 7 * 24 * 60 * 60;
// GameTDB's disc pictures are some 30 to 60 KB; a larger answer is not one.
constexpr std::size_t kMaxPng = 512u << 10;

std::string StorePath(const std::string& id) { return std::string(kDir) + "/" + id + ".png"; }
std::string MissPath(const std::string& id) { return std::string(kDir) + "/" + id + ".none"; }

// A game's six characters, or a channel's four.
bool ValidId(const std::string& id) {
    return loader_file_id(id);
}

constexpr ArtDownload kDownload{ArtKind::Disc, kDir, "disc", kMaxPng, StorePath, MissPath, nullptr};
ArtJob g_background;

void RunBackgroundFetch() {
    OutOfMemoryScope out_of_memory;
    g_background.got = kDownload.Fetch(g_background.id, {}, g_background.error);
    if (g_background.got != CoverFetch::Stored && out_of_memory.failed()) {
        g_background.got = CoverFetch::NotFound;
        g_background.error = "out of memory";
        logf("Disc art: no room to read the disc picture of %s\n", g_background.id.c_str());
    }
    mem::WatchHeap(("after the disc art download of " + g_background.id).c_str());
}

// A stored picture that cannot be shown (a write cut short, a damaged
// card) goes, so the page downloads it again.
bool Unusable(const std::string& game_id, const std::string& why) {
    logf("Disc art: %s on the card cannot be used (%s); it is downloaded again\n", game_id.c_str(), why.c_str());
    std::remove(StorePath(game_id).c_str());
    return false;
}

}  // namespace

DiscArt::~DiscArt() { free(data); }

bool DiscArtWanted(const std::string& game_id) {
    if (!ValidId(game_id)) return false;
    struct stat st;
    if (stat(StorePath(game_id).c_str(), &st) == 0) return false;
    if (stat(MissPath(game_id).c_str(), &st) == 0 && std::time(nullptr) - st.st_mtime < kRetryAfter) return false;
    return true;
}

bool StartDiscArtFetch(const std::string& game_id) {
    return g_background.Prepare(game_id) && g_background.Launch(RunBackgroundFetch);
}

const std::string& DiscArtFetchGame() { return g_background.id; }

bool TakeDiscArtFetch(std::string& game_id, CoverFetch& got, std::string& error) {
    return g_background.Take(game_id, got, error);
}

bool LoadDiscArt(const std::string& game_id, DiscArt& out) {
    if (!ValidId(game_id)) return false;
    FILE* f = std::fopen(StorePath(game_id).c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size <= 0 || static_cast<std::size_t>(size) > kMaxPng) {
        std::fclose(f);
        return Unusable(game_id, "its size is wrong");
    }
    std::vector<std::uint8_t> png(static_cast<std::size_t>(size));
    const bool read = std::fread(png.data(), 1, png.size(), f) == png.size();
    std::fclose(f);
    if (!read) return Unusable(game_id, "it could not be read");
    std::vector<std::uint8_t> rgba;
    int w = 0, h = 0;
    std::string why;
    if (!DecodePngRgba(png, rgba, w, h, why)) {
        // No room is not a damaged file: it stays for the next page.
        if (took_out_of_memory()) return false;
        return Unusable(game_id, why);
    }
    int tw = 0, th = 0;
    const std::vector<std::uint8_t> texture = disc_art_texture(rgba.data(), w, h, tw, th);
    if (texture.empty()) return Unusable(game_id, "it is " + std::to_string(w) + "x" + std::to_string(h));
    u8* data = static_cast<u8*>(memalign(32, texture.size()));
    if (!data) return false;
    std::memcpy(data, texture.data(), texture.size());
    DCFlushRange(data, texture.size());
    free(out.data);
    out.data = data;
    out.w = tw;
    out.h = th;
    return true;
}

}  // namespace riftwii::wii
