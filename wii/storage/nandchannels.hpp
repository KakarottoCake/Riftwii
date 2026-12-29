// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/bnr.hpp"
#include "riftwii/nandchannel.hpp"

namespace riftwii::wii {

// A WiiWare or Virtual Console game installed on the Wii (riftwii/nandchannel.hpp
// decides which titles those are).
struct NandChannel {
    std::uint64_t title_id = 0;
    std::string code;     // the four letters of its title ID ("WBME")
    std::string game_id;  // what RiftWii keys it by (riftwii/nandchannel.hpp's channel_game_id: "WBME01")
    ChannelClass kind;
    // Its name in GameTDB's title list, in the menu's language (empty
    // without a list).
    std::string listed_name;
    TmdContents tmd;
    // Its names from the banner's IMET header, one per BannerLanguage
    // (some empty); all empty when the banner could not be read.
    std::array<std::string, kBnrLanguages> names;
    // The banner file: /title/00010001/xxxxxxxx/content/<index 0>.app.
    std::string banner_path;
    // Whether the program the system starts (the boot index's content) is
    // there: a channel whose contents were deleted to make room keeps its
    // TMD, and cannot start.
    bool playable = false;
    // Deleted on the Wii Menu (channel_contents_deleted). Home's scan drops it
    // once a copy in the emulated NAND or a WAD could take its place, so on
    // Home only one just opened from the saved list can be (SelectChannel).
    bool deleted = false;
    // The emulated NAND folder on the SD card it is installed in
    // ("sd:/nands/01"), as USB Loader GX keeps channels; empty for the
    // Wii's own. Its files are read from the card, and it runs under d2x's
    // NAND emulation of that folder, its saves kept there.
    std::string emu_nand;
    // sd:/private/wii/title/<code>/content.bin when the Wii Menu moved the
    // game to the SD card (movedchannels.hpp): its banner and program are
    // read from there, and the Wii only keeps its TMD, ticket and save.
    std::string content_bin;
    std::string wad_path;          // drop-and-play source, empty for an installed channel
    // emu_nand was chosen before the USB drive was read, which may hold the
    // other loader's settings naming another folder: prepare_wad_channel
    // looks it up again first.
    bool emu_nand_recheck = false;
    // A WAD whose emu_nand is an installed copy's folder, with its save
    // (merge_wad_channels): no settings change where it goes.
    bool emu_nand_installed = false;
    std::string wad_banner_cache;  // its decrypted banner on SD, never a key
    Sha1Digest wad_stamp{};
    // The WAD's size and date as its folder lists them (VolumeEntry), to
    // tell at the next look whether it changed. Zero when not known.
    std::uint64_t wad_size = 0;
    std::uint64_t wad_modified = 0;
    bool non_game = false;
    // Listed from sd:/riftwii/homelist.txt without its files being read:
    // `tmd` and `names` are empty (listed_name has the name), and it may be
    // gone since. open_saved_channel reads it before anything uses them.
    bool from_saved_list = false;
};

// How a listing below treats the channels Home has already.
struct ChannelLook {
    // The library as Home shows it: a channel found where this has it, with
    // nothing to say it changed, is taken from here unread. Null: every one
    // is read.
    const std::vector<NandChannel>* known = nullptr;
    // Asked between two channels; true ends the listing, whose result is
    // then not the whole one.
    bool (*stop)() = nullptr;
    // Only this title (0: all), for open_saved_channel.
    std::uint64_t only = 0;
    // Set when a place that may hold channels could not be read, as opposed
    // to not being there: the listing may lack some then.
    bool* unread = nullptr;

