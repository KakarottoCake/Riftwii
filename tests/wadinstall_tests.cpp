// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Production folder scan and installer, with synthetic WADs and a raw USB
// view. Every key and content byte is made up here.
#include "wadfolder.hpp"
#include "loadersettings.hpp"
#include "wadinstall.hpp"
#include "dlcinstall.hpp"
#include "riftwii/dlcfiles.hpp"
#include "sharednandfind.hpp"
#include "usbcatalog.hpp"
#include "riftwii/settingsfile.hpp"
#include "wadbuild.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>

namespace fs = std::filesystem;
using namespace riftwii;
using namespace riftwii::wii;

namespace {
int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)
constexpr std::uint64_t kTitle = 0x0001000157413445ull;
const std::uint8_t kCommonKey[16] = {1, 2, 3};
const std::uint8_t kTitleKey[16] = {4, 5, 6};
std::map<std::string, std::vector<std::uint8_t>> usb_files;
// When each file was last written, as its folder gives it. The SD card's
// change with every write(); the USB drive's are all this one.
std::map<std::string, std::uint16_t> card_times;
std::uint16_t next_card_time = 1;
std::uint64_t usb_modified = 5;
// A card RiftWii's own reader can't list (FAT16): libfat lists it.
bool card_reader_fails = false;
// Why the USB drive's folders can't be listed; empty: they can.
std::string usb_folder_error;
// USB Loader GX's channel folder, as GXGlobal.cfg's NandEmuChanPath gives it.
std::string channel_nand_folder = "sd:/nands/01";
unsigned usb_banner_reads = 0;
unsigned key_reads = 0;
std::array<int, 3> key_choices = {1, -1, -1};
std::vector<WadKeySource> key_sources;
bool fail_commit = false;
LoaderSettings settings;
#ifdef RIFTWII_TEST_WRAP_RENAME
int writes_before_failure = -1;  // only the rename-wrapped builds count writes
#endif

std::vector<std::uint8_t> make_wad(std::uint8_t seed, bool shared = false) {
    std::vector<std::uint8_t> banner(0x700);
    std::memcpy(banner.data() + 0x40, "IMET", 4);
    // English name, UTF-16BE at IMET + 0x1C + 84.
    const std::string name = "Test Game";
    for (std::size_t index = 0; index < name.size(); ++index) banner[0x40 + 0x1C + 84 + index * 2 + 1] = name[index];
    const std::vector<std::uint8_t> program(0x123, static_cast<std::uint8_t>(seed + 1));
    const std::vector<std::uint8_t> extra(0x123, static_cast<std::uint8_t>(seed + 2));
    return make_wad_file(kTitle, kCommonKey, kTitleKey, 0x3031, {},
                         {{0x10, 0, banner}, {0x11, 1, program}, {0x12, 2, extra, shared}});
}

void write(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    CHECK(file.good());
    card_times[path] = next_card_time++;
}

