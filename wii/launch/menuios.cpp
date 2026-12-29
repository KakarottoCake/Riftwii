// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "menuios.hpp"

#include <fat.h>
#include <gccore.h>
#include <ogc/isfs.h>
#include <malloc.h>
#include <ogc/machine/processor.h>
#include <sdcard/wiisd_io.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "boot.hpp"
#include "riftwii/checkedalloc.hpp"
#include "ios_reload.hpp"
#include "keepaccess.h"
#include "d2xsd.hpp"
#include "log.hpp"
#include "usbcatalog.hpp"
#include "nanduse.hpp"

namespace riftwii::wii {
namespace {

constexpr const char* kSettingPath = "sd:/riftwii/menu_ios.txt";
constexpr int kFirstSlot = 248;
constexpr int kLastSlot = 252;
int g_menu_cios = 0;
int g_menu_ios_lost = 0;  // MenuIosLost()

// SYSCONF (wiibrew /shared2/sys/SYSCONF): "SCv0", an item count and a
// table of item offsets; an item starts with a byte holding its type in
// the top three bits and its name length - 1 below, then the name, then
// for a big array a 16-bit length - 1 and the bytes.
constexpr std::size_t kSysconfBytes = 0x4000;
constexpr unsigned kTypeBigArray = 1;
// BT.DINF: a registered count, then ten entries of a 6-byte address and a
// 64-byte name.
constexpr std::size_t kPadEntryBytes = 6 + 0x40;
constexpr int kPadEntries = 10;

std::uint16_t be16(const std::uint8_t* p) { return static_cast<std::uint16_t>((p[0] << 8) | p[1]); }

}  // namespace

int LoadMenuIos() {
    FILE* f = std::fopen(kSettingPath, "r");
    if (!f) return 0;
    char text[16] = {};
    const std::size_t n = std::fread(text, 1, sizeof(text) - 1, f);
    std::fclose(f);
    text[n] = 0;
    const int slot = std::atoi(text);
    return slot >= kFirstSlot && slot <= kLastSlot ? slot : 0;
}

bool SaveMenuIos(int slot) {
    if (slot == 0) {
        // No file is IOS 58 already; one that cannot be removed keeps its slot.
        return std::remove(kSettingPath) == 0 || errno == ENOENT;
    }
    FILE* f = std::fopen(kSettingPath, "w");
    if (!f) return false;
    const bool ok = std::fprintf(f, "%d\n", slot) > 0;
    return std::fclose(f) == 0 && ok;
}

std::vector<int> MenuIosChoices() {
    std::vector<int> out{0};
    for (int slot = kFirstSlot; slot <= kLastSlot; ++slot) {
        if (slot_has_ticket(slot)) out.push_back(slot);
    }
    return out;
}

int MenuCiosSlot() { return g_menu_cios; }

int MenuIosLost() { return g_menu_ios_lost; }

bool LeaveSessionCios(bool sd_mounted, const char* why) {
    if (g_menu_cios == 0) return IOS_GetVersion() == 58;
    logf("Menu IOS: back to IOS58 from IOS%d (%s)\n", g_menu_cios, why);
    keepaccess_change es_change{};
    if (read32(0x0D800064) == 0xFFFFFFFF) keep_hardware_access("Menu IOS", &es_change);
    if (sd_mounted) {
        LogClose();
        fatUnmount("sd:");
        libogc_sd_stop();
    }
    std::string error;
    ReloadResult r = reload_ios(58, error, true);
    if (r == ReloadResult::Terminal) halt_after_terminal_reload();
    if (IOS_GetVersion() != 58) {  // once more, as after a restart
        r = reload_ios(58, error, true);
        if (r == ReloadResult::Terminal) halt_after_terminal_reload();
    }
    if (sd_mounted && libogc_sd_start() && fatMountSimple("sd", sd_interface())) LogReopen();
    if (IOS_GetVersion() != 58) {
        g_menu_cios = IOS_GetVersion() == g_menu_cios ? g_menu_cios : 0;
        logf("Menu IOS: still on IOS%d (%s)\n", IOS_GetVersion(), error.c_str());
        undo_keep_hardware_access("Menu IOS", &es_change);
        return false;
    }
    g_menu_cios = 0;
    logf("Menu IOS: IOS58 rev %d again\n", IOS_GetRevision());
    return true;
}

int BurnedDiscSlot() {
    for (int slot : {249, 250, 251, 248, 252}) {
        if (slot_has_ticket(slot)) return slot;
    }
    return 0;
}

bool StartMenuIos(bool sd_mounted, bool fresh, int session_slot, const char* session_why) {
    int slot = sd_mounted ? LoadMenuIos() : 0;
    if (slot != 0 && !slot_has_ticket(slot)) {
        logf("Menu IOS: IOS%d is not installed; staying on IOS%d\n", slot, IOS_GetVersion());
        slot = 0;
    }
    if (slot == 0 && session_slot != 0) {
        logf("Menu IOS: IOS%d for this session, %s\n", session_slot, session_why);
        slot = session_slot;
    }
    if (slot == 0) {
        if (!fresh) return true;
        std::string error;
        // Hardware access (the Homebrew Channel's AHBPROT) kept over the
        // reload: without it the restarted menu could not read the Wii's
        // channels, the cIOS slots or its font (a tester's vWii).
        keepaccess_change es_change{};
        if (read32(0x0D800064) == 0xFFFFFFFF) keep_hardware_access("Menu IOS", &es_change);
        if (sd_mounted) {
            LogClose();
            fatUnmount("sd:");
            libogc_sd_stop();
        }
        ReloadResult r = reload_ios(58, error, true);
        if (r == ReloadResult::Terminal) halt_after_terminal_reload();
        // A tester's Wii U came back under the cIOS a failed launch had
        // reloaded into (IOS249 answered the reload into 58), and the menu
        // then saw no USB drive. Once more before giving up.
        std::string first_error;
        if (IOS_GetVersion() != 58) {
            first_error = error;
            r = reload_ios(58, error, true);
            if (r == ReloadResult::Terminal) halt_after_terminal_reload();
        }
        g_menu_ios_lost = IOS_GetVersion() != 58 ? IOS_GetVersion() : 0;
        if (sd_mounted && libogc_sd_start() && fatMountSimple("sd", sd_interface())) {
            LogReopen();
        }
        if (r == ReloadResult::Failed || r == ReloadResult::NotInstalled) undo_keep_hardware_access("Menu IOS", &es_change);
        if (!first_error.empty()) logf("Menu IOS: the reload into IOS58 after a restart failed once (%s)\n", first_error.c_str());
        logf("Menu IOS: fresh IOS%d after a restart%s%s\n", IOS_GetVersion(), error.empty() ? "" : ": ",
             error.c_str());
        return false;
    }
    const PadPairings before = ReadPadPairings();
    logf("Menu IOS: reloading into IOS%d (%s)\n", slot, DescribePadPairings(before).c_str());
    LogClose();
    fatUnmount("sd:");
    libogc_sd_stop();
    std::string error;
    const ReloadResult r = reload_ios(slot, error, fresh);
    if (r == ReloadResult::Terminal) halt_after_terminal_reload();
    const bool mounted = libogc_sd_start() && fatMountSimple("sd", sd_interface());
    if (mounted) LogReopen();
    if (r == ReloadResult::NotInstalled || r == ReloadResult::Failed) {
        logf("Menu IOS: reload into IOS%d failed (%s); staying on IOS%d\n", slot, error.c_str(), IOS_GetVersion());
        return false;
    }
    g_menu_cios = IOS_GetVersion() == slot ? slot : 0;
    const PadPairings after = ReadPadPairings();
    logf("Menu IOS: running IOS%d rev %d (%s); %s%s\n", IOS_GetVersion(), IOS_GetRevision(),
         last_reload_detail().c_str(), DescribePadPairings(after).c_str(),
         after.fake > before.fake ? ", added by this IOS just now (fakemote is in it)" : "");
    return g_menu_cios != 0;
}

namespace {

// The pad list in a SYSCONF image of kSysconfBytes (its BT.DINF entry).
PadPairings ParsePadPairings(const std::uint8_t* conf) {
    PadPairings out;
    const std::size_t conf_bytes = kSysconfBytes;
    if (std::memcmp(conf, "SCv0", 4) != 0) return out;
    const unsigned count = be16(conf + 4);
    static const char kName[] = "BT.DINF";
    const std::size_t name_len = sizeof(kName) - 1;
    for (unsigned i = 0; i < count && 6 + 2 * i + 2 <= conf_bytes; ++i) {
        const std::size_t at = be16(conf + 6 + 2 * i);
        if (at + 1 + name_len + 2 > conf_bytes) continue;
        const std::uint8_t head = conf[at];
        if ((head >> 5) != kTypeBigArray || (head & 0x1F) + 1u != name_len) continue;
        if (std::memcmp(conf + at + 1, kName, name_len) != 0) continue;
        const std::size_t data = at + 1 + name_len + 2;
        const std::size_t length = be16(conf + at + 1 + name_len) + 1u;
        if (length < 1 + kPadEntryBytes * kPadEntries || data + length > conf_bytes) return out;
        const int registered = conf[data];
        out.registered = registered > kPadEntries ? kPadEntries : registered;
        for (int e = 0; e < out.registered; ++e) {
            char name[0x41] = {};
            std::memcpy(name, conf + data + 1 + e * kPadEntryBytes + 6, 0x40);
            if (std::strstr(name, "Fake Wiimote")) ++out.fake;
            if (std::strstr(name, "RVL-CNT-01-UC")) {
                std::array<std::uint8_t, 6> address;
                std::memcpy(address.data(), conf + data + 1 + e * kPadEntryBytes, 6);
                out.pro.push_back(address);
            }
        }
        return out;
    }
    return out;
}

}  // namespace

PadPairings ReadPadPairings() {
    // From the heap, not a static: it is needed for a moment at a few
    // launches, and 16 KiB of .bss is room the DOL's code needs below the
    // 16 MiB line (wii/core/mem1tail.ld). The pairing list itself is on the
    // heap too, so this read already needs it.
    if (!can_allocate(kSysconfBytes)) return PadPairings{};
    std::uint8_t* conf = static_cast<std::uint8_t*>(memalign(32, kSysconfBytes));
    if (conf == nullptr) return PadPairings{};
    // Opened and closed per read: an IOS reload in between leaves a kept
    // /dev/fs handle dead, and nothing else here uses ISFS.
    s32 got = -1;
    if (NandOpen() >= 0) {
        const s32 fd = ISFS_Open("/shared2/sys/SYSCONF", ISFS_OPEN_READ);
        if (fd >= 0) {
            got = ISFS_Read(fd, conf, kSysconfBytes);
            ISFS_Close(fd);
        }
        NandClose();
    }
    PadPairings out;
    if (got == static_cast<s32>(kSysconfBytes)) out = ParsePadPairings(conf);
    free(conf);
    return out;
}

std::string DescribePadPairings(const PadPairings& p) {
    if (p.registered < 0) return "SYSCONF pad list unreadable";
    return std::to_string(p.registered) + " Wii Remote pairing(s), " + std::to_string(p.fake) + " from fakemote";
}

}  // namespace riftwii::wii
