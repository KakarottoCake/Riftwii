// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "boot.hpp"
#include "riftwii/launch.hpp"
#include "riftwii/patch.hpp"

// Packs served from a PC over RiiFS (docs/RIIFS.md). A server is named by
// <network protocol="riifs" address="…" port="…"/> in any XML in
// sd:/riivolution (the way Riivolution is pointed at one), or found on the
// local network when the Network packs setting is on. Its packs are
// copied to a cache on the card, sd:/riftwii/riifs/<address>_<port>/,
// laid out as on the server: the pack list when the menu scans, the files
// a launch needs just before it. The game then runs from the card like any
// other pack; saves stay in the cache.
namespace riftwii::wii {

constexpr const char* kNetCacheDir = kNetworkPackCache;

// A pack XML's text, from the SD card or the USB drive ("usb:/...", read
// through the menu's mount of it); empty when it cannot be read.
std::string ReadPackText(const std::string& path);

struct PackFile {
    std::string file;  // the name the menu keys choices by: "mod.xml", "mod.xml @ 192.168.1.20:1137"
    std::string path;  // "sd:/riivolution/mod.xml", "sd:/riftwii/riifs/…/riivolution/mod.xml"
    std::string text;
    bool text_cached = false;  // distinguishes an unreadable/empty file from an uncached one
};
constexpr std::size_t kPackTextCacheBytes = 2u << 20;
// A pack folder ListPackFiles read every XML of, and the XMLs in it whose
// text names a server (<network ...>, a pack's or a server-only XML's), for
// RefreshNetworkPacks in the same look at the drives.
struct NetworkXmlFolder {
    std::string folder;              // as pack_folders names it: "sd:/riivolution"
    std::vector<std::string> names;  // "server.xml"
};
// Every pack XML: sd:/riivolution and sd:/apps/riivolution first, then
// usb:/riivolution and usb:/apps/riivolution (" @ USB"), then each
// server's cached lists (the same two folders).
// keep_text retains at most 2 MiB of the text already read to distinguish
// server-only XMLs. Larger libraries still list in full; uncached XMLs are
// read when needed. The scan owns the result until it hands it to the menu.
// `earlier`: the list the same look at the drives made a moment ago (the
// SD card's part, before the USB drive was read). A pack of the card's two
// folders whose text it kept is not read from the card a second time.
// `network`: gets each pack folder whose XMLs were all read, with those
// that name a server (a folder past `limit` is left out).
std::vector<PackFile> ListPackFiles(std::size_t limit, bool& limited, bool keep_text = false,
                                    const std::vector<PackFile>* earlier = nullptr,
                                    std::vector<NetworkXmlFolder>* network = nullptr);

// The folder a pack XML's paths start from, as the pack sees it:
// "/riivolution" or "/apps/riivolution" (for a network pack, the folder on
// the server). Pass it to parse_package.
std::string PackFolderOf(const std::string& xml_sd_path);
// The disc identity packs are planned for, with the console ID that
// {$__ngid} names.
DiscIdentity PackIdentity(const DiscProbe& probe);

// The card folder a cached network pack's paths are relative to
// ("/riftwii/riifs/192.168.1.20_1137"); empty for a pack on the card.
std::string NetworkRootOf(const std::string& xml_sd_path);
// Prefixes every external path of `plan` with `root` (see NetworkRootOf).
void RebasePlan(Plan& plan, const std::string& root);

bool NetworkPacksEnabled();
void SetNetworkPacksEnabled(bool on);
// The next launch copies every file of its network packs again, same
// size or not (RiiFS reports no modification times).
void ForceNextSync();

// Menu scan: fetches each server's pack list into the cache. Returns a
// line for the status bar, empty when no server is configured. `busy`
// hears a status line before the network comes up (it takes seconds).
// `known`: what ListPackFiles found a moment ago in the same look (the SD
// card's part): of a folder it read whole, only the XMLs that named a
// server are read again; with none, nothing of it is.
std::string RefreshNetworkPacks(const std::function<void(const char*)>& busy,
                                const std::vector<NetworkXmlFolder>* known = nullptr);

// Whether the launch must stop because the player has not said yes to this
// pack as its XML reads now (network_pack_answer). `error` is then what the
// player reads, translated; the log gets it in English with the pack's path.
bool RefuseNetworkPack(const PackageChoices& pack, const std::string& xml, std::string& error);

// Launch: copies what the chosen options of the network packs among
// `packages` need, before the compile reads the card. A server that is
// not reachable leaves the last copy in use, with a warning. The same
// selection twice in a row (the menu's check, then the launch) copies
// once. When the launch's layout is a network pack's (the first pack that
// applies and names one), it and its gestures go to kNetworkControlsCache,
// apart from the patches; a failure there is only a warning.
bool SyncNetworkPackages(const std::vector<PackageChoices>& packages, const DiscProbe& probe,
                         std::vector<std::string>& warnings, std::string& error);

}  // namespace riftwii::wii