std::vector<std::uint8_t> read(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

const std::string title = "sd:/nands/01/title/00010001/57413445";

void test_installer_rollback() {
    auto good = make_wad(20, true);
    write("sd:/wiiware/game.wad", good);
    std::string code, error;
    CHECK(install_wad("sd:/wiiware/game.wad", "sd:/nands/01", {}, code, error));
    const auto original_tmd = read(title + "/content/title.tmd");
    const auto original_program = read(title + "/content/00000011.app");
    const auto original_map = read("sd:/nands/01/shared1/content.map");
    const auto original_ticket = read("sd:/nands/01/ticket/00010001/57413445.tik");
    const auto original_uid = read("sd:/nands/01/sys/uid.sys");
    write(title + "/data/save.dat", {7, 8, 9});

    auto changed = make_wad(90, true);
    // Break a later content, after earlier files have been staged.
    changed[changed.size() - 64] ^= 1;
    write("sd:/wiiware/game.wad", changed);
    CHECK(!install_wad("sd:/wiiware/game.wad", "sd:/nands/01", {}, code, error));
    CHECK(read(title + "/content/title.tmd") == original_tmd);
    CHECK(read(title + "/content/00000011.app") == original_program);
    CHECK(read("sd:/nands/01/shared1/content.map") == original_map);
    CHECK(read("sd:/nands/01/ticket/00010001/57413445.tik") == original_ticket);
    CHECK(read(title + "/data/save.dat") == std::vector<std::uint8_t>({7, 8, 9}));
    CHECK(!fs::exists(title + "/.riftwii-stage"));
    CHECK(!install_wad("sd:/wiiware/game.wad", "sd:/nands/broken", {}, code, error));
    CHECK(!fs::exists("sd:/nands/broken/title/00010001/57413445"));

    write("sd:/wiiware/game.wad", make_wad(90, true));
    fail_commit = true;
#ifdef RIFTWII_TEST_WRAP_RENAME
    CHECK(!install_wad("sd:/wiiware/game.wad", "sd:/nands/01", {}, code, error));
    CHECK(read(title + "/content/title.tmd") == original_tmd);
    CHECK(read("sd:/nands/01/shared1/content.map") == original_map);
    CHECK(read("sd:/nands/01/ticket/00010001/57413445.tik") == original_ticket);
    CHECK(read("sd:/nands/01/sys/uid.sys") == original_uid);
    CHECK(!fs::exists("sd:/nands/01/shared1/00000001.app"));
    fail_commit = false;
    writes_before_failure = 1;
    CHECK(!install_wad("sd:/wiiware/game.wad", "sd:/nands/01", {}, code, error));
    CHECK(read(title + "/content/title.tmd") == original_tmd);
    CHECK(read(title + "/content/00000011.app") == original_program);
    CHECK(!fs::exists(title + "/.riftwii-stage"));
    writes_before_failure = -1;
#endif
    fail_commit = false;
    CHECK(install_wad("sd:/wiiware/game.wad", "sd:/nands/01", {}, code, error));
    CHECK(read(title + "/content/00000011.app") != original_program);
    CHECK(read(title + "/data/save.dat") == std::vector<std::uint8_t>({7, 8, 9}));
    CHECK(!install_wad("sd:/wiiware/game.wad", "sd:/../escape", {}, code, error));
    CHECK(!install_wad("sd:/wiiware/game.wad", "sd:/nands/01", {}, code, error, kTitle + 1));
}

void test_verified_installer_sources() {
    fs::remove_all("sd:");
    write("sd:/wiiware/game.wad", make_wad(20));
    std::string code, error;
    key_choices = {0, 1, 1};
    key_sources.clear();
    CHECK(install_wad("sd:/wiiware/game.wad", "sd:/nands/01", {}, code, error));
    CHECK(key_sources == std::vector<WadKeySource>({WadKeySource::Otp, WadKeySource::Ios}));
    const auto original_program = read(title + "/content/00000011.app");
    write(title + "/data/save.dat", {3, 2, 1});

    // A wrong key from every available source fails before staging an update.
    key_choices = {0, -1, 0};
    key_sources.clear();
    write("sd:/wiiware/game.wad", make_wad(90));
    CHECK(!install_wad("sd:/wiiware/game.wad", "sd:/nands/01", {}, code, error));
    CHECK(key_sources.size() == 3);
    CHECK(read(title + "/content/00000011.app") == original_program);
    CHECK(read(title + "/data/save.dat") == std::vector<std::uint8_t>({3, 2, 1}));
    CHECK(!fs::exists(title + "/.riftwii-stage"));

    key_choices = {-1, -1, 1};
    key_sources.clear();
    std::vector<NandChannel> channels;
    CHECK(list_wad_channels(false, channels) == 0);
    CHECK(channels.size() == 1);
    CHECK(key_sources.size() == 3);
    key_sources.clear();
    if (!channels.empty()) CHECK(prepare_wad_channel(channels[0], {}, error));
    CHECK(key_sources.size() == 3);  // first Play checks again, even after a cached scan
    CHECK(read(title + "/content/00000011.app") != original_program);
    key_choices = {1, -1, -1};
}

void test_drop_play_and_cache() {
    fs::remove_all("sd:");
    write("sd:/wiiware/nested/game.WAD", make_wad(20));
    write("sd:/wiiware/nested/deeper/ignored.wad", make_wad(30));
    write("sd:/wiiware/._ignored.wad", make_wad(30));
    std::vector<NandChannel> channels;
    list_wad_channels(false, channels);
    CHECK(channels.size() == 1);
    if (channels.empty()) return;
    CHECK(channels[0].names[kBnrEnglish] == "Test Game");
    CHECK(!channels[0].wad_banner_cache.empty());
    const unsigned keys_after_scan = key_reads;
    channels.clear();
    list_wad_channels(false, channels);
    CHECK(key_reads == keys_after_scan);  // the banner was read from its small cache
    unsigned progress_calls = 0;
    std::string error;
    CHECK(prepare_wad_channel(channels[0], [&](double) { ++progress_calls; }, error));
    CHECK(progress_calls != 0);
    CHECK(wad_managed_title("sd:/nands/01", kTitle));
    write(title + "/data/save.dat", {1, 3, 5});
    progress_calls = 0;
    CHECK(prepare_wad_channel(channels[0], [&](double) { ++progress_calls; }, error));
    CHECK(progress_calls == 0);
    write("sd:/wiiware/nested/game.WAD", make_wad(60));
    CHECK(prepare_wad_channel(channels[0], [&](double) { ++progress_calls; }, error));
    CHECK(progress_calls != 0);
    CHECK(read(title + "/data/save.dat") == std::vector<std::uint8_t>({1, 3, 5}));
    fs::remove("sd:/wiiware/nested/game.WAD");
    channels.clear();
    list_wad_channels(false, channels);
    CHECK(channels.empty());
    CHECK(fs::exists(title + "/data/save.dat"));
    write("sd:/wiiware/broken.wad", {1, 2, 3});
    CHECK(list_wad_channels(false, channels) == 1);
    CHECK(channels.empty());
}

void test_stale_cache_is_replaced() {
    // A WAD replaced since its banner was cached: the next scan reads the
    // banner again and caches it over the old entry, so later scans don't.
    // libfat refuses a rename onto a taken name, which kept the stale entry
    // for good; the rename wrapper below refuses it the same way.
    fs::remove_all("sd:");
    write("sd:/wiiware/game.wad", make_wad(20));
    std::vector<NandChannel> channels;
    list_wad_channels(false, channels);
    CHECK(channels.size() == 1);
    write("sd:/wiiware/game.wad", make_wad(60));
    const unsigned keys_before = key_reads;
    channels.clear();
    list_wad_channels(false, channels);
    CHECK(key_reads == keys_before + 1);  // the replaced WAD's banner, read once
    const unsigned keys_after = key_reads;
    channels.clear();
    list_wad_channels(false, channels);
    CHECK(channels.size() == 1);
    CHECK(key_reads == keys_after);  // and cached again
}

// A look that has Home's channels opens only the WADs whose size or date
// changed. What it did not open is shown by filling the file with nonsense
// behind its back.
void test_unchanged_wads_are_not_opened() {
    for (const bool usb : {false, true}) {
        fs::remove_all("sd:");
        usb_files.clear();
        const std::string path = std::string(usb ? "usb" : "sd") + ":/wiiware/game.wad";
        const auto put = [&](const std::vector<std::uint8_t>& bytes, bool noticed) {
            const std::uint16_t before = card_times[path];
            if (usb) usb_files[path] = bytes;
            else write(path, bytes);
            if (usb && noticed) ++usb_modified;
            if (!usb && !noticed) card_times[path] = before;
        };
        const std::vector<std::uint8_t> wad = make_wad(20);
        put(wad, true);
        std::vector<NandChannel> home;
        list_wad_channels(usb, home);
        CHECK(home.size() == 1);
        if (home.empty()) return;
        CHECK(home[0].wad_size == wad.size() && home[0].wad_modified != 0);
        // As from the saved list, which has a name and no banner names.
        home[0].from_saved_list = true;
        home[0].listed_name = "Kept";
        home[0].emu_nand = "sd:/nands/01";
        ChannelLook look;
        look.known = &home;

        put(std::vector<std::uint8_t>(wad.size(), 0x77), false);
        channel_nand_folder = "sd:/nands/gx";
        std::vector<NandChannel> channels;
        CHECK(list_wad_channels(usb, channels, look) == 0);
        CHECK(channels.size() == 1 && channels[0].listed_name == "Kept" && channels[0].from_saved_list);
        // The folder it is prepared in is this look's.
        CHECK(channels.size() == 1 && channels[0].emu_nand == "sd:/nands/gx");
        channel_nand_folder = "sd:/nands/01";

        // The same file with another date: opened, and found to be no WAD.
        put(std::vector<std::uint8_t>(wad.size(), 0x77), true);
        channels.clear();
        CHECK(list_wad_channels(usb, channels, look) == 1);
        CHECK(channels.empty());
        // Another size.
        put(make_wad(60), true);
        list_wad_channels(usb, channels, look);
        CHECK(channels.size() == 1 && !channels[0].from_saved_list && channels[0].names[kBnrEnglish] == "Test Game");

        // Gone: not listed, though Home still has it.
        if (usb) usb_files.clear();
        else fs::remove(path);
        channels.clear();
        list_wad_channels(usb, channels, look);
        CHECK(channels.empty());
        CHECK(home.size() == 1);

        // A look that is stopped gives nothing.
        put(wad, true);
        look.stop = [] { return true; };
        CHECK(list_wad_channels(usb, channels, look) == 0);
        CHECK(channels.empty());
    }
    usb_files.clear();
    // A second WAD of the same game, and one of a game the Wii has: neither
    // is on Home, and neither is opened again once it is known.
    const std::vector<std::uint8_t> wad = make_wad(20);
    write("sd:/wiiware/a.wad", wad);
    write("sd:/wiiware/b.wad", wad);
    std::vector<NandChannel> shown, hidden;
    list_wad_channels(false, shown, ChannelLook{}, &hidden);
    CHECK(shown.size() == 1 && shown[0].wad_path == "sd:/wiiware/a.wad");
    CHECK(hidden.size() == 1 && hidden[0].wad_path == "sd:/wiiware/b.wad");
    std::vector<NandChannel> both = shown;
    both.insert(both.end(), hidden.begin(), hidden.end());
    ChannelLook known_both;
    known_both.known = &both;
    const std::uint16_t time_b = card_times["sd:/wiiware/b.wad"];
    write("sd:/wiiware/b.wad", std::vector<std::uint8_t>(wad.size(), 0x77));
    card_times["sd:/wiiware/b.wad"] = time_b;
    shown.clear();
    hidden.clear();
    CHECK(list_wad_channels(false, shown, known_both, &hidden) == 0);
    CHECK(shown.size() == 1 && hidden.size() == 1);
    // The one on Home goes: the other takes its place.
    fs::remove("sd:/wiiware/a.wad");
    shown.clear();
    hidden.clear();
    list_wad_channels(false, shown, known_both, &hidden);
    CHECK(shown.size() == 1 && shown[0].wad_path == "sd:/wiiware/b.wad" && hidden.empty());
    fs::remove_all("sd:/wiiware");
    // A folder that isn't there holds nothing. One that can't be read may.
    bool unread = false;
    ChannelLook asked;
    asked.unread = &unread;
    usb_folder_error = "no such directory 'wiiware' in '/wiiware'";
    list_wad_channels(true, shown, asked);
    CHECK(!unread);
    usb_folder_error = "'wiiware' is not a directory in '/wiiware'";
    list_wad_channels(true, shown, asked);
    CHECK(!unread);
    usb_folder_error = "NTFS root directory record is not a directory";
    list_wad_channels(true, shown, asked);
    CHECK(unread);
    unread = false;
    usb_folder_error = "read error in the directory";
    list_wad_channels(true, shown, asked);
    CHECK(unread);
    usb_folder_error.clear();
    // A card only libfat can list has no dates to go by: its WADs are opened.
    card_reader_fails = true;
    write("sd:/wiiware/game.wad", make_wad(20));
    std::vector<NandChannel> home;
    list_wad_channels(false, home);
    CHECK(home.size() == 1 && home[0].wad_modified == 0);
    ChannelLook look;
    look.known = &home;
    write("sd:/wiiware/game.wad", {1, 2, 3});
    std::vector<NandChannel> channels;
    CHECK(list_wad_channels(false, channels, look) == 1);
    card_reader_fails = false;

    // One WAD opened from the saved list.
    write("sd:/wiiware/game.wad", make_wad(20));
    channels.clear();
    read_wad_channel("sd:/wiiware/game.wad", channels);
    CHECK(channels.size() == 1 && channels[0].title_id == kTitle && channels[0].wad_path == "sd:/wiiware/game.wad");
    channels.clear();
    read_wad_channel("sd:/wiiware/gone.wad", channels);
    CHECK(channels.empty());
}

void test_channel_nand_on_usb() {
    // A tester's USB Loader GX keeps its channels in usb1:/nands/01: a WAD
    // can only be prepared on the SD card, so it goes to sd:/nands/01.
    usb_files["usb:/wiiware/game.wad"] = make_wad(20);
    channel_nand_folder = "usb1:/nands/01";
    std::vector<NandChannel> channels;
    list_wad_channels(true, channels);
    CHECK(channels.size() == 1 && channels[0].emu_nand == "sd:/nands/01");
    // One on the SD card is used as it is.
    channel_nand_folder = "sd:/nands/gx";
    channels.clear();
    list_wad_channels(true, channels);
    CHECK(channels.size() == 1 && channels[0].emu_nand == "sd:/nands/gx");
    channel_nand_folder = "sd:/nands/01";
    usb_files.clear();
    // The same rule for Settings > Install WAD files (wad_nand_folder),
    // and sd:/nands/01 when the configured folder can't be used.
    SharedNandLookup nand;
    nand.usable = true;
    nand.folder = "usb1:/nands/01";
    CHECK(wad_nand_folder(nand) == "sd:/nands/01");
    nand.folder = "sd:/nands/gx";
    CHECK(wad_nand_folder(nand) == "sd:/nands/gx");
    nand.usable = false;
    CHECK(wad_nand_folder(nand) == "sd:/nands/01");
}

void test_usb_partitions_and_merge() {
    usb_files["usb:/wiiware/game.wad"] = make_wad(20);
    usb_files["usb2:/wiiware/nested/game.wad"] = make_wad(30);
    usb_files["usb2:/wiiware/nested/deeper/ignored.wad"] = make_wad(40);
    std::vector<NandChannel> channels;
    list_wad_channels(true, channels);
    CHECK(channels.size() == 1);
    CHECK(channels[0].wad_path == "usb:/wiiware/game.wad");
    const unsigned banner_reads = usb_banner_reads;
    channels.clear();
    list_wad_channels(true, channels);
    CHECK(usb_banner_reads == banner_reads);
    std::string error;
    CHECK(prepare_wad_channel(channels[0], {}, error));
    NandChannel installed = channels[0];
    installed.wad_path.clear();
    installed.emu_nand.clear();
    std::vector<NandChannel> real = {installed};
    merge_wad_channels(real, channels);
    CHECK(real.size() == 1 && real[0].wad_path.empty());
    installed.emu_nand = "sd:/nands/old";
    real = {installed};
    // A WAD whose folder was chosen before the USB drive was read keeps the
    // installed copy's folder, with its save, rather than looking again.
    for (auto& channel : channels) channel.emu_nand_recheck = true;
    merge_wad_channels(real, channels);
    CHECK(real.size() == 1 && real[0].emu_nand == "sd:/nands/old" && !real[0].wad_path.empty());
    CHECK(!real[0].emu_nand_recheck && real[0].emu_nand_installed);
    // Known at the next look, it goes where the settings say until the
    // merge finds the installed copy again.
    ChannelLook known;
    known.known = &real;
    std::vector<NandChannel> again;
    list_wad_channels(true, again, known);
    CHECK(again.size() == 1 && again[0].emu_nand == "sd:/nands/01" && !again[0].emu_nand_installed);
    // An installed copy in an emulated NAND on the USB drive (USB Loader
    // GX's channel folder there): the WAD stays prepared on the SD card.
    channels.clear();
    list_wad_channels(true, channels);  // the merges above moved them out
    const std::string wad_folder = channels[0].emu_nand;
    CHECK(wad_folder.compare(0, 4, "sd:/") == 0);
    installed.emu_nand = "usb1:/nands/01";
    real = {installed};
    merge_wad_channels(real, channels);
    CHECK(real.size() == 1 && real[0].emu_nand == wad_folder && !real[0].wad_path.empty());
}

void test_game_folders() {
    // A tester keeps every game under sd:/roms: WADs in a Game folder are
    // found as those in wiiware are, one level of subfolders down.
    fs::remove_all("sd:");
    settings.parse("game_folders = sd:/roms/wii - wiiware; usb2:/roms\n");
    write("sd:/roms/wii - wiiware/game.wad", make_wad(20));
    std::vector<NandChannel> channels;
    CHECK(list_wad_channels(false, channels) == 0);
    CHECK(channels.size() == 1 && channels[0].wad_path == "sd:/roms/wii - wiiware/game.wad");
    // A Game folder that wiiware's own scan reaches too (wiiware itself, in
    // another case, or a folder inside it) reads each WAD once: one broken
    // WAD counts once.
    fs::remove_all("sd:");
    settings.parse("game_folders = /WiiWare; sd:/wiiware/nested\n");
    write("sd:/wiiware/nested/broken.wad", {1, 2, 3});
    channels.clear();
    CHECK(list_wad_channels(false, channels) == 1);
    CHECK(channels.empty());
    // On USB, a Game folder named for one partition is read on that one.
    usb_files.clear();
    usb_files["usb:/roms/other.wad"] = make_wad(30);
    settings.parse("game_folders = usb2:/roms\n");
    channels.clear();
    list_wad_channels(true, channels);
    CHECK(channels.empty());
    usb_files["usb2:/roms/vc/game.wad"] = make_wad(20);
    list_wad_channels(true, channels);
    CHECK(channels.size() == 1 && channels[0].wad_path == "usb2:/roms/vc/game.wad");
    usb_files.clear();
    settings = LoaderSettings();
    fs::remove_all("sd:");
}
}  // namespace

