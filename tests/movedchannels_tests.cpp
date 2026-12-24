// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the production startup cleanup with real card files and mocked NAND.
#include "movedchannels.hpp"

#include <gccore.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>

#include "riftwii/sha1.hpp"
#include "riftwii/wiicrypt.hpp"

namespace {
namespace fs = std::filesystem;
using namespace riftwii;
using namespace riftwii::wii;

unsigned failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::cerr << "Line " << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

constexpr u64 kTitle = 0x0001000157424d45ull;
constexpr const char* kList = "sd:/riftwii/staged_channels.txt";
constexpr const char* kOld = "sd:/riftwii/staged_channels.old";
constexpr const char* kNew = "sd:/riftwii/staged_channels.new";
constexpr const char* kReady = "sd:/riftwii/staged_channels.ready";
constexpr const char* kCardFile = "sd:/private/wii/title/WBME/content.bin";
constexpr const char* kNotes = "sd:/riftwii/staged_channels.sums";
const std::string first_path = nand_content_path(kTitle, 0x10);
const std::string second_path = nand_content_path(kTitle, 0x11);
std::vector<u8> stored_tmd;
std::vector<std::string> deleted;
// Deletes in RiftWii's folder in /tmp, where a copy waits until it is whole.
std::vector<std::string> unfinished_deleted;
s32 rename_result = 0;
s32 close_result = 0;
u32 free_clusters = 100;
bool stats_readable = true;
s32 nand_result = 0;
s32 delete_result = 0;
bool fail_rename = false;
bool have_key = true;
bool permission_check_found = true;
u8 nand_attribute = 0x52;
s32 attr_result = 0;
unsigned create_calls = 0;
// Whether ISFS_CreateFile makes the file (staging then copies into it).
bool create_ok = false;
// The log's lines, for the tests that check which check cleanup ran.
std::vector<std::string> log_lines;
// NAND files that ISFS_Open finds, by path, and the one open for reading.
std::map<std::string, std::string> nand_files;
std::string open_path;
std::size_t read_at = 0;
// The mocked console key (ConsoleBackupKey below) and each content's bytes.
const u8 kKey[16] = {1};
const std::string plain[2] = {std::string(16, 'A'), std::string(16, 'B')};

void put_be(std::vector<u8>& bytes, std::size_t offset, u64 value, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
        bytes[offset + count - i - 1] = static_cast<u8>(value >> (8 * i));
    }
}

void write_file(const char* path, const std::string& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    file.close();
    CHECK(file.good());
}

