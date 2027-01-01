// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The actual d2x SD client (wii/storage/d2xsd.cpp) against a mocked IOS
// that reloads: a handle from before a reload must not be used after it
// (#270), so the next open really opens and starts the new IOS's device.
// And right after a reload, d2x's device may not be there yet: the launch
// waits for it (d2x_sd_open_waiting).
#include "d2xsd.hpp"
#include "ios/iosrt.h"

#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/mutex.h>
#include <sdcard/wiisd_io.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {

int failures = 0;
#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            std::cerr << "Failed: " #condition " at " << __LINE__ << '\n'; \
            ++failures; \
        } \
    } while (0)

constexpr s32 kInit = 0x01;
constexpr s32 kRead = 0x02;
constexpr s32 kWrite = 0x03;
constexpr s32 kIpcNotFound = -6;  // what IOS answers for a descriptor it does not know

// One IOS at a time. A reload kills every descriptor the old one gave out;
// descriptor numbers start over, as on a Wii, so a stale number can even
// match a live one: the mock tells them apart by the IOS they came from.
struct MockIos {
    unsigned generation = 1;
    bool has_sdhc = true;  // the IOS has d2x's /dev/sdio/sdhc
    unsigned opens_before_ready = 0;  // d2x registers the device only after this many opens
    s32 missing_answer = kIpcNotFound;  // what IOS_Open answers while the device is not there
    u64 clock_ms = 0;
    u64 open_ms = 0;  // how long each IOS_Open takes on the test's clock
    unsigned sleeps = 0;  // pauses between tries (usleep, below, moves the same clock)
    u64 lock_ms = 0;  // how long taking the card's lock takes (another thread holding it)
    unsigned locks = 0;
    unsigned other_thread_opens_at_lock = 0;  // that lock waits for another thread that opens the device
    s32 init_result = 0;
    s32 live_fd = -1;
    unsigned live_generation = 0;
    unsigned opens = 0;
    unsigned inits = 0;
    unsigned closes = 0;
    unsigned dead_handle_calls = 0;  // any call on a descriptor of an IOS that is gone
    unsigned reads = 0;
    unsigned writes = 0;
    unsigned libogc_startups = 0;
    unsigned libogc_writes = 0;
    bool libogc_write_fails = false;
    std::vector<u8> card = std::vector<u8>(200 * 512);
    std::vector<std::pair<u32, u32>> written;  // sector, count
    u32 refused_sector = 0;                    // a write that has it fails; 0: none
    s32 write_answer = 0;  // what else a write is answered with; nothing is written then
    std::vector<std::pair<u32, u32>> asked_to_write;
    bool reads_fail = false;
    int lock_depth = 0;
    int deepest_lock = 0;

    void reload() {
        ++generation;
        live_fd = -1;  // gone with the old IOS, without a close
    }
    bool is_live(s32 fd) const { return fd >= 0 && fd == live_fd && live_generation == generation; }
} ios;

bool libogc_startup() {
    ++ios.libogc_startups;
    return true;
}
bool libogc_none() { return true; }
bool libogc_read(sec_t, sec_t, void*) { return true; }
bool libogc_write(sec_t, sec_t, const void*) { return ++ios.libogc_writes != 0 && !ios.libogc_write_fails; }

void start_over() {
    riftwii::wii::d2x_sd_forget();
    ios = MockIos{};
}

// Opens the device as libfat's mount does, through the driver the loader
// picked: d2x's after a reload into the game's cIOS.
bool mount_through_d2x() {
    riftwii::wii::use_d2x_sd(true);
    return riftwii::wii::sd_interface()->startup();
}

bool read_one_sector() {
    alignas(32) static u8 sector[512];
    return riftwii::wii::d2x_sd_read(0, 1, sector);
}

// The bug the issue's probe showed: open, reload, open again. Before the
// fix the second open returned the first IOS's handle (IOS_Open calls=1)
// and the sector read failed.
void test_reload_between_opens_opens_again() {
    start_over();
    CHECK(mount_through_d2x());
    CHECK(ios.opens == 1 && ios.inits == 1);
    const s32 first_fd = riftwii::wii::d2x_sd_fd();
    CHECK(ios.is_live(first_fd));
    CHECK(read_one_sector());

    // What reload_ios (wii/launch/ios_reload.cpp) does: d2x_sd_forget
    // while the old IOS still answers, then the IOS goes. This test calls
    // the hook itself; that reload_ios calls it is checked by reading.
    riftwii::wii::d2x_sd_forget();
    CHECK(ios.closes == 1);  // closed by the IOS that opened it
    CHECK(riftwii::wii::d2x_sd_fd() == -1);
    CHECK(!riftwii::wii::using_d2x_sd());
    ios.reload();

    CHECK(mount_through_d2x());
    CHECK(ios.opens == 2 && ios.inits == 2);
    CHECK(ios.is_live(riftwii::wii::d2x_sd_fd()));
    CHECK(read_one_sector());
    CHECK(ios.reads == 2);
    CHECK(ios.dead_handle_calls == 0);
    CHECK(riftwii::wii::d2x_sd_last_error().empty());
}

