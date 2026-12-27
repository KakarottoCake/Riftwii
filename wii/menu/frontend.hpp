// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "modplan.hpp"
#include "emulators.hpp"
#include "nandchannels.hpp"
#include "packcatalog.hpp"
#include "riftwii/launch.hpp"
#include "riftwii/netplaypacks.hpp"
#include "riftwii/profiles.hpp"
#include "usbcatalog.hpp"

namespace riftwii::wii {

// The SD defaults; pack_folders(Settings(), usb_volume_roots()) supplies the
// complete search order. Riivolution's shared config stays in kPackageDir.
constexpr const char* kPackageDir = "sd:/riivolution";
constexpr const char* kChoicesDir = "sd:/riftwii/choices";
// ScanPackages says this when the card scanned cleanly; the mods screen
// shows its hotkey line instead (it says the same, and more).
constexpr const char* kScanReady = "ready";

// Read while opening a banner, then consumed by its Settings or Start.
// Keeping one pending tile bounds memory and avoids stale choices after
// saving, switching profiles, rescanning or returning from a game page.
struct PreparedGameChoices {
    std::string path;
    std::string text;
    bool riivolution = false;
    std::vector<std::string> usb_mods;
};

// What CtgprPackOn and CtgprNativeStandIn found, kept as long as the packs
// and their choices stay as they were: working it out reads every switched-on
// pack's XML from the card, and the menu asks on every redraw.
struct CtgprPackCache {
    bool valid = false;
    std::string key;                   // the game, the packs and their choices it was worked out for
    std::size_t pack_on = SIZE_MAX;    // CtgprPackOn's answer
    bool native_stand_in = false;      // CtgprNativeStandIn's answer
};

struct FrontendState {
    // Accepted for this hand-off only, after saving the installer marker failed.
    bool channel_allow_unmarked = false;
    // The update prompt's Update now opened the installer: it updates at once,
    // without a button, and comes back (a controller it can't read, such as a
    // GameCube controller on an adapter, can't leave the player stuck there).
    bool channel_update_now = false;
    std::string game_id;
    std::string disc_title;
    std::string disc_status;
    std::uint8_t game_revision = 0;
    std::uint8_t game_disc_number = 0;
    riftwii::LaunchModel model;
    PackageCatalog package_catalog;
    std::string choices_path;
    PreparedGameChoices prepared_choices;
    // A profile's tile was opened (riftwii/profiles.hpp): its key and name,
    // and choices_path is its own choices file. Empty for the game's own tile.
    std::string profile_key;
    std::string profile_name;
    CompiledMod compiled;
    bool has_compiled = false;
    ImageCatalog usb_catalog;
    ImageCatalog sd_catalog;
    EmulatorCatalog emulators;
    // The WiiWare and Virtual Console games installed on the Wii
    // (nandchannels.hpp), listed with the drives' games on Home.
    std::vector<NandChannel> channels;
    bool use_usb = false;
    bool use_sd = false;
    // A WiiWare or Virtual Console game of the Wii's (channels[channel_index]):
    // its page offers cheats and the game's settings, and Play leaves
    // RiftWii for the channel loader (boot.hpp's boot_channel).
    bool use_channel = false;
    // A Wii RVZ on a network share (wii/launch/netlaunch.hpp), opened when
    // its Play was pressed: launched as an RVZ on the SD card, read over
    // the network.
    bool use_share = false;
    ImageGame share_game;
    std::size_t usb_index = 0;
    std::size_t sd_index = 0;
    std::size_t channel_index = 0;
    // Shown on the first press of Start for an RVZ: the plain "experimental"
    // note, or the at-own-risk warning (with its reasons); the second press
    // starts it.
    std::string launch_warning;
    bool warning_shown = false;
    // The incomplete-cheat warning the player chose to go on with, after the
    // cheat file it was about: when another note asks for Start again, this
    // one isn't asked twice. Cleared when a game is picked and when its
    // Cheats page was open.
    std::string cheat_warning_accepted;
    // A start from the menu asked about cut-short cheats: the launch then
    // leaves out one the player wasn't asked about (their cheat file gone
    // since, and the game's other one used). Not set by a launch nobody can
    // answer for (autorun, another loader).
    bool cheat_warning_asked = false;
    // launch_warning is the plain "RVZ is experimental" note, which the
    // player may turn off (Don't show again). The menu offers the button only
    // when it is also all the Start box holds (LaunchNote in rift_menu.cpp).
    bool rvz_note_hideable = false;
    // Picked at Start for a code mod: without RiftWii's extras (as the
    // mod's own loader would start it).
    bool code_build_plain = false;
    // The code mod's crash logs, from its Mods page (#496): off unless on.
    bool code_build_crash_logs = false;
    // The menu settled code_build_plain and code_build_crash_logs (asked,
    // or the Mods page's settings): settings.txt is then not used.
    bool code_build_asked = false;
    // The player accepted an SD fallback for this launch; the saved card choice stays intact.
    bool gc_card_fallback = false;
    // Folders on the USB drive holding code builds for this game (usb_mod_folders),
    // found by ScanPackages. The game does not start while there are any.
    std::vector<std::string> usb_mods;
    // Not part of the state's meaning: a memo for the const queries below.
    mutable CtgprPackCache ctgpr_cache;
};

// The save and GameCube pages prefer SD; banner and space checks prefer USB.
inline const ImageGame* SelectedImage(const FrontendState& state, ImageDevice first = ImageDevice::Usb) {
    const auto& sd = state.sd_catalog.games;
    const auto& usb = state.usb_catalog.games;
    const bool sdSelected = state.use_sd && state.sd_index < sd.size();
    if (sdSelected && first == ImageDevice::Sd) return &sd[state.sd_index];
    if (state.use_usb && state.usb_index < usb.size()) return &usb[state.usb_index];
    return sdSelected ? &sd[state.sd_index] : nullptr;
}

// Initializes source labels only. It performs no storage enumeration or DI I/O
// so the source screen appears before a slow/broken device is touched.
void InitializeFrontend(FrontendState& state);
// Physical-disc selection for the menu and headless autorun; reuses its identity
// until removal or DI invalidation. Launches still perform their own fresh probe.
void IdentifyDisc(FrontendState& state, void (*progress)(const char*) = nullptr);
// A channel the system's own loader starts, with none of RiftWii's pad
// code or cheats (main.cpp's StartChannel): one on the Wii's own NAND (Boot from:
// Real NAND), or one on a WFS drive.
inline bool ChannelStartsWithoutRiftWii(const FrontendState& state) {
    if (!state.use_channel) return false;
    if (state.model.game.nand_source == "real") return true;
    return state.channel_index < state.channels.size() &&
           state.channels[state.channel_index].kind.kind == ChannelKind::Wfs;
}

void ResetPickedGame(FrontendState& state);
void ResetGameWarning(FrontendState& state);
bool SelectDisc(FrontendState& state, std::string& error, void (*progress)(const char*) = nullptr);
// A cover check only, called on the menu thread while Home or a page is idle.
void PollDiscCover();
bool SelectUsbGame(FrontendState& state, std::size_t index, std::string& error);
bool SelectSdGame(FrontendState& state, std::size_t index, std::string& error);
// False with `error` when the channel's game data was removed from the Wii.
bool SelectChannel(FrontendState& state, std::size_t index, std::string& error);
LaunchSource SelectedSource(const FrontendState& state);
// The save mode the picked game's launch uses (#487): its own page's
// choice, or for "Default" Settings' choice for every game. Default stays
// on the Wii for a GameCube game (its saves are memory cards) and for a
// disc when the emulated NAND is on the USB drive (only d2x's NAND
// emulation keeps that, which a disc launch does not use); a disc's page
// can still pick it, and then the launch says why it can't.
std::string EffectiveSaveMode(const FrontendState& state);
// Explicit rescans read a new catalog; opening a page reuses Home's snapshot.
// A banner prepares its tile's choices afresh before Settings can be pressed.
void PrepareGameChoices(FrontendState& state, const std::string& game_id, const std::string& profile_key);
std::string ScanPackages(FrontendState& state, bool reuse_catalog = false);
// Why the game cannot start with its mods where they are, or "": a code
// build on the USB drive, or one turned on with the game on the SD card. `brief` is
// the short form for the game page.
std::string ModPlaceProblem(const FrontendState& state, bool brief = false);

// CTGP-R takes precedence over everything else (its anti-cheat must stay
// whole): while its pack is switched on for the game, cheats and every other
// pack are locked off. CtgprPackOn returns the index of that pack in
// state.model.packages, or SIZE_MAX when it is not on. ApplyCtgprPrecedence
// switches the others and the cheats off and says whether it changed
// anything (ScanPackages does it for choices saved before the rule).
std::size_t CtgprPackOn(const FrontendState& state);
// Whether the selected packs replace the game with the CTGP-R channel app, the one the
// native CTGP-R launch takes the place of (ctgp_is_native_stand_in, as RunLaunch checks it).
bool CtgprNativeStandIn(const FrontendState& state);
bool ApplyCtgprPrecedence(FrontendState& state);
bool SaveChoices(FrontendState& state, std::string& error);
// `model`'s choices written to `path` (a profile's new file), safely as SaveChoices.
bool SaveChoicesTo(const riftwii::LaunchModel& model, const std::string& path, std::string& error);
// The game just selected, opened as one of its profiles: its choices from
// then on are the profile's own file. Call after SelectUsbGame or
// SelectSdGame (which leave the game's own choices selected).
void SelectProfile(FrontendState& state, const riftwii::Profile& profile);
// What Home keys the open tile on (play history, favourites): the
// profile's key, or the game ID.
std::string TileKey(const FrontendState& state);
// The packs, code builds and cheats a netplay room compares (its mod
// fingerprint is net_pack_list_print of this list), as the Netplay page and
// the test build's `room` command both send it. False, with the XML's path
// in `unreadable`, when a chosen pack's XML can't be read.
bool NetplayPackList(const FrontendState& state, NetPackList& packs, std::string& unreadable);

}  // namespace riftwii::wii