std::string read_file(const char* path) {
    std::ifstream file(path, std::ios::binary);
    CHECK(file.good());
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

void reset_files() {
    // CTest gives this suite a private directory; only its fixtures live here.
    fs::remove_all("sd:");
    fs::create_directories("sd:/riftwii");
    fs::create_directories("sd:/private/wii/title/WBME");
    deleted.clear();
    nand_result = 0;
    delete_result = 0;
    fail_rename = false;
    have_key = true;
    permission_check_found = true;
    nand_attribute = 0x52;
    attr_result = 0;
    unfinished_deleted.clear();
    rename_result = close_result = 0;
    free_clusters = 100;
    stats_readable = true;
    create_calls = 0;
    create_ok = false;
    log_lines.clear();
    nand_files.clear();
}

// `bk` is where the "Bk" header lands: right after part A, as with no
// icon, or further on, as after a bigger icon.
void make_card_file(bool include_second = true, bool damaged = false, std::size_t bk = 0x640) {
    stored_tmd.assign(0x1e4 + 2 * 36, 0);
    put_be(stored_tmd, 0x18c, kTitle, 8);
    put_be(stored_tmd, 0x1de, 2, 2);
    for (unsigned i = 0; i < 2; ++i) {
        const std::size_t record = 0x1e4 + i * 36;
        put_be(stored_tmd, record, 0x10 + i, 4);
        put_be(stored_tmd, record + 4, i, 2);
        put_be(stored_tmd, record + 6, 1, 2);
        put_be(stored_tmd, record + 8, 16, 8);
        const Sha1Digest hash = sha1(reinterpret_cast<const u8*>(plain[i].data()), plain[i].size());
        std::memcpy(stored_tmd.data() + record + 16, hash.data(), hash.size());
    }
    const std::size_t tmd_offset = bk + 0x80;
    const std::size_t data_offset = (tmd_offset + stored_tmd.size() + 63) & ~std::size_t(63);
    const std::size_t data_size = include_second ? 0x80 : 0x40;
    std::vector<u8> bytes(data_offset + data_size + 0x340, 0);
    put_be(bytes, bk, 0x70426b0001ull, 8);
    put_be(bytes, bk + 8, 1, 4);
    put_be(bytes, bk + 0x14, stored_tmd.size(), 4);
    put_be(bytes, bk + 0x18, data_size, 4);
    put_be(bytes, bk + 0x1c, bytes.size() - bk, 4);
    bytes[bk + 0x20] = include_second ? 3 : 1;
    std::memcpy(bytes.data() + tmd_offset, stored_tmd.data(), stored_tmd.size());
    // Each included content, encrypted with the mocked console key, in its
    // own 64-byte-aligned slot. Cleanup decrypts it to its hash.
    for (unsigned i = 0; i < (include_second ? 2u : 1u); ++i) {
        u8 iv[16] = {};
        iv[1] = static_cast<u8>(i);
        u8* slot = bytes.data() + data_offset + i * 0x40;
        Aes128(kKey).cbc_encrypt(iv, reinterpret_cast<const u8*>(plain[i].data()), slot, plain[i].size());
    }
    if (damaged) bytes[data_offset] ^= 1;
    write_file(kCardFile, std::string(bytes.begin(), bytes.end()));
}

void test_missing_and_unreadable_card() {
    reset_files();
    write_file(kList, first_path + "\n");
    UnstageMovedChannels();
    CHECK(deleted.empty());
    CHECK(read_file(kList) == first_path + "\n");

    write_file(kCardFile, "damaged");
    UnstageMovedChannels();
    CHECK(deleted.empty());
    CHECK(read_file(kList) == first_path + "\n");

    make_card_file();
    have_key = false;
    UnstageMovedChannels();
    CHECK(deleted.empty());
    CHECK(read_file(kList) == first_path + "\n");

    have_key = true;
    UnstageMovedChannels();
    CHECK(deleted == std::vector<std::string>{first_path});
    CHECK(!fs::exists(kList));
}

void test_verified_content_only() {
    reset_files();
    make_card_file(false);
    write_file(kList, first_path + "\n" + second_path + "\n");
    UnstageMovedChannels();
    CHECK(deleted == std::vector<std::string>{first_path});
    CHECK(!fs::exists(kList));

    write_file(kList, first_path + "\n");
    deleted.clear();
    nand_attribute = 0;
    UnstageMovedChannels();
    CHECK(deleted.empty());
    CHECK(!fs::exists(kList));
}

void test_damaged_card_keeps_copy() {
    // With the card's copy damaged, the Wii's copy is the only good one.
    reset_files();
    make_card_file(true, true);
    write_file(kList, first_path + "\n");
    UnstageMovedChannels();
    CHECK(deleted.empty());
    CHECK(read_file(kList) == first_path + "\n");
}

void test_header_found_in_any_piece() {
    // The header is looked for 64 KiB at a time. Wherever it lies in the
    // first 1 MiB, including across the end of a piece, the card file
    // opens and cleanup removes the Wii's copy.
    for (const std::size_t bk : {std::size_t(0xff40), std::size_t(0xff80), std::size_t(0xffc0),
                                 std::size_t(0x10000), std::size_t(0x1ffc0), std::size_t(0xfff80)}) {
        reset_files();
        make_card_file(true, false, bk);
        write_file(kList, first_path + "\n");
        UnstageMovedChannels();
        CHECK(deleted == std::vector<std::string>{first_path});
        CHECK(!fs::exists(kList));
    }
    // Past the first 1 MiB it is not looked for, as before: the file is
    // not used and the Wii's copy stays.
    reset_files();
    make_card_file(true, false, 0x100000);
    write_file(kList, first_path + "\n");
    UnstageMovedChannels();
    CHECK(deleted.empty());
    CHECK(read_file(kList) == first_path + "\n");
}

// Whether the log has a line containing `text`.
bool logged(const std::string& text) {
    for (const std::string& line : log_lines)
        if (line.find(text) != std::string::npos) return true;
    return false;
}

// Flips the bits `flip` of the card file's byte at `offset`.
void change_card_file(std::size_t offset, u8 flip) {
    std::string bytes = read_file(kCardFile);
    bytes[offset] = static_cast<char>(bytes[offset] ^ flip);
    write_file(kCardFile, bytes);
}

// Where make_card_file puts content `index`'s encrypted bytes.
std::size_t card_content_offset(unsigned index) {
    const std::size_t data_offset = (0x640 + 0x80 + stored_tmd.size() + 63) & ~std::size_t(63);
    return data_offset + index * 0x40;
}

void stage_both() {
    reset_files();
    make_card_file();
    create_ok = true;
    std::string error;
    CHECK(stage_moved_channel(kTitle, {}, error));
    CHECK(nand_files[first_path] == plain[0]);
    CHECK(nand_files[second_path] == plain[1]);
    deleted.clear();
    log_lines.clear();
}

void test_staging_notes_card_copies() {
    // Staging notes each copy it made and checked, and the next start
    // confirms the card's copies by those notes, without decrypting them.
    stage_both();
    std::ifstream notes(kNotes);
    std::string line;
    std::vector<StagedCardCheck> noted;
    while (std::getline(notes, line)) {
        StagedCardCheck check;
        CHECK(parse_staged_card_check(line, check));
        noted.push_back(check);
    }
    notes.close();
    CHECK(noted.size() == 2);
    if (noted.size() == 2) {
        CHECK(noted[0].path == first_path);
        CHECK(noted[0].console_id == 1);
        CHECK(noted[0].key_check == content_key_check(kKey));
        CHECK(noted[0].index == 0);
        CHECK(noted[1].index == 1);
        CHECK(noted[0].offset == card_content_offset(0));
        CHECK(noted[0].size == 16);
        CHECK(noted[1].path == second_path);
    }
    UnstageMovedChannels();
    CHECK(deleted == (std::vector<std::string>{first_path, second_path}));
    CHECK(logged("(2 with staging's note)"));
    CHECK(logged("2 card copy(ies) confirmed by staging's note, 0 read back in full"));
    CHECK(!fs::exists(kList));
    CHECK(!fs::exists(kNotes));
}

void test_card_damaged_after_staging() {
    // The card's first copy is damaged after staging: its note no longer
    // matches, the full read finds the damage, and the Wii's copy stays
    // with its note. The second, untouched, goes by its note.
    stage_both();
    change_card_file(card_content_offset(0), 1);
    UnstageMovedChannels();
    CHECK(deleted == std::vector<std::string>{second_path});
    CHECK(logged("1 card copy(ies) confirmed by staging's note, 1 read back in full"));
    CHECK(read_file(kList) == first_path + "\n");
    StagedCardCheck kept;
    std::string notes = read_file(kNotes);
    CHECK(!notes.empty() && notes.back() == '\n');
    if (!notes.empty()) notes.pop_back();
    CHECK(parse_staged_card_check(notes, kept) && kept.path == first_path);

    // Still damaged at the next start: kept again.
    deleted.clear();
    UnstageMovedChannels();
    CHECK(deleted.empty());
    CHECK(read_file(kList) == first_path + "\n");

    // A change in the gap between two contents is in neither: both
    // still go by their notes.
    stage_both();
    change_card_file(card_content_offset(0) + 0x20, 1);
    UnstageMovedChannels();
    CHECK(deleted == (std::vector<std::string>{first_path, second_path}));
    CHECK(logged("2 card copy(ies) confirmed by staging's note, 0 read back in full"));
}

void test_notes_that_do_not_fit() {
    // A note for another place, console or hash, a damaged notes file, or
    // none: each copy is read back in full, as before notes.
    stage_both();
    std::string notes = read_file(kNotes);
    notes[notes.size() - 2] = notes[notes.size() - 2] == '0' ? '1' : '0';  // the second note's hash
    write_file(kNotes, notes);
    UnstageMovedChannels();
    CHECK(deleted == (std::vector<std::string>{first_path, second_path}));
    CHECK(logged("1 card copy(ies) confirmed by staging's note, 1 read back in full"));

    // Another key for the same console (a keys.bin replaced since): the
    // note was made with the first key, so it does not count, and the full
    // check with this key fails and keeps both copies.
    stage_both();
    have_key = false;
    std::string keys(0x400, '\0');
    keys[0x100 + 0x24 + 3] = 1;     // console 1, as the card file says
    keys[0x100 + 0x68] = 2;         // but not the key that wrote it
    write_file("sd:/keys.bin", keys);
    UnstageMovedChannels();
    CHECK(deleted.empty());
    CHECK(logged("0 card copy(ies) confirmed by staging's note, 2 read back in full"));
    have_key = true;

    // A note for another index (where decrypting starts) does not count.
    stage_both();
    notes = read_file(kNotes);
    notes[first_path.size() + 1 + 2 * 9 + 7] = '5';  // the first note's index
    write_file(kNotes, notes);
    UnstageMovedChannels();
    CHECK(deleted == (std::vector<std::string>{first_path, second_path}));
    CHECK(logged("1 card copy(ies) confirmed by staging's note, 1 read back in full"));

    // Nor one for another size: the hash covers that much of the bytes.
    stage_both();
    notes = read_file(kNotes);
    notes[first_path.size() + 1 + 4 * 9 + 7] = '1';  // the first note's size, 16 to 17
    write_file(kNotes, notes);
    UnstageMovedChannels();
    CHECK(deleted == (std::vector<std::string>{first_path, second_path}));
    CHECK(logged("1 card copy(ies) confirmed by staging's note, 1 read back in full"));

    // Two notes for one path, whichever comes first: neither counts, even
    // the right one, and that copy is read back in full.
    stage_both();
    notes = read_file(kNotes);
    const std::string first_note = notes.substr(0, notes.find('\n') + 1);
    const std::string second_note = notes.substr(first_note.size());
    std::string stale = first_note;
    stale[stale.size() - 2] = stale[stale.size() - 2] == '0' ? '1' : '0';
    for (const std::string& both : {stale + first_note, first_note + stale, first_note + first_note}) {
        stage_both();
        write_file(kNotes, both + second_note);
        UnstageMovedChannels();
        CHECK(deleted == (std::vector<std::string>{first_path, second_path}));
        CHECK(logged("1 card copy(ies) confirmed by staging's note, 1 read back in full"));
    }

    // A whole note inside a longer line, or before a NUL and more on its
    // line, is damage: only whole lines count.
    const std::string note_alone = first_note.substr(0, first_note.size() - 1);
    for (const std::string& damaged : {std::string(191, 'x') + first_note,
                                       note_alone + std::string(1, '\0') + "junk\n",
                                       note_alone + "junk\n"}) {
        stage_both();
        write_file(kNotes, damaged + second_note);
        UnstageMovedChannels();
        CHECK(deleted == (std::vector<std::string>{first_path, second_path}));
        CHECK(logged("1 card copy(ies) confirmed by staging's note, 1 read back in full"));
    }
    // The same note on its own line (Windows line ends too) still counts.
    stage_both();
    write_file(kNotes, note_alone + "\r\n" + second_note);
    UnstageMovedChannels();
    CHECK(logged("2 card copy(ies) confirmed by staging's note, 0 read back in full"));

    stage_both();
    write_file(kNotes, "not a note\n");
    UnstageMovedChannels();
    CHECK(deleted == (std::vector<std::string>{first_path, second_path}));
    CHECK(logged("0 card copy(ies) confirmed by staging's note, 2 read back in full"));
    CHECK(!fs::exists(kNotes));

    // A notes file cut off mid-line: staging's next note starts its own line.
    reset_files();
    make_card_file();
    create_ok = true;
    write_file(kNotes, "/title/00010001/57424d45/cont");
    std::string error;
    CHECK(stage_moved_channel(kTitle, {}, error));
    deleted.clear();
    log_lines.clear();
    UnstageMovedChannels();
    CHECK(deleted == (std::vector<std::string>{first_path, second_path}));
    CHECK(logged("2 card copy(ies) confirmed by staging's note, 0 read back in full"));
}

void test_no_note_without_a_check() {
    // A card copy that fails its hash check while staging gets no note.
    reset_files();
    make_card_file(true, true);
    create_ok = true;
    std::string error;
    CHECK(!stage_moved_channel(kTitle, {}, error));
    CHECK(error.find("does not match its hash") != std::string::npos);
    CHECK(!fs::exists(kNotes) || read_file(kNotes).empty());

    // A full notes file takes no more: staging says so, and the next start
    // reads both copies back in full.
    reset_files();
    make_card_file();
    create_ok = true;
    std::string full;
    while (full.size() < 64 * 1024 - 100) full += std::string(99, 'x') + "\n";
    write_file(kNotes, full);
    CHECK(stage_moved_channel(kTitle, {}, error));
    CHECK(read_file(kNotes) == full);
    CHECK(logged("no note was kept for " + first_path));
    deleted.clear();
    log_lines.clear();
    UnstageMovedChannels();
    CHECK(deleted == (std::vector<std::string>{first_path, second_path}));
    CHECK(logged("(0 with staging's note)"));
    CHECK(logged("0 card copy(ies) confirmed by staging's note, 2 read back in full"));
    CHECK(!fs::exists(kNotes));
}

void test_staging_checks_nand_files() {
    // A file ES installed that cannot be read is not replaced.
    reset_files();
    make_card_file();
    nand_attribute = 0;
    std::string error;
    CHECK(!stage_moved_channel(kTitle, {}, error));
    CHECK(error.find("could not be read") != std::string::npos);
    CHECK(create_calls == 0);
    CHECK(deleted.empty());

    // Nor one whose attributes cannot be read.
    reset_files();
    make_card_file();
    attr_result = -102;
    error.clear();
    CHECK(!stage_moved_channel(kTitle, {}, error));
    CHECK(error.find("could not be checked") != std::string::npos);
    CHECK(create_calls == 0);
    CHECK(deleted.empty());

    // RiftWii's copies from an earlier start are used when their bytes are
    // the contents'.
    reset_files();
    make_card_file();
    nand_files[first_path] = plain[0];
    nand_files[second_path] = plain[1];
    error.clear();
    CHECK(stage_moved_channel(kTitle, {}, error));
    CHECK(create_calls == 0);
    CHECK(deleted.empty());

    // At the right size with the wrong bytes, a copy is made again.
    nand_files[first_path] = std::string(16, 'Z');
    CHECK(!stage_moved_channel(kTitle, {}, error));  // the mock refuses to create it
    CHECK(create_calls == 1);
    CHECK(deleted == std::vector<std::string>{first_path});
}

const std::string first_unfinished = "/tmp/riftwii/00000010.app";

// A copy that can't be finished leaves nothing, in the title or in /tmp.
void test_unfinished_copies() {
    for (int step = 0; step < 2; ++step) {
        reset_files();
        make_card_file();
        create_ok = true;
        if (step == 0) rename_result = -101;
        if (step == 1) close_result = -1;
        std::string error;
        CHECK(!stage_moved_channel(kTitle, {}, error));
        CHECK(error.find("could not be finished") != std::string::npos);
        CHECK(nand_files.empty());
    }

    // One a start cut short left goes at the next start, with its path.
    reset_files();
    make_card_file();
    write_file(kList, first_path + "\n");
    nand_files[first_unfinished] = "part";
    attr_result = -106;  // the title's folder has no such file
    UnstageMovedChannels();
    CHECK(nand_files.empty() && deleted.empty());
    CHECK(unfinished_deleted == std::vector<std::string>{first_unfinished});
    CHECK(!fs::exists(kList));
}

void test_room_on_the_wii() {
    // Two contents of one cluster each.
    reset_files();
    make_card_file();
    create_ok = true;
    free_clusters = 1;
    std::string error;
    attr_result = -106;
    CHECK(!stage_moved_channel(kTitle, {}, error));
    CHECK(error.find("too little free space") != std::string::npos);
    CHECK(create_calls == 0 && deleted.empty() && !fs::exists(kList));
    free_clusters = 2;
    error.clear();
    CHECK(stage_moved_channel(kTitle, {}, error));

    // A wrong copy of RiftWii's own makes room when it goes.
    reset_files();
    make_card_file();
    create_ok = true;
    free_clusters = 1;
    nand_files[first_path] = std::string(16, 'Z');
    CHECK(stage_moved_channel(kTitle, {}, error));

    // Unreadable free space does not stop a copy that would fit.
    reset_files();
    make_card_file();
    create_ok = true;
    stats_readable = false;
    CHECK(stage_moved_channel(kTitle, {}, error));
}

void test_nand_failures_keep_list() {
    reset_files();
    make_card_file();
    write_file(kList, first_path + "\n");
    nand_result = -1;
    UnstageMovedChannels();
    CHECK(deleted.empty());
    CHECK(read_file(kList) == first_path + "\n");

    nand_result = 0;
    delete_result = -1;
    UnstageMovedChannels();
    CHECK(read_file(kList) == first_path + "\n");
}

void test_cleanup_without_permission_patch() {
    // An IOS without the check to open (Dolphin's) still lets RiftWii remove
    // the copies it was let write; one that refuses keeps them listed.
    reset_files();
    make_card_file();
    write_file(kList, first_path + "\n");
    permission_check_found = false;
    UnstageMovedChannels();
    CHECK(deleted == std::vector<std::string>{first_path});
    CHECK(!fs::exists(kList));

    write_file(kList, first_path + "\n");
    deleted.clear();
    delete_result = -102;  // ISFS_EPERM
    UnstageMovedChannels();
    CHECK(read_file(kList) == first_path + "\n");
}

void test_rewrite_failure_keeps_both_lists() {
    reset_files();
    write_file(kList, first_path + "\n");
    write_file(kOld, second_path + "\n");
    fs::create_directory(kNew);  // the replacement cannot be opened
    write_file("sd:/riftwii/staged_channels.new/block", "keep the directory nonempty");
    UnstageMovedChannels();
    CHECK(deleted.empty());
    CHECK(read_file(kList) == first_path + "\n");
    CHECK(read_file(kOld) == second_path + "\n");

    fs::remove_all(kNew);
    UnstageMovedChannels();
    CHECK(read_file(kList) == first_path + "\n" + second_path + "\n");
    CHECK(!fs::exists(kOld));
    CHECK(!fs::exists(kReady));
    make_card_file();
    UnstageMovedChannels();
    CHECK(deleted == (std::vector<std::string>{first_path, second_path}));
    CHECK(!fs::exists(kList));
    CHECK(!fs::exists(kOld));
}

void test_merge_and_legacy_overflow() {
    reset_files();
    std::string large;
    while (large.size() <= 64 * 1024) large += first_path + "\r\n";
    large += second_path + "\n";
    write_file(kList, large);
    write_file(kOld, second_path + "\n" + first_path + "\n");
    UnstageMovedChannels();
    CHECK(deleted.empty());
    CHECK(read_file(kList) == first_path + "\n" + second_path + "\n");
    CHECK(!fs::exists(kOld));
    CHECK(!fs::exists(kReady));
}

void test_ready_publication_recovery() {
    // A closed replacement can survive with both originals, or after the
    // main list was removed. It supersedes their already-cleaned entries.
    for (bool have_main : {false, true}) {
        reset_files();
        if (have_main) write_file(kList, first_path + "\n");
        write_file(kOld, first_path + "\n");
        write_file(kReady, second_path + "\n");
        write_file(kNew, "unfinished");
        UnstageMovedChannels();
        CHECK(read_file(kList) == second_path + "\n");
        CHECK(!fs::exists(kOld));
        CHECK(!fs::exists(kReady));
        CHECK(!fs::exists(kNew));
    }
}

void test_unreadable_list_is_preserved() {
    reset_files();
    const std::string too_large(4 * 1024 * 1024 + 1, '\n');
    write_file(kList, too_large);
    write_file(kOld, first_path + "\n");
    UnstageMovedChannels();
    CHECK(deleted.empty());
    CHECK(read_file(kList) == too_large);
    CHECK(read_file(kOld) == first_path + "\n");
}

void test_append_limit_and_unfinished_line() {
    constexpr std::size_t limit = 64 * 1024;
    const std::size_t entry_bytes = first_path.size() + 1;
    for (std::size_t spare : {entry_bytes, entry_bytes - 1, std::size_t(0)}) {
        reset_files();
        make_card_file();
        const std::string original(limit - spare, '\n');
        write_file(kList, original);
        std::string error;
        CHECK(!stage_moved_channel(kTitle, {}, error));
        if (spare == entry_bytes) {
            CHECK(create_calls == 1);
            CHECK(fs::file_size(kList) == limit);
        } else {
            CHECK(create_calls == 0);
            CHECK(error.find("cleanup list is full") != std::string::npos);
            CHECK(read_file(kList) == original);
        }
    }

    reset_files();
    make_card_file();
    write_file(kList, "unfinished");
    std::string error;
    CHECK(!stage_moved_channel(kTitle, {}, error));
    CHECK(create_calls == 0);
    CHECK(error.find("unfinished line") != std::string::npos);
    CHECK(read_file(kList) == "unfinished");

    write_file(kList, "");
    write_file(kReady, first_path + "\n");
    CHECK(!stage_moved_channel(kTitle, {}, error));
    CHECK(create_calls == 0);
    CHECK(error.find("could not be published") != std::string::npos);
}

#ifdef RIFTWII_TEST_WRAP_RENAME
void test_publication_and_rollback_failure() {
    reset_files();
    write_file(kList, first_path + "\n");
    fail_rename = true;
    UnstageMovedChannels();
    CHECK(read_file(kReady) == first_path + "\n");
    CHECK(!fs::exists(kList));

    fail_rename = false;
    UnstageMovedChannels();
    CHECK(read_file(kList) == first_path + "\n");
    CHECK(!fs::exists(kOld));
    CHECK(!fs::exists(kReady));
}
#endif

}  // namespace

