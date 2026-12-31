// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gccore.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "emunandmanage.hpp"
#include "loadersettings.hpp"
#include "riftwii/titles.hpp"
#include "riftwii/emunand.hpp"
#include "riftwii/miidb.hpp"
#include "riftwii/sha1.hpp"

namespace fs = std::filesystem;
using namespace riftwii;
using namespace riftwii::wii;

namespace {

constexpr u64 kTitle = 0x0001000157424D45ULL;
const std::string kData = "/title/00010001/57424d45/data";
const std::string kRoot = "sd:/nands/01";
int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::cerr << "Line " << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

// The Wii's memory, made up. Its rules on owners and renames are Dolphin's
// reading of IOS, not a Wii's answers; who may open or rename a file is not
// modelled.
struct Entry {
    bool directory = false;
    std::string bytes;
    u32 owner = 0x1001;
    u16 group = 0x3031;
};
struct Handle {
    std::string path;
    std::size_t offset = 0;
};
std::map<std::string, Entry> nand_files;
std::map<s32, Handle> handles;
std::vector<u64> real_titles;
std::map<std::string, std::string> title_names;
std::vector<std::string> opened_paths;
bool installed = true;
bool fail_write = false;
bool damage_write = false;  // the write says it went well, and did not
bool refuse_data = false;
std::string fail_rename_to;
std::string fail_create;  // the path that can't be created
std::string fail_delete;  // the path that can't be deleted
unsigned renames_until_failure = 0;  // this one of the renames to come fails (from 1); 0: none
bool stats_readable = true;
u32 free_clusters = 2000;
u32 free_entries = 3000;
unsigned writes = 0;  // outside RiftWii's own temporary folder
u32 caller = 0;       // the user IOS runs RiftWii as
bool escaped = false;

void check_write(const std::string& path) {
    const bool save = path == kData || path.compare(0, kData.size() + 1, kData + "/") == 0;
    const bool miis = path.compare(0, 22, "/shared2/menu/FaceLib/") == 0;
    const bool staging = path == "/tmp/riftwii" || path.compare(0, 13, "/tmp/riftwii/") == 0;
    if (!staging) ++writes;
    if (!save && !miis && !staging) escaped = true;
}

// Called after every change to the NAND: a power cut there must find each
// of these files whole, old or new.
std::map<std::string, std::vector<std::string>> always_whole;
void check_whole() {
    for (const auto& file : always_whole) {
        const auto found = nand_files.find(file.first);
        CHECK(found != nand_files.end() && std::count(file.second.begin(), file.second.end(), found->second.bytes) == 1);
    }
}

void card_file(const std::string& relative, const std::string& bytes, const std::string& root = kRoot) {
    const fs::path path = root + relative;
    fs::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output << bytes;
}

std::string card_read(const std::string& relative, const std::string& root = kRoot) {
    std::ifstream input(root + relative, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), {});
}

void reset() {
    // The CTest working directory is a dedicated fixture in build-host.
    // Check containment before removing the previous run's fake SD card.
    const fs::path working = fs::current_path();
    const fs::path card = fs::absolute("sd:").lexically_normal();
    CHECK(card.parent_path() == working);
    if (card.parent_path() != working) std::abort();
    fs::remove_all(card);
    fs::create_directories(kRoot);
    nand_files.clear();
    handles.clear();
    real_titles = {kTitle};
    title_names.clear();
    opened_paths.clear();
    nand_files[kData] = {true, ""};
    nand_files[kData + "/save.bin"] = {false, "old save"};
    nand_files[kData + "/obsolete"] = {false, "old extra"};
    nand_files[kEmuNandMiis] = {false, "old Miis"};
    // The title's owner, 0x1001, as the Wii's uid.sys gives it.
    nand_files["/sys/uid.sys"] = {false, std::string("\x00\x01\x00\x01\x57\x42\x4D\x45\x00\x00\x10\x01", 12)};
    installed = true;
    fail_write = refuse_data = escaped = false;
    fail_rename_to.clear();
    fail_create.clear();
    fail_delete.clear();
    damage_write = false;
    stats_readable = true;
    free_clusters = 2000;
    free_entries = 3000;
    always_whole.clear();
    writes = 0;
    caller = 0;
    renames_until_failure = 0;
}