// Back to IOS 58 for the menu: the driver choice goes with the cIOS, so the
// menu mounts the card through libogc's driver, not d2x's.
void test_reload_drops_the_driver_choice() {
    start_over();
    CHECK(mount_through_d2x());
    riftwii::wii::d2x_sd_forget();
    ios.reload();
    ios.has_sdhc = false;  // IOS 58
    CHECK(!riftwii::wii::using_d2x_sd());
    CHECK(riftwii::wii::sd_interface()->startup());
    CHECK(ios.libogc_startups == 1);
    CHECK(ios.opens == 1);  // d2x's device was not asked for again
    CHECK(riftwii::wii::d2x_sd_fd() == -1);
}

// The new IOS's device opens but cannot start the card: the open fails
// with the reason kept for the launch's error, the half-open handle is
// closed, nothing is cached, and the next attempt asks IOS again.
void test_failed_start_after_reload_is_reported_and_retried() {
    start_over();
    CHECK(mount_through_d2x());
    riftwii::wii::d2x_sd_forget();
    ios.reload();
    ios.init_result = -4;
    CHECK(!mount_through_d2x());
    CHECK(ios.opens == 2 && ios.inits == 2 && ios.closes == 2);
    CHECK(riftwii::wii::d2x_sd_fd() == -1);
    CHECK(riftwii::wii::d2x_sd_last_error().find("could not start the card (-4)") != std::string::npos);
    CHECK(!read_one_sector());

    ios.init_result = 0;
    CHECK(mount_through_d2x());
    CHECK(ios.opens == 3 && ios.inits == 3);
    CHECK(riftwii::wii::d2x_sd_last_error().empty());
    CHECK(read_one_sector());
    CHECK(ios.dead_handle_calls == 0);
}

// A cIOS without d2x's SD device (the next slot holds something else).
void test_missing_device_after_reload() {
    start_over();
    CHECK(mount_through_d2x());
    riftwii::wii::d2x_sd_forget();
    ios.reload();
    ios.has_sdhc = false;
    std::string error;
    riftwii::wii::use_d2x_sd(true);
    CHECK(!riftwii::wii::d2x_sd_open(error));
    CHECK(error.find("cannot open d2x's SD device") != std::string::npos);
    CHECK(riftwii::wii::d2x_sd_last_error() == error);
    CHECK(ios.dead_handle_calls == 0);
}

// Forgetting twice (the menu reloads into IOS 58 twice when the first try
// lands elsewhere) or with nothing open closes nothing.
void test_forget_without_a_handle() {
    start_over();
    riftwii::wii::d2x_sd_forget();
    CHECK(ios.closes == 0);
    CHECK(mount_through_d2x());
    riftwii::wii::d2x_sd_forget();
    riftwii::wii::d2x_sd_forget();
    CHECK(ios.closes == 1);
    CHECK(ios.lock_depth == 0 && ios.deepest_lock >= 1);
}

// While d2x's FAT module holds the card for its NAND emulation, nothing of
// RiftWii's reaches it, on either driver, until the hold ends.
void test_held_card_refuses_until_the_reload() {
    for (bool d2x : {false, true}) {
        start_over();
        riftwii::wii::use_d2x_sd(d2x);
        riftwii::wii::hold_sd_for_d2x_fat(true);
        const DISC_INTERFACE* card = riftwii::wii::sd_interface();
        alignas(32) static u8 sector[512];
        CHECK(!card->startup());
        CHECK(!card->isInserted());
        CHECK(!card->readSectors(0, 1, sector));
        CHECK(!card->writeSectors(0, 1, sector));
        CHECK(!riftwii::wii::d2x_sd_read(0, 1, sector));
        CHECK(!riftwii::wii::d2x_sd_write(0, 1, sector));
        CHECK(!riftwii::wii::libogc_sd_start());
        CHECK(!riftwii::wii::libogc_sd_inserted());
        CHECK(ios.opens == 0 && ios.reads == 0 && ios.libogc_startups == 0);
        // d2x_sd_forget (before every reload) keeps it: a reload refused
        // early leaves the old IOS and its module running.
        riftwii::wii::d2x_sd_forget();
        CHECK(riftwii::wii::sd_held_by_d2x_fat());
        CHECK(!riftwii::wii::sd_interface()->startup());
        // reload_ios ends it once the old IOS is gone.
        riftwii::wii::hold_sd_for_d2x_fat(false);
        CHECK(riftwii::wii::sd_interface()->startup());
        CHECK(riftwii::wii::libogc_sd_start() && ios.libogc_startups == 2);
    }
}

// Right after the reload, d2x registers its SD device a little later than
// the new IOS starts answering: the wait tries again every 10 ms while
// IOS_Open says -6, and counts the real time, opens and pauses both
// (Gecko: 22 ms, every SD launch).
// The hold of RiftWii's own piece in IOS is another one: giving the card back from
// d2x, as every launch's end does, must not end it.
void test_piece_hold_is_its_own() {
    start_over();
    riftwii::wii::hold_sd_for_ios_piece(true);
    CHECK(!riftwii::wii::sd_held_by_d2x_fat());  // so TakeCardBackFromD2x does nothing
    riftwii::wii::hold_sd_for_d2x_fat(false);
    CHECK(riftwii::wii::sd_held_by_ios_piece());
    CHECK(!riftwii::wii::sd_interface()->startup());
    CHECK(!riftwii::wii::libogc_sd_start());
    riftwii::wii::hold_sd_for_ios_piece(false);
    CHECK(!riftwii::wii::sd_held_by_ios_piece());
}

