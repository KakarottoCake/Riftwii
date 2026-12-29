// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "homeremember.hpp"

#include <sys/stat.h>

#include <cstdio>
#include <string>
#include <vector>

#include "banners.hpp"
#include "loadersettings.hpp"
#include "log.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/homelist.hpp"
#include "textfile.hpp"

namespace riftwii::wii {
namespace {

constexpr const char* kListPath = "sd:/riftwii/homelist.txt";
constexpr const char* kLookDuePath = "sd:/riftwii/homelist-due.txt";

// The list on the card is the last look's: none is due any more.
void EndLookDue() {
    if (PathExists(kLookDuePath)) std::remove(kLookDuePath);
}

// A name as one line of the list: a game whose name could not be written
// would leave the list without it, and the drives looked at in full at every
// start for its sake.
std::string LineName(const std::string& name, const std::string& otherwise) {
    std::string line = name;
    for (char& c : line)
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) c = ' ';
    if (line.size() > kHomeListMaxName) {
        std::size_t end = kHomeListMaxName;
        // Not inside a character: its later bytes are 10xxxxxx.
        while (end > 0 && (static_cast<unsigned char>(line[end]) & 0xC0) == 0x80) --end;
        line.resize(end);
    }
    return line.empty() ? otherwise : line;
}

// False without the memory for the list: nothing is written then.
bool AddRemembered(const ImageCatalog& catalog, const PackIndex& packs, std::vector<RememberedGame>& out) {
    for (const ImageGame& game : catalog.games) {
        RememberedGame remembered;
        remembered.usb = game.device == ImageDevice::Usb;
        remembered.id = game.id;
        remembered.disc_number = game.disc_number;
        remembered.gamecube = game.gamecube;
        remembered.has_mods = packs.has_packs(game.id);
        remembered.name = LineName(ImageGameName(game), game.id);
        remembered.path = game.path;
        remembered.patch_source = game.gc_patch_source;
        remembered.revision = game.revision;
        remembered.title = game.title;
        if (!try_push_back(out, std::move(remembered))) return false;
    }
    return true;
}

RememberedChannel Remembered(const NandChannel& channel) {
    RememberedChannel remembered;
    remembered.title_id = channel.title_id;
    remembered.game_id = channel.game_id;
    remembered.playable = channel.playable;
    remembered.non_game = channel.non_game;
    remembered.wfs = channel.kind.kind == ChannelKind::Wfs;
    remembered.name = LineName(nand_channel_name(channel, BannerLanguageIndex()), channel.code);
    if (!channel.wad_path.empty()) {
        remembered.place = ChannelPlace::Wad;
        remembered.path = channel.wad_path;
        remembered.size = channel.wad_size;
        remembered.modified = channel.wad_modified;
        if (channel.emu_nand_installed) remembered.folder = channel.emu_nand;
        return remembered;
    }
    remembered.banner = channel.banner_path;
    if (!channel.content_bin.empty()) {
        remembered.place = ChannelPlace::MovedToCard;
        remembered.path = channel.content_bin;
    } else if (!channel.emu_nand.empty()) {
        remembered.place = ChannelPlace::EmuNand;
        remembered.path = channel.emu_nand;
    }
    return remembered;
}

NandChannel ChannelFrom(RememberedChannel&& remembered) {
    NandChannel channel;
    channel.from_saved_list = true;
    channel.title_id = remembered.title_id;
    channel.kind = classify_channel(remembered.title_id);
    if (remembered.wfs) channel.kind.kind = ChannelKind::Wfs;
    channel.code = channel_code(remembered.title_id);
    channel.game_id = std::move(remembered.game_id);
    channel.listed_name = std::move(remembered.name);
    channel.playable = remembered.playable;
    channel.non_game = remembered.non_game;
    channel.banner_path = std::move(remembered.banner);
    switch (remembered.place) {
        case ChannelPlace::Wii: break;
        case ChannelPlace::EmuNand: channel.emu_nand = std::move(remembered.path); break;
        case ChannelPlace::MovedToCard: channel.content_bin = std::move(remembered.path); break;
        case ChannelPlace::Wad:
            channel.wad_path = std::move(remembered.path);
            channel.wad_size = remembered.size;
            channel.wad_modified = remembered.modified;
            // With an installed copy's save, or else where WADs go unless
            // another loader's settings say otherwise, which are read when
            // the game is opened.
            channel.emu_nand_installed = !remembered.folder.empty();
            channel.emu_nand_recheck = !channel.emu_nand_installed;
            channel.emu_nand = channel.emu_nand_installed ? std::move(remembered.folder) : std::string("sd:/nands/01");
            break;
    }
    return channel;
}

// The list's emulators and their games. False when one could not be used:
// the list is not the whole library then.
bool RestoreEmulators(const RememberedHome& home, bool usb_listed, EmulatorCatalog& out) {
    bool whole = true;
    std::vector<std::size_t> places(home.emulators.size(), SIZE_MAX);
    for (std::size_t i = 0; i < home.emulators.size(); ++i) {
        const RememberedEmulator& emulator = home.emulators[i];
        if (!usb_listed && (is_usb_path(emulator.program) || is_usb_path(emulator.folder))) continue;
        if (restore_emulator(out, emulator.wiiflow, emulator.description, emulator.folder, emulator.program))
            places[i] = out.addons.size() - 1;
        else
            whole = false;
    }
    for (const RememberedRom& rom : home.roms) {
        if (places[rom.emulator] == SIZE_MAX || (!usb_listed && is_usb_path(rom.path))) continue;
        if (!add_emulator_game(out, places[rom.emulator], rom.path)) return false;
    }
    return whole;
}

}  // namespace