void save_transfers() {
    reset();
    card_file(kData + "/save.bin", "incoming");
    card_file(kData + "/rw000000.tmp", "a game's own file, not a temporary copy");
    std::string error;
    // An owner the mock never gives a new file: the published copy must
    // keep the old file's.
    nand_files[kData + "/save.bin"].owner = 0x2002;
    always_whole[kData + "/save.bin"] = {"old save", "incoming"};
    // What a copy cut short left in RiftWii's temporary folder.
    nand_files["/tmp/riftwii"] = {true, ""};
    nand_files["/tmp/riftwii/save.bin"] = {false, "incomi"};
    nand_files["/tmp/riftwii/another"] = {false, "left"};
    CHECK(emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));
    CHECK(nand_files[kData + "/save.bin"].bytes == "incoming");
    CHECK(nand_files[kData + "/save.bin"].owner == 0x2002);
    CHECK(nand_files[kData + "/rw000000.tmp"].bytes == "a game's own file, not a temporary copy");
    CHECK(nand_files.count(kData + "/obsolete") == 0);
    CHECK(card_read("/riftwii-backups/00010001-57424d45/wii-save.bak0/save.bin") == "old save");
    CHECK(!escaped && handles.empty());
    CHECK(nand_files.count("/tmp/riftwii/save.bin") == 0 && nand_files.count("/tmp/riftwii/another") == 0);

    reset();
    card_file(kData + "/save.bin", "emulated old");
    CHECK(emunand_manager_action(kRoot, EmuNandAction::SaveToEmulated, kTitle, error));
    CHECK(card_read(kData + "/save.bin") == "old save");
    CHECK(card_read("/riftwii-backups/00010001-57424d45/emulated-save.bak0/save.bin") == "emulated old");
    CHECK(writes == 0);
}