#ifdef RIFTWII_TEST_WRAP_RENAME
extern "C" int __real_rename(const char*, const char*);
extern "C" std::size_t __real_fwrite(const void*, std::size_t, std::size_t, FILE*);
extern "C" std::size_t __wrap_fwrite(const void* data, std::size_t size, std::size_t count, FILE* file) {
    if (writes_before_failure == 0) return 0;
    if (writes_before_failure > 0) --writes_before_failure;
    return __real_fwrite(data, size, count, file);
}
extern "C" int __wrap_rename(const char* from, const char* to) {
    if (fail_commit && std::string(from).find("/.riftwii-stage/content") != std::string::npos &&
        std::string(to) == title + "/content") return -1;
    // As libfat on the Wii: no rename onto a name that is taken, for the
    // banner cache (the host's rename would replace it and hide the bug).
    if (std::string(to).find("wiiware-cache/") != std::string::npos && fs::exists(to)) return -1;
    return __real_rename(from, to);
}
#endif

// A made-up downloadable-content WAD (title 00010005 "aBJE", TMD version
// `version`): `count` contents of type 0x4001 from index `first`, no
// program. Index n holds 0x45 + n bytes of seed + n.
constexpr std::uint64_t kDlcTitle = 0x0001000561424A45ull;
void put(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint64_t value, unsigned count) {
    for (unsigned i = 0; i < count; ++i) bytes[at + count - 1 - i] = static_cast<std::uint8_t>(value >> (8 * i));
}

