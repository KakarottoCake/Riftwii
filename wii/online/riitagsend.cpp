// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riitagsend.hpp"

#include <cstdio>
#include <vector>

#include "loadersettings.hpp"
#include "log.hpp"
#include "netsock.hpp"
#include "online.hpp"
#include "riftwii/http.hpp"
#include "riftwii/riitag.hpp"
#include "textfile.hpp"
#include "usbcatalog.hpp"

namespace riftwii::wii {
namespace {

// Where a Wiinnertag.xml may already be: RiftWii's folder, then USB
// Loader GX's (its default WiinnertagPath, in GX's own folder), so a tag
// set up for GX works here as it is: on the SD card, then on the USB drive
// (a tester's GX lives there).
const char* const kTagFiles[] = {"sd:/riftwii/Wiinnertag.xml", "sd:/apps/usbloader_gx/Wiinnertag.xml",
                                 "usb:/riftwii/Wiinnertag.xml", "usb:/apps/usbloader_gx/Wiinnertag.xml"};

std::vector<std::string> g_urls;  // for Send, on the network's thread

void Send() {
    for (const std::string& url : g_urls) {
        std::vector<std::uint8_t> answer;
        std::string error;
        const bool sent = HttpGet(url, answer, error, 4096, 6000);
        // The host alone in the log, never the key.
        HttpUrl address;
        std::string ignored;
        parse_http_url(url, address, ignored);
        logf("RiiTag: %s%s\n", address.host.c_str(), sent ? " updated" : (": " + error).c_str());
    }
}

}  // namespace

void TagGame(const std::string& game_id, bool background) {
    if (!Settings().online) return;
    std::vector<RiiTagEntry> entries;
    for (const char* path : kTagFiles) {
        std::string text;
        // The USB drive as libfat mounts it (FAT32), else as the menu reads
        // it (NTFS too).
        const bool usb = std::string(path).compare(0, 5, "usb:/") == 0;
        if (!ReadTextFile(path, text, 16u << 10) && !(usb && read_usb_text(path, text))) continue;
        const std::vector<RiiTagEntry> found = parse_wiinnertag(text);
        if (found.empty()) logf("RiiTag: %s has no <Tag URL=... Key=...>\n", path);
        entries.insert(entries.end(), found.begin(), found.end());
    }
    if (!Settings().riitag_key.empty()) entries.push_back({kRiiTagUrl, Settings().riitag_key});
    g_urls.clear();
    for (const RiiTagEntry& e : entries) {
        const std::string url = riitag_url(e, game_id);
        bool seen = url.empty();
        for (const std::string& u : g_urls) seen = seen || u == url;
        if (!seen) g_urls.push_back(url);
    }
    if (g_urls.empty()) return;
    logf("RiiTag: %s to %u server(s)\n", game_id.c_str(), static_cast<unsigned>(g_urls.size()));
    // On the network's thread: Start answers at once, and leaving the menu
    // waits for it (wii/main.cpp) while the network is still up.
    if (background) {
        NetWaitForBackground();  // a cover download, say: seconds at most
        if (NetRunInBackground(Send)) return;
    }
    Send();
}

}  // namespace riftwii::wii