void refused_and_failed_writes() {
    std::string error;
    reset();
    card_file(kData + "/save.bin", "incoming");
    installed = false;
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));
    CHECK(writes == 0);

    reset();
    card_file(kData + "/save.bin", "incoming");
    card_file("/riftwii-backups", "a file blocks the backup folder");
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));
    CHECK(writes == 0);
    CHECK(nand_files[kData + "/save.bin"].bytes == "old save");

    reset();
    card_file(kData + "/riftwii.cln", "");
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));
    CHECK(writes == 0);

    reset();
    card_file(kData + "/save.bin", "incoming");
    refuse_data = true;
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));
    CHECK(writes == 0);

    reset();
    card_file(kData + "/save.bin", "incoming");
    fail_write = true;
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));
    CHECK(nand_files[kData + "/save.bin"].bytes == "old save");
    CHECK(nand_files.count(kData + "/obsolete") == 1);
    CHECK(handles.empty() && !escaped);

    // Too little room, or room that can't be told: refused before anything
    // changes. Room to spare is a megabyte (64 clusters).
    for (int refusal = 0; refusal < 3; ++refusal) {
        reset();
        card_file(kData + "/save.bin", std::string(20 * 1024, 'n'));  // 2 clusters
        if (refusal == 0) free_clusters = 65;
        if (refusal == 1) free_entries = 8;
        if (refusal == 2) stats_readable = false;
        CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));
        CHECK(writes == 0 && nand_files[kData + "/save.bin"].bytes == "old save");
        CHECK((error.find("(ISFS_GetStats error -101)") != std::string::npos) == (refusal == 2));
    }
    reset();
    card_file(kData + "/save.bin", std::string(20 * 1024, 'n'));
    free_clusters = 66;
    CHECK(emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));

    // A copy that does not read back as it was written is not put in place.
    reset();
    card_file(kData + "/save.bin", "incoming");
    damage_write = true;
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));
    CHECK(error.find("does not read back as it was written") != std::string::npos);
    CHECK(nand_files[kData + "/save.bin"].bytes == "old save");
    CHECK(nand_files.count("/tmp/riftwii/save.bin") == 0 && handles.empty() && !escaped);

    reset();
    card_file(kData + "/save.bin", "incoming");
    fail_rename_to = kData + "/save.bin";
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));
    CHECK(error.find("could not be moved into place (ISFS_Rename error -101)") != std::string::npos);
    CHECK(nand_files[kData + "/save.bin"].bytes == "old save");
    CHECK(card_read("/riftwii-backups/00010001-57424d45/wii-save.bak0/save.bin") == "old save");
    CHECK(!escaped);

    // A data folder left with another owner (a failed import whose cleanup
    // failed too) is put back to the title's owner from uid.sys.
    reset();
    card_file(kData + "/save.bin", "incoming");
    nand_files[kData].owner = 0x2222;
    CHECK(emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));
    CHECK(nand_files[kData].owner == 0x1001);

    // Refused, on an empty test file: no backup, nothing written, and the
    // reason with the facts.
    reset();
    card_file(kData + "/save.bin", "incoming");
    card_file(kData + "/new.bin", "incoming too");
    caller = 0x1005;
    EmuNandFailure failure = EmuNandFailure::Started;
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error, &failure));
    CHECK(failure == EmuNandFailure::Refused && writes == 0);
    CHECK(error == "the Wii does not let RiftWii give files to the title they belong to (ISFS_SetAttr error -102): "
                   "a new file of RiftWii's has owner 0x00001005 group 0x0000; giving it to owner 0x00001001 group 0x3031: "
                   "refused (-102); nothing was changed");
    CHECK(!fs::exists(kRoot + "/riftwii-backups"));
    CHECK(nand_files[kData + "/save.bin"].bytes == "old save");
    CHECK(nand_files.count(kData + "/new.bin") == 0 && nand_files.count(kData + "/obsolete") == 1);
    CHECK(nand_files.count("/tmp/riftwii/rwowner.tmp") == 0);
    CHECK(handles.empty() && !escaped);

    // The test file, or its folder, can't be made, or can't be removed after
    // the owner was allowed: not the Wii refusing the change.
    const std::string test_file = "/tmp/riftwii/rwowner.tmp";
    const struct {
        std::string create, remove, says;
    } trials[] = {
        {"/tmp/riftwii", "", "could not be created (ISFS_CreateDir error -104)"},
        {test_file, "", "the test file " + test_file + " could not be created (ISFS_CreateFile error -104)"},
        {"", test_file, "the test file " + test_file + " could not be removed (ISFS_Delete error -104)"},
    };
    for (const auto& trial : trials) {
        reset();
        card_file(kData + "/save.bin", "incoming");
        fail_create = trial.create;
        fail_delete = trial.remove;
        failure = EmuNandFailure::Started;
        CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error, &failure));
        CHECK(failure == EmuNandFailure::Unchanged && writes == 0);
        CHECK(error.find(trial.says) != std::string::npos && error.find("does not let RiftWii") == std::string::npos);
        CHECK(!fs::exists(kRoot + "/riftwii-backups"));
        CHECK(nand_files[kData + "/save.bin"].bytes == "old save");
    }

    // The save's file is RiftWii's own already, so only a folder can need
    // another owner: none does (0), the save folder does (1), a new folder
    // does (2).
    for (int folder = 0; folder < 3; ++folder) {
        reset();
        card_file(kData + "/save.bin", "incoming");
        caller = 0x1005;
        nand_files[kData + "/save.bin"].owner = caller;
        nand_files[kData + "/save.bin"].group = 0;
        if (folder == 1) nand_files[kData].owner = 0x2222;
        if (folder == 2) fs::create_directories(kRoot + kData + "/sub");
        failure = EmuNandFailure::Started;
        const bool copied = emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error, &failure);
        CHECK(copied == (folder == 0));
        CHECK(nand_files[kData + "/save.bin"].bytes == (folder == 0 ? "incoming" : "old save"));
        CHECK(fs::exists(kRoot + "/riftwii-backups") == (folder == 0));
        if (folder == 0) continue;
        CHECK(failure == EmuNandFailure::Refused && writes == 0);
        CHECK(error.find("(ISFS_SetAttr error -102)") != std::string::npos);
        CHECK(nand_files[kData].owner == (folder == 1 ? 0x2222u : 0x1001u) && nand_files.count(kData + "/sub") == 0);
    }

    // Allowed, and the second file's move fails: the first is in place
    // (which one that is depends on the card's order).
    reset();
    card_file(kData + "/save.bin", "incoming");
    card_file(kData + "/new.bin", "incoming too");
    renames_until_failure = 2;
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error, &failure));
    CHECK(failure == EmuNandFailure::Started);
    const bool first_is_save = nand_files[kData + "/save.bin"].bytes == "incoming";
    const bool first_is_new = nand_files.count(kData + "/new.bin") == 1;
    CHECK(first_is_save != first_is_new);
    CHECK(first_is_save || nand_files[kData + "/save.bin"].bytes == "old save");
    CHECK(!first_is_new || nand_files[kData + "/new.bin"].bytes == "incoming too");
    CHECK(card_read("/riftwii-backups/00010001-57424d45/wii-save.bak0/save.bin") == "old save");
    CHECK(handles.empty() && !escaped);

    // The save folder gets its owner back, or is created, and then the first
    // file can't be written: something did change.
    for (const bool missing : {false, true}) {
        reset();
        card_file(kData + "/save.bin", "incoming");
        if (missing) {
            nand_files.erase(kData);
            nand_files.erase(kData + "/save.bin");
            nand_files.erase(kData + "/obsolete");
        } else {
            nand_files[kData].owner = 0x2222;
        }
        fail_write = true;
        failure = EmuNandFailure::Unchanged;
        CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error, &failure));
        CHECK(failure == EmuNandFailure::Started);
        CHECK(nand_files.count(kData) == 1 && nand_files[kData].owner == 0x1001);
        CHECK(missing ? nand_files.count(kData + "/save.bin") == 0 : nand_files[kData + "/save.bin"].bytes == "old save");
    }

    // Allowed, and the first file can't be written: nothing changed yet.
    reset();
    card_file(kData + "/save.bin", "incoming");
    fail_write = true;
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error, &failure));
    CHECK(failure == EmuNandFailure::Unchanged && writes == 0);
    CHECK(error.find("could not be written at byte 0 (ISFS_Write error -101)") != std::string::npos);

    // A save folder IOS won't show: its answer is in the reason.
    reset();
    card_file(kData + "/save.bin", "incoming");
    refuse_data = true;
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error, &failure));
    CHECK(failure == EmuNandFailure::Unchanged && error.find("(ISFS_ReadDir error -102)") != std::string::npos);

    // Refused too with a save folder that has another owner, and with one
    // that is not there yet: neither is touched.
    for (const bool missing : {false, true}) {
        reset();
        card_file(kData + "/save.bin", "incoming");
        caller = 0x1005;
        if (missing) {
            nand_files.erase(kData);
            nand_files.erase(kData + "/save.bin");
            nand_files.erase(kData + "/obsolete");
        } else {
            nand_files[kData].owner = 0x2222;
        }
        CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error, &failure));
        CHECK(failure == EmuNandFailure::Refused && writes == 0);
        CHECK(missing ? nand_files.count(kData) == 0 : nand_files[kData + "/save.bin"].bytes == "old save");
    }

    // The same for a folder inside the save.
    reset();
    card_file(kData + "/sub/inner.bin", "incoming");
    nand_files[kData + "/sub"] = {true, ""};
    nand_files[kData + "/sub"].owner = 0x2222;
    CHECK(emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));
    CHECK(nand_files[kData + "/sub"].owner == 0x1001);
    CHECK(nand_files[kData + "/sub/inner.bin"].bytes == "incoming");

    // A Wii save with two names the card can't tell apart is refused before
    // any backup is written.
    reset();
    card_file(kData + "/save.bin", "incoming");
    nand_files[kData + "/SAVE.BIN"] = {false, "other case"};
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));
    CHECK(!fs::exists(kRoot + "/riftwii-backups"));
    CHECK(nand_files[kData + "/save.bin"].bytes == "old save");

    reset();
    card_file(kData + "/bad:name", "unsafe");
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));
    CHECK(writes == 0);
    reset();
    card_file(kData + "/huge.bin", "");
    fs::resize_file(kRoot + kData + "/huge.bin", kEmuNandMaxSaveFile + 1);
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::SaveToWii, kTitle, error));
    CHECK(writes == 0);
}