// Simulate FAT rename failures without depending on host permissions.
#ifdef RIFTWII_TEST_WRAP_RENAME
extern "C" int __real_rename(const char* from, const char* to);
extern "C" int __wrap_rename(const char* from, const char* to) {
    if (fail_rename && std::strcmp(to, kList) == 0) return -1;
    return __real_rename(from, to);
}
#endif

s32 ES_GetStoredTMDSize(u64, u32* size) {
    *size = static_cast<u32>(stored_tmd.size());
    return 0;
}
s32 ES_GetStoredTMD(u64, signed_blob* data, u32 size) {
    CHECK(size == stored_tmd.size());
    std::memcpy(data, stored_tmd.data(), size);
    return 0;
}
s32 ISFS_Open(const char* path, u8) {
    if (nand_files.count(path) == 0) return -106;
    open_path = path;
    read_at = 0;
    return 3;
}
s32 ISFS_Close(s32) { return close_result; }
s32 ISFS_GetFileStats(s32, fstats* stats) {
    stats->file_length = static_cast<u32>(nand_files[open_path].size());
    return 0;
}
s32 ISFS_Read(s32, void* data, u32 size) {
    const std::string& file = nand_files[open_path];
    const std::size_t piece = std::min<std::size_t>(size, file.size() - read_at);
    std::memcpy(data, file.data() + read_at, piece);
    read_at += piece;
    return static_cast<s32>(piece);
}
s32 ISFS_GetAttr(const char*, u32*, u16*, u8* attribute, u8*, u8*, u8*) {
    *attribute = nand_attribute;
    return attr_result;
}
s32 ISFS_Delete(const char* path) {
    if (std::string(path).compare(0, 13, "/tmp/riftwii/") == 0) {
        unfinished_deleted.emplace_back(path);
        return delete_result < 0 ? delete_result : nand_files.erase(path) ? 0 : -106;
    }
    deleted.emplace_back(path);
    return delete_result;
}
s32 ISFS_CreateFile(const char* path, u8, u8, u8, u8) {
    ++create_calls;
    if (!create_ok) return -1;
    nand_files[path].clear();
    return 0;
}
s32 ISFS_Write(s32, const void* data, u32 size) {
    if (!create_ok) return -1;
    // Never a part of a file in the title's own folder.
    CHECK(open_path.compare(0, 13, "/tmp/riftwii/") == 0);
    nand_files[open_path].append(static_cast<const char*>(data), size);
    return static_cast<s32>(size);
}

