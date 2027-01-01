// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "covers.hpp"
#include "emulators.hpp"

namespace riftwii::wii {

bool ReadSteamGridKey(std::string& key);
bool SteamGridJson(const std::string& path, const std::string& key, std::string& json, std::string& error);
std::string SteamGridSearchTitle(const std::string& title);
// Publishes a bounded copy for the cover loader and download threads.
void ConfigureEmulatorCovers(const EmulatorCatalog& catalog);
bool EmulatorCoverWanted(const std::string& id);
// The same question for Home, which asks it for every game it lists at once:
// answered from the folders' listings (an ArtFolderLook must be open), never
// from a file of the game's own. A game whose sources had no picture has a
// note saying so and since when. Each note is a file to open, so CheckNotes
// leaves them to StartEmulatorNoteCheck. `steamgrid_key`: SteamGridDB is on
// and has a key.
enum class EmulatorCoverAsk { No, Wanted, CheckNotes };
EmulatorCoverAsk AskEmulatorCover(const std::string& id, bool steamgrid_key);
// Reads those notes for a few games on the network's thread. False when that
// thread is busy, or an earlier check was not taken yet.
bool StartEmulatorNoteCheck(const std::vector<std::string>& ids);
// Once it is done: the games to look for again, their notes being too old or
// about another source.
bool TakeEmulatorNoteCheck(std::vector<std::string>& due);
void ForgetEmulatorCoverMiss(const std::string& id);
bool SteamGridKeyFound();
// Only the last four characters leave the key reader for display.
std::string SteamGridKeySuffix();
bool SaveSteamGridKey(const std::string& key);
bool ClearSteamGridKey();
bool EmulatorDownloadedCoversAllowed();

// Local PNGs are checked on the loader thread before the downloaded cache,
// even with all downloads disabled. The result is the normal 80x112 RWC file.
bool ReadEmulatorLocalCover(const std::string& id, std::vector<std::uint8_t>& file);
// channel-<cover ID> requests share catalog, settings and the network worker,
// with independent banner caches and missing-source notes.
bool ReadEmulatorBanner(const std::string& key, std::vector<std::uint8_t>& file);
CoverFetch FetchEmulatorCover(const std::string& id, std::string& error);

// The player's own cover of a Wii or GameCube game (#384), read as the
// emulator games' own covers are: `name` is a game ID, or a mod tile's
// "<game ID>@<slug>", and the file riftwii/covers/<name>.png on the SD
// card, else on the USB drive once the drives are read. The result is the
// normal 80x112 RWC file.
bool ReadLoaderCover(const std::string& name, std::vector<std::uint8_t>& file);

bool ReadOwnCover(const std::string& name, std::vector<std::uint8_t>& file);
// Whether such a file is there (without reading it all).
bool OwnCoverThere(const std::string& name);
// Whether it starts as a PNG the cover reader would take (its first bytes
// only: cheap enough for the menu thread; the reader still decodes it).
bool OwnCoverLooksReadable(const std::string& name);
// Forgets whether usb:/riftwii/covers was there: the USB scan is done (a
// drive found, swapped or gone since).
void ForgetUsbCoversFolder();

}  // namespace riftwii::wii