// The piece's own device, in the place of d2x's: reads only, and never the slot.
void test_piece_shares_the_card() {
    start_over();
    riftwii::wii::share_sd_with_ios_piece(true);
    CHECK(!riftwii::wii::sd_shared_by_ios_piece());  // nothing without the hold
    CHECK((riftwii::wii::sd_interface()->features & FEATURE_MEDIUM_CANWRITE) != 0);
    riftwii::wii::hold_sd_for_ios_piece(true);
    CHECK(!riftwii::wii::sd_interface()->startup());  // a new hold starts unshared
    riftwii::wii::share_sd_with_ios_piece(true);
    riftwii::wii::use_d2x_sd(true);
    const DISC_INTERFACE* const card = riftwii::wii::sd_interface();
    CHECK((card->features & FEATURE_MEDIUM_CANREAD) != 0 && (card->features & FEATURE_MEDIUM_CANWRITE) == 0);
    CHECK(card->startup() && ios.opens == 1 && ios.inits == 1);
    alignas(32) static u8 sector[512];
    CHECK(card->readSectors(0, 1, sector) && read_one_sector() && ios.reads == 2);
    CHECK(!card->writeSectors(5, 1, sector) && !riftwii::wii::d2x_sd_write(5, 1, sector) && ios.reads == 2);
    CHECK(!riftwii::wii::libogc_sd_start() && !riftwii::wii::libogc_sd_inserted() && ios.libogc_startups == 0);
    // d2x's own hold is stronger.
    riftwii::wii::hold_sd_for_d2x_fat(true);
    CHECK(!read_one_sector() && !riftwii::wii::sd_interface()->startup());
    riftwii::wii::hold_sd_for_d2x_fat(false);
    // Back to the piece alone, then to RiftWii.
    riftwii::wii::d2x_sd_forget();
    riftwii::wii::share_sd_with_ios_piece(false);
    CHECK(ios.closes == 1 && !riftwii::wii::sd_interface()->startup() && !riftwii::wii::libogc_sd_start());
    riftwii::wii::share_sd_with_ios_piece(true);
    riftwii::wii::hold_sd_for_ios_piece(false);
    CHECK(!riftwii::wii::sd_shared_by_ios_piece() && riftwii::wii::libogc_sd_start());
    riftwii::wii::hold_sd_for_ios_piece(true);
    CHECK(!riftwii::wii::sd_shared_by_ios_piece());
    riftwii::wii::hold_sd_for_ios_piece(false);
}

// Writes through the piece only when asked for, and never longer than that turn.
void test_piece_writes_only_when_asked() {
    using namespace riftwii::wii;
    start_over();
    alignas(32) static u8 sector[512];
    hold_sd_for_ios_piece(true);
    share_sd_with_ios_piece(true);
    use_d2x_sd(true);
    CHECK(sd_interface()->startup());
    CHECK(!d2x_sd_write(5, 1, sector) && !sd_interface()->writeSectors(5, 1, sector) && ios.writes == 0);
    share_sd_with_ios_piece(true, true);
    CHECK((sd_interface()->features & FEATURE_MEDIUM_CANWRITE) != 0);
    CHECK(ios_piece_writes_in_doubt());
    CHECK(d2x_sd_write(5, 1, sector) && ios.writes == 1);
    sector[0] = 1;
    CHECK(sd_interface()->writeSectors(5, 1, sector) && ios.writes == 2);
    CHECK(!libogc_sd_start() && ios.libogc_startups == 0);
    share_sd_with_ios_piece(false, true);  // no sharing, no writes
    CHECK(!sd_interface()->writeSectors(5, 1, sector));
    share_sd_with_ios_piece(true);  // the next turn asks anew
    ios_piece_writes_went_well();
    CHECK(!d2x_sd_write(5, 1, sector) && (sd_interface()->features & FEATURE_MEDIUM_CANWRITE) == 0);
    CHECK(ios.writes == 2 && failed_ios_piece_writes() == 0 && !sd_kept_unwritten());
    d2x_sd_forget();
    hold_sd_for_ios_piece(false);
}

// libfat's cache writes whole stretches. Only what is different on the card goes to the
// piece, so nothing of other files, and nothing it would refuse for no reason.
void test_piece_gets_only_what_changed() {
    using namespace riftwii::wii;
    start_over();
    hold_sd_for_ios_piece(true);
    share_sd_with_ios_piece(true, true);
    use_d2x_sd(true);
    const DISC_INTERFACE* const card = sd_interface();
    CHECK(card->startup());
    for (std::size_t i = 0; i < ios.card.size(); ++i) ios.card[i] = static_cast<u8>(i / 512 * 7 + i);
    const u32 failed = failed_ios_piece_writes();
    using Written = std::vector<std::pair<u32, u32>>;
    for (const std::size_t off : {0u, 4u}) {  // through the bounce buffer either way
        alignas(32) static u8 room[150 * 512 + 32];
        u8* const data = room + off;
        std::copy_n(ios.card.begin() + 10 * 512, 150 * 512, data);
        ios.written.clear();
        CHECK(card->writeSectors(10, 150, data) && ios.written.empty());
        // The last byte of one, two next to each other across the bounce buffer's end, and the very last.
        for (const u32 sector : {1u, 40u, 63u, 64u, 149u}) data[sector * 512 + 511] ^= 0x55;
        ios.refused_sector = 10 + 20;  // unchanged, so it is not in the way
        CHECK(card->writeSectors(10, 150, data));
        CHECK((ios.written == Written{{11, 1}, {50, 1}, {73, 1}, {74, 1}, {159, 1}}));
        CHECK(std::memcmp(&ios.card[10 * 512], data, 150 * 512) == 0);
        for (u32 sector = 19; sector < 22; ++sector) data[sector * 512] ^= 0x33;
        ios.written.clear();
        ios.refused_sector = 0;
        CHECK(card->writeSectors(10, 150, data) && (ios.written == Written{{29, 3}}));
    }
    // What the write test wants refused is asked for as it is, and changes nothing.
    ios.written.clear();
    ios.refused_sector = 12;
    CHECK(ios_piece_refuses_write(12, 1, &ios.card[12 * 512]) && ios.asked_to_write.back() == Written::value_type(12, 1));
    CHECK(ios_piece_refuses_write(11, 2, &ios.card[11 * 512]) && ios.written.empty());
    alignas(32) u8 one[512] = {1};
    CHECK(card->writeSectors(14, 1, one) && (ios.written == Written{{14, 1}}));
    CHECK(failed_ios_piece_writes() == failed && !sd_kept_unwritten());
    ios_piece_writes_went_well();
    d2x_sd_forget();
    hold_sd_for_ios_piece(false);
    std::string error;
    CHECK(d2x_sd_open(error) && !d2x_sd_write(12, 1, one));  // d2x's own device does not count
    CHECK(failed_ios_piece_writes() == failed && !sd_kept_unwritten());
}