s32 ISFS_CreateDir(const char* path, u8, u8, u8, u8) {
    CHECK(std::string(path) == "/tmp/riftwii");
    return -105;  // there from an earlier start
}
// As IOS: a file keeps its name.
s32 ISFS_Rename(const char* from, const char* to) {
    const auto name = [](const std::string& path) { return path.substr(path.find_last_of('/') + 1); };
    if (rename_result < 0) return rename_result;
    if (nand_files.count(from) == 0) return -106;
    if (name(from) != name(to)) return -101;
    nand_files[to] = nand_files[from];
    nand_files.erase(from);
    return 0;
}
s32 ISFS_GetStats(void* stats) {
    if (!stats_readable) return -101;
    const u32 words[7] = {16 * 1024, free_clusters, 0, 0, 0, 100, 0};
    std::memcpy(stats, words, sizeof words);
    return 0;
}

namespace riftwii::wii {
s32 NandOpen() { return nand_result; }
void NandClose() {}
bool open_nand_permissions(const char*) { return permission_check_found; }
void close_nand_permissions(const char*) {}
void logf(const char* format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    log_lines.emplace_back(line);
}
void LogSync() {}
bool ConsoleBackupKey(BackupKey& out) {
    out.console_id = 1;
    out.prng[0] = 1;
    return have_key;
}
}  // namespace riftwii::wii

int main() {
    test_missing_and_unreadable_card();
    test_verified_content_only();
    test_damaged_card_keeps_copy();
    test_header_found_in_any_piece();
    test_staging_notes_card_copies();
    test_card_damaged_after_staging();
    test_notes_that_do_not_fit();
    test_no_note_without_a_check();
    test_staging_checks_nand_files();
    test_unfinished_copies();
    test_room_on_the_wii();
    test_nand_failures_keep_list();
    test_cleanup_without_permission_patch();
    test_rewrite_failure_keeps_both_lists();
    test_merge_and_legacy_overflow();
    test_ready_publication_recovery();
    test_unreadable_list_is_preserved();
    test_append_limit_and_unfinished_line();
#ifdef RIFTWII_TEST_WRAP_RENAME
    test_publication_and_rollback_failure();
#endif
    fs::remove_all("sd:");
    return failures ? 1 : 0;
}