void deletion_and_system_files() {
    reset();
    std::string error;
    {
        // A ticket left with no title folder is listed and can be deleted.
        card_file("/ticket/00010001/57424d45.tik", "ticket");
        std::vector<EmuNandTitle> titles;
        bool sysconf = false;
        bool settings = false;
        CHECK(emunand_manager_list(kRoot, titles, sysconf, settings, error));
        const auto found = std::find_if(titles.begin(), titles.end(), [](const EmuNandTitle& t) { return t.id == kTitle; });
        CHECK(found != titles.end() && found->ticket_only && !found->emulated);
        CHECK(emunand_manager_action(kRoot, EmuNandAction::DeleteTitle, kTitle, error));
        CHECK(!fs::exists(kRoot + "/ticket/00010001/57424d45.tik"));
        reset();
    }
    card_file("/title/00000001/00000002/data/setting.txt", "console settings");
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::DeleteTitle, 0x100000002ULL, error));
    CHECK(card_read(kEmuNandSettings) == "console settings");
    card_file(kData + "/save.bin", "save");
    card_file("/title/00010001/57424d45/content/title.tmd", "metadata");
    card_file("/title/00010001/57424d45/content/.riftwii-wad", "marker");
    card_file("/ticket/00010001/57424d45.tik", "ticket");
    card_file("/shared1/00000000.app", "shared program");
    CHECK(emunand_manager_action(kRoot, EmuNandAction::DeleteSave, kTitle, error));
    CHECK(fs::exists(kRoot + "/title/00010001/57424d45/content/title.tmd"));
    CHECK(emunand_manager_action(kRoot, EmuNandAction::DeleteTitle, kTitle, error));
    CHECK(!fs::exists(kRoot + "/title/00010001/57424d45"));
    CHECK(!fs::exists(kRoot + "/ticket/00010001/57424d45.tik"));
    CHECK(card_read("/shared1/00000000.app") == "shared program");
    CHECK(writes == 0);

    card_file(kEmuNandSysconf, "sysconf");
    CHECK(emunand_manager_action(kRoot, EmuNandAction::RemoveSettings, 0, error));
    CHECK(card_read(std::string(kEmuNandSettings) + ".bak0") == "console settings");
    CHECK(card_read(std::string(kEmuNandSysconf) + ".bak0") == "sysconf");
    CHECK(!fs::exists(kRoot + kEmuNandSettings));
    CHECK(!fs::exists(kRoot + kEmuNandSysconf));
    CHECK(writes == 0);
}

// A Mii database with no Miis and a matching check; `mark` goes in the part
// after the Miis, to tell one from another.
std::string mii_database(char mark) {
    std::vector<std::uint8_t> db(kMiiDbMinSize, 0);
    std::memcpy(db.data(), "RNOD", 4);
    db[0x1D10] = static_cast<std::uint8_t>(mark);
    const std::uint16_t crc = mii_db_crc(db.data(), kMiiCrcAt);
    db[kMiiCrcAt] = static_cast<std::uint8_t>(crc >> 8);
    db[kMiiCrcAt + 1] = static_cast<std::uint8_t>(crc);
    return std::string(db.begin(), db.end());
}

