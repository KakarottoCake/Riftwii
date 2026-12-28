// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <gctypes.h>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

// Box art (riftwii/coverart.hpp) on the Wii: fetched from GameTDB (or the
// emulator sources in emulatorcovers.hpp) into
// sd:/riftwii/covers/<ID>.rwc, and read back into a fixed pool of
// textures in MEM2 (up to 369 covers, within a shared 7 MB picture budget)
// for drawing.
namespace riftwii::wii {

// True when the game has no stored cover and GameTDB was not found
// without one in the last week.
bool CoverWanted(const std::string& game_id);
// Forgets that GameTDB had no cover for the game, so the next look asks
// again instead of waiting out the week (Settings > Download missing covers).
void ForgetCoverMiss(const std::string& game_id);
// True when the game's cover is on the card.
bool CoverStored(const std::string& game_id);

enum class CoverFetch { Stored, NotFound, NoAnswer, Failed };

bool ReadPicture(const std::string& path, long limit, std::vector<std::uint8_t>& out);
bool WriteArtFile(const std::string& path, const std::vector<std::uint8_t>& bytes);
bool InflateCoverPng(const std::uint8_t* data, std::size_t size, std::uint8_t* out, std::size_t out_size);

// The worker owns the answer from launch until Take joins it. Each picture
// kind keeps its own pending answer, even though they share one thread.
struct ArtJob {
    std::string id;
    CoverFetch got = CoverFetch::Failed;
    std::string error;

    bool Prepare(const std::string& game_id);
    bool Launch(void (*worker)(), bool run_here = true);
    bool Take(std::string& game_id, CoverFetch& result, std::string& why);
};

using ArtPath = std::string (*)(const std::string&);
enum class ArtKind { Box, Cover3d, Disc };
struct ArtDownload {
    ArtKind kind;
    const char* folder;
    const char* category;
    std::size_t limit;
    ArtPath picture;
    ArtPath miss;
    ArtPath from;  // null for discs, which never have mod tiles

    CoverFetch Fetch(const std::string& game_id, const std::string& tile_match, std::string& error) const;
    CoverFetch NoteTileMiss(const std::string& key, const std::string& art_of, bool missed, std::string& error) const;
};

// What a try at the player's own picture came to. Retry: a failure that
// may pass (no memory, the card full or refusing a read or write): tried
// again some seconds later, a few times, rather than given up on until
// RiftWii starts again.
enum class OwnCut { Ready, None, Retry };
constexpr u32 kOwnRetryFrames = 600;  // about ten seconds
constexpr int kOwnTries = 3;
struct OwnRetry {
    u32 after = 0;
    int tries = 0;
};

struct OwnArt {
    ArtKind kind;
    std::size_t limit;
    std::size_t file_size;
    ArtPath png;
    ArtPath cut;
    ArtPath source;