// The first write that did not surely go well is the last one, whatever was wrong with it.
// Nothing turns that back, so each of these has a run of the test for itself.
struct LastWrite {
    const char* what;
    void (*ask)(const DISC_INTERFACE* card, u8* data);
    u32 reach_ios = 1;  // of its own requests to write
};
void through_libfat(const DISC_INTERFACE* card, u8* data) { CHECK(!card->writeSectors(20, 1, data)); }
void as_it_is(const DISC_INTERFACE*, u8* data) { CHECK(!riftwii::wii::d2x_sd_write(20, 1, data)); }
void must_be_refused(const DISC_INTERFACE*, u8* data) { CHECK(!riftwii::wii::ios_piece_refuses_write(20, 1, data)); }
const LastWrite kLastWrites[] = {
    {"refused", [](const DISC_INTERFACE* card, u8* data) { ios.refused_sector = 20; through_libfat(card, data); }},
    {"refused, raw", [](const DISC_INTERFACE* card, u8* data) { ios.refused_sector = 20; as_it_is(card, data); }},
    {"failed", [](const DISC_INTERFACE* card, u8* data) { ios.write_answer = IOSRT_CARD_ERROR; through_libfat(card, data); }},
    {"no answer", [](const DISC_INTERFACE* card, u8* data) { ios.write_answer = -101; through_libfat(card, data); }},
    {"no answer, raw", [](const DISC_INTERFACE* card, u8* data) { ios.write_answer = -101; as_it_is(card, data); }},
    {"short", [](const DISC_INTERFACE* card, u8* data) { ios.write_answer = 1; through_libfat(card, data); }},
    {"half of a long one", [](const DISC_INTERFACE* card, u8* data) {
         ios.refused_sector = 20 + 70;
         CHECK(!card->writeSectors(20, 100, data));
     }, 2},
    {"half of a long one, raw", [](const DISC_INTERFACE*, u8* data) {
         ios.refused_sector = 20 + 70;
         CHECK(!riftwii::wii::d2x_sd_write(20, 100, data + 4));
     }, 2},
    {"what is there can't be read", [](const DISC_INTERFACE* card, u8* data) { ios.reads_fail = true; through_libfat(card, data); }, 0},
    {"no handle", [](const DISC_INTERFACE* card, u8* data) { riftwii::wii::d2x_sd_forget(); through_libfat(card, data); }, 0},
    {"no handle, raw", [](const DISC_INTERFACE* card, u8* data) { riftwii::wii::d2x_sd_forget(); as_it_is(card, data); }, 0},
    {"d2x has the card", [](const DISC_INTERFACE* card, u8* data) {
         riftwii::wii::hold_sd_for_d2x_fat(true);
         through_libfat(card, data);
         riftwii::wii::hold_sd_for_d2x_fat(false);
     }, 0},
    {"d2x has the card, raw", [](const DISC_INTERFACE* card, u8* data) {
         riftwii::wii::hold_sd_for_d2x_fat(true);
         as_it_is(card, data);
         riftwii::wii::hold_sd_for_d2x_fat(false);
     }, 0},
    {"not shared any more", [](const DISC_INTERFACE* card, u8* data) { riftwii::wii::share_sd_with_ios_piece(false); through_libfat(card, data); }, 0},
    {"only read again", [](const DISC_INTERFACE* card, u8* data) { riftwii::wii::share_sd_with_ios_piece(true); through_libfat(card, data); }, 0},
    {"only read again, raw", [](const DISC_INTERFACE* card, u8* data) { riftwii::wii::share_sd_with_ios_piece(true); as_it_is(card, data); }, 0},
    {"after a crash", [](const DISC_INTERFACE* card, u8* data) { riftwii::wii::stop_ios_piece_writes(); through_libfat(card, data); }, 0},
    {"done, not refused", must_be_refused},
    {"failed, not refused", [](const DISC_INTERFACE* card, u8* data) { ios.write_answer = IOSRT_CARD_ERROR; must_be_refused(card, data); }},
    {"no answer, not refused", [](const DISC_INTERFACE* card, u8* data) { ios.write_answer = -101; must_be_refused(card, data); }},
    {"no handle, not refused", [](const DISC_INTERFACE* card, u8* data) { riftwii::wii::d2x_sd_forget(); must_be_refused(card, data); }, 0},
    {"too long to be refused", [](const DISC_INTERFACE*, u8* data) { CHECK(!riftwii::wii::ios_piece_refuses_write(20, 65, data)); }, 0},
    {"only read again, not refused", [](const DISC_INTERFACE* card, u8* data) { riftwii::wii::share_sd_with_ios_piece(true); must_be_refused(card, data); }, 0},
};
void test_last_write(const LastWrite& last) {
    using namespace riftwii::wii;
    alignas(32) static u8 data[101 * 512];
    for (std::size_t i = 0; i < sizeof(data); ++i) data[i] = static_cast<u8>(i / 512 + 1);
    const DISC_INTERFACE* const own = sd_interface();
    hold_sd_for_ios_piece(true);
    share_sd_with_ios_piece(true, true);
    use_d2x_sd(true);
    const DISC_INTERFACE* const card = sd_interface();
    CHECK(card->startup() && card->writeSectors(5, 1, data) && d2x_sd_write(6, 1, data));
    CHECK(ios.asked_to_write.size() == 2 && !sd_kept_unwritten());
    last.ask(card, data);
    CHECK(ios.asked_to_write.size() == 2 + last.reach_ios);
    CHECK(sd_kept_unwritten() && ios_piece_writes_in_doubt() && failed_ios_piece_writes() == 1);
    // All is well again with the card, and nothing of what comes reaches IOS any more.
    ios.refused_sector = 0;
    ios.write_answer = 0;
    ios.reads_fail = false;
    ios_piece_writes_went_well();
    const auto nothing_goes = [&] {
        CHECK(!card->writeSectors(5, 1, data + 512) && !d2x_sd_write(5, 1, data + 512));
        CHECK(!ios_piece_refuses_write(5, 1, data + 512) && !own->writeSectors(5, 1, data + 512));
        const DISC_INTERFACE* const now = sd_interface();
        CHECK((now->features & FEATURE_MEDIUM_CANWRITE) == 0 || !now->startup());
        CHECK(!now->writeSectors(5, 1, data + 512));
    };
    nothing_goes();
    share_sd_with_ios_piece(true, true);
    std::string error;
    CHECK(d2x_sd_open(error));
    nothing_goes();
    CHECK(sd_interface()->readSectors(5, 1, data));
    d2x_sd_forget();
    hold_sd_for_ios_piece(false);
    nothing_goes();
    use_d2x_sd(true);
    CHECK(d2x_sd_open(error));
    nothing_goes();
    CHECK(ios.asked_to_write.size() == 2 + last.reach_ios && ios.libogc_writes == 0);
    CHECK(ios_piece_writes_in_doubt());
}