ShownList ShowRememberedGames(ImageCatalog& sd, ImageCatalog& usb, PackIndex& packs,
                              std::vector<NandChannel>& channels, std::vector<NandChannel>& hidden_channels,
                              EmulatorCatalog& emulators) {
    ShownList shown;
    shown.look_due = PathExists(kLookDuePath);
    std::string text;
    if (!ReadTextFile(kListPath, text, kHomeListMaxBytes)) return shown;
    RememberedHome home;
    if (!parse_home_list(text, home)) {
        logf("Home: %s is not whole, so Home starts empty and fills in as the drives are read\n", kListPath);
        return shown;
    }
    std::string().swap(text);
    // With Settings > Drives > Games on the SD card or on a USB drive off,
    // that drive's games are not listed, remembered or not.
    const bool sd_listed = Settings().sd_games != "off";
    const bool usb_listed = Settings().usb_games != "off";
    ImageCatalog remembered_sd;
    remembered_sd.device = ImageDevice::Sd;
    ImageCatalog remembered_usb;
    remembered_usb.device = ImageDevice::Usb;
    PackIndex remembered_packs;
    std::vector<NandChannel> remembered_channels;
    std::vector<NandChannel> remembered_hidden;
    for (RememberedChannel& channel : home.channels) {
        if (!usb_listed && is_usb_path(channel.path)) continue;
        auto& channels_kept = channel.hidden ? remembered_hidden : remembered_channels;
        if (!try_push_back(channels_kept, ChannelFrom(std::move(channel)))) {
            logf("Home: there is not enough memory to show the channels found at the last start.\n");
            return shown;
        }
    }
    EmulatorCatalog remembered_emulators;
    const bool emulators_whole = RestoreEmulators(home, usb_listed, remembered_emulators);
    for (const RememberedGame& remembered : home.games) {
        if (remembered.usb ? !usb_listed : !sd_listed) continue;
        ImageGame game;
        game.device = remembered.usb ? ImageDevice::Usb : ImageDevice::Sd;
        game.id = remembered.id;
        game.disc_number = remembered.disc_number;
        game.gamecube = remembered.gamecube;
        game.display = remembered.name;
        game.path = remembered.path;
        game.gc_patch_source = remembered.patch_source;
        game.revision = remembered.revision;
        game.title = remembered.title;
        // Not opened. The scan's own entry replaces this one before
        // anything is started from it, or, when the list is kept, picking
        // the game opens it (check_image_game).
        game.checked = false;
        prepare_saved_game(game);
        // Up to kHomeListMaxGames, from a file on the card: a heap that
        // cannot hold them starts with Home empty, as without a list.
        auto& games = remembered.usb ? remembered_usb.games : remembered_sd.games;
        if (!try_push_back(games, std::move(game)) ||
            (remembered.has_mods && !remembered_packs.add_game(remembered.id))) {
            logf("Home: there is not enough memory to show the games found at the last start\n");
            return shown;
        }
    }
    shown.whole = home.complete && emulators_whole;
    shown.usb = usb_listed ? home.usb : RememberedUsb::None;
    shown.language = home.language;
    if (remembered_sd.games.empty() && remembered_usb.games.empty() && remembered_channels.empty() &&
        remembered_emulators.games.empty())
        return shown;
    logf("Home: showing %u SD games, %u USB games, %u channels and %u emulator games from %s.\n",
         static_cast<unsigned>(remembered_sd.games.size()), static_cast<unsigned>(remembered_usb.games.size()),
         static_cast<unsigned>(remembered_channels.size()), static_cast<unsigned>(remembered_emulators.games.size()),
         kListPath);
    sd = std::move(remembered_sd);
    usb = std::move(remembered_usb);
    packs = std::move(remembered_packs);
    channels = std::move(remembered_channels);
    hidden_channels = std::move(remembered_hidden);
    emulators = std::move(remembered_emulators);
    shown.games = true;
    return shown;
}