void mii_transfers() {
    reset();
    const std::string old_miis = mii_database('o'), new_miis = mii_database('n');
    nand_files[kEmuNandMiis].bytes = old_miis;
    card_file(kEmuNandMiis, new_miis);
    always_whole[kEmuNandMiis] = {old_miis, new_miis};
    std::string error;
    CHECK(emunand_manager_action(kRoot, EmuNandAction::MiisToWii, 0, error));
    CHECK(nand_files[kEmuNandMiis].bytes == new_miis);
    CHECK(card_read(std::string(kEmuNandMiis) + ".wii.bak0") == old_miis);
    CHECK(!escaped);
    CHECK(emunand_manager_action(kRoot, EmuNandAction::MiisToEmulated, 0, error));
    CHECK(card_read(std::string(kEmuNandMiis) + ".bak0") == new_miis);
    CHECK(emunand_manager_action(kRoot, EmuNandAction::MiisToEmulated, 0, error));
    CHECK(card_read(std::string(kEmuNandMiis) + ".bak1") == new_miis);
    // Refused before anything: all of them, or one Mii.
    EmuNandFailure failure = EmuNandFailure::Started;
    caller = 0x1005;
    unsigned untouched = writes;
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::MiisToWii, 0, error, &failure));
    CHECK(failure == EmuNandFailure::Refused && writes == untouched);
    CHECK(!fs::exists(kRoot + std::string(kEmuNandMiis) + ".wii.bak1"));
    caller = 0;
    std::string one_mii = new_miis;
    one_mii[4 + 0x18 + 3] = 7;  // the first Mii's ID
    const std::uint16_t crc = mii_db_crc(reinterpret_cast<const std::uint8_t*>(one_mii.data()), kMiiCrcAt);
    one_mii[kMiiCrcAt] = static_cast<char>(crc >> 8);
    one_mii[kMiiCrcAt + 1] = static_cast<char>(crc);
    card_file(kEmuNandMiis, one_mii);
    caller = 0x1005;
    failure = EmuNandFailure::Started;
    CHECK(!emunand_manager_change_mii(kRoot, MiiChange::CopyToWii, 0, error, &failure));
    CHECK(failure == EmuNandFailure::Refused && writes == untouched);
    CHECK(error.find("(ISFS_SetAttr error -102)") != std::string::npos);
    CHECK(!fs::exists(kRoot + std::string(kEmuNandMiis) + ".wii.bak1"));
    caller = 0;
    always_whole.erase(kEmuNandMiis);  // a third database, made here
    CHECK(emunand_manager_change_mii(kRoot, MiiChange::CopyToWii, 0, error, &failure));
    CHECK(card_read(std::string(kEmuNandMiis) + ".wii.bak1") == new_miis);
    nand_files[kEmuNandMiis].bytes = new_miis;
    fs::remove(kRoot + std::string(kEmuNandMiis) + ".wii.bak1");
    // Not a whole database: the Wii's stays, and no backup is made.
    std::string damaged = new_miis;
    damaged[0x100] ^= 1;
    for (const std::string& bad : {damaged, std::string(new_miis.size(), '\0'), new_miis.substr(0, 1000)}) {
        card_file(kEmuNandMiis, bad);
        const unsigned before = writes;
        CHECK(!emunand_manager_action(kRoot, EmuNandAction::MiisToWii, 0, error));
        CHECK(writes == before && nand_files[kEmuNandMiis].bytes == new_miis);
        CHECK(!fs::exists(kRoot + std::string(kEmuNandMiis) + ".wii.bak1"));
    }
    card_file(kEmuNandMiis, "truncated");
    CHECK(!emunand_manager_action(kRoot, EmuNandAction::MiisToWii, 0, error));
    CHECK(nand_files[kEmuNandMiis].bytes == new_miis);
}

void protected_deletes() {
    const std::uint64_t protected_titles[] = {
        0x0001000248414341ULL, 0x0001000848414C45ULL,
        0x0001000148414241ULL, 0x0001000148435445ULL,
        0x0001000148435641ULL, 0x000100014843584AULL,
        0x000100014843594AULL,
    };
    for (const std::uint64_t title : protected_titles) {
        reset();
        EmuNandTitlePaths paths;
        CHECK(emunand_title_paths(title, paths));
        card_file(paths.data + "/save.bin", "keep save");
        card_file(paths.title + "/content/title.tmd", "keep program");
        card_file(paths.ticket, "keep ticket");
        std::string error;
        for (const EmuNandAction action : {EmuNandAction::DeleteSave, EmuNandAction::DeleteTitle}) {
            CHECK(!emunand_manager_action(kRoot, action, title, error));
            CHECK(card_read(paths.data + "/save.bin") == "keep save");
            CHECK(card_read(paths.title + "/content/title.tmd") == "keep program");
            CHECK(card_read(paths.ticket) == "keep ticket");
        }
        // The ticket-only cleanup path must enforce the same protection.
        fs::remove_all(kRoot + paths.title);
        CHECK(!emunand_manager_action(kRoot, EmuNandAction::DeleteTitle, title, error));
        CHECK(card_read(paths.ticket) == "keep ticket");
        CHECK(writes == 0 && handles.empty());
    }
}

// Small synthetic metadata and name headers, without console assets.
std::string channel_metadata(std::uint64_t title) {
    std::string tmd(0x1E4 + 36, '\0');
    for (int i = 0; i < 8; ++i) tmd[0x18C + i] = static_cast<char>(title >> (56 - 8 * i));
    tmd[0x1DF] = 1;
    tmd[0x1E7] = 1;  // Content 1, index 0.
    return tmd;
}

