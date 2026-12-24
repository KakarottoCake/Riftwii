// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "movedchannels.hpp"

#include <gccore.h>
#include <malloc.h>

#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>

#include "boot.hpp"
#include "log.hpp"
#include "nanduse.hpp"
#include "nandpermissions.hpp"
#include "otpkey.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/nandspace.hpp"
#include "riftwii/sha1.hpp"
#include "riftwii/zipread.hpp"

namespace riftwii::wii {
namespace {

// Read, decrypted and written this much at a time.
constexpr std::size_t kChunkBytes = 64 * 1024;
// A content.bin is a channel's contents (the Shop's biggest were a few
// hundred MB); past this its offsets would not fit the card's file API.
constexpr long kMaxFileBytes = 0x7FFFFFFF;
// BootMii puts a Wii's keys here when it backs up its NAND.
constexpr const char* kBootMiiKeys = "sd:/keys.bin";
constexpr const char* kStagedList = "sd:/riftwii/staged_channels.txt";
// Older rewrites left a backup here. Both copies are read and merged
// before a replacement is published, so neither copy can lose a path.
constexpr const char* kStagedNew = "sd:/riftwii/staged_channels.new";
constexpr const char* kStagedOld = "sd:/riftwii/staged_channels.old";
// Only a complete, closed .new is renamed here. At start this publication
// is finished before another rewrite or append can change the list.
constexpr const char* kStagedReady = "sd:/riftwii/staged_channels.ready";
// Staging's notes on the card's copies it checked (StagedCardCheck), one
// line each. Only a shortcut for cleanup: a note proves only what still
// matches it, and a missing or damaged one costs a full read of the
// card's copy, so this file needs none of the staged list's care. It
// guards against damage, not against someone writing to the card on
// purpose: a note made up to fit damaged bytes would pass, but whoever can
// write it can as well replace RiftWii itself, which the card also holds.
constexpr const char* kStagedChecks = "sd:/riftwii/staged_channels.sums";
// About 460 notes; a fuller file is not added to or read.
constexpr long kMaxChecksBytes = 64 * 1024;
constexpr std::size_t kMaxKeysBytes = 0x400;
constexpr std::size_t kMaxStagedListBytes = 64 * 1024;
// Read older lists that grew past the append limit, without accepting an
// unbounded file from the card. A failed read leaves every copy intact.
constexpr long kMaxStagedReadBytes = 4 * 1024 * 1024;
// The FS attribute byte of each content file staging creates. ES makes the
// ones it installs (the Wii Menu moving a channel back among them) with 0,
// so a file with this one is RiftWii's copy: the cleanup removes no other,
// whatever the list on the card names.
constexpr u8 kStagedAttribute = 0x52;
// Each copy is written here first, under its own name, and moved to the
// title's folder once it is whole (IOS moves a file only under the name it
// has). A start cut short then leaves nothing half written in the title.
constexpr const char* kUnfinishedFolder = "/tmp/riftwii";
std::string unfinished_path(const std::string& path) {
    return kUnfinishedFolder + path.substr(path.find_last_of('/'));
}

using AlignedBuffer = std::unique_ptr<u8, decltype(&std::free)>;
AlignedBuffer aligned(std::size_t bytes) {
    return AlignedBuffer(static_cast<u8*>(memalign(32, (bytes + 31) & ~std::size_t(31))), &std::free);
}

bool read_at(FILE* file, std::uint64_t offset, std::uint8_t* out, std::size_t length) {
    return std::fseek(file, static_cast<long>(offset), SEEK_SET) == 0 && std::fread(out, 1, length, file) == length;
}

// The key for a content.bin written by the console `console_id`.
bool key_for(std::uint32_t console_id, BackupKey& out, std::string& error) {
    BackupKey own;
    const bool have_own = ConsoleBackupKey(own);
    if (have_own && own.console_id == console_id) {
        out = own;
        return true;
    }
    if (FILE* file = std::fopen(kBootMiiKeys, "rb")) {
        std::uint8_t bytes[kMaxKeysBytes];
        const std::size_t got = std::fread(bytes, 1, sizeof bytes, file);
        std::fclose(file);
        BackupKey other;
        if (parse_bootmii_keys(bytes, got, other) && other.console_id == console_id) {
            out = other;
            other = BackupKey{};
            return true;
        }
    }
    own = BackupKey{};
    char text[200];
    if (!have_own) {
        std::snprintf(text, sizeof text,
                      "this Wii's key could not be read, and %s is not the key of the Wii that moved it (%08x)",
                      kBootMiiKeys, static_cast<unsigned>(console_id));
    } else {
        std::snprintf(text, sizeof text,
                      "another Wii (console %08x) moved it to the card, and %s is not that Wii's key",
                      static_cast<unsigned>(console_id), kBootMiiKeys);
    }
    error = text;
    return false;
}

// ISFS wants its path in memory it can reach: a 32-byte-aligned buffer.
const char* isfs_path(const std::string& path) {
    static char name[64] ATTRIBUTE_ALIGN(32);
    std::snprintf(name, sizeof name, "%s", path.c_str());
    return name;
}

void log_nand_refusal(const std::string& path, s32 result, bool permissions_open) {
    if (result == -102 && permissions_open) {
        logf("SD card channels: %s was still refused (-102) with the NAND permission check open.\n", path.c_str());
    }
}

// The size of a NAND file, or -1 when it is not there or cannot be read.
s64 nand_file_size(const std::string& path, bool permissions_open) {
    const s32 fd = ISFS_Open(isfs_path(path), ISFS_OPEN_READ);
    log_nand_refusal(path, fd, permissions_open);
    if (fd < 0) return -1;
    static fstats stats ATTRIBUTE_ALIGN(32);
    const s64 size = ISFS_GetFileStats(fd, &stats) < 0 ? -1 : static_cast<s64>(stats.file_length);
    ISFS_Close(fd);
    return size;
}

// Whether the NAND file's bytes are the content's: its full size and the
// TMD's hash. False when it cannot be read.
bool nand_file_matches(const std::string& path, const TmdContent& content, bool permissions_open) {
    const s32 fd = ISFS_Open(isfs_path(path), ISFS_OPEN_READ);
    log_nand_refusal(path, fd, permissions_open);
    if (fd < 0) return false;
    AlignedBuffer buffer = aligned(kChunkBytes);
    Sha1 hash;
    std::uint64_t done = 0;
    bool read = buffer != nullptr;
    while (read && done < content.size) {
        const u32 piece = static_cast<u32>(std::min<std::uint64_t>(kChunkBytes, content.size - done));
        read = ISFS_Read(fd, buffer.get(), piece) == static_cast<s32>(piece);
        if (read) {
            hash.update(buffer.get(), piece);
            done += piece;
        }
    }
    ISFS_Close(fd);
    return read && hash.finish() == content.sha1;
}

// Moves a file inside the NAND. Both names in memory of their own, as
// isfs_path has one buffer.
s32 nand_move(const std::string& from, const std::string& to) {
    static char target[64] ATTRIBUTE_ALIGN(32);
    std::snprintf(target, sizeof target, "%s", to.c_str());
    return ISFS_Rename(isfs_path(from), target);
}

// Whether the Wii's memory has room for `contents`, once `reclaimed` (what
// earlier copies in their place take) is free. When the free space can't be
// read, copying is tried: a copy that fails is undone.
bool room_for(const std::vector<TmdContent>& contents, const NandSpace& reclaimed) {
    static u32 words[7] ATTRIBUTE_ALIGN(32);
    NandSpace free;
    if (ISFS_GetStats(words) < 0 || !nand_space(words, free)) {
        logf("Wii channels: the free space in the Wii's memory could not be read; copying is tried anyway\n");
        return true;
    }
    free.clusters += reclaimed.clusters;
    free.entries += reclaimed.entries;
    NandSpaceNeed need;
    need.folder();  // kUnfinishedFolder
    for (const TmdContent& c : contents) need.file(c.size);
    logf("Wii channels: the copy needs %d clusters of the Wii's memory; %u are free\n", static_cast<int>(need.clusters()),
         static_cast<unsigned>(free.clusters));
    return need.fits(free, 0, 0);
}

// Whether the NAND file is a copy staging made (kStagedAttribute). 1 when
// it is, 0 when it is another's, -106 when it is not there, else an error.
s32 staged_by_riftwii(const std::string& path, bool permissions_open) {
    u32 owner = 0;
    u16 group = 0;
    u8 attribute = 0, owner_perm = 0, group_perm = 0, other_perm = 0;
    const s32 result = ISFS_GetAttr(isfs_path(path), &owner, &group, &attribute, &owner_perm, &group_perm, &other_perm);
    log_nand_refusal(path, result, permissions_open);
    if (result < 0) return result;
    return attribute == kStagedAttribute ? 1 : 0;
}

// False when the list could not be written: the file must then not be
// made, or nothing would remove it again.
bool append_staged(const std::string& nand_path, std::string& error) {
    struct stat pending;
    if (stat(kStagedReady, &pending) == 0) {
        error = "the SD card channels' cleanup list could not be published; start RiftWii again to retry";
        return false;
    }
    FILE* list = std::fopen(kStagedList, "a+b");
    if (!list) {
        error = std::string(kStagedList) + " could not be written (is the card locked or full?)";
        return false;
    }
    const bool sought = std::fseek(list, 0, SEEK_END) == 0;
    const long size = sought ? std::ftell(list) : -1;
    const std::size_t entry_bytes = nand_path.size() + 1;
    if (size < 0 || entry_bytes > kMaxStagedListBytes ||
        static_cast<unsigned long>(size) > kMaxStagedListBytes - entry_bytes) {
        std::fclose(list);
        error = "the SD card channels' cleanup list is full or could not be sized; no new copy was made";
        return false;
    }
    // A failed earlier append may have left half a line. Do not join a
    // new path to it, since cleanup would not recognize the combined line.
    if (size > 0 && (std::fseek(list, -1, SEEK_END) != 0 || std::fgetc(list) != '\n')) {
        std::fclose(list);
        error = "the SD card channels' cleanup list has an unfinished line; start RiftWii again to retry";
        return false;
    }
    if (std::fseek(list, 0, SEEK_END) != 0) {
        std::fclose(list);
        error = "the SD card channels' cleanup list could not be written";
        return false;
    }
    const bool wrote = std::fprintf(list, "%s\n", nand_path.c_str()) > 0;
    const bool closed = std::fclose(list) == 0;
    if (!wrote || !closed) {
        error = std::string(kStagedList) + " could not be written (is the card locked or full?)";
        return false;
    }
    return true;
}

// Adds a note to kStagedChecks. False when it could not be written; the
// next start then reads that card copy back in full, as without notes.
bool append_card_check(const StagedCardCheck& check) {
    const std::string line = format_staged_card_check(check);
    if (line.empty()) return false;
    FILE* notes = std::fopen(kStagedChecks, "a+b");
    if (!notes) return false;
    const bool sought = std::fseek(notes, 0, SEEK_END) == 0;
    const long size = sought ? std::ftell(notes) : -1;
    const long line_bytes = static_cast<long>(line.size()) + 2;
    bool ok = size >= 0 && size <= kMaxChecksBytes - line_bytes;
    // A line cut short by an earlier failed write would swallow this one,
    // so this one starts on a line of its own.
    bool new_line_first = false;
    if (ok && size > 0) {
        ok = std::fseek(notes, -1, SEEK_END) == 0;
        const int last = ok ? std::fgetc(notes) : EOF;
        ok = ok && last != EOF;
        new_line_first = last != '\n';
    }
    // A stream read from must be positioned before it is written to.
    ok = ok && std::fseek(notes, 0, SEEK_END) == 0;
    if (ok && new_line_first) ok = std::fputc('\n', notes) != EOF;
    if (ok) ok = std::fprintf(notes, "%s\n", line.c_str()) > 0;
    const bool closed = std::fclose(notes) == 0;
    return ok && closed;
}

bool path_before(const StagedCardCheck& a, const StagedCardCheck& b) { return a.path < b.path; }

// Staging's notes, sorted by path, one for each path. Left empty
// when the file is missing, too big or unreadable, or there is no memory
// for it: cleanup then reads every copy back.
void read_card_checks(std::vector<StagedCardCheck>& out) {
    out.clear();
    FILE* notes = std::fopen(kStagedChecks, "rb");
    if (!notes) return;
    const bool sought = std::fseek(notes, 0, SEEK_END) == 0;
    const long size = sought ? std::ftell(notes) : -1;
    if (size < 0 || size > kMaxChecksBytes || std::fseek(notes, 0, SEEK_SET) != 0) {
        std::fclose(notes);
        return;
    }
    // The whole file is read at once, so each line is taken whole, by its
    // length: a line longer than a note, or with a NUL in it, is damage and
    // counts for nothing. Room is asked for first, as the sizes come from
    // the card.
    std::vector<char> text;
    const std::size_t bytes = static_cast<std::size_t>(size);
    const std::size_t most_notes = bytes / (kStagedCardCheckBytes + 1) + 1;
    bool read = try_resize(text, bytes) && try_reserve(out, most_notes);
    read = read && (bytes == 0 || std::fread(text.data(), 1, bytes, notes) == bytes);
    std::fclose(notes);
    if (!read) return;
    for (std::size_t start = 0; start < bytes && out.size() < out.capacity();) {
        const char* line = text.data() + start;
        const void* newline = std::memchr(line, '\n', bytes - start);
        std::size_t length = newline ? static_cast<std::size_t>(static_cast<const char*>(newline) - line) : bytes - start;
        start += length + 1;
        if (length > 0 && line[length - 1] == '\r') --length;
        StagedCardCheck check;
        if (length == kStagedCardCheckBytes && std::memchr(line, '\0', length) == nullptr &&
            parse_staged_card_check(std::string(line, length), check)) {
            out.push_back(check);
        }
    }
    // A path with more than one note (copied again while its last copy
    // could not be removed) has none: which one is right is not known, and
    // the full check costs only that start.
    std::sort(out.begin(), out.end(), path_before);
    std::size_t kept = 0;
    for (std::size_t i = 0; i < out.size();) {
        std::size_t next = i + 1;
        while (next < out.size() && out[next].path == out[i].path) ++next;
        if (next - i == 1) out[kept++] = out[i];
        i = next;
    }
    out.resize(kept);
}

// The note for `path` among sorted notes, or nullptr.
const StagedCardCheck* find_card_check(const std::vector<StagedCardCheck>& checks, const std::string& path) {
    StagedCardCheck key;
    key.path = path;
    const auto at = std::lower_bound(checks.begin(), checks.end(), key, path_before);
    return at != checks.end() && at->path == path ? &*at : nullptr;
}

// Keeps the notes of the copies still on the Wii, and drops the rest. Each
// is written as it is formatted, so no buffer grows with the card's file.
// A write cut short only loses notes, which costs full reads next time.
void rewrite_card_checks(const std::vector<StagedCardCheck>& checks, const std::vector<std::string>& left) {
    FILE* notes = nullptr;
    bool wrote = true;
    for (const std::string& path : left) {
        const StagedCardCheck* note = find_card_check(checks, path);
        if (note == nullptr) continue;
        const std::string line = format_staged_card_check(*note);
        if (line.empty()) continue;
        if (notes == nullptr) notes = std::fopen(kStagedChecks, "wb");
        if (notes == nullptr || std::fprintf(notes, "%s\n", line.c_str()) <= 0) {
            wrote = false;
            break;
        }
    }
    if (notes != nullptr && std::fclose(notes) != 0) wrote = false;
    // No note left to keep, or a file that may be cut short: none at all.
    if (notes == nullptr || !wrote) std::remove(kStagedChecks);
}

// Adds the paths in a staged list to `paths`, each once.
bool read_staged(const char* file, std::vector<std::string>& paths) {
    FILE* list = std::fopen(file, "rb");
    if (!list) return errno == ENOENT;
    const bool sought = std::fseek(list, 0, SEEK_END) == 0;
    const long size = sought ? std::ftell(list) : -1;
    if (size < 0 || size > kMaxStagedReadBytes || std::fseek(list, 0, SEEK_SET) != 0) {
        std::fclose(list);
        return false;
    }
    // A valid path is 45 bytes without its newline. Reserve enough for
    // this file before building a list whose size comes from the card.
    if (!try_reserve(paths, paths.size() + static_cast<std::size_t>(size) / 45 + 1)) {
        std::fclose(list);
        return false;
    }
    char line[128];
    while (std::fgets(line, sizeof line, list)) {
        std::string path = line;
        while (!path.empty() && (path.back() == '\n' || path.back() == '\r')) path.pop_back();
        std::uint64_t title_id = 0;
        std::uint32_t content_id = 0;
        if (parse_staged_content_path(path, title_id, content_id)) paths.push_back(path);
    }
    const bool read = std::ferror(list) == 0;
    const bool closed = std::fclose(list) == 0;
    // Sorted in place and repeats dropped once, not searched per line: a
    // full list would take quadratic time before Home's games are in. Sorting
    // also keeps each title's paths together, so cleanup opens its
    // content.bin once.
    std::sort(paths.begin(), paths.end());
    paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
    return read && closed;
}

bool file_exists(const char* path) {
    struct stat st;
    return stat(path, &st) == 0;
}

// Finish publishing a complete replacement. Keep the old backup until the
// replacement has its final name; .ready survives a failed rename or a cut
// in power after the main list was removed.
bool publish_staged() {
    if (!file_exists(kStagedReady)) return true;
    if (file_exists(kStagedList) && std::remove(kStagedList) != 0) return false;
    if (std::rename(kStagedReady, kStagedList) != 0) return false;
    return !file_exists(kStagedOld) || std::remove(kStagedOld) == 0;
}

// Both input lists have already been read and merged, and `paths` holds
// every entry still needed. Mark the checked replacement as ready before
// touching either input, so an interrupted rewrite can always finish.
bool write_staged(const std::vector<std::string>& paths) {
    if (!publish_staged()) return false;
    std::size_t bytes = 0;
    for (const std::string& path : paths) {
        const std::size_t entry_bytes = path.size() + 1;
        if (entry_bytes > static_cast<std::size_t>(kMaxStagedReadBytes) - bytes) return false;
        bytes += entry_bytes;
    }
    FILE* list = std::fopen(kStagedNew, "wb");
    if (!list) return false;
    bool wrote = true;
    for (const std::string& path : paths) {
        if (std::fprintf(list, "%s\n", path.c_str()) <= 0) {
            wrote = false;
            break;
        }
    }
    if (std::fclose(list) != 0) wrote = false;
    if (!wrote) {
        std::remove(kStagedNew);  // the list as it was stays
        return false;
    }
    if (std::rename(kStagedNew, kStagedReady) != 0) {
        std::remove(kStagedNew);
        return false;
    }
    if (!publish_staged()) return false;
    if (paths.empty()) std::remove(kStagedList);
    return true;
}

// The TMD the Wii keeps for the title, as ES gives it.
bool read_stored_tmd(std::uint64_t title_id, TmdContents& out, std::string& error) {
    constexpr u32 kMaxTmdBytes = 0x10000;
    u32 size = 0;
    if (ES_GetStoredTMDSize(title_id, &size) < 0 || size < 0x1E4 || size > kMaxTmdBytes) {
        error = "the Wii's TMD for it could not be read";
        return false;
    }
    AlignedBuffer tmd = aligned(size);
    if (!tmd || ES_GetStoredTMD(title_id, reinterpret_cast<signed_blob*>(tmd.get()), size) < 0) {
        error = "the Wii's TMD for it could not be read";
        return false;
    }
    return parse_tmd_contents(tmd.get(), size, out, error);
}

// Whether each of the title's own contents is on the Wii at its full
// size, so it starts without the card's copy.
bool title_contents_on_wii(std::uint64_t title_id, bool permissions_open) {
    TmdContents tmd;
    std::string ignored;
    if (!read_stored_tmd(title_id, tmd, ignored)) return false;
    for (const TmdContent& c : tmd.contents) {
        if ((c.type & 0x8000) != 0) continue;  // shared: in /shared1, never moved
        if (nand_file_size(nand_content_path(title_id, c.id), permissions_open) != static_cast<s64>(c.size)) return false;
    }
    return true;
}

}  // namespace

std::string moved_channel_file(const std::string& code) {
    if (code.size() != 4) return "";
    const std::string path = "sd:" + content_bin_path(code);
    struct stat st;
    if (stat(path.c_str(), &st) != 0 || S_ISDIR(st.st_mode)) return "";
    return path;
}

MovedChannel::~MovedChannel() {
    if (file_) std::fclose(file_);
    key_ = BackupKey{};
}

bool MovedChannel::open(const std::string& path, std::uint64_t title_id, std::string& error) {
    file_ = std::fopen(path.c_str(), "rb");
    if (!file_) {
        error = path + " could not be opened";
        return false;
    }
    path_ = path;
    std::fseek(file_, 0, SEEK_END);
    const long file_size = std::ftell(file_);
    if (file_size <= 0 || file_size >= kMaxFileBytes) {
        error = "it is not a size a content.bin has";
        return false;
    }
    ContentBinLayout layout;
    if (!find_layout(static_cast<std::uint64_t>(file_size), layout, error)) return false;
    std::vector<std::uint8_t> tmd_bytes;
    if (!try_resize(tmd_bytes, static_cast<std::size_t>(layout.tmd_size))) {
        error = "out of memory for " + path;
        return false;
    }
    if (!read_at(file_, layout.tmd_offset, tmd_bytes.data(), tmd_bytes.size()) ||
        !parse_tmd_contents(tmd_bytes.data(), tmd_bytes.size(), tmd_, error)) {
        if (error.empty()) error = "its TMD could not be read";
        return false;
    }
    if (tmd_.title_id != title_id) {
        char text[96];
        std::snprintf(text, sizeof text, "it holds title %08x-%08x, not this channel",
                      static_cast<unsigned>(tmd_.title_id >> 32), static_cast<unsigned>(tmd_.title_id));
        error = text;
        return false;
    }
    // The Wii's TMD is the one the game is started by: a content.bin from
    // before the channel was updated, or of another copy, is not used.
    TmdContents installed;
    if (!read_stored_tmd(title_id, installed, error) || !content_bin_matches_tmd(tmd_, installed, error)) return false;
    if (!content_bin_places(layout, tmd_, places_, error)) return false;
    console_id_ = layout.console_id;
    if (!key_for(layout.console_id, key_, error)) return false;
    key_check_ = content_key_check(key_.prng);
    return true;
}

bool MovedChannel::find_layout(std::uint64_t file_size, ContentBinLayout& out, std::string& error) {
    // The "Bk" header is looked for one piece of the file's start at a
    // time, stopping at the piece that holds it: usually the first, as the
    // icon before it is a few KB. Reading the whole search range first cost
    // 1 MiB of card reads per open, and the game list opens each moved
    // channel more than once (its entry, then its banner).
    const std::uint64_t search_end = std::min<std::uint64_t>(kContentBinSearchBytes, file_size);
    std::vector<std::uint8_t> piece;
    if (!try_resize(piece, std::min<std::uint64_t>(kChunkBytes, search_end))) {
        error = "out of memory for " + path_;
        return false;
    }
    std::uint64_t offset = 0;
    for (;;) {
        const std::size_t length = static_cast<std::size_t>(std::min<std::uint64_t>(piece.size(), search_end - offset));
        if (!read_at(file_, offset, piece.data(), length)) {
            error = path_ + " could not be read";
            return false;
        }
        std::uint64_t next_offset = 0;
        const ContentBinPiece found =
            search_content_bin_piece(piece.data(), length, offset, file_size, out, next_offset, error);
        if (found != ContentBinPiece::kKeepLooking) return found == ContentBinPiece::kFound;
        // The last piece ends the search with its "not found" error. A
        // full piece always moves the search on, but a short one need not.
        const bool last_piece = offset + length >= search_end;
        if (last_piece || next_offset <= offset || next_offset >= search_end) return false;
        offset = next_offset;
    }
}

const WadContentPlace* MovedChannel::place_of(std::uint32_t content_id) const {
    for (const WadContentPlace& place : places_)
        if (place.content.id == content_id) return &place;
    return nullptr;
}

bool MovedChannel::has(std::uint32_t content_id) const { return place_of(content_id) != nullptr; }

bool MovedChannel::stream(std::uint32_t content_id,
                          const std::function<bool(const std::uint8_t*, std::size_t)>& sink, std::string& error,
                          std::uint32_t* raw_crc32) {
    const WadContentPlace* place = place_of(content_id);
    char name[32];
    std::snprintf(name, sizeof name, "content %08x", static_cast<unsigned>(content_id));
    if (place == nullptr) {
        error = std::string(name) + " is not in " + path_;
        return false;
    }
    std::vector<std::uint8_t> chunk;
    if (!try_resize(chunk, kChunkBytes)) {
        error = "out of memory for " + path_;
        return false;
    }
    WadContentDecrypter decrypter(key_.prng, place->content);
    std::uint32_t crc = 0;
    for (std::uint64_t done = 0; done < place->stored;) {
        const std::size_t piece = static_cast<std::size_t>(std::min<std::uint64_t>(kChunkBytes, place->stored - done));
        if (!read_at(file_, place->offset + done, chunk.data(), piece)) {
            error = path_ + " could not be read";
            return false;
        }
        if (raw_crc32 != nullptr) crc = zip_crc32_update(crc, chunk.data(), piece);
        const std::size_t own = decrypter.decrypt(chunk.data(), piece);
        if (own != 0 && !sink(chunk.data(), own)) {
            if (error.empty()) error = std::string(name) + " could not be written";
            return false;
        }
        done += piece;
    }
    if (!decrypter.matches()) {
        error = std::string(name) + " does not match its hash (a damaged content.bin)";
        return false;
    }
    if (raw_crc32 != nullptr) *raw_crc32 = crc;
    return true;
}

bool MovedChannel::card_check(std::uint32_t content_id, std::uint32_t raw_crc32, StagedCardCheck& out) const {
    const WadContentPlace* place = place_of(content_id);
    if (place == nullptr) return false;
    out.console_id = console_id_;
    out.key_check = key_check_;
    out.index = place->content.index;
    out.offset = place->offset;
    out.size = place->content.size;
    out.crc32 = raw_crc32;
    out.sha1 = place->content.sha1;
    return true;
}

bool MovedChannel::still_matches(std::uint32_t content_id, const StagedCardCheck& check) {
    StagedCardCheck now;
    if (!card_check(content_id, 0, now)) return false;
    // Every input of the full check, as StagedCardCheck lists them: a
    // keys.bin replaced with another key for the same console, say, must
    // not pass on a note made with the first one.
    if (now.console_id != check.console_id || now.key_check != check.key_check || now.index != check.index ||
        now.offset != check.offset || now.size != check.size || now.sha1 != check.sha1) {
        return false;
    }
    // The bytes are read where the card's own layout puts them; the note's
    // numbers were only compared.
    const WadContentPlace* place = place_of(content_id);
    std::vector<std::uint8_t> chunk;
    if (!try_resize(chunk, kChunkBytes)) return false;
    std::uint32_t crc = 0;
    for (std::uint64_t done = 0; done < place->stored;) {
        const std::size_t piece = static_cast<std::size_t>(std::min<std::uint64_t>(kChunkBytes, place->stored - done));
        if (!read_at(file_, place->offset + done, chunk.data(), piece)) return false;
        crc = zip_crc32_update(crc, chunk.data(), piece);
        done += piece;
    }
    return crc == check.crc32;
}

bool MovedChannel::read(std::uint32_t content_id, std::uint64_t bytes, std::vector<std::uint8_t>& out,
                        std::string& error) {
    const WadContentPlace* place = place_of(content_id);
    if (place == nullptr) {
        char text[64];
        std::snprintf(text, sizeof text, "content %08x is not in the file", static_cast<unsigned>(content_id));
        error = text;
        return false;
    }
    if (bytes >= place->content.size) {
        std::vector<std::uint8_t> whole;
        if (!try_resize(whole, static_cast<std::size_t>(place->content.size))) {
            error = "out of memory for " + path_;
            return false;
        }
        std::size_t at = 0;
        const bool read = stream(content_id, [&](const std::uint8_t* data, std::size_t length) {
            std::memcpy(whole.data() + at, data, length);
            at += length;
            return true;
        }, error);
        if (!read) return false;
        out.swap(whole);
        return true;
    }
    // A head only: CBC decrypts from the start without the rest, and the
    // hash, over the whole content, is left to the full reads.
    const std::size_t stored = static_cast<std::size_t>((bytes + 15) & ~std::uint64_t(15));
    std::vector<std::uint8_t> head;
    if (!try_resize(head, stored) || !read_at(file_, place->offset, head.data(), head.size())) {
        error = path_ + " could not be read";
        return false;
    }
    WadContentDecrypter decrypter(key_.prng, place->content);
    decrypter.decrypt(head.data(), head.size());
    head.resize(static_cast<std::size_t>(bytes));
    out.swap(head);
    return true;
}

bool stage_moved_channel(std::uint64_t title_id, const std::function<void(double)>& progress, std::string& error) {
    const std::string code = channel_code(title_id);
    logf("Wii channels: looking for %s's content.bin on the SD card.\n", code.c_str());
    LogSync();
    const std::string path = moved_channel_file(code);
    if (path.empty()) {
        logf("Wii channels: no content.bin for %s; no contents will be staged.\n", code.c_str());
        return true;
    }
    logf("Wii channels: opening the Wii filesystem to stage %s.\n", code.c_str());
    if (NandOpen() < 0) {
        error = "the Wii's memory could not be opened";
        return false;
    }
    struct NandUser {
        ~NandUser() { NandClose(); }
    } nand_user;
    // The title's content folder belongs to ES: the running IOS refuses it
    // to an app, both what is there and writing to it, until the
    // permission check is opened. RiftWii writes there only for this.
    NandPermissionSession permissions("SD card channels");
    MovedChannel moved;
    logf("Wii channels: opening %s before staging its contents.\n", path.c_str());
    if (!moved.open(path, title_id, error)) {
        // A content.bin left on the card (damaged, another Wii's, or older
        // than the channel) does not stop a channel the Wii has in full.
        if (!title_contents_on_wii(title_id, permissions.IsOpen())) return false;
        logf("Wii channels: %s is on the Wii in full; %s is not used (%s)\n", code.c_str(), path.c_str(),
             error.c_str());
        error.clear();
        return true;
    }

    // What the NAND lacks. A file ES installed (the Wii Menu's own) at full
    // size is used as it is, as the Wii Menu would. A copy from an earlier
    // start that was not removed is used only when its bytes are the
    // content's; otherwise it is copied again. A file that cannot be checked
    // stops the start: it may be ES's, which staging must not replace.
    std::vector<TmdContent> missing;
    NandSpace reclaimed;
    std::uint64_t total = 0;
    for (const TmdContent& c : moved.tmd().contents) {
        if (!moved.has(c.id)) continue;
        const std::string to = nand_content_path(title_id, c.id);
        logf("Wii channels: checking %s before staging it.\n", to.c_str());
        const s32 ours = staged_by_riftwii(to, permissions.IsOpen());
        const bool absent = ours == -106;
        if (ours < 0 && !absent) {
            error = to + " could not be checked on the Wii (" + std::to_string(ours) + ")";
            return false;
        }
        if (ours == 0) {
            const s64 size = nand_file_size(to, permissions.IsOpen());
            if (size == static_cast<s64>(c.size)) continue;
            error = size < 0 ? to + " is on the Wii but could not be read, and it is not a copy RiftWii made"
                             : to + " is on the Wii already at another size, and it is not a copy RiftWii made";
            return false;
        }
        if (!absent && nand_file_matches(to, c, permissions.IsOpen())) continue;
        if (!absent) {
            const s64 size = nand_file_size(to, permissions.IsOpen());
            if (size > 0) reclaimed.clusters += nand_clusters(static_cast<std::uint64_t>(size));
            ++reclaimed.entries;
        }
        missing.push_back(c);
        total += c.size;
    }
    if (missing.empty()) return true;
    logf("Wii channels: %s was moved to the SD card; copying %u content(s), %llu bytes, to the Wii for this game, "
         "as the Wii Menu does\n",
         code.c_str(), static_cast<unsigned>(missing.size()), static_cast<unsigned long long>(total));

    if (!room_for(missing, reclaimed)) {
        error = "the Wii's memory has too little free space for " + code + "'s contents";
        return false;
    }
    const s32 folder = ISFS_CreateDir(isfs_path(kUnfinishedFolder), 0, ISFS_OPEN_RW, ISFS_OPEN_RW, ISFS_OPEN_RW);
    if (folder < 0 && folder != -105) {  // -105: there already
        error = std::string(kUnfinishedFolder) + " could not be created on the Wii (" + std::to_string(folder) + ")";
        return false;
    }

    std::vector<std::string> written;
    const auto undo = [&]() {
        for (const std::string& file : written) ISFS_Delete(isfs_path(file));
    };
    AlignedBuffer buffer = aligned(kChunkBytes);
    std::uint64_t done = 0;
    bool ok = buffer != nullptr;
    if (!ok) error = "out of memory for copying the game";
    for (const TmdContent& c : missing) {
        if (!ok) break;
        // Only absent files and RiftWii's own copies are in `missing`; a
        // short or wrong copy from an earlier start is replaced.
        const std::string to = nand_content_path(title_id, c.id);
        logf("Wii channels: staging %s (%llu bytes).\n", to.c_str(), static_cast<unsigned long long>(c.size));
        LogSync();
        if (!append_staged(to, error)) {
            ok = false;
            break;
        }
        const std::string unfinished = unfinished_path(to);
        ISFS_Delete(isfs_path(to));
        ISFS_Delete(isfs_path(unfinished));
        s32 result = ISFS_CreateFile(isfs_path(unfinished), kStagedAttribute, ISFS_OPEN_RW, ISFS_OPEN_RW, ISFS_OPEN_READ);
        // Undone from here on, even when it cannot be opened.
        if (result >= 0) written.push_back(unfinished);
        const s32 fd = result < 0 ? result : ISFS_Open(isfs_path(unfinished), ISFS_OPEN_WRITE);
        log_nand_refusal(to, fd, permissions.IsOpen());
        if (fd < 0) {
            error = to + " could not be created on the Wii (" + std::to_string(fd) + ")";
            ok = false;
            break;
        }
        std::uint32_t raw_crc32 = 0;
        ok = moved.stream(c.id, [&](const std::uint8_t* data, std::size_t length) {
            std::memcpy(buffer.get(), data, length);
            result = ISFS_Write(fd, buffer.get(), length);
            if (result != static_cast<s32>(length)) {
                error = to + " could not be written (" + std::to_string(result) +
                        "; is the Wii's memory full?)";
                return false;
            }
            done += length;
            if (progress && total) progress(static_cast<double>(done) / static_cast<double>(total));
            return true;
        }, error, &raw_crc32);
        result = ISFS_Close(fd);
        if (ok && result >= 0) result = nand_move(unfinished, to);
        if (ok && result < 0) {
            error = to + " could not be finished on the Wii (" + std::to_string(result) + ")";
            ok = false;
        }
        if (ok) written.back() = to;
        // The card's copy just passed its hash check: a note of its bytes
        // lets the next start confirm it without decrypting it again.
        StagedCardCheck check;
        check.path = to;
        if (ok && !(moved.card_check(c.id, raw_crc32, check) && append_card_check(check))) {
            logf("Wii channels: no note was kept for %s; the next start reads the card's copy back in full before "
                 "removing it\n", to.c_str());
        }
    }
    if (!ok) undo();
    if (ok) logf("Wii channels: %s's contents are on the Wii until RiftWii starts again\n", code.c_str());
    return ok;
}

void UnstageMovedChannels() {
    if (!publish_staged()) {
        logf("Wii channels: the SD card channels' cleanup list could not be published; cleanup is tried next time\n");
        return;
    }
    // A rewrite cut short leaves a kStagedNew, never read: it may be partial.
    std::remove(kStagedNew);
    std::vector<std::string> paths;
    if (!read_staged(kStagedList, paths) || !read_staged(kStagedOld, paths)) {
        logf("Wii channels: the SD card channels' cleanup lists could not be read in full; both are kept for next time\n");
        return;
    }
    if (paths.empty()) {
        write_staged(paths);
        std::remove(kStagedChecks);
        return;
    }
    // The list stays for the next start when the files cannot be removed now.
    if (NandOpen() < 0) {
        logf("Wii channels: the Wii's memory could not be opened; the SD card channels' copies are removed next time\n");
        return;
    }
    // Tried without the opened check too, as staging is: an IOS that lets
    // RiftWii write the copies (Dolphin's has no check to open) lets it
    // remove them, and one that refuses keeps each path for next time.
    NandPermissionSession permissions("SD card channels");
    if (!permissions.IsOpen()) {
        logf("Wii channels: removing the SD card channels' copies without the NAND permission check opened\n");
    }
    std::vector<StagedCardCheck> checks;
    read_card_checks(checks);
    unsigned noted = 0;
    for (const std::string& path : paths) noted += find_card_check(checks, path) != nullptr ? 1 : 0;
    // With the last line below, the log's times show how long this took.
    logf("Wii channels: checking %u content file(s) copied to the Wii for SD card channels last time (%u with "
         "staging's note)\n", static_cast<unsigned>(paths.size()), noted);
    unsigned removed = 0, kept = 0, by_note = 0, read_in_full = 0;
    std::vector<std::string> left;
    // The content.bin of the title the last paths were under, opened once.
    std::uint64_t open_title = 0;
    bool tried = false;
    std::unique_ptr<MovedChannel> moved;
    for (const std::string& path : paths) {
        std::uint64_t title_id = 0;
        std::uint32_t content_id = 0;
        // Only exact paths of contents staging can copy. Other entries in
        // the card's list cannot authorize removing a NAND file.
        if (!parse_staged_content_path(path, title_id, content_id)) {
            ++kept;
            continue;
        }
        // A copy a start cut short left unfinished: no use to anyone.
        const s32 unfinished = ISFS_Delete(isfs_path(unfinished_path(path)));
        if (unfinished < 0 && unfinished != -106) {
            left.push_back(path);
            continue;
        }
        // Only RiftWii's own copies: not a file ES installed, which the list
        // on the card cannot vouch for.
        const s32 ours = staged_by_riftwii(path, permissions.IsOpen());
        if (ours == -106) {  // already gone
            ++removed;
            continue;
        }
        if (ours == 0) {
            ++kept;
            continue;
        }
        if (ours < 0) {
            left.push_back(path);
            continue;
        }
        if (!tried || title_id != open_title) {
            tried = true;
            open_title = title_id;
            moved.reset(new (std::nothrow) MovedChannel());
            const std::string file = moved_channel_file(channel_code(title_id));
            std::string why;
            if (moved && (file.empty() || !moved->open(file, title_id, why))) moved.reset();
        }
        // A missing or unreadable card file cannot establish which contents
        // were copied. Keep the paths so cleanup can retry with that file.
        if (!moved) {
            left.push_back(path);
            continue;
        }
        if (!moved->has(content_id)) {
            ++kept;
            continue;
        }
        // The card's copy must still be whole, to its hash, before the
        // Wii's goes: with a damaged content.bin, the copy on the Wii is the
        // only good one, and the next start uses it as it is. Staging's
        // note shows that cheaply while the card's bytes are still the ones
        // it checked (no decrypting or hashing); otherwise, or with no
        // note, they are read back, decrypted and hashed in full.
        const StagedCardCheck* note = find_card_check(checks, path);
        bool card_whole = note != nullptr && moved->still_matches(content_id, *note);
        if (card_whole) {
            ++by_note;
        } else {
            ++read_in_full;
            std::string why;
            card_whole = moved->stream(content_id, [](const std::uint8_t*, std::size_t) { return true; }, why);
        }
        if (!card_whole) {
            left.push_back(path);
            continue;
        }
        const s32 result = ISFS_Delete(isfs_path(path));
        log_nand_refusal(path, result, permissions.IsOpen());
        if (result >= 0 || result == -106) {
            ++removed;
        } else {
            left.push_back(path);
        }
    }
    NandClose();
    rewrite_card_checks(checks, left);
    if (!write_staged(left)) {
        logf("Wii channels: the SD card channels' cleanup list could not be rewritten; its recovery copies are kept\n");
    }
    logf("Wii channels: removed %u content file(s) copied to the Wii for SD card channels last time%s%s\n", removed,
         kept ? " (some kept: not copies RiftWii made, or not included in their channel's card file)" : "",
         left.empty() ? "" : " (some could not be removed or checked; tried again next time)");
    logf("Wii channels: %u card copy(ies) confirmed by staging's note, %u read back in full\n", by_note, read_in_full);
}

}  // namespace riftwii::wii