std::vector<std::uint8_t> make_dlc_wad(std::uint8_t seed, unsigned count, unsigned first = 0, unsigned version = 0) {
    std::vector<std::uint8_t> ticket(kTicketBytes);
    put(ticket, 0, 0x10001, 4);
    put(ticket, 0x1DC, kDlcTitle, 8);
    std::uint8_t iv[16] = {};
    std::memcpy(iv, ticket.data() + 0x1DC, 8);
    Aes128(kCommonKey).cbc_encrypt(iv, kTitleKey, ticket.data() + 0x1BF, 16);
    std::vector<std::uint8_t> tmd(0x1E4 + count * 36);
    put(tmd, 0, 0x10001, 4);
    put(tmd, 0x18C, kDlcTitle, 8);
    put(tmd, 0x1DE, count, 2);
    put(tmd, 0x1DC, version, 2);
    put(tmd, 0x1E0, 0xFFFF, 2);
    std::vector<std::uint8_t> data;
    for (unsigned n = 0; n < count; ++n) {
        const unsigned i = first + n;
        std::vector<std::uint8_t> content(0x45 + i, static_cast<std::uint8_t>(seed + i));
        const std::size_t at = 0x1E4 + n * 36;
        put(tmd, at, 0x200 + i, 4);
        put(tmd, at + 4, i, 2);
        put(tmd, at + 6, 0x4001, 2);
        put(tmd, at + 8, content.size(), 8);
        const auto hash = sha1(content.data(), content.size());
        std::copy(hash.begin(), hash.end(), tmd.begin() + at + 16);
        content.resize((content.size() + 15) & ~std::size_t(15));
        std::memset(iv, 0, sizeof iv);
        iv[0] = static_cast<std::uint8_t>(i >> 8);
        iv[1] = static_cast<std::uint8_t>(i);
        Aes128(kTitleKey).cbc_encrypt(iv, content.data(), content.data(), content.size());
        data.insert(data.end(), content.begin(), content.end());
        data.resize((data.size() + 63) & ~std::size_t(63));
    }
    std::vector<std::uint8_t> header(0x20);
    put(header, 0, 0x20, 4);
    header[4] = 'I';
    header[5] = 's';
    put(header, 0x10, ticket.size(), 4);
    put(header, 0x14, tmd.size(), 4);
    put(header, 0x18, data.size(), 4);
    std::vector<std::uint8_t> wad;
    for (const auto* part : {&header, &ticket, &tmd, &data}) {
        wad.insert(wad.end(), part->begin(), part->end());
        wad.resize((wad.size() + 63) & ~std::size_t(63));
    }
    return wad;
}