std::string channel_name_header(const std::string& name) {
    std::string banner(0x700, '\0');
    banner.replace(0x40, 4, "IMET");
    const std::size_t english_name = 0x40 + 0x1C + 84;
    for (std::size_t i = 0; i < name.size(); ++i) banner[english_name + 2 * i + 1] = name[i];
    return banner;
}

void listed_title_names() {
    reset();
    constexpr u64 real_channel = 0x0001000154455354ULL;  // TEST.
    constexpr u64 disc_save = 0x0001000052365245ULL;     // R6RE.
    real_titles = {kTitle, real_channel, disc_save};
    title_names["WBME"] = "Listed game";
    // A disc game is listed under its 6-character ID; its save's 4-letter code finds it.
    title_names["R6RE01"] = "Listed disc game";
    card_file(kData + "/save.bin", "save");
    card_file("/title/00010000/52365245/data/save.bin", "disc save");
    nand_files["/title/00010001/54455354/content/title.tmd"] = {false, channel_metadata(real_channel)};
    nand_files["/title/00010001/54455354/content/00000001.app"] = {false, channel_name_header("Wii banner name")};
    // A listed title must not open its banner when the title table is cheaper.
    nand_files["/title/00010001/57424d45/content/title.tmd"] = {false, channel_metadata(kTitle)};

    std::vector<EmuNandTitle> titles;
    bool sysconf = false;
    bool settings = false;
    std::string error;
    CHECK(emunand_manager_list(kRoot, titles, sysconf, settings, error));
    CHECK(titles.size() == 3);
    for (const EmuNandTitle& title : titles) {
        if (title.id == kTitle) {
            CHECK(title.name == "Listed game (WBME)");
            CHECK(title.emulated && title.real);
        } else if (title.id == real_channel) {
            CHECK(title.name == "Wii banner name");
            CHECK(!title.emulated && title.real);
        } else if (title.id == disc_save) {
            CHECK(title.name == "Listed disc game (R6RE)");
            CHECK(title.emulated && title.real);
        }
    }
    CHECK(std::find(opened_paths.begin(), opened_paths.end(),
        "/title/00010001/57424d45/content/title.tmd") == opened_paths.end());
    CHECK(std::find(opened_paths.begin(), opened_paths.end(),
        "/title/00010000/52365245/content/title.tmd") == opened_paths.end());
    CHECK(handles.empty() && writes == 0);

    // The same bounded header read also names channels only on the card.
    real_titles.clear();
    card_file("/title/00010001/54455354/content/title.tmd", channel_metadata(real_channel));
    card_file("/title/00010001/54455354/content/00000001.app", channel_name_header("Card banner name"));
    CHECK(emunand_manager_list(kRoot, titles, sysconf, settings, error));
    const auto found = std::find_if(titles.begin(), titles.end(), [&](const EmuNandTitle& title) {
        return title.id == real_channel;
    });
    CHECK(found != titles.end() && found->name == "Card banner name" && found->emulated && !found->real);
    CHECK(handles.empty() && writes == 0);
}

}  // namespace

s32 ES_GetStoredTMDSize(u64 title, u32* size) {
    *size = 0x1E4;
    return installed && title == kTitle ? 0 : -106;
}
s32 ES_GetStoredTMD(u64 title, signed_blob* data, u32 size) {
    if (!installed || title != kTitle || size != 0x1E4) return -106;
    auto* bytes = reinterpret_cast<u8*>(data);
    std::memset(bytes, 0, size);
    for (unsigned i = 0; i < 8; ++i) bytes[0x18C + i] = static_cast<u8>(title >> (56 - i * 8));
    // The title's group, as the mock's folders have it.
    bytes[0x198] = 0x30;
    bytes[0x199] = 0x31;
    return 0;
}
s32 ES_GetNumTitles(u32* count) {
    *count = installed ? static_cast<u32>(real_titles.size()) : 0;
    return 0;
}
s32 ES_GetTitles(u64* titles, u32 count) {
    for (u32 i = 0; i < count; ++i) titles[i] = real_titles[i];
    return 0;
}

