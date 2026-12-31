// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "cover3d.hpp"
#include "homebrewart.hpp"
#include "riftwii/appmeta.hpp"

#include <ogc/cache.h>
#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <ctime>
#include <new>
#include <set>
#include <unordered_map>

#include "artfolder.hpp"
#include "log.hpp"
#include "memlimits.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/coverart.hpp"
#include "riftwii/modcover.hpp"
#include "skin.hpp"
#include "video.h"

namespace riftwii::wii {
namespace {

constexpr const char* kDir = "sd:/riftwii/covers3d";
constexpr std::time_t kRetryAfter = 7 * 24 * 60 * 60;
// The wheel considers at most eleven pictures (gui_shelf.cpp, kRingReach),
// culling those outside the screen before loading. Two sets leave room
// for the preceding frame while scrolling; slots take MEM2 only as needed.
constexpr int kSlots = 22;
// GameTDB's 3D covers are some 60 KB; a larger answer is not one.
constexpr std::size_t kMaxPng = 1u << 20;

std::string StorePath(const std::string& id) { return std::string(kDir) + "/" + id + ".rw3"; }
std::string MissPath(const std::string& id) { return std::string(kDir) + "/" + id + ".none"; }

// Beside a mod tile's picture or miss: the GameTDB entry it came from.
std::string FromPath(const std::string& id) { return std::string(kDir) + "/" + id + ".mod"; }

// The player's own 3D cover (riftwii::own_art_needs_cut): their PNG, and
// the picture cut from it beside it. In the pool under '!' and the name,
// which no ID or key starts with, apart from the downloaded one.
std::string OwnPath(const std::string& id, const char* suffix) {
    const std::string name = valid_app_tile_key(id) ? HomebrewArtName(id, HomebrewArt::Cover3d) : id;
    return name.empty() ? "" : std::string(kDir) + "/" + name + suffix;
}
std::string OwnPngPath(const std::string& id) { return OwnPath(id, ".png"); }
std::string OwnStorePath(const std::string& id) { return OwnPath(id, ".own.rw3"); }
std::string OwnSourcePath(const std::string& id) { return OwnPath(id, ".own.src"); }
std::string OwnKey(const std::string& id) { return "!" + id; }
// As a download's (kMaxPng): GameTDB's are some 60 KB. The 3D covers are
// read on the GUI thread, so the cap also bounds the one decode a picture's
// first showing costs.
constexpr std::size_t kOwnPngMax = kMaxPng;

// A game's six characters, a homebrew app's four (GameTDB keeps full and
// 3D covers for those too, riftwii/homebrewmatch.hpp), or a mod tile's
// key (riftwii/modcover.hpp).
bool ValidId(const std::string& id) { return valid_art_name(id); }

// The GameTDB entry a mod tile matches now; "" for a game, or a tile GameTDB doesn't list.
std::string TileMatch(const std::string& id) { return is_tile_art_name(id) ? ModTileCoverId(id) : std::string(); }

constexpr ArtDownload kDownload{ArtKind::Cover3d, kDir, "cover3D", kMaxPng, StorePath, MissPath, FromPath};
ArtJob g_background;

void RunBackgroundFetch() {
    OutOfMemoryScope out_of_memory;
    g_background.got = kDownload.Fetch(g_background.id, TileMatch(g_background.id), g_background.error);
    if (g_background.got != CoverFetch::Stored && out_of_memory.failed()) {
        // NoAnswer, not Failed: a memory shortage must not turn 3D covers off.
        g_background.got = CoverFetch::NoAnswer;
        g_background.error = "out of memory";
        logf("3D covers: no room to read the 3D cover of %s\n", g_background.id.c_str());
    }
    mem::WatchHeap(("after the 3D cover download of " + g_background.id).c_str());
}

struct Slot {
    std::string id;
    u8* data = nullptr;
    unsigned used = 0;
    u32 frame = 0;  // the frame it was last drawn in
};
Slot g_slots[kSlots];
std::unordered_map<std::string, Slot*> g_index;  // the filled slots by game
unsigned g_clock = 0;
u32 g_readFrame = ~0u;           // the frame a picture was last read in
std::set<std::string> g_absent;  // not on the card (the player's own: or unreadable)
// Stored pictures that were there but wouldn't load (no memory for a slot,
// a read the card refused): tried again a little later.
// Marking them absent hid a game's 3D cover until RiftWii started again,
// so the view showed its flat cover for the rest of the session.
constexpr u32 kReadRetryFrames = 600;      // about ten seconds
constexpr u32 kReadRetryMaxFrames = 3600;  // about a minute
struct ReadRetry {
    u32 after = 0;
    u32 wait = kReadRetryFrames;
};
std::unordered_map<std::string, ReadRetry> g_readRetry;
// Downloaded pictures found damaged and removed, for Home to ask for again
// (TakeDamagedCover3d): a file cut short or not one of ours never reads
// however often it is tried, and its game kept the flat cover for good.
std::vector<std::string> g_damaged;
// Mod tiles read (or found absent), by the GameTDB entry they matched then:
// once matched to another (renamed, GameTDB's list changed), read again.
std::unordered_map<std::string, std::string> g_tileReadFor;

// Reads a stored 3D cover into the pool for `key`: the slot drawn longest
// ago makes room, never one drawn in this frame or the last (still on
// screen). `path_of` names the file once a slot is free (it may read the
// card: never while none is); an empty name or a missing file notes `key`
// absent. With `could_pass` (a downloaded picture), a file that is there but
// won't load sets it, so the caller can try again later, and a damaged one
// is removed so it downloads again. Without it (the player's own, which
// has its own retry), any file that won't load notes `key` absent too.
// One read a frame; on the GUI thread (`g_damaged` is read while it is halted).
template <typename PathOf>
const u8* LoadIntoSlot(const std::string& key, PathOf path_of, bool* could_pass = nullptr) {
    if (could_pass) *could_pass = false;
    Slot* victim = nullptr;
    for (Slot& s : g_slots) {
        if (!s.id.empty() && s.frame + 1 >= FrameTimer) continue;
        if (!victim || s.used < victim->used) victim = &s;
    }
    if (!victim) return nullptr;
    if (!victim->id.empty()) g_index.erase(victim->id);
    victim->id.clear();
    g_readFrame = FrameTimer;
    const std::string path = path_of();
    FILE* f = path.empty() ? nullptr : std::fopen(path.c_str(), "rb");
    if (!f) {
        // Only a file that isn't there is absent; a card that didn't answer is not.
        const bool missing = path.empty() || errno == ENOENT || errno == ENOTDIR;
        if (missing || !could_pass) g_absent.insert(key);
        else *could_pass = true;
        return nullptr;
    }
    if (!victim->data) victim->data = skin::Mem2Alloc(kCover3dPixelBytes, skin::Mem2Part::Covers3d);
    std::uint8_t header[kCover3dHeaderSize];
    bool ok = false;
    bool damaged = false;
    if (victim->data) {
        const bool header_read = std::fread(header, 1, sizeof header, f) == sizeof header;
        // A changed header in a later version makes every stored 3D cover
        // look damaged: all are downloaded again, worth a line in its notes.
        if (header_read && !cover3d_header_valid(header)) damaged = true;
        else if (header_read) ok = std::fread(victim->data, 1, kCover3dPixelBytes, f) == kCover3dPixelBytes;
    }
    std::fclose(f);
    // A short read is damage only when the file itself is the wrong size;
    // otherwise the card missed a read, and the file is fine.
    if (!ok && !damaged && victim->data) {
        struct stat info {};
        damaged = stat(path.c_str(), &info) == 0 &&
                  static_cast<std::size_t>(info.st_size) != kCover3dHeaderSize + kCover3dPixelBytes;
    }
    if (!ok) {
        victim->id.clear();
        victim->used = 0;
        if (could_pass && damaged) {
            std::remove(path.c_str());
            g_absent.insert(key);
            g_damaged.push_back(key);
            logf("3D covers: the stored 3D cover of %s was damaged; removed, so it downloads again\n", key.c_str());
        } else if (could_pass) {
            *could_pass = true;
        } else {
            g_absent.insert(key);
        }
        return nullptr;
    }
    DCFlushRange(victim->data, kCover3dPixelBytes);
    GX_InvalidateTexAll();
    victim->id = key;
    victim->used = ++g_clock;
    victim->frame = FrameTimer;
    g_index[key] = victim;
    return victim->data;
}

std::unordered_map<std::string, OwnRetry> g_ownRetry;
// Names whose PNG was found, so a picture waiting for a slot or a retry
// doesn't look on the card again every frame.
std::set<std::string> g_ownFound;

constexpr OwnArt kOwn{ArtKind::Cover3d, kOwnPngMax, kCover3dHeaderSize + kCover3dPixelBytes,
                      OwnPngPath, OwnStorePath, OwnSourcePath};

// The player's own 3D cover for `id` (a game's ID or a mod tile's key), cut
// from their PNG the first time it is wanted; nullptr when there is none.
const u8* OwnCover3dTexture(const std::string& id) {
    const bool app = valid_app_tile_key(id);
    if (!ValidId(id) && !app) return nullptr;
    if (app && HomebrewArtName(id, HomebrewArt::Cover3d).empty()) return nullptr;
    const std::string key = OwnKey(id);
    const auto found = g_index.find(key);
    if (found != g_index.end()) {
        found->second->used = ++g_clock;
        found->second->frame = FrameTimer;
        return found->second->data;
    }
    if (g_absent.count(key)) return nullptr;
    // No PNG, as for most games: noted without using this frame's one read
    // from the card, so the downloaded picture behind it isn't held up.
    if (!g_ownFound.count(key)) {
        struct stat png_info {};
        if (stat(OwnPngPath(id).c_str(), &png_info) != 0 && (errno == ENOENT || errno == ENOTDIR)) {
            g_absent.insert(key);
            return nullptr;
        }
        g_ownFound.insert(key);
    }
    if (g_readFrame == FrameTimer) return nullptr;
    const auto waiting = g_ownRetry.find(key);
    if (waiting != g_ownRetry.end() && static_cast<s32>(FrameTimer - waiting->second.after) < 0) return nullptr;
    OwnCut cut = OwnCut::None;
    const u8* picture = LoadIntoSlot(key, [&] {
        cut = kOwn.Cut(id);
        return cut == OwnCut::Ready ? OwnStorePath(id) : std::string();
    });
    if (picture) {
        g_ownRetry.erase(key);
    } else if (cut == OwnCut::Retry || cut == OwnCut::Ready) {
        // Ready, yet it wouldn't read (or no memory for its slot): without its
        // note it no longer counts as cut, so the retry cuts it again.
        if (cut == OwnCut::Ready) std::remove(OwnSourcePath(id).c_str());
        OwnRetry& retry = g_ownRetry[key];
        if (++retry.tries < kOwnTries) {
            g_absent.erase(key);
            retry.after = FrameTimer + kOwnRetryFrames;
        }
    }
    return picture;
}

}  // namespace

void ForgetCover3dMiss(const std::string& game_id) {
    if (ValidId(game_id)) std::remove(MissPath(game_id).c_str());
}

bool Cover3dWanted(const std::string& game_id) {
    if (!ValidId(game_id)) return false;
    const std::string match = TileMatch(game_id);
    // A mod tile GameTDB doesn't list: nothing to ask for (it shows its game's).
    if (is_tile_art_name(game_id) && match.empty()) return false;
    // Answered from the folder's listing inside Home's ArtFolderLook.
    struct stat st;
    StoredArt stored;
    stored.picture = ArtFileThere(StorePath(game_id));
    stored.recent_miss = ArtFileStat(MissPath(game_id), st) && std::time(nullptr) - st.st_mtime < kRetryAfter;
    if (!match.empty()) stored.from = ReadTileArtFrom(FromPath(game_id));
    return art_wanted(game_id, match, stored);
}

bool StartCover3dFetch(const std::string& game_id) {
    return g_background.Prepare(game_id) && g_background.Launch(RunBackgroundFetch);
}

const std::string& Cover3dFetchGame() { return g_background.id; }

bool TakeCover3dFetch(std::string& game_id, CoverFetch& got, std::string& error) {
    return g_background.Take(game_id, got, error);
}

const u8* Cover3dTexture(const std::string& game_id) {
    if (!ValidId(game_id)) return nullptr;
    const bool tile = is_tile_art_name(game_id);
    const std::string match = tile ? ModTileCoverId(game_id) : std::string();
    if (tile) {
        const auto read_for = g_tileReadFor.find(game_id);
        if (read_for != g_tileReadFor.end() && read_for->second != match) ForgetCover3d(game_id);
        // A tile GameTDB doesn't list has none of its own: its game's shows.
        if (match.empty()) return nullptr;
    }
    const auto found = g_index.find(game_id);
    if (found != g_index.end()) {
        found->second->used = ++g_clock;
        found->second->frame = FrameTimer;
        return found->second->data;
    }
    if (g_readFrame == FrameTimer || g_absent.count(game_id)) return nullptr;
    const auto waiting = g_readRetry.find(game_id);
    if (waiting != g_readRetry.end() && static_cast<s32>(FrameTimer - waiting->second.after) < 0) return nullptr;
    bool could_pass = false;
    const u8* picture = LoadIntoSlot(
        game_id,
        [&] {
            // A tile's picture only when it came from the entry the tile matches now.
            if (tile) g_tileReadFor[game_id] = match;
            const bool current = !tile || tile_art_current(ReadTileArtFrom(FromPath(game_id)), match);
            return current ? StorePath(game_id) : std::string();
        },
        &could_pass);
    if (picture) {
        g_readRetry.erase(game_id);
    } else if (could_pass) {
        // Each failure in a row waits twice as long, up to a minute, so a
        // card that keeps refusing costs one small read a minute, not one a frame.
        ReadRetry& retry = g_readRetry[game_id];
        if (retry.after != 0) retry.wait = std::min(retry.wait * 2, kReadRetryMaxFrames);
        retry.after = FrameTimer + retry.wait;
        if (retry.after == 0) retry.after = 1;
        logf("3D covers: the stored 3D cover of %s wouldn't load; trying again in %u s\n", game_id.c_str(),
             static_cast<unsigned>(retry.wait / 60));
    }
    return picture;
}

const u8* TileCover3dTexture(const std::string& cover_name, const std::string& game_id, const u8* front) {
    // As TileBoxTexture: the player's own 3D cover for this tile or game
    // first, whatever the tile is called (riftwii::own_art_needs_cut), then
    // riftwii::tile_art_order's: a mod tile's own 3D cover after only the
    // player's own PNG for that tile.
    if (const u8* players = OwnCover3dTexture(cover_name)) return players;
    if (valid_app_tile_key(cover_name)) {
        if (front && CoverBeforeBox(cover_name)) return nullptr;
        const std::string fallback = HomebrewCoverId(cover_name);
        return fallback.empty() ? nullptr : TileCover3dTexture(fallback, fallback, front);
    }
    const bool tile = is_tile_art_name(cover_name);
    if (tile_art_order(tile, front && tile && CoverIsTileOwn(cover_name), false).tile_art_first) {
        if (const u8* own_case = Cover3dTexture(cover_name)) return own_case;
    }
    if (tile_art_order(tile, false, front && CoverBeforeBox(cover_name)).flat_before_game_art) return nullptr;
    if (game_id.empty()) return nullptr;
    // A mod tile with no 3D cover of its own: its game's, the player's own first.
    if (tile) {
        if (const u8* players_game = OwnCover3dTexture(game_id)) return players_game;
    }
    return Cover3dTexture(game_id);
}

bool TakeDamagedCover3d(std::string& game_id) {
    if (g_damaged.empty()) return false;
    game_id = g_damaged.back();
    g_damaged.pop_back();
    return true;
}

void ForgetCover3d(const std::string& game_id) {
    g_absent.erase(game_id);
    g_readRetry.erase(game_id);
    g_absent.erase(OwnKey(game_id));
    g_ownRetry.erase(OwnKey(game_id));
    g_ownFound.erase(OwnKey(game_id));
    const auto own = g_index.find(OwnKey(game_id));
    if (own != g_index.end()) {
        own->second->id.clear();
        own->second->used = 0;
        g_index.erase(own);
    }
    g_tileReadFor.erase(game_id);
    const auto found = g_index.find(game_id);
    if (found == g_index.end()) return;
    found->second->id.clear();
    found->second->used = 0;
    g_index.erase(found);
}

void ForgetAllCovers3d() {
    g_absent.clear();
    g_readRetry.clear();
    g_ownRetry.clear();
    g_ownFound.clear();
    g_tileReadFor.clear();
    g_index.clear();
    for (Slot& s : g_slots) {
        s.id.clear();
        s.used = 0;
    }
}

}  // namespace riftwii::wii
