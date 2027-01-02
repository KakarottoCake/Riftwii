// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

#include "frontend.hpp"
#include "riftwii/casecolour.hpp"
#include "riftwii/cheats.hpp"
#include "riftwii/launchargs.hpp"
#include "riftwii/playhistory.hpp"

// The per-game extras the game page offers beside the mod packs: cheats
// (sd:/riftwii/cheats/<ID>.txt) and the video settings, and handing them
// to the boot code (boot.hpp's LaunchExtras) before a launch.
namespace riftwii::wii {

// Reads the game's cheat file. With `download` and the online setting on,
// a missing file is fetched first. False with `status` saying why there
// are no cheats (no file, none in the archive, offline...). `revision` is
// the disc header's revision byte: a file with a section per release gives
// only that release's cheats (riftwii/cheats.hpp).
// `source_path` is the exact file to read after GameCheatPath resolves a
// saved choice; empty means the main file for unattended launches.
bool LoadGameCheats(const std::string& game_id, int revision, bool download, CheatFile& out,
                     std::string& status, const std::string& source_path = {});

// What the last launch of the game found about its borders (boot.cpp
// writes sd:/riftwii/choices/<ID>.video): a sentence for the game page,
// empty when the game has not been started yet.
std::string BorderNote(const std::string& game_id);

// Builds the extras for the selected game from its choices and the
// global settings and passes them to the boot code. Needs the card
// mounted; call it just before leaving the menu.
// A headless launch (wii/launch/headless.hpp) passes what the other loader
// chose: its cheat file, custom server domain and return-to title.
void PrepareLaunchExtras(const FrontendState& state, const HeadlessLaunch* headless = nullptr);
// Only Settings > Controllers of the above (the GameCube adapter, rumble and
// calibrated sticks), for a GameCube game started without the menu, which
// has no game page to take the rest from.
void PrepareGcPadSettings();
// Whether the code builds turned on for the game (with its cheats) can
// run; `error` says why not, for the game page. Needs the card mounted.
bool CheckCodeBuilds(const FrontendState& state, std::string& error);
// A picked cheat whose code is cut short, which the player can go on with.
struct CheatWarning {
    std::string text;  // for the player; empty when there is none
    std::string file;  // the cheat file it was read from
    // What the player's Continue stands for (cheat_warning_accepted): this
    // text about this file. When the chosen file is gone from the card, the
    // game's other file can have a cheat of the same name.
    std::string key() const { return file + "\n" + text; }
};
// Needs the card mounted.
CheatWarning IncompleteCheatWarning(const FrontendState& state);
// "Controllers act as" on Default (where no pack asks for a form): whether USB
// controllers play as Classic Controllers in this game (a USB pad RiftWii
// can use plugged in, HidPadsConnected: a layout on the card alone isn't
// enough; no code build turned on, and not a game that clears
// MEM1's top, nor New Super Mario Bros. Wii, which needs most of MEM2 and
// takes no Classic Controller: game_needs_most_of_mem2). The row's "Default (USB: Classic)" and the launch both ask.
bool UsbClassicOnDefault(const FrontendState& state);

// Which games were started from RiftWii (sd:/riftwii/history.txt), read
// once.
const PlayHistory& History();
// Remembers the last launch even with history off. With history on, also
// counts a start of the game (or of a profile's tile) and saves the history.
// `gamecube`: a GameCube game, which leaves no play log to collect.
void RecordPlay(const std::string& game_id, bool gamecube = false);
// A launch that failed was no play: takes back what this run's RecordPlay
// counted (the game's count and day as they were before) and saves the
// history, once the failed launch has the SD card mounted again. For disc, SD
// and USB games, from the menu or another loader; a channel or a homebrew app
// that fails to start still counts. Nothing when no play was counted
// (Settings > Play history off, or no RecordPlay in this run).
void TakeBackPlay();
// For a launch that never comes back to TakeBackPlay (out of memory or a crash
// restarts RiftWii from its handler, which must not touch the card), or whose
// failure could not be saved. KeepPlayUndo, before the launch of a disc, SD or
// USB game, notes what TakeBackPlay would put back (sd:/riftwii/play_undo.txt).
// SettleLastPlay, at every start once the card and the log are there, puts it back
// when that launch failed (PlayUnsettled, wii/core/restart.hpp) and takes the
// note away; the note of a game that ran goes too.
// MarkPlayFailed adds to the note that the launch is known to have failed, for
// a next start that is not RiftWii's own restart: the crash screen (the player
// may turn the Wii off there) and a history that can't be saved.
void KeepPlayUndo();
void MarkPlayFailed();
void SettleLastPlay();
// The tile launched (the game ID, or a profile's key), kept in
// sd:/riftwii/last_tile.txt even with the history off: a problem report
// then shows the choices that ran (riftwii/profiles.hpp's launched_choices_key).
void RememberLaunchedTile(const std::string& key);
// At RiftWii's start: adds the play time the Wii Menu's play log holds for
// the tile launched last to its total (riftwii/playtime.hpp). Needs the card
// and the settings; leaves the log itself alone.
void CollectPlayTime();
// The game page's play time: "Play time 2 h 5 min", or "Play time not
// recorded" for a GameCube game or an emulator game. Empty with history off,
// for a tile never played and for a Wii game with no time yet.
std::string PlayTimeNote(const std::string& game_id, bool gamecube);
// The last game's key for automatic start, including when Play history is off.
std::string LastGameKey();
// Drops a tile from the history (a profile removed).
bool ForgetPlays(const std::string& game_id);
// "Played 3 times, last on 9/21" for the game page; empty when never.
// `compact` leaves the date out (the page line is too wide).
std::string PlayNote(const std::string& game_id, bool compact = false);

// Home's own order (sd:/riftwii/order.txt, riftwii/homeorder.hpp) and
// Homebrew's (sd:/riftwii/homebrew-order.txt, apart so moving an app can't
// rearrange Favorites), each read once, and written back after a move.
enum class OrderList { Home, Homebrew };
const std::vector<std::string>& HomeOrder(OrderList list = OrderList::Home);
// The player's own case colours (sd:/riftwii/case_colors.txt,
// riftwii/casecolour.hpp), read once; none when there is no file.
const CaseColourOverrides& PlayerCaseColours();

// Forget the play history, Home order and case colours read from the SD
// card, so the next use reads them again (the card was taken out, maybe
// swapped), and settle a failed launch's note on it (SettleLastPlay).
void ForgetCardHistoryAndOrder();
// False when the order isn't on the card afterwards (a file that couldn't
// be read is kept, or the write failed): it lasts until RiftWii closes.
bool SaveHomeOrder(const std::vector<std::string>& order, OrderList list = OrderList::Home);

}  // namespace riftwii::wii