void test_dlc_install() {
    fs::remove_all("sd:");
    const std::string folder = "sd:/private/wii/data/aBJE";
    const auto plenty = [](std::uint64_t& bytes) {
        bytes = 1ull << 30;
        return true;
    };
    write("sd:/wad/songs.wad", make_dlc_wad(10, 3));
    CHECK(wad_file_is_dlc("sd:/wad/songs.wad"));
    std::string code, error;
    // The channel installer leaves it alone.
    CHECK(!install_wad("sd:/wad/songs.wad", "sd:/nands/01", {}, code, error));
    CHECK(!fs::exists("sd:/nands/01/title/00010005"));
    double last = 0;
    CHECK(install_dlc_wad("sd:/wad/songs.wad", kCommonKey, [&](double done) { last = done; }, code, error, plenty));
    CHECK(code == "aBJE");
    CHECK(last == 1.0);
    // The <dlc> layout: <NNN>.bin unencrypted, the WAD's TMD, the marker.
    for (unsigned i = 0; i < 3; ++i) {
        char name[16];
        std::snprintf(name, sizeof name, "/%03u.bin", i);
        CHECK(read(folder + name) == std::vector<std::uint8_t>(0x45 + i, static_cast<std::uint8_t>(10 + i)));
    }
    const auto wad = make_dlc_wad(10, 3);
    const std::size_t tmd_at = 0x40 + ((kTicketBytes + 63) & ~std::size_t(63));
    CHECK(read(folder + "/title.tmd") == std::vector<std::uint8_t>(wad.begin() + tmd_at, wad.begin() + tmd_at + 0x1E4 + 3 * 36));
    CHECK(fs::exists(folder + "/" + kInstalledDlcMarker));
    CHECK(!fs::exists(folder + ".riftwii-stage"));
    CHECK(std::distance(fs::directory_iterator(folder), fs::directory_iterator()) == 5);
    // The launch finds it for its game, and only then.
    CHECK(find_installed_dlc("ABCE01") == std::vector<std::string>({"aBJE"}));
    CHECK(find_installed_dlc("ABJE") == std::vector<std::string>({"aBJE"}));
    CHECK(find_installed_dlc("ABCP01").empty());
    CHECK(find_installed_dlc("XYZE01").empty());

    // A content that fails its hash: the earlier install stays, whole,
    // and nothing half-made is left beside it.
    const auto first = read(folder + "/001.bin");
    auto broken = make_dlc_wad(50, 3);
    broken[broken.size() - 64] ^= 1;  // the last content
    write("sd:/wad/songs.wad", broken);
    CHECK(!install_dlc_wad("sd:/wad/songs.wad", kCommonKey, {}, code, error, plenty));
    CHECK(read(folder + "/001.bin") == first);
    CHECK(fs::exists(folder + "/" + kInstalledDlcMarker));
    CHECK(!fs::exists(folder + ".riftwii-stage"));
    CHECK(!fs::exists(folder + ".riftwii-old"));
    // With no earlier install, a failed one leaves no folder at all.
    fs::remove_all(folder);
    CHECK(!install_dlc_wad("sd:/wad/songs.wad", kCommonKey, {}, code, error, plenty));
    CHECK(!fs::exists(folder));
    CHECK(!fs::exists(folder + ".riftwii-stage"));
    CHECK(find_installed_dlc("ABCE01").empty());

    // Songs come as many WADs for one title: a second one adds to the
    // first, both sets stay, and the TMD lists them all.
    const auto bytes_of = [](unsigned index, std::uint8_t seed) {
        return std::vector<std::uint8_t>(0x45 + index, static_cast<std::uint8_t>(seed + index));
    };
    const auto listed = [&](unsigned expected) {
        const auto tmd = read(folder + "/title.tmd");
        return tmd.size() == 0x1E4 + expected * 36 && ((tmd[0x1DE] << 8) | tmd[0x1DF]) == static_cast<int>(expected);
    };
    write("sd:/wad/songs.wad", make_dlc_wad(10, 3));
    CHECK(install_dlc_wad("sd:/wad/songs.wad", kCommonKey, {}, code, error, plenty));
    write("sd:/wad/more.wad", make_dlc_wad(10, 2, 5));  // indexes 5 and 6
    CHECK(install_dlc_wad("sd:/wad/more.wad", kCommonKey, {}, code, error, plenty));
    for (unsigned i : {0u, 1u, 2u, 5u, 6u}) {
        char name[16];
        std::snprintf(name, sizeof name, "/%03u.bin", i);
        CHECK(read(folder + name) == bytes_of(i, 10));
    }
    CHECK(listed(5));
    CHECK(!fs::exists(folder + ".riftwii-old"));
    CHECK(!fs::exists(folder + ".riftwii-stage"));
    CHECK(find_installed_dlc("ABCE01") == std::vector<std::string>({"aBJE"}));
    // The same WAD again changes nothing, its TMD stays byte for byte.
    const auto merged_tmd = read(folder + "/title.tmd");
    CHECK(install_dlc_wad("sd:/wad/more.wad", kCommonKey, {}, code, error, plenty));
    CHECK(read(folder + "/title.tmd") == merged_tmd);
    CHECK(std::distance(fs::directory_iterator(folder), fs::directory_iterator()) == 7);
    // One with the same version and other bytes for an index already
    // there does not replace it (the installed TMD lists more).
    write("sd:/wad/other.wad", make_dlc_wad(70, 2));
    CHECK(install_dlc_wad("sd:/wad/other.wad", kCommonKey, {}, code, error, plenty));
    CHECK(read(folder + "/000.bin") == bytes_of(0, 10));
    CHECK(listed(5));
    // A newer version does, and what it doesn't list stays.
    write("sd:/wad/other.wad", make_dlc_wad(70, 2, 0, 1));
    CHECK(install_dlc_wad("sd:/wad/other.wad", kCommonKey, {}, code, error, plenty));
    CHECK(read(folder + "/000.bin") == bytes_of(0, 70));
    CHECK(read(folder + "/002.bin") == bytes_of(2, 10));
    CHECK(read(folder + "/006.bin") == bytes_of(6, 10));
    CHECK(listed(5));
    {
        const auto tmd = read(folder + "/title.tmd");
        CHECK(tmd[0x1DD] == 1);  // the newer TMD leads
    }
    // A failed second install leaves the first as it was. (Its damaged
    // content must be one the merge uses: new indexes.)
    auto broken_more = make_dlc_wad(10, 2, 8);
    broken_more[broken_more.size() - 64] ^= 1;
    write("sd:/wad/songs.wad", broken_more);
    const auto before = read(folder + "/title.tmd");
    CHECK(!install_dlc_wad("sd:/wad/songs.wad", kCommonKey, {}, code, error, plenty));
    CHECK(read(folder + "/title.tmd") == before);
    CHECK(read(folder + "/005.bin") == bytes_of(5, 10));

    // A power cut between the renames: the earlier copy was set aside and
    // some of its files had moved into the unfinished stage. The launch's
    // lookup puts it back, files and all.
    fs::rename(folder, folder + ".riftwii-old");
    fs::create_directories(folder + ".riftwii-stage");
    fs::rename(folder + ".riftwii-old/005.bin", folder + ".riftwii-stage/005.bin");
    write(folder + ".riftwii-stage/007.bin", {1, 2, 3});
    CHECK(find_installed_dlc("ABCE01") == std::vector<std::string>({"aBJE"}));
    CHECK(read(folder + "/005.bin") == bytes_of(5, 10));
    CHECK(!fs::exists(folder + "/007.bin"));
    CHECK(read(folder + "/title.tmd") == before);
    CHECK(!fs::exists(folder + ".riftwii-stage"));
    CHECK(!fs::exists(folder + ".riftwii-old"));
    // Cut after the stage was whole (it has the marker): it is finished.
    fs::rename(folder, folder + ".riftwii-stage");
    write(folder + ".riftwii-old/000.bin", {4});
    write(folder + ".riftwii-old/" + kInstalledDlcMarker, {4});
    CHECK(find_installed_dlc("ABCE01") == std::vector<std::string>({"aBJE"}));
    CHECK(read(folder + "/000.bin") == bytes_of(0, 70));
    CHECK(!fs::exists(folder + ".riftwii-old"));
    // A set-aside folder without RiftWii's marker is never brought back.
    fs::remove_all(folder);
    write(folder + ".riftwii-old/000.bin", {4});
    CHECK(find_installed_dlc("ABCE01").empty());
    CHECK(!fs::exists(folder));
    fs::remove_all(folder + ".riftwii-old");

    // Not enough room: nothing is written.
    fs::remove_all(folder);
    fs::remove_all(folder + ".riftwii-stage");
    write("sd:/wad/songs.wad", make_dlc_wad(10, 3));
    const auto tight = [](std::uint64_t& bytes) {
        bytes = 1024;
        return true;
    };
    CHECK(!install_dlc_wad("sd:/wad/songs.wad", kCommonKey, {}, code, error, tight));
    CHECK(error.find("free") != std::string::npos);
    CHECK(!fs::exists(folder));
    CHECK(!fs::exists(folder + ".riftwii-stage"));

    // A folder RiftWii did not make (the game's own backups) is never touched.
    write(folder + "/000.bin", {9, 9});
    CHECK(!install_dlc_wad("sd:/wad/songs.wad", kCommonKey, {}, code, error, plenty));
    CHECK(read(folder + "/000.bin") == std::vector<std::uint8_t>({9, 9}));
    CHECK(find_installed_dlc("ABCE01").empty());
    fs::remove_all(folder);

    // This Wii's keys: the same sources as a channel's.
    key_choices = {-1, 1, -1};
    CHECK(install_dlc_wad("sd:/wad/songs.wad", nullptr, {}, code, error, plenty));
    key_choices = {0, 0, 0};
    fs::remove_all(folder);
    CHECK(!install_dlc_wad("sd:/wad/songs.wad", nullptr, {}, code, error, plenty));
    CHECK(!fs::exists(folder));
    key_choices = {1, -1, -1};

    // In the WiiWare folder it is no game: no Home entry.
    fs::remove_all("sd:");
    write("sd:/wiiware/songs.wad", make_dlc_wad(10, 3));
    std::vector<NandChannel> channels;
    CHECK(list_wad_channels(false, channels) == 0);
    CHECK(channels.empty());
}

