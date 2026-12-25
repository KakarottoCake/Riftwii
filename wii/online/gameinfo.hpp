// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <ctime>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "riftwii/gametdb.hpp"

// A game's details for its About page (riftwii/gametdb.hpp), from GameTDB's
// database of every Wii game: sd:/riftwii/wiitdb-all-<lang>.zip, which the
// About page downloads when the player asks, and Home once the drives are
// read with Download names and cheats on (about 3.3 MB: the texts in the
// menu's language, English where there is no translation), else a
// wiitdb.xml another loader left on the card. Reading the whole database
// takes seconds on a Wii, so the details of the games on the player's
// drives are kept in sd:/riftwii/gameinfo-<lang>.txt and it is read again
// only for a game that is not in there yet, or once the database is newer.
namespace riftwii::wii {

// The database on the card: its path and when it was written. False when
// there is none.
bool GameInfoSource(std::string& path, std::time_t& written);

enum class GameInfoResult { Found, NotListed, NoDatabase, Failed };

// `id`'s details. When the cache does not have them, the database is read
// for `id` and every game in `wanted` (the rest of the player's games, so
// it is read once for all of them). `progress` gets the share done, 0 to
// 1, and stops the reading by returning false.
GameInfoResult FindGameInfo(const std::string& id, const std::set<std::string>& wanted, GameInfo& out,
                            std::string& error, const std::function<bool(double done)>& progress = nullptr);

// The details of a mod tile's GameTDB entry (typed or chosen), title included
// (old cached details without one are read again). Only that entry is
// looked for: the lists of mods and homebrew apps made from the drives'
// games stay as they are, and an ID that isn't listed is not remembered,
// so a mistyped one changes nothing on the card.
GameInfoResult LookUpTypedGameInfo(const std::string& id, GameInfo& out, std::string& error,
                                   const std::function<bool(double done)>& progress = nullptr);

// `id`'s details when the cache already has them: the game page's line of
// facts. Reads nothing but the cache file (once a session), never the
// database.
bool PeekGameInfo(const std::string& id, GameInfo& out);
// Only `id`'s genres, from the cache as PeekGameInfo reads it: Home asks
// for every game it lists when the player picks a genre. False when the
// cache has no details for it.
bool PeekGameGenres(const std::string& id, std::vector<std::string>& out);
// Only `id`'s rating system and value, from the cache as PeekGameInfo reads
// it, without copying the rest of its details. False when the cache has
// none for it.
bool PeekGameRating(const std::string& id, std::string& system, std::string& rating);

// The colour GameTDB's database gives the game's case (GameInfo::case_colour,
// "rrggbb", empty for the usual case), from the cache as PeekGameInfo reads
// it. False when the database was not read for the game yet.
bool PeekCaseColour(const std::string& id, std::string& rrggbb);
// What the cache says that changes how Home draws a game, by game: its case
// colour, and whether it is custom (the MODS badge, the Mods view). Compared
// before and after something that may read the database (Home's network
// page) to see whether Home needs drawing again.
std::map<std::string, std::string> CachedHomeDetails();

// Whether GameTDB's database lists the game as custom (GameInfo::custom:
// <type>CUSTOM</type>), from the cache: false until the database was read
// for it (StartGameInfoRead, or the About page).
bool IsCustomGame(const std::string& id);

// Discards the card's cached details and any untaken background answer.
// Call only once its background jobs have stopped, before Home rebuilds
// after removal or replacement; the next lookup reads the new card.
void ForgetGameInfo();

// Reads the database on the network's background thread for the games in
// `wanted` the cache has not looked for yet (all of them once the database
// is newer than the cache), so Home knows which are custom without the
// About page being opened. With no database on the card it is downloaded
// first when `download` (Download names and cheats on). Busy: the network's
// thread is, or an earlier read was not taken yet; ask again later. The
// read is cancellable (NetCancelBackground): the SD card taken out stops it.
enum class GameInfoReadStart { Started, NothingToRead, Busy };
GameInfoReadStart StartGameInfoRead(const std::set<std::string>& wanted, bool download);
// A started read whose answer was not taken yet.
bool GameInfoReadPending();
// True, once, when a started read has ended, the cache then updated; also
// while another job holds the network's thread by then. `changed`: the
// games found custom, or the games' case colours, are not the ones before.
bool TakeGameInfoRead(bool& changed);

// GameTDB's homebrew apps (riftwii/homebrewmatch.hpp), kept in
// sd:/riftwii/homebrew-titles.txt whenever the database is read, for the
// Homebrew view's covers. False when there is no such file or it can't be
// read; true with no apps for the empty list (a database without homebrew).
bool LoadHomebrewTitles(std::vector<HomebrewTitle>& out);
// How many times that file was written this session: the apps are matched
// again once it changes (a game's About page read the database).
unsigned HomebrewTitlesWritten();
// Whether the database on the card is newer than that file (or there is
// no file yet), and was not read for it this session.
bool HomebrewTitlesNeedReading();
// Forgets that the database was read for its homebrew apps this session:
// the SD card was put back and may be another one, with its own database.
void ForgetHomebrewTitlesRead();
// Reads the database for its homebrew apps alone and keeps them;
// `progress` as FindGameInfo's.
bool ReadHomebrewTitles(std::string& error, const std::function<bool(double done)>& progress = nullptr);

// GameTDB's mods of the player's games (riftwii/modcover.hpp), kept in
// sd:/riftwii/mod-titles.txt whenever the database is read, for the mod
// tiles' own covers (#385). False when there is no such file or it can't
// be read.
bool LoadModTitles(std::vector<CustomGame>& out);
// How many times that file was written this session: the tiles are
// matched again once it changes.
unsigned ModTitlesWritten();

// Downloads the database in the menu's language (`received`: bytes so
// far). The cache is made again from it at the next FindGameInfo.
bool DownloadGameInfo(std::string& error, const std::function<void(std::size_t received)>& received = nullptr);

}  // namespace riftwii::wii