// Without writes let through, one that is asked for all the same is refused as before.
void test_reading_only_ends_nothing() {
    using namespace riftwii::wii;
    start_over();
    alignas(32) u8 sector[512] = {1};
    hold_sd_for_ios_piece(true);
    share_sd_with_ios_piece(true);
    use_d2x_sd(true);
    const DISC_INTERFACE* const card = sd_interface();
    CHECK(card->startup() && !card->writeSectors(5, 1, sector) && !d2x_sd_write(5, 1, sector));
    CHECK(!sd_kept_unwritten() && !ios_piece_writes_in_doubt() && ios.writes == 0);
    d2x_sd_forget();
    hold_sd_for_ios_piece(false);
    CHECK(sd_interface()->writeSectors(5, 1, sector) && ios.libogc_writes == 1);
}

// From the first write on until somebody has found that all went well.
void test_piece_writes_are_in_doubt() {
    using namespace riftwii::wii;
    start_over();
    ios_piece_writes_went_well();
    hold_sd_for_ios_piece(true);
    share_sd_with_ios_piece(true);
    CHECK(!ios_piece_writes_in_doubt());
    share_sd_with_ios_piece(true, true);
    CHECK(ios_piece_writes_in_doubt());
    share_sd_with_ios_piece(true);
    CHECK(ios_piece_writes_in_doubt());
    hold_sd_for_ios_piece(false);
    CHECK(ios_piece_writes_in_doubt() && !sd_kept_unwritten());
    ios_piece_writes_went_well();
    CHECK(!ios_piece_writes_in_doubt());
}

// One of libogc's driver that fails is remembered, but ends nothing by itself.
void test_failed_writes_are_remembered() {
    using namespace riftwii::wii;
    start_over();
    alignas(32) u8 sector[512] = {1};
    const DISC_INTERFACE* const own = sd_interface();
    CHECK(own->writeSectors(5, 1, sector) && !sd_interface_only_read()->writeSectors(5, 1, sector));
    CHECK(!sd_write_failed() && ios.libogc_writes == 1);
    first_failed_sd_write_ends_all(true);
    first_failed_sd_write_ends_all(false);
    ios.libogc_write_fails = true;
    CHECK(!own->writeSectors(5, 1, sector) && sd_write_failed());
    ios.libogc_write_fails = false;
    CHECK(own->writeSectors(5, 1, sector) && sd_write_failed() && !sd_kept_unwritten());
}