namespace riftwii::wii {
void logf(const char*, ...) {}
LoaderSettings& Settings() { return settings; }
bool ConsoleWadTitleKey(WadKeySource source, const std::vector<std::uint8_t>&, std::uint8_t out[16]) {
    ++key_reads;
    key_sources.push_back(source);
    const int choice = key_choices[static_cast<unsigned>(source)];
    std::memset(out, 0x55, 16);
    if (choice == 1) std::memcpy(out, kTitleKey, 16);
    return choice >= 0;
}
SharedNandLookup look_up_channel_nand() {
    SharedNandLookup result;
    result.usable = true;
    result.folder = channel_nand_folder;
    return result;
}
bool prepare_wad_nand_system(const std::string&, std::string&) { return true; }
std::vector<std::string> usb_volume_roots() { return {"usb:/", "usb2:/"}; }
bool read_usb_range(const std::string& path, std::uint64_t offset, std::uint8_t* out, std::size_t length,
                    std::uint64_t& size) {
    const auto found = usb_files.find(path);
    if (found == usb_files.end()) return false;
    const auto& bytes = found->second;
    size = bytes.size();
    if (offset > size || length > size - offset) return false;
    if (length == 0x700) ++usb_banner_reads;
    if (length) std::memcpy(out, bytes.data() + offset, length);
    return true;
}
void forget_sd_layout() {}
bool list_sd_directory(const std::string& path, std::vector<Fat32Entry>& out, bool& missing, std::string& error) {
    missing = false;
    if (card_reader_fails) {
        error = "not a FAT32 card";
        return false;
    }
    if (!fs::is_directory(path)) {
        missing = true;
        return false;
    }
    for (const auto& found : fs::directory_iterator(path)) {
        Fat32Entry entry;
        entry.name = found.path().filename().string();
        entry.is_directory = found.is_directory();
        if (!entry.is_directory) entry.size = static_cast<std::uint32_t>(found.file_size());
        entry.write_date = 0x5999;
        entry.write_time = card_times[path + "/" + entry.name];
        out.push_back(entry);
    }
    return true;
}
bool list_usb_folder(const std::string& path, std::vector<VolumeEntry>& out, std::string* error) {
    if (!usb_folder_error.empty()) {
        if (error) *error = usb_folder_error;
        return false;
    }
    std::map<std::string, VolumeEntry> entries;
    const std::string prefix = path + "/";
    for (const auto& file : usb_files) {
        if (file.first.compare(0, prefix.size(), prefix) != 0) continue;
        const std::string rest = file.first.substr(prefix.size());
        const auto slash = rest.find('/');
        const std::string name = rest.substr(0, slash);
        entries[name] = {name, slash != std::string::npos, file.second.size(), usb_modified};
    }
    for (const auto& entry : entries) out.push_back(entry.second);
    return true;
}
}  // namespace riftwii::wii

int main() {
    fs::remove_all("sd:");
    test_installer_rollback();
    test_verified_installer_sources();
    test_drop_play_and_cache();
    test_stale_cache_is_replaced();
    test_unchanged_wads_are_not_opened();
    test_channel_nand_on_usb();
    test_usb_partitions_and_merge();
    test_game_folders();
    test_dlc_install();
    fs::remove_all("sd:");
    return failures == 0 ? 0 : 1;
}
