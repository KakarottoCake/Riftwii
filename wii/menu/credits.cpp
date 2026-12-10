// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "credits.hpp"


#include <cstdint>

#include "stash.hpp"
#include "i18n.hpp"
#include "zstd.h"

namespace riftwii::wii {
namespace {

// The notice and the credits, one paragraph per entry ("" for a gap).
const char* const kCredits[] = {
    "RiftWii " RIFTWII_VERSION,
    "Copyright (C) 2026 the RiftWii contributors",
    "",
    "This program is free software: you can redistribute it and/or modify it under the terms of the GNU "
    "General Public License as published by the Free Software Foundation, either version 3 of the License, "
    "or (at your option) any later version.",
    "",
    "This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even "
    "the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General "
    "Public License, in full below, for more details.",
    "",
    "Source code: https://github.com/KakarottoCake/Riftwii, the tag v" RIFTWII_VERSION " for this version. "
    "Each release's zip also carries LICENSE.txt, NOTICE.md and SOURCE.txt.",
    "",
    "CREDITS",
    "",
    "RiftWii contains or follows the work below. NOTICE.md, in the source and in each release, lists "
    "every piece with its origin and license, and each file that follows someone's work names them in "
    "its header.",
    "",
    "USB Loader GX (github.com/wiidev/usbloadergx, GPL-3.0): its fixes for particular games (Kirby's Return "
    "to Dream Land, New Super Mario Bros. Wii, Prince of Persia, Resident Evil 4, Excite Truck, the error #002 "
    "and 480p fixes), the IOS reload block, the region video fix (WiiPower's VIDTV patch), the region strings "
    "fix, the aspect ratio, rumble and speaker options, the online server patches, the Mario Kart Wii "
    "security fix and the Gecko code handler's hook. With thanks to those whose work it carries: ToadKing "
    "(wiilauncher-nossl), Leseratte and the Wiimmfi team (the Wiimmfi patches), giantpune (the "
    "return-to-channel patch), Nuke (the language patch), crediar (Kirby's MetaFortress patch), dcx2, "
    "container12345, blackb0x and WiiPower. Read as a reference for its automatic cIOS choice, d2x's emulated "
    "NAND and USB device, the Wiinnertag file, the Wii Menu's fonts, the channel ticket layout, the video mode "
    "tables, the disc language fallback and hooking a game's second executable.",
    "",
    "Gecko OS by Nuke, brkirch, Link and the Gecko authors: the cheat code handler and the WiiRD debugger "
    "(GPL-2.0-or-later).",
    "",
    "Brainslug by Alex Chadwick and Florian Bach (MIT): the boot sequence.",
    "",
    "libruntimeiospatch by Joseph Jordan, damysteryman, Christopher Bratusek, DarkMatterCore, megazig "
    "and FIX94: how a reloaded IOS keeps hardware access (followed, not copied).",
    "",
    "wup-028-bslug by Alex Chadwick (MIT): the GameCube controller adapter.",
    "",
    "Nintendont by FIX94 and contributors: the USB controller layouts RiftWii carries and the GameCube sound "
    "program patches, used with its developers' permission. Its USB HID driver and controller.ini format were "
    "read as a reference.",
    "",
    "Mario Party 4 community decompilation: GameCube font encoding behavior, read as documentation only.",
    "",
    "OGWS community decompilation: Wii sequence envelopes, volume controls and pan, read as documentation only.",
    "",
    "WiiDRC by FIX94 (MIT): the Wii U GamePad.",
    "",
    "libwiiinput by quatric: the USB keyboard, pen tablet and uDraw GameTablet drivers.",
    "",
    "dolxz by FIX94 (MIT): the idea of the packed boot.dol (RiftWii's own stub and format).",
    "",
    "CTGP-R's channel: how CTGP-R signs its update files and hash lists (what the signature covers and the 48-byte filler pattern that stands in for it), read as documentation of behavior. The pattern and CTGP-R's public signing key are carried as data; no code is copied.",
    "",
    "Priiloader by DacoTaco: how to tell it is installed, from its installer, and the layout of its settings and "
    "installed-file files, for Start at power-on (read only, no code copied).",
    "",
    "libwiigui by Tantric (GPL), FreeTypeGX by Armin Tamzarian (GPL-3.0-or-later), oggplayer and libasnd by "
    "Francisco Munoz \"Hermes\" (BSD-3-Clause): the menu's toolkit, text and music player, and the streaming mixer API reference.",
    "",
    "WiiLink WFC, wfc-patcher-wii (GPL-2.0-or-later): WiiLink online play. Online communications credit "
    "to WiiLink WFC, wfc.wiilink.ca.",
    "",
    "wad2bin and Yet Another BlueDump Mod by DarkMatterCore (GPL-3.0): the layout of the content.bin the Wii "
    "Menu writes when it moves a channel to the SD card.",
    "",
    "wfslib and wfs-tools by koolkdev (MIT), and Dolphin's IOS59 WFS devices (GPL-2.0-or-later): the WFS drive "
    "format Dragon Quest X installs to, read as documentation.",
    "",
    "WiiFlow Lite (github.com/Fledge68/WiiFlow_Lite, GPL-3.0): the USB Gecko output sent with interrupts off, "
    "and the WiiRD debugger's code handler and its pause at start.",
    "",
    "WiiFlow Lite and USB Loader GX: channel application type and BI2 setup; USB Loader GX, d2x and Dolphin: "
    "channel boot context and SD mount lifetime, read as documentation (source commits in NOTICE.md). "
    "WiiFlow Lite's cover flow: the shelf's plastic cases round the paper, and how their colors are chosen. "
    "WiiFlow Lite's disc install: how Copy a game disc lays out its WBFS file, read as documentation.",
    "",
    "d2x cIOS: the USB and SD game loading interface, and how its FAT module mounts and lets go of the SD card "
    "for its emulated NAND. USB Loader GX documents the generic channel identity; libogc and d2x document "
    "the channel launch and ticket-view interfaces used by the fallback.",
    "",
    "devkitPro, libogc and libfat (Michael Wiedenbauer, Dave Murphy, Hector Martin, Sven Peter and "
    "others): the toolchain and the Wii library, the physical GameCube card protocol reference, "
    "and network cleanup before a launch.",
    "",
    "libogc: USB storage request lifetime and interface reference.",
    "",
    "doldecomp/ogws, libogc and Dolphin: controller reconnection and saved player numbers, "
    "read as documentation; no code copied.",
    "",
    "Dolphin, wiibrew and the Riivolution patch format wiki: how the Wii and the patch format behave, "
    "read as documentation. Dolphin and libogc also for timed network waits used by the in-game read deadline, "
    "and Dolphin for how the Wii Remote extension's encryption key is used "
    "(the Wii U Pro Controller translator).",
    "",
    "Dolphin's ES service (GPL-2.0-or-later) and wiibrew: read-only WAD title-key decryption through IOS, read as documentation; no code or key bytes copied.",
    "",
    "naari3's Mario Kart Arcade GP2 decompilation and Dolphin's Triforce boards: how the arcade "
    "boards answer the game, read as documentation; no code copied.",
    "",
    "projectPiki's Pikmin 2 decompilation: GameCube SDK controller lifecycle behaviour, "
    "read as documentation; no code copied.",
    "",
    "The Mario Kart: Double Dash!! decompilation (doldecomp): how the game asks SIProbe before it reads "
    "a controller port, read as documentation; no code copied.",
    "",
    "zeldaret's oot-gc decompilation: how the N64 emulator on the Zelda Ocarina of Time / Master Quest disc "
    "takes its ROM and options as arguments, read as documentation; no code copied.",
    "",
    "dekuNukem's Nintendo Switch reverse engineering notes, HIDtoVPAD by Maschell (its controller_patcher, "
    "GPL-3.0), Linux's hid-nintendo and SDL's Switch driver: the wired Switch Pro Controller's start-up messages "
    "and reports, read as documentation; no code copied.",
    "",
    "libwbfs by Kwiirk and contributors, as in Wiimm's WBFS tools: the layout of a WBFS drive. "
    "Friivolution by december: the launch argument other loaders pass. Both read as documentation, "
    "nothing copied.",
    "",
    "pugixml by Arseny Kapoulkine (MIT), Zstandard by Meta (BSD-3-Clause), BearSSL by Thomas Pornin "
    "(MIT), FreeType (FreeType License), zlib, Tremor and libogg (BSD-3-Clause), libmad by Underbit "
    "Technologies (GPL-2.0-or-later).",
    "",
    "usmb2 by Ronnie Sahlberg (MIT), unfs4 by Ronnie Sahlberg (BSD-2-Clause).",
    "RSA Data Security, Inc. MD4 Message-Digest Algorithm; MD5 derived from the RSA Data Security, Inc. MD5 Message-Digest Algorithm.",
    "",
    "Menu font: M PLUS 1 SemiBold by the M+ Fonts Project (SIL Open Font License 1.1).",
    "Logo lettering and rare fallback characters: M PLUS Rounded 1c Bold by the M+ Fonts Project (SIL Open Font License 1.1).",
    "Korean font: Noto Sans KR by Adobe and the Noto authors (SIL Open Font License 1.1), "
    "cut down and rounded for RiftWii; korean.ttf and Korean-OFL.txt beside boot.dol.",
    "Controller and button pictures: Input Prompts by Kenney (kenney.nl, CC0).",
    "The Rift Store's bag: Lucide (lucide.dev, ISC), from Feather by Cole Bemis (MIT).",
    "Age rating marks: the ESRB's, PEGI's, CERO's, the GRAC's and the GSRR's, as drawn on Wikimedia "
    "Commons (public domain).",
    "",
    "Korean translation: DDinghoya. French translation: MidyGamy.",
    "",
    "Menu music: \"Insect Factory (Wii-style music)\" by Zane Little (CC0).",
    "",
    "The soyjak in one theme you may find: from soyjak.party, used with their permission.",
    "",
    "Game names and covers from GameTDB (gametdb.com). Cheat codes from the GeckoCodes archive kept by "
    "RiiConnect24 (codes.rc24.xyz). When that has none, cheat codes from GameHacking.org (gamehacking.org), "
    "where the Gecko codes went after geckocodes.org closed.",
    "",
    "Animated GameCube banners: the community's banners, hosted by RiiConnect24 (banner.rc24.xyz).",
    "",
    "Emulator covers: libretro-thumbnails contributors, MobyGames and Fandom. Optional covers: SteamGridDB contributors. Original artwork belongs to the games' developers and publishers.",
    "",
    "RiftWii contains no Riivolution code and no Nintendo keys or assets.",
    "",
    "THE GNU GENERAL PUBLIC LICENSE, VERSION 3",
    "",
};

// Word-wrapped to `width` bytes; long words are cut between UTF-8 characters.
void Wrap(const std::string& text, std::size_t width, std::vector<std::string>& out) {
    if (width == 0) width = 1;
    if (text.empty()) {
        out.emplace_back();
        return;
    }
    std::size_t at = 0;
    while (at < text.size()) {
        while (at < text.size() && text[at] == ' ') ++at;
        if (at >= text.size()) break;
        std::size_t end = at + width;
        if (end >= text.size()) {
            out.push_back(text.substr(at));
            break;
        }
        std::size_t cut = text.rfind(' ', end);
        if (cut == std::string::npos || cut <= at) {
            cut = end;
            while (cut > at && (static_cast<unsigned char>(text[cut]) & 0xc0) == 0x80) --cut;
            // A character wider than the line still has to make progress.
            if (cut == at) {
                cut = end;
                while (cut < text.size() && (static_cast<unsigned char>(text[cut]) & 0xc0) == 0x80) ++cut;
            }
        }
        out.push_back(text.substr(at, cut - at));
        at = cut;
    }
}

// The license's paragraphs, rewrapped: a paragraph starts after a blank
// line or at an indented line (the license indents each paragraph's
// first line, and every line of its title block and sample notice).
void AddLicence(std::size_t width, std::vector<std::string>& out) {
    // LICENSE, zstd-compressed in the start-up stash (Makefile.wii).
    const u8* packed = nullptr;
    u32 packed_size = 0;
    std::string text;
    if (stash::Find("licence.zst", packed, packed_size)) {
        const unsigned long long size = ZSTD_getFrameContentSize(packed, packed_size);
        if (size != ZSTD_CONTENTSIZE_UNKNOWN && size != ZSTD_CONTENTSIZE_ERROR && size > 0 && size < (1u << 20)) {
            text.resize(static_cast<std::size_t>(size));
            if (ZSTD_decompress(&text[0], text.size(), packed, packed_size) != text.size()) text.clear();
        }
    }
    if (text.empty()) {
        out.push_back("The license could not be unpacked. It is at https://www.gnu.org/licenses/gpl-3.0.txt");
        return;
    }
    std::string paragraph;
    const auto flush = [&]() {
        if (!paragraph.empty()) Wrap(paragraph, width, out);
        paragraph.clear();
    };
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(at, end - at);
        at = end + 1;
        if (line.find_first_not_of(' ') == std::string::npos) {
            flush();
            out.emplace_back();
        } else if (line[0] == ' ') {
            flush();  // an indented line starts a paragraph
            paragraph = line.substr(line.find_first_not_of(' '));
        } else {
            if (!paragraph.empty()) paragraph += ' ';
            paragraph += line.substr(line.find_first_not_of(' '));
        }
    }
    flush();
}

}  // namespace

std::vector<std::string> CreditsLines(std::size_t width) {
    std::vector<std::string> out;
    for (const char* paragraph : kCredits) Wrap(tr(paragraph), width, out);
    AddLicence(width, out);
    // No run of blank rows.
    std::vector<std::string> lines;
    for (const std::string& line : out) {
        if (line.empty() && (lines.empty() || lines.back().empty())) continue;
        lines.push_back(line);
    }
    return lines;
}

}  // namespace riftwii::wii