// The question at RiftWii's start (pieceagain.cpp): the failed write is the last one that the
// card gets; libfat would try it again when it unmounts.
void test_first_failure_ends_writes(bool made_up) {
    using namespace riftwii::wii;
    start_over();
    alignas(32) u8 sector[512] = {1};
    const DISC_INTERFACE* const own = sd_interface();
    first_failed_sd_write_ends_all(true);
    CHECK(own->writeSectors(5, 1, sector) && !sd_kept_unwritten() && ios.libogc_writes == 1);
    if (made_up) fail_next_sd_write();
    else ios.libogc_write_fails = true;
    const unsigned writes = made_up ? 1 : 2;
    CHECK(!own->writeSectors(5, 1, sector) && ios.libogc_writes == writes);
    CHECK(sd_write_failed() && sd_kept_unwritten());
    ios.libogc_write_fails = false;
    CHECK(!own->writeSectors(5, 1, sector) && !own->writeSectors(6, 1, sector));
    first_failed_sd_write_ends_all(false);
    CHECK(!own->writeSectors(5, 1, sector) && !sd_interface()->writeSectors(5, 1, sector));
    CHECK((sd_interface()->features & FEATURE_MEDIUM_CANWRITE) == 0);
    CHECK(own->readSectors(5, 1, sector) && ios.libogc_writes == writes);
}

// Not all went well: nothing is written any more, by no driver, mounted before or after.
void test_card_is_kept_unwritten() {
    using namespace riftwii::wii;
    start_over();
    alignas(32) u8 sector[512] = {1};
    const DISC_INTERFACE* const own = sd_interface();
    CHECK(own->writeSectors(5, 1, sector) && ios.libogc_writes == 1);
    keep_sd_unwritten();
    ios_piece_writes_went_well();  // too late
    CHECK(sd_kept_unwritten() && ios_piece_writes_in_doubt());
    leave_sd_alone(true);
    leave_sd_alone(false);  // that lifts only its own
    CHECK(!own->writeSectors(5, 1, sector));
    CHECK((sd_interface()->features & FEATURE_MEDIUM_CANWRITE) == 0 && sd_interface()->startup());
    CHECK(sd_interface()->readSectors(5, 1, sector) && !sd_interface()->writeSectors(5, 1, sector));
    use_d2x_sd(true);
    CHECK((sd_interface()->features & FEATURE_MEDIUM_CANWRITE) == 0 && sd_interface()->startup());
    CHECK(sd_interface()->readSectors(5, 1, sector) && !sd_interface()->writeSectors(5, 1, sector));
    CHECK(!d2x_sd_write(5, 1, sector));
    hold_sd_for_ios_piece(true);
    share_sd_with_ios_piece(true, true);
    CHECK((sd_interface()->features & FEATURE_MEDIUM_CANWRITE) == 0 && !d2x_sd_write(5, 1, sector));
    hold_sd_for_ios_piece(false);
    CHECK(ios.libogc_writes == 1 && ios.writes == 0);
}

// A card that Home leaves alone gets no write either, but only as long as that lasts.
void test_left_alone_ends() {
    using namespace riftwii::wii;
    start_over();
    alignas(32) u8 sector[512] = {1};
    const DISC_INTERFACE* const own = sd_interface();
    const unsigned before = ios.libogc_writes;
    leave_sd_alone(true);
    CHECK(!own->writeSectors(5, 1, sector) && sd_interface()->readSectors(5, 1, sector));
    CHECK((sd_interface()->features & FEATURE_MEDIUM_CANWRITE) == 0 && !sd_interface()->writeSectors(5, 1, sector));
    CHECK(!d2x_sd_write(5, 1, sector) && ios.libogc_writes == before && ios.writes == 0);
    CHECK(!sd_kept_unwritten() && !ios_piece_writes_in_doubt());
    leave_sd_alone(false);
    CHECK(sd_interface() == own && own->writeSectors(5, 1, sector) && ios.libogc_writes == before + 1);
}

// After a crash the interface libfat already has fails them too.
void test_a_crash_ends_the_piece_writes() {
    using namespace riftwii::wii;
    start_over();
    alignas(32) static u8 sector[512];
    hold_sd_for_ios_piece(true);
    share_sd_with_ios_piece(true, true);
    use_d2x_sd(true);
    const DISC_INTERFACE* const mounted = sd_interface();
    sector[0] = 1;  // as the card does not have it
    CHECK(mounted->startup() && mounted->writeSectors(5, 1, sector) && ios.writes == 1);
    stop_ios_piece_writes();
    sector[0] = 2;
    CHECK(!mounted->writeSectors(5, 1, sector) && !d2x_sd_write(5, 1, sector));
    CHECK(mounted->readSectors(5, 1, sector));
    share_sd_with_ios_piece(true, true);  // another thread goes on with the write test
    CHECK(!d2x_sd_write(5, 1, sector) && (sd_interface()->features & FEATURE_MEDIUM_CANWRITE) == 0);
    CHECK(ios.writes == 1);
}

void test_wait_for_the_device_after_reload() {
    start_over();
    riftwii::wii::use_d2x_sd(true);
    ios.opens_before_ready = 3;
    ios.open_ms = 5;
    std::string error;
    int waited_ms = -1;
    CHECK(riftwii::wii::d2x_sd_open_waiting(error, 2000, waited_ms));
    CHECK(ios.opens == 4 && ios.inits == 1);
    CHECK(ios.sleeps == 3);
    CHECK(waited_ms == 4 * 5 + 3 * 10);
    CHECK(ios.is_live(riftwii::wii::d2x_sd_fd()));
    CHECK(riftwii::wii::d2x_sd_last_error().empty());
    CHECK(ios.lock_depth == 0 && ios.deepest_lock >= 1);  // each try under the card's lock
    // Already open: no new open, no wait.
    CHECK(riftwii::wii::d2x_sd_open_waiting(error, 2000, waited_ms));
    CHECK(ios.opens == 4 && waited_ms == 0);
}

