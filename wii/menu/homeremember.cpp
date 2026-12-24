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

bool OnCard(const char* path) {
    struct stat info;
    return stat(path, &info) == 0;
}

// The list on the card is the last look's: none is due any more.
void EndLookDue() {
    if (OnCard(kLookDuePath)) std::remove(kLookDuePath);
}

// The name the game's tile shows: the title list's, else the disc's own,
// else its ID (as Home names it).
std::string ShownName(const ImageGame& game) {
    if (!game.display.empty()) return game.display;
    if (!game.title.empty()) return game.title;
    return game.id;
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
        remembered.name = ShownName(game);
        remembered.path = game.path;
        remembered.patch_source = game.gc_patch_source;
        remembered.revision = game.revision;
        remembered.title = game.title;
        if (!try_push_back(out, std::move(remembered))) return false;
    }
    return true;
}

}  // namespace

ShownList ShowRememberedGames(ImageCatalog& sd, ImageCatalog& usb, PackIndex& packs,
                              std::vector<NandChannel>& channels) {
    ShownList shown;
    shown.look_due = OnCard(kLookDuePath);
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
    for (RememberedWad& wad : home.wads) {
        NandChannel channel;
        channel.title_id = wad.title_id;
        channel.kind = classify_channel(wad.title_id);
        channel.code = channel_code(wad.title_id);
        channel.game_id = std::move(wad.game_id);
        channel.listed_name = std::move(wad.name);
        // No WAD path or launch data until the SD scan replaces this tile.
        if (!try_push_back(remembered_channels, std::move(channel))) {
            logf("Home: there is not enough memory to show the SD channels found at the last start.\n");
            return shown;
        }
    }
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
        if (!try_push_back((remembered.usb ? remembered_usb : remembered_sd).games, std::move(game))) {
            logf("Home: there is not enough memory to show the games found at the last start\n");
            return shown;
        }
        if (remembered.has_mods && !remembered_packs.add_game(remembered.id)) {
            logf("Home: there is not enough memory to show the games found at the last start\n");
            return shown;
        }
    }
    shown.whole = true;
    shown.usb = usb_listed ? home.usb : RememberedUsb::None;
    if (remembered_sd.games.empty() && remembered_usb.games.empty() && remembered_channels.empty()) return shown;
    logf("Home: showing %u SD games, %u USB games and %u SD WAD channels from %s.\n",
         static_cast<unsigned>(remembered_sd.games.size()), static_cast<unsigned>(remembered_usb.games.size()),
         static_cast<unsigned>(remembered_channels.size()), kListPath);
    sd = std::move(remembered_sd);
    usb = std::move(remembered_usb);
    packs = std::move(remembered_packs);
    channels = std::move(remembered_channels);
    shown.games = true;
    return shown;
}

RememberedUsb UsbAfterLook(bool read, bool extras) {
    const bool off = Settings().usb_games == "off";
    RememberedHome before;
    bool known = false;
    // Only a drive that did not answer is judged by the list before.
    if (!off && !read) {
        std::string text;
        known = ReadTextFile(kListPath, text, kHomeListMaxBytes) && parse_home_list(text, before);
    }
    return remembered_usb_after_look(off, read, read && usb_is_raw_disc(), extras, known ? &before : nullptr);
}

void MarkLookDue() {
    if (OnCard(kLookDuePath)) return;
    static const char kText[] = "RiftWii was asked to look for games and has not finished. Safe to delete.\n";
    mkdir("sd:/riftwii", 0777);
    if (!WriteWholeFile(kLookDuePath, kText, sizeof(kText) - 1))
        logf("Home: %s could not be written, so a look that doesn't finish is not made up for at the next start\n",
             kLookDuePath);
}

void RememberGames(const ImageCatalog& sd, const ImageCatalog& usb, const PackIndex& packs,
                   const std::vector<NandChannel>& channels, RememberedUsb usb_drive) {
    RememberedHome home;
    // Not looked for now: the list says nothing of the drive, so it is
    // looked at once games on a USB drive are turned on again.
    home.usb = Settings().usb_games == "off" ? RememberedUsb::Unread : usb_drive;
    if (!AddRemembered(sd, packs, home.games) || !AddRemembered(usb, packs, home.games)) {
        logf("Home: there is not enough memory to remember the games for the next start\n");
        return;
    }
    for (const NandChannel& channel : channels) {
        if (channel.wad_path.compare(0, 4, "sd:/") != 0) continue;
        if (home.wads.size() == kHomeListMaxWads) break;
        RememberedWad wad;
        wad.title_id = channel.title_id;
        wad.game_id = channel.game_id;
        wad.name = nand_channel_name(channel, BannerLanguageIndex());
        if (!try_push_back(home.wads, std::move(wad))) {
            logf("Home: there is not enough memory to remember the SD channels for the next start.\n");
            return;
        }
    }
    if (home.games.empty() && home.wads.empty() && Settings().start_scan != "off") {
        // No games on either drive (a disc-only setup): no list to keep,
        // and an old one must not bring games back at the next start. With
        // the look at the start off, the empty list is what skips it.
        if (OnCard(kListPath)) std::remove(kListPath);
        EndLookDue();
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
    logf("Home: saved the game and SD WAD list to %s for the next start.\n", kListPath);
}

}  // namespace riftwii::wii
