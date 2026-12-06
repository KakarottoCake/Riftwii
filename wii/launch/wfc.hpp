// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2018 Leseratte (Wiimmfi)
// SPDX-FileCopyrightText: USB Loader GX contributors <https://github.com/wiidev/usbloadergx>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/mempatch.hpp"
#include "riftwii/wfcpatch.hpp"

// Points the loaded game at an online server (riftwii/wfcpatch.hpp), just
// before it starts. Besides the string patches:
//   - Wiimmfi on Mario Kart Wii: Wiimmfi's own patch (its code in 0x500
//     bytes below the MEM1 arena end), from do_new_wiimmfi;
//   - Wiimmfi, AltWFC, a custom server or RiftWii on Mario Kart Wii: the fix
//     for its remote code execution hole (patch_error_codes);
//   - RiftWii on Mario Kart Wii: no https->http; the game's built-in root CA
//     call is pointed at RiftWii's root, put below the MEM2 arena end, which
//     drops by its 856 bytes plus up to 31 more to align it to 32 bytes.
//     When that can't be done safely, the game gets https->http instead, as
//     other games on RiftWii do (they are patched as for a custom server);
//   - RiftWii on Mario Kart Wii, too: a license whose stored profile id is
//     not the one our server gives (it was online on another server) goes
//     into the game's own registration instead of error 60000; 12 words
//     over that error's code, in place (find_dwc_reregister_sites);
//   - WiiLink WFC: WiiLink's hook, done as their launcher does
//     (vendor-wwfc): their downloader payload below the MEM1 arena end, a
//     128 KB block below the MEM2 arena end for what it fetches, for the
//     disc titles in their list.
// The arena ends (0x80000034, 0x80003110, 0x80003128) move down past what
// is added. Needs the low-memory globals already written.
namespace riftwii::wii {

void ApplyWfc(const std::vector<MemoryRegion>& loaded, WfcServer server, const std::string& domain,
              const std::string& game_id, std::uint8_t disc_version);

}  // namespace riftwii::wii