// A device that never appears stops at the limit, with IOS's answer kept.
void test_wait_gives_up_at_the_limit() {
    start_over();
    riftwii::wii::use_d2x_sd(true);
    ios.has_sdhc = false;
    ios.open_ms = 10;
    std::string error;
    int waited_ms = -1;
    // Tries end at 10, 30 and 50 ms; the third reaches the limit.
    CHECK(!riftwii::wii::d2x_sd_open_waiting(error, 50, waited_ms));
    CHECK(ios.opens == 3 && ios.sleeps == 2);
    CHECK(waited_ms == 50);
    CHECK(error.find("cannot open d2x's SD device /dev/sdio/sdhc (-6)") != std::string::npos);
    CHECK(riftwii::wii::d2x_sd_fd() == -1);
}

// The limit passes during a pause: no try starts after it.
void test_wait_starts_no_try_after_the_limit() {
    start_over();
    riftwii::wii::use_d2x_sd(true);
    ios.has_sdhc = false;
    ios.open_ms = 10;
    std::string error;
    int waited_ms = -1;
    // The first try ends at 10 ms, the pause at 20 ms, past the 15 ms limit.
    CHECK(!riftwii::wii::d2x_sd_open_waiting(error, 15, waited_ms));
    CHECK(ios.opens == 1 && ios.sleeps == 1);
    CHECK(waited_ms == 20);
    CHECK(error.find("(-6)") != std::string::npos);
}

// The limit passes while another thread holds the card's lock: the retry
// that then gets the lock starts no open. The first try always runs.
void test_wait_starts_no_try_after_a_slow_lock() {
    start_over();
    riftwii::wii::use_d2x_sd(true);
    ios.has_sdhc = false;
    ios.open_ms = 5;
    ios.lock_ms = 10;
    std::string error;
    int waited_ms = -1;
    // Lock 10 ms, open to 15, pause to 25 (inside the 30 ms limit), then the
    // lock is held until 35: past the limit, so no second open.
    CHECK(!riftwii::wii::d2x_sd_open_waiting(error, 30, waited_ms));
    CHECK(ios.opens == 1 && ios.sleeps == 1);
    CHECK(waited_ms == 35);
    CHECK(error.find("(-6)") != std::string::npos);
    CHECK(ios.lock_depth == 0);  // the lock is let go on the way out

    // The limit passes during the pause: no wait for the lock at all.
    start_over();
    riftwii::wii::use_d2x_sd(true);
    ios.has_sdhc = false;
    ios.open_ms = 5;
    ios.lock_ms = 100;
    // Lock to 100, open to 105, pause to 115: past the 110 ms limit.
    CHECK(!riftwii::wii::d2x_sd_open_waiting(error, 110, waited_ms));
    CHECK(ios.opens == 1 && ios.sleeps == 1);
    CHECK(waited_ms == 115);

    // Past the limit, but the thread that held the lock opened the device
    // meanwhile: it is used, with no open of the wait's own.
    start_over();
    riftwii::wii::use_d2x_sd(true);
    ios.opens_before_ready = 1;
    ios.lock_ms = 10;
    ios.other_thread_opens_at_lock = ios.locks + 2;
    // Lock to 10 (first open: -6), pause to 20, lock to 30: past 25.
    CHECK(riftwii::wii::d2x_sd_open_waiting(error, 25, waited_ms));
    CHECK(ios.opens == 2);  // the wait's first try and the other thread's
    CHECK(ios.is_live(riftwii::wii::d2x_sd_fd()));
    CHECK(waited_ms == 30);

    // A limit already past before the first try still gets that one try.
    start_over();
    riftwii::wii::use_d2x_sd(true);
    ios.has_sdhc = false;
    ios.lock_ms = 10;
    CHECK(!riftwii::wii::d2x_sd_open_waiting(error, 5, waited_ms));
    CHECK(ios.opens == 1 && ios.sleeps == 0);
}

// Any other answer is not "not there yet": no second try.
void test_wait_does_not_retry_other_failures() {
    start_over();
    riftwii::wii::use_d2x_sd(true);
    ios.has_sdhc = false;
    ios.missing_answer = -1;
    std::string error;
    int waited_ms = -1;
    CHECK(!riftwii::wii::d2x_sd_open_waiting(error, 2000, waited_ms));
    CHECK(ios.opens == 1);

    start_over();
    riftwii::wii::use_d2x_sd(true);
    ios.init_result = -4;
    CHECK(!riftwii::wii::d2x_sd_open_waiting(error, 2000, waited_ms));
    CHECK(ios.opens == 1 && ios.inits == 1 && ios.closes == 1);
    CHECK(error.find("could not start the card (-4)") != std::string::npos);
}

}  // namespace

u64 gettime() { return ios.clock_ms; }
u64 ticks_to_millisecs(u64 ticks) { return ticks; }