RememberedUsb UsbAfterLook(bool read) {
    const bool off = Settings().usb_games == "off";
    RememberedHome before;
    bool known = false;
    // Only a drive that did not answer is judged by the list before.
    if (!off && !read) {
        std::string text;
        known = ReadTextFile(kListPath, text, kHomeListMaxBytes) && parse_home_list(text, before);
    }
    return remembered_usb_after_look(off, read, read && usb_is_raw_disc(), known ? &before : nullptr);
}

void MarkLookDue() {
    if (PathExists(kLookDuePath)) return;
    static const char kText[] = "RiftWii was asked to look for games and has not finished. Safe to delete.\n";
    mkdir("sd:/riftwii", 0777);
    if (!WriteWholeFile(kLookDuePath, kText, sizeof(kText) - 1))
        logf("Home: %s could not be written, so a look that doesn't finish is not made up for at the next start\n",
             kLookDuePath);
}

void RememberGames(const ImageCatalog& sd, const ImageCatalog& usb, const PackIndex& packs,
                   const std::vector<NandChannel>& channels, const std::vector<NandChannel>& hidden_channels,
                   const EmulatorCatalog& emulators,
                   const std::string& language, RememberedUsb usb_drive, bool whole) {
    RememberedHome home;
    home.complete = whole;
    home.language = language;
    // Not looked for now: the list says nothing of the drive, so it is
    // looked at once games on a USB drive are turned on again.
    home.usb = Settings().usb_games == "off" ? RememberedUsb::Unread : usb_drive;
    if (!AddRemembered(sd, packs, home.games) || !AddRemembered(usb, packs, home.games)) {
        logf("Home: there is not enough memory to remember the games for the next start\n");
        return;
    }
    bool stored = true;
    for (const NandChannel& channel : channels) {
        // Not on Home, so the next start must not show it from the list.
        if (channel.deleted) continue;
        stored = stored && try_push_back(home.channels, Remembered(channel));
    }
    for (const NandChannel& channel : hidden_channels) {
        RememberedChannel remembered = Remembered(channel);
        remembered.hidden = true;
        stored = stored && try_push_back(home.channels, std::move(remembered));
    }
    for (const EmulatorAddon& addon : emulators.addons)
        stored = stored && try_push_back(home.emulators, RememberedEmulator{!addon.plugin_identity.empty(),
                                                                            addon.description_folder, addon.file.dol,
                                                                            addon.description});
    for (const EmulatorGame& game : emulators.games)
        stored = stored && try_push_back(home.roms, RememberedRom{game.emulator, game.path});
    if (!stored) {
        logf("Home: there is not enough memory to remember the channels and emulator games for the next start.\n");
        return;
    }
    const std::string text = serialize_home_list(home);
    // The card is written only when the games changed: most starts find
    // the same ones. The file is read again rather than kept from the
    // start, as the card may be another one by now.
    std::string on_card;
    if (ReadTextFile(kListPath, on_card, kHomeListMaxBytes) && on_card == text) {
        EndLookDue();
        return;
    }
    mkdir("sd:/riftwii", 0777);
    if (!WriteWholeFile(kListPath, text.data(), text.size())) {
        logf("Home: %s could not be written, so the next start shows the games as the drives are read\n", kListPath);
        return;
    }
    EndLookDue();
    logf("Home: saved the library to %s for the next start.\n", kListPath);
}

}  // namespace riftwii::wii