s32 ISFS_ReadDir(const char* path, char* names, u32* count) {
    if (refuse_data && std::string(path).compare(0, kData.size(), kData) == 0) return -102;
    const auto entry = nand_files.find(path);
    if (entry == nand_files.end()) return -106;
    if (!entry->second.directory) return -101;
    const std::string prefix = std::string(path) + "/";
    std::vector<std::string> children;
    for (const auto& item : nand_files) {
        if (item.first.compare(0, prefix.size(), prefix) != 0) continue;
        const std::string name = item.first.substr(prefix.size());
        if (name.find('/') == std::string::npos) children.push_back(name);
    }
    if (names) {
        if (*count < children.size()) return -101;
        for (const std::string& name : children) {
            std::memcpy(names, name.c_str(), name.size() + 1);
            names += name.size() + 1;
        }
    }
    *count = static_cast<u32>(children.size());
    return 0;
}
s32 ISFS_Open(const char* path, u8) {
    opened_paths.push_back(path);
    if (refuse_data && std::string(path).compare(0, kData.size(), kData) == 0) return -102;
    const auto found = nand_files.find(path);
    if (found == nand_files.end()) return -106;
    if (found->second.directory) return -101;
    const s32 fd = handles.empty() ? 1 : handles.rbegin()->first + 1;
    handles[fd] = {path, 0};
    return fd;
}
s32 ISFS_Close(s32 fd) { return handles.erase(fd) ? 0 : -101; }
s32 ISFS_GetFileStats(s32 fd, fstats* stats) {
    if (!handles.count(fd)) return -101;
    stats->file_length = static_cast<u32>(nand_files[handles[fd].path].bytes.size());
    return 0;
}
s32 ISFS_Read(s32 fd, void* data, u32 size) {
    if (!handles.count(fd)) return -101;
    Handle& handle = handles[fd];
    const std::string& bytes = nand_files[handle.path].bytes;
    const std::size_t take = std::min<std::size_t>(size, bytes.size() - handle.offset);
    std::memcpy(data, bytes.data() + handle.offset, take);
    handle.offset += take;
    return static_cast<s32>(take);
}
s32 ISFS_Write(s32 fd, const void* data, u32 size) {
    if (!handles.count(fd) || fail_write) return -101;
    Handle& handle = handles[fd];
    check_write(handle.path);
    nand_files[handle.path].bytes.append(static_cast<const char*>(data), size);
    if (damage_write && size > 0) nand_files[handle.path].bytes.back() ^= 1;
    check_whole();
    return static_cast<s32>(size);
}
s32 ISFS_GetAttr(const char* path, u32* owner, u16* group, u8* flags, u8* owner_perm, u8* group_perm, u8* other_perm) {
    if (refuse_data && std::string(path).compare(0, kData.size(), kData) == 0) return -102;
    const auto entry = nand_files.find(path);
    if (entry == nand_files.end()) return -106;
    *owner = entry->second.owner;
    *group = entry->second.group;
    *flags = 0;
    *owner_perm = *group_perm = 3;
    *other_perm = 0;
    return 0;
}
s32 ISFS_SetAttr(const char* path, u32 owner, u16 group, u8, u8, u8, u8) {
    check_write(path);
    if (!nand_files.count(path)) return -106;
    Entry& entry = nand_files[path];
    // As Dolphin has IOS: only user 0 may change an owner, and a file's only while empty.
    if (caller != 0 && (caller != entry.owner || owner != entry.owner)) return -102;
    if (owner != entry.owner && !entry.directory && !entry.bytes.empty()) return -115;
    entry.owner = owner;
    entry.group = group;
    return 0;
}
s32 ISFS_CreateFile(const char* path, u8, u8, u8, u8) {
    check_write(path);
    if (path == fail_create) return -104;
    if (nand_files.count(path)) return -105;
    nand_files[path] = {false, "", caller, 0};
    return 0;
}
s32 ISFS_GetStats(void* stats) {
    if (!stats_readable) return -101;
    const u32 words[7] = {16 * 1024, free_clusters, 1000, 0, 0, free_entries, 500};
    std::memcpy(stats, words, sizeof(words));
    return 0;
}
s32 ISFS_CreateDir(const char* path, u8 flags, u8 owner, u8 group, u8 other) {
    const s32 result = ISFS_CreateFile(path, flags, owner, group, other);
    if (result >= 0) nand_files[path].directory = true;
    return result;
}
s32 ISFS_Delete(const char* path) {
    check_write(path);
    if (path == fail_delete) return -104;
    const bool there = nand_files.erase(path) != 0;
    check_whole();
    return there ? 0 : -106;
}
// As IOS: a file keeps its name, and replaces one already there.
s32 ISFS_Rename(const char* from, const char* to) {
    check_write(from);
    check_write(to);
    if (renames_until_failure != 0 && --renames_until_failure == 0) return -101;
    if (to == fail_rename_to) {
        fail_rename_to.clear();
        return -101;
    }
    if (!nand_files.count(from)) return -106;
    const auto name = [](const std::string& path) { return path.substr(path.find_last_of('/') + 1); };
    if (!nand_files[from].directory && name(from) != name(to)) return -101;
    nand_files[to] = nand_files[from];
    nand_files.erase(from);
    check_whole();
    return 0;
}

namespace riftwii::wii {
// The list is always loaded here, so the manager's read-on-demand call
// has nothing to do.
bool GameTitleListed(const std::string&, std::string& title) {
    title.clear();
    return true;
}
// The game-name list as the menu has loaded it, made from title_names.
const riftwii::TitleTable* LoadedTitles() {
    static riftwii::TitleTable table;
    table = riftwii::TitleTable{};
    std::string text;
    for (const auto& entry : title_names) text += entry.first + " = " + entry.second + "\n";
    table.add_text(text);
    return &table;
}
s32 NandOpen() { return 0; }
void NandClose() {}
bool open_nand_permissions(const char*) { return true; }
void close_nand_permissions(const char*) {}
void logf(const char*, ...) {}
LoaderSettings& Settings() {
    static LoaderSettings settings;
    return settings;
}
bool mount_usb_nand_folder(const std::string&, std::string&, std::string&) { return false; }
void unmount_usb_nand_folder() {}
}  // namespace riftwii::wii