// Stands in for the C library's usleep for d2xsd.cpp: a pause moves the
// test's clock instead of waiting.
int usleep(useconds_t microseconds) {
    ++ios.sleeps;
    ios.clock_ms += microseconds / 1000;
    return 0;
}
const DISC_INTERFACE __io_wiisd = {
    DEVICE_TYPE_WII_SD, FEATURE_MEDIUM_CANREAD | FEATURE_MEDIUM_CANWRITE | FEATURE_WII_SD,
    libogc_startup,     libogc_none,
    libogc_read,        libogc_write,
    libogc_none,        libogc_none,
};

s32 IOS_Open(const char* path, u32 mode) {
    CHECK(std::string(path) == "/dev/sdio/sdhc" && mode == 1);
    CHECK(ios.live_fd == -1);  // one handle at a time
    ++ios.opens;
    ios.clock_ms += ios.open_ms;
    if (!ios.has_sdhc) return ios.missing_answer;
    if (ios.opens <= ios.opens_before_ready) return kIpcNotFound;
    // Numbers start over in each IOS, so the new handle may well have the
    // old one's number.
    ios.live_fd = 17;
    ios.live_generation = ios.generation;
    return ios.live_fd;
}

s32 IOS_Close(s32 fd) {
    if (!ios.is_live(fd)) {
        ++ios.dead_handle_calls;
        return kIpcNotFound;
    }
    ++ios.closes;
    ios.live_fd = -1;
    return 0;
}

s32 IOS_Ioctlv(s32 fd, s32 command, u32, u32, ioctlv* vectors) {
    if (!ios.is_live(fd)) {
        ++ios.dead_handle_calls;
        return kIpcNotFound;
    }
    if (command == kInit) {
        ++ios.inits;
        return ios.init_result;
    }
    if (command != kRead && command != kWrite) return 0;
    u32 sector, count;
    std::memcpy(&sector, vectors[0].data, 4);
    std::memcpy(&count, vectors[1].data, 4);
    CHECK(vectors[2].len == count * 512 && (sector + count) * std::size_t{512} <= ios.card.size());
    u8* const at = &ios.card[sector * std::size_t{512}];
    if (command == kRead) {
        ++ios.reads;
        if (ios.reads_fail) return -5;
        std::memcpy(vectors[2].data, at, count * 512);
        return 0;
    }
    ++ios.writes;
    ios.asked_to_write.emplace_back(sector, count);
    if (ios.write_answer != 0) return ios.write_answer;
    if (ios.refused_sector != 0 && ios.refused_sector >= sector && ios.refused_sector < sector + count) return IOSRT_READ_ONLY;
    ios.written.emplace_back(sector, count);
    std::memcpy(at, vectors[2].data, count * 512);
    return 0;
}

s32 LWP_MutexInit(mutex_t* mutex, bool) {
    *mutex = 1;
    return 0;
}

s32 LWP_MutexLock(mutex_t) {
    ios.clock_ms += ios.lock_ms;
    ++ios.locks;
    if (ios.locks == ios.other_thread_opens_at_lock) {
        std::string ignored;
        riftwii::wii::d2x_sd_open(ignored);
    }
    ++ios.lock_depth;
    if (ios.lock_depth > ios.deepest_lock) ios.deepest_lock = ios.lock_depth;
    return 0;
}

s32 LWP_MutexUnlock(mutex_t) {
    --ios.lock_depth;
    return 0;
}

int main(int argc, char** argv) {
    // With a number: one of those that end all writes for good.
    constexpr int kLast = sizeof(kLastWrites) / sizeof(kLastWrites[0]);
    // CMakeLists.txt runs each number up to that one: a new entry needs a new number there.
    static_assert(kLast + 3 == RIFTWII_D2XSD_LAST_WRITE, "CMakeLists.txt: d2xsd_last_write");
    if (argc == 2) {
        const int which = std::atoi(argv[1]);
        if (which < 0 || which > kLast + 3) return 2;
        start_over();
        if (which == kLast) test_a_crash_ends_the_piece_writes();
        else if (which == kLast + 1) test_card_is_kept_unwritten();
        else if (which > kLast + 1) test_first_failure_ends_writes(which == kLast + 3);
        else test_last_write(kLastWrites[which]);
        std::cout << (which < kLast ? kLastWrites[which].what : "crash, kept or first failure") << (failures == 0 ? ": ok\n" : ": FAILED\n");
        return failures == 0 ? 0 : 1;
    }
    test_reload_between_opens_opens_again();
    test_reload_drops_the_driver_choice();
    test_failed_start_after_reload_is_reported_and_retried();
    test_missing_device_after_reload();
    test_forget_without_a_handle();
    test_held_card_refuses_until_the_reload();
    test_piece_hold_is_its_own();
    test_piece_shares_the_card();
    test_piece_writes_only_when_asked();
    test_piece_gets_only_what_changed();
    test_piece_writes_are_in_doubt();
    test_failed_writes_are_remembered();
    test_wait_for_the_device_after_reload();
    test_wait_gives_up_at_the_limit();
    test_wait_starts_no_try_after_the_limit();
    test_wait_starts_no_try_after_a_slow_lock();
    test_wait_does_not_retry_other_failures();
    test_reading_only_ends_nothing();
    test_left_alone_ends();
    CHECK(!riftwii::wii::sd_kept_unwritten());
    if (failures == 0) std::cout << "d2x SD handle is opened and started again after every IOS reload\n";
    return failures == 0 ? 0 : 1;
}