    OwnCut Cut(const std::string& id) const;
};

// Downloads, shrinks and stores the game's cover. NotFound: GameTDB has
// none (remembered for a week); NoAnswer: no answer about it (no network,
// TLS, a timeout, GameTDB in trouble, no memory to prepare it; `error`),
// not remembered; Failed: the card could not be written (`error`). The
// shelf's boxes and the 3D
// covers (boxart.hpp, cover3d.hpp) answer the same way.
CoverFetch FetchCover(const std::string& game_id, std::string& error);

// FetchCover on the network's background thread (NetRunInBackground), so
// the menu keeps answering while the network comes up and GameTDB answers
// (seconds). One at a time: false while the network's thread is busy or
// the last one's answer was not taken yet.
bool StartCoverFetch(const std::string& game_id);
// The game a started fetch is for, until its answer is taken ("" if none).
const std::string& CoverFetchGame();
// Whether the fetch TakeCoverFetch last gave was of GameTDB's second set
// (CoverSecondSet when it started): a set changed meanwhile means another
// fetch.
bool TakenFetchWasSecondSet();
// The answer of a started fetch once it has finished, once.
bool TakeCoverFetch(std::string& game_id, CoverFetch& got, std::string& error);

// The game's cover as an RGB5A3 texture of kCoverWidth x kCoverHeight,
// or nullptr while there is none in memory. Never reads the card: a cover
// not in the pool is asked of a loader thread (a few frames), so draw
// without it and ask again next frame; asks not renewed for a moment are
// dropped. `rank` orders the asks, lowest first. GUI thread only.
const u8* CoverTexture(const std::string& game_id, int rank = 0);
// The player's own PNGs the cover loader found but could not use (cut
// short: CoverWanted reads only their first bytes), each once until the
// covers are forgotten; now wanted from GameTDB after all. Menu thread.
std::vector<std::string> TakeBrokenOwnCovers();
// Whether the cover in memory for `name` is the player's own PNG (#384):
// then it is shown instead of GameTDB's full box art too (the shelf, the
// close-up). Never reads the card; false while it isn't in memory.
bool CoverIsOwn(const std::string& name);
// Whether the cover in memory for a mod tile's key is the player's own PNG
// for that tile (not its game's): it comes before the mod's own 3D cover
// and full box from GameTDB too (boxart.hpp, cover3d.hpp).
bool CoverIsTileOwn(const std::string& name);
// Which reading of `name`'s slot the cover in memory is: another once it
// is read again (another set, a USB drive's), at the same address. 0
// while it isn't in memory.
unsigned CoverFill(const std::string& name);
// Whether the cover in memory for `name` is shown instead of the game's
// full box art (the shelf, the ring, the close-up, the game page): the
// player's own, GameTDB's second set when chosen (the full box is always
// the first set's), or a mod tile's own cover from GameTDB (#385).
bool CoverBeforeBox(const std::string& name);
// The same loader, with a separate 24-picture pool, for Channels' emulator
// pictures. Called only for drawn tiles; no whole-library read-ahead.
const u8* EmulatorBannerTexture(const std::string& game_id);
// Asks for a cover to be read ahead (a page next to the one shown), and
// keeps it in memory while asked for every frame.
void CoverPrefetch(const std::string& game_id, int rank);
// Room in MEM2 for up to this many covers (the games in the grid and the
// game page), taken once in one piece. Fewer when MEM2 is short (a big
// library): then the slots take turns, the longest not drawn read again
// first, but never fewer than the pages around the one shown need. GUI
// thread, before the first CoverTexture.
void CoverReserve(int covers);
// Covers for the loader to read when nothing is asked for, in this order,
// while there is room: a library that fits never waits for its covers.
void CoverReadAll(const std::vector<std::string>& game_ids);
// Which of GameTDB's cover sets the game shows (#384): the first, or the
// second (coverB) that some games have. Kept per game beside its cover
// (sd:/riftwii/covers/<ID>.second), so every download follows it.
bool CoverSecondSet(const std::string& game_id);
// False: the card could not be written.
bool ChooseCoverSet(const std::string& game_id, bool second);

// The mod tiles GameTDB lists as games of their own (#385), tile key to
// that entry's ID ("RMCE01@retro-rewind" -> "RMCETO",
// riftwii/modcover.hpp): their own covers are downloaded under the tile's
// key, and shown before the game's. Other tiles show the game's cover.
// Kept from the start, before any cover is asked for.
void SetModCoverIds(std::map<std::string, std::string> ids);
// How many times ForgetAllCovers dropped them (the SD card swapped, among
// others): they are to be set again then.
unsigned ModCoverIdsCleared();
// The GameTDB entry a mod tile matches (#385), "" when none.
std::string ModTileCoverId(const std::string& tile_key);
// A mod tile's ".mod" file beside its downloaded picture (or its "GameTDB
// has none" note) in a picture folder: the GameTDB entry they came from,
// "" when there is none. Kept so a renamed tile's old picture isn't used.
std::string ReadTileArtFrom(const std::string& path);
bool WriteTileArtFrom(const std::string& path, const std::string& entry);

// Drops what the pool remembers about the game (after a new download).
void ForgetCover(const std::string& game_id);
// The USB drive is read now (or again): every game cover in memory is
// read again, in case the drive has the player's own PNG (#384), another
// one than before, or none any more.
void ForgetGameCoversBeforeUsb();
// Drops every cover the pool holds and every "not on the card" it
// remembers: the SD card was put back and may be another one.
void ForgetAllCovers();
// Stops the loader reading the card, waiting for a read in flight: before
// the card is unmounted, read raw or IOS reloaded. Lifted by
// CoverLoaderRelease (the menu's ResumeGui).
void CoverLoaderHold();
void CoverLoaderRelease();

// A PNG file's bytes to RGBA rows (a cover, a theme's picture).
bool DecodePngRgba(const std::vector<std::uint8_t>& png, std::vector<std::uint8_t>& rgba, int& w, int& h,
                   std::string& error);

}  // namespace riftwii::wii