    bool stopped() const { return stop && stop(); }
    void could_not_read() const {
        if (unread) *unread = true;
    }
};

// The WiiWare and Virtual Console games installed on this Wii, sorted by
// code. `status` says in a plain sentence how many were found and why any
// were left out. Reads through ES and ISFS, opening the IOS's NAND
// permission check (boot.hpp) when the running IOS refuses the files, and
// closing it again before returning.
//
// What was decided for each channel GameTDB's list does not name is kept
// in sd:/riftwii/channelchecks.txt and used again while its TMD is the same
// (riftwii/channelchecks.hpp).
// False when the Wii's titles could not be read.
bool list_nand_channels(std::vector<NandChannel>& out, std::string& status, bool include_non_games = false,
                        const ChannelLook& look = ChannelLook{});

// Look for games again: deletes sd:/riftwii/channelchecks.txt, and the
// next list_nand_channels judges every unlisted channel afresh even if
// the file could not be deleted.
void RejudgeUnlistedChannels();

// The WiiWare and Virtual Console games installed in the emulated NAND
// `folder` (sd:/...), added to `out`; a title the Wii itself has (already
// in `out`) is not listed twice. `status` says how many, in a plain
// sentence. False when the folder holds no channels.
bool list_emu_channels(const std::string& folder, std::vector<NandChannel>& out, std::string& status,
                       bool include_non_games = false, const ChannelLook& look = ChannelLook{});

// Reads a channel of the saved list (NandChannel::from_saved_list) from
// where it is, in its place. False when it is gone or can't be read, with
// `error` in a sentence for the player. Any other channel is left as it is.
bool open_saved_channel(NandChannel& channel, std::string& error);

// Uses the listing's TMD and program-content check; a leftover TMD alone is not playable.
bool emu_channel_program_present(const std::string& folder, std::uint64_t title_id);

// Seed only missing system settings/certificates/ownership from this Wii
// before a WAD starts from a previously empty full emulated NAND.
bool prepare_wad_nand_system(const std::string& folder, std::string& error);

// Copies the channel `title` (RiftWii's own, the return title) from this
// Wii into the emulated NAND `folder` (sd:/...) unless it is there
// already: its TMD, ticket and own contents, and its entry in the
// ownership list, then the IOS its TMD names (with its shared contents).
// Under d2x's emulation of the whole NAND, "Wii Menu" from a game starts
// the return title from that folder, and the IOS from there too; without
// the channel a vWii fell back to the Wii U's menu, without the IOS it
// stopped on a black screen. False with `error` in a sentence; nothing
// half-written is left as a whole title (each TMD goes last).
bool copy_return_channel_to_emu_nand(const std::string& folder, std::uint64_t title, std::string& error);

// The whole banner file (content index 0), for the Channels view's banner
// store (wii/menu/banners.hpp). False with `error` saying why.
bool read_nand_channel_banner(const NandChannel& channel, std::vector<std::uint8_t>& out, std::string& error);

// The name a channel is shown by: GameTDB's name, else its banner's name in `language` (a
// BannerLanguage), then English, then the first one there is, then its code.
std::string nand_channel_name(const NandChannel& channel, int language);

// What RiftWii needs to start a channel with its own loader (boot.hpp's
// boot_channel): the program to load, and the title's TMD, ticket and the
// system's certificates, for ES to run the game as that title (its saves
// are its own title's).
struct ChannelBootFiles {
    std::uint64_t title_id = 0;
    std::string emu_nand;  // NandChannel::emu_nand
    std::string game_id;
    std::uint32_t required_ios = 0;
    // The IOSes to try, in order: ES runs a game as its own title
    // (ES_Identify) only for the Wii Menu on Nintendo's IOSes, and for
    // anyone on a d2x cIOS, so the d2x slots image games would take come
    // first, then the IOS the title asks for on the real NAND. A copied
    // NAND needs d2x, so it gets no stock IOS fallback. The system launch
    // can still be tried with d2x's NAND emulation active. In Dolphin (no d2x)
    // only the requested IOS is used, for either.
    std::vector<int> ios_order;
    ChannelProgram program;
    std::vector<std::uint8_t> dol;  // the program content, whole
    std::vector<std::uint8_t> tmd;
    std::vector<std::uint8_t> ticket;
    bool ticket_synthetic = false;  // generated because the installed ticket could not be read
    std::vector<std::uint8_t> certs;
};

// Reads them for `title_id`, under the running IOS (opening its NAND
// permission check as the listing does). False with `error` saying why:
// the system then starts the title as the Wii Menu does.
// `emu_nand` is the channel's folder, empty for the Wii's own NAND.
// A nonzero `ios_choice` puts the player's chosen IOS first in the launch order.
bool read_channel_boot(std::uint64_t title_id, const std::string& emu_nand, ChannelBootFiles& out,
                       std::string& error, int ios_choice = 0);

// Whether Priiloader is installed on this Wii: its copy of the Wii Menu's
// program (priiloader_copy_path) is there, is not, or could not be looked
// for (the Wii Menu's TMD unread, or the NAND refused). Looked for once,
// under the running IOS (opening its NAND permission check if need be),
// then kept.
enum class PriiloaderFound { Yes, No, Unknown };
PriiloaderFound PriiloaderInstalled();

// The channel game the menu is launching (MENU_PLAY_CHANNEL, wii/main.cpp's
// StartChannel): set by the menu when Start is pressed on one.
void SetChannelToStart(const NandChannel& channel);
std::uint64_t ChannelToStart();
// Its emulated NAND folder, empty for the Wii's own.
const std::string& ChannelToStartNand();
void SetChannelToStartNand(const std::string& folder);
void SetChannelToStartIos(int ios);
int ChannelToStartIos();
void SetChannelToStartDirect(bool direct);
bool ChannelToStartDirect();
// A WFS title (Dragon Quest X; ChannelKind::Wfs): only the system starts it.
bool ChannelToStartWfs();

}  // namespace riftwii::wii