void gx_folders() {
    // USB Loader GX's per-game settings: a last record exactly the reader's
    // buffer long (20 KiB less its terminator), with no newline, is still
    // whole, so its folder is offered.
    reset();
    fs::create_directories("sd:/custom");
    const std::string tail = "NandEmuPath:sd:/custom;";
    std::string record = "game:RMCE01 = Pad:";
    record += std::string(20 * 1024 - 1 - record.size() - tail.size() - 1, 'a');
    record += ";" + tail;
    CHECK(record.size() == 20 * 1024 - 1);
    fs::create_directories("sd:/apps/usbloader_gx");
    {
        std::ofstream file("sd:/apps/usbloader_gx/GXGameSettings.cfg", std::ios::binary);
        file << "game:RSBE01 = Pad:a;\n" << record;
    }
    const std::vector<std::string> folders = emunand_manager_folders();
    CHECK(std::count(folders.begin(), folders.end(), std::string("sd:/custom")) == 1);
    fs::remove_all("sd:/apps");
    fs::remove_all("sd:/custom");
}

// A WiiWare title with one shared content, in kRoot, for the copy tests.
const std::string kShared = std::string(20 * 1024, 'S');

void shared_title_in_source() {
    const Sha1Digest digest = sha1(reinterpret_cast<const std::uint8_t*>(kShared.data()), kShared.size());
    std::string tmd = channel_metadata(kTitle);
    tmd[0x1E4 + 6] = '\x80';                            // type 0x8001: shared
    tmd[0x1E4 + 7] = '\x01';
    tmd[0x1E4 + 8 + 6] = static_cast<char>(kShared.size() >> 8);
    std::memcpy(&tmd[0x1E4 + 16], digest.data(), digest.size());
    card_file("/title/00010001/57424d45/content/title.tmd", tmd);
    card_file("/ticket/00010001/57424d45.tik", std::string(0x2A4, 'T'));
    card_file("/shared1/00000005.app", kShared);
    card_file("/shared1/content.map", "00000005" + std::string(reinterpret_cast<const char*>(digest.data()), 20));
}

void shared_content_copies() {
    const std::string destination = "sd:/nands/02";
    const Sha1Digest digest = sha1(reinterpret_cast<const std::uint8_t*>(kShared.data()), kShared.size());
    const std::string listed = "00000000" + std::string(reinterpret_cast<const char*>(digest.data()), 20);
    std::string error;
    bool already = false;

    // The destination lists the content, but its file has the right size
    // and the wrong bytes (a damaged card): it is copied again, under the
    // same name, and the list is left alone.
    reset();
    shared_title_in_source();
    card_file("/shared1/content.map", listed, destination);
    card_file("/shared1/00000000.app", std::string(kShared.size(), 'X'), destination);
    CHECK(emunand_manager_copy_title(kRoot, "sd:/nands/02", kTitle, already, error));
    CHECK(!already);
    CHECK(card_read("/shared1/00000000.app", destination) == kShared);
    CHECK(card_read("/shared1/content.map", destination) == listed);
    CHECK(fs::exists("sd:/nands/02/ticket/00010001/57424d45.tik"));

    // The listed file is there whole: used as it is, nothing else added.
    fs::remove_all("sd:/nands/02/title");
    CHECK(emunand_manager_copy_title(kRoot, "sd:/nands/02", kTitle, already, error));
    CHECK(card_read("/shared1/content.map", destination) == listed);
    CHECK(!fs::exists("sd:/nands/02/shared1/00000001.app"));

    // A second copy is refused and says so.
    CHECK(!emunand_manager_copy_title(kRoot, "sd:/nands/02", kTitle, already, error));
    CHECK(already);

    // The listed name can't be read as a file (a folder in its place) nor
    // written over: the copy fails, and the title folder and the ticket it
    // had made are taken out again.
    reset();
    shared_title_in_source();
    card_file("/shared1/content.map", listed, destination);
    fs::create_directories("sd:/nands/02/shared1/00000000.app/inside");
    CHECK(!emunand_manager_copy_title(kRoot, "sd:/nands/02", kTitle, already, error));
    CHECK(!already);
    CHECK(!fs::exists("sd:/nands/02/title/00010001/57424d45"));
    CHECK(!fs::exists("sd:/nands/02/ticket/00010001/57424d45.tik"));
    CHECK(card_read("/shared1/content.map", destination) == listed);
}

int main() {
    save_transfers();
    refused_and_failed_writes();
    deletion_and_system_files();
    protected_deletes();
    listed_title_names();
    mii_transfers();
    gx_folders();
    shared_content_copies();
    CHECK(!escaped && handles.empty());
    return failures ? 1 : 0;
}
