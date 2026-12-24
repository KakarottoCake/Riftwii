// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/riifs.hpp"

#include "riftwii/checkedalloc.hpp"
#include "riftwii/logtext.hpp"

#include <algorithm>
#include <cstring>

namespace riftwii::riifs {
namespace {

// Every number on the wire is a big-endian 32-bit word, stats aside.
constexpr std::uint32_t kActionSet = 1;     // an option (argument) for the next command
constexpr std::uint32_t kActionCall = 2;    // run a command; the server answers

constexpr std::uint32_t kOptHandshake = 0x00;
constexpr std::uint32_t kOptFile = 0x01;
constexpr std::uint32_t kOptPath = 0x02;
constexpr std::uint32_t kOptMode = 0x03;
constexpr std::uint32_t kOptLength = 0x04;

constexpr std::uint32_t kCmdHandshake = 0x00;
constexpr std::uint32_t kCmdGoodbye = 0x01;
constexpr std::uint32_t kCmdOpen = 0x10;
constexpr std::uint32_t kCmdRead = 0x11;
constexpr std::uint32_t kCmdClose = 0x16;
constexpr std::uint32_t kCmdStat = 0x17;
constexpr std::uint32_t kCmdOpenDir = 0x21;
constexpr std::uint32_t kCmdCloseDir = 0x22;
constexpr std::uint32_t kCmdNextName = 0x23;
constexpr std::uint32_t kCmdNextStat = 0x24;

constexpr const char* kClientVersion = "1.03";
constexpr std::int32_t kMinServerVersion = 3;
constexpr std::size_t kNameBytes = 1024;  // a listing's name comes in a fixed field
constexpr std::size_t kStatBytes = 24;
constexpr std::size_t kMaxChunk = 0x100000;
// FAT's own limit on one folder: a listing longer than that is not a pack
// the card could hold, and would only fill the Wii's memory.
constexpr std::size_t kMaxListing = 65536;

void put32(std::uint8_t* p, std::uint32_t v) {
    p[0] = static_cast<std::uint8_t>(v >> 24);
    p[1] = static_cast<std::uint8_t>(v >> 16);
    p[2] = static_cast<std::uint8_t>(v >> 8);
    p[3] = static_cast<std::uint8_t>(v);
}

std::uint32_t get32(const std::uint8_t* p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) | p[3];
}

std::uint64_t get64(const std::uint8_t* p) {
    return (static_cast<std::uint64_t>(get32(p)) << 32) | get32(p + 4);
}

bool is_hex_digit(char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
}

// The form of the short names FAT makes up: at most eight characters that
// end in '~' and a number, then at most three after a dot. The card library
// counts in hexadecimal, and uses up to four such digits once a folder has
// several names that begin alike.
bool is_short_alias(const std::string& name) {
    const std::size_t dot = name.find('.');
    const std::string base = name.substr(0, dot);
    if (base.size() > 8) return false;
    if (dot != std::string::npos) {
        const std::string extension = name.substr(dot + 1);
        if (extension.size() > 3 || extension.find('.') != std::string::npos) return false;
    }
    const std::size_t tilde = base.rfind('~');
    if (tilde == std::string::npos || tilde + 1 == base.size()) return false;
    return std::all_of(base.begin() + static_cast<std::ptrdiff_t>(tilde) + 1, base.end(), is_hex_digit);
}

}  // namespace

bool Client::set_option(std::uint32_t option, const void* data, std::size_t length) {
    std::uint8_t head[12];
    put32(head, kActionSet);
    put32(head + 4, option);
    put32(head + 8, static_cast<std::uint32_t>(length));
    return transport_.send(head, sizeof(head)) && (length == 0 || transport_.send(data, length));
}

bool Client::set_word(std::uint32_t option, std::uint32_t value) {
    std::uint8_t word[4];
    put32(word, value);
    return set_option(option, word, sizeof(word));
}

bool Client::command(std::uint32_t cmd) {
    std::uint8_t head[8];
    put32(head, kActionCall);
    put32(head + 4, cmd);
    return transport_.send(head, sizeof(head));
}

bool Client::result(std::int32_t& value) {
    std::uint8_t word[4];
    if (!transport_.receive(word, sizeof(word))) return false;
    value = static_cast<std::int32_t>(get32(word));
    return true;
}

bool Client::read_stat(Stat& out) {
    std::uint8_t raw[kStatBytes];
    if (!transport_.receive(raw, sizeof(raw))) return false;
    out.identifier = get64(raw);
    out.size = get64(raw + 8);
    out.device = get32(raw + 16);
    out.mode = get32(raw + 20);
    return true;
}

bool Client::handshake(std::string& error) {
    std::int32_t version = -1;
    if (!set_option(kOptHandshake, kClientVersion, std::strlen(kClientVersion)) || !command(kCmdHandshake) ||
        !result(version)) {
        error = "RiiFS: no answer to the handshake";
        return false;
    }
    if (version < kMinServerVersion) {
        error = "RiiFS: the server does not speak protocol " + std::string(kClientVersion) + " (answered " +
                std::to_string(version) + ")";
        return false;
    }
    return true;
}

bool Client::stat(const std::string& path, Stat& out, bool& missing, std::string& error) {
    missing = false;
    std::int32_t rc = -1;
    Stat st;
    if (!set_option(kOptPath, path.data(), path.size()) || !command(kCmdStat) || !read_stat(st) || !result(rc)) {
        error = "RiiFS: connection lost at stat " + path;
        return false;
    }
    if (rc < 0) {
        missing = true;
        error = "RiiFS: " + path + " does not exist on the server";
        return false;
    }
    out = st;
    return true;
}

std::size_t listing_bytes(const std::vector<DirEntry>& entries) {
    std::size_t bytes = 0;
    for (const DirEntry& e : entries) bytes += kListingEntryBytes + e.name.size();
    return bytes;
}

bool Client::list(const std::string& path, std::vector<DirEntry>& out, bool& missing, std::string& error,
                  std::size_t max_bytes, std::size_t* left_out) {
    missing = false;
    if (left_out) *left_out = 0;
    std::int32_t dir = -1;
    if (!set_option(kOptPath, path.data(), path.size()) || !command(kCmdOpenDir) || !result(dir)) {
        error = "RiiFS: connection lost at listing " + path;
        return false;
    }
    if (dir < 0) {
        missing = true;
        error = "RiiFS: folder " + path + " does not exist on the server";
        return false;
    }
    std::vector<DirEntry> entries;
    std::vector<char> name(kNameBytes + 1, 0);
    // listing_bytes(entries), and the same for the names left out: a listing
    // of those alone ends where one of good names would.
    std::size_t bytes = 0;
    std::size_t unusable = 0;  // names left out
    // Why the listing stops early; the folder is closed first, so the
    // connection stays usable.
    std::string refused;
    // Every entry the PC sends counts, "." and ".." too (two of each kind
    // at most): skipped ones were not, and a server answering "." for ever
    // held the listing for good (BUG-11).
    std::size_t received = 0;
    for (;;) {
        std::int32_t length = -1;
        if (!set_word(kOptFile, static_cast<std::uint32_t>(dir)) || !command(kCmdNextName) ||
            !transport_.receive(name.data(), kNameBytes) || !result(length)) {
            error = "RiiFS: connection lost while listing " + path;
            return false;
        }
        if (length < 0) break;  // no more entries
        if (++received > kMaxListing + 2) {
            refused = path + " lists more than " + std::to_string(kMaxListing) + " entries";
            break;
        }
        DirEntry e;
        std::int32_t rc = -1;
        if (!command(kCmdNextStat) || !read_stat(e.stat) || !result(rc)) {
            error = "RiiFS: connection lost while listing " + path;
            return false;
        }
        if (rc < 0) {
            // No partial listing: dummy stats could replace cached files, and
            // entries not reached could be mistaken for stale copies.
            refused = "the server could not stat an entry while listing " + path;
            break;
        }
        name[kNameBytes] = 0;
        const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(length), std::strlen(name.data()));
        e.name.assign(name.data(), n);
        if (e.name.empty() || e.name == "." || e.name == "..") continue;
        if (entries.size() + unusable >= kMaxListing) {
            refused = path + " lists more than " + std::to_string(kMaxListing) + " entries";
            break;
        }
        const std::size_t entry_bytes = kListingEntryBytes + e.name.size();
        if (entry_bytes > max_bytes - bytes) {
            refused = "the PC lists more files than there is room for, at " + path;
            break;
        }
        bytes += entry_bytes;
        // Checked before it is kept: a name is one name ("../x" or "a/b"
        // would land outside this folder, or outside the cache). A Mac or
        // Linux PC has names the card can't take ("notes?.txt"): such a
        // file is no reason to do without the rest of the folder.
        if (!name_ok(e.name)) {
            ++unusable;
            continue;
        }
        if (!try_push_back(entries, std::move(e))) {
            refused = "no memory to list " + path;
            break;
        }
    }
    std::int32_t ignored = 0;
    if (!set_word(kOptFile, static_cast<std::uint32_t>(dir)) || !command(kCmdCloseDir) || !result(ignored)) {
        error = "RiiFS: connection lost while listing " + path;
        return false;
    }
    if (!refused.empty()) {
        error = "RiiFS: " + refused;
        return false;
    }
    out = std::move(entries);
    if (left_out) *left_out = unusable;
    return true;
}

bool Client::open_read(const std::string& path, std::int32_t& fd, std::string& error) {
    fd = -1;
    if (!set_option(kOptPath, path.data(), path.size()) || !set_word(kOptMode, 0) || !command(kCmdOpen) ||
        !result(fd)) {
        error = "RiiFS: connection lost at opening " + path;
        return false;
    }
    if (fd < 0) {
        error = "RiiFS: the server cannot open " + path;
        return false;
    }
    return true;
}

void Client::close_file(std::int32_t fd) {
    std::int32_t ignored = 0;
    if (set_word(kOptFile, static_cast<std::uint32_t>(fd)) && command(kCmdClose)) result(ignored);
}

bool Client::fetch(const std::string& path, std::uint64_t expected,
                   const std::function<bool(const std::uint8_t*, std::size_t)>& sink, std::string& error,
                   std::size_t chunk) {
    if (chunk == 0 || chunk > kMaxChunk) chunk = kMaxChunk;
    // The menu's memory can be short: no room fails the read, not the menu
    // (CodeRabbit on GitHub, 17 Dec).
    std::vector<std::uint8_t> buffer;
    if (!try_resize(buffer, chunk)) {
        error = "RiiFS: no memory to read " + path;
        return false;
    }
    std::int32_t fd = -1;
    if (!open_read(path, fd, error)) return false;
    std::uint64_t done = 0;
    bool ok = true;
    for (;;) {
        // Ask for one byte past the expected end at the last piece, so a
        // file that grew since the stat is noticed.
        const std::uint64_t left = expected - done;
        const std::size_t want = left >= chunk ? chunk : static_cast<std::size_t>(left) + 1;
        std::int32_t got = -1;
        // The server always sends `want` bytes (padded past the end), then
        // how many of them are the file's.
        if (!set_word(kOptFile, static_cast<std::uint32_t>(fd)) ||
            !set_word(kOptLength, static_cast<std::uint32_t>(want)) || !command(kCmdRead) ||
            !transport_.receive(buffer.data(), want) || !result(got)) {
            error = "RiiFS: connection lost while reading " + path;
            return false;  // the stream is out of step; no close
        }
        if (got < 0 || static_cast<std::size_t>(got) > want) {
            error = "RiiFS: the server failed reading " + path;
            ok = false;
            break;
        }
        if (static_cast<std::uint64_t>(got) > left) {
            error = "RiiFS: " + path + " is larger than the server said; it changed during the copy";
            ok = false;
            break;
        }
        if (got > 0 && !sink(buffer.data(), static_cast<std::size_t>(got))) {
            error = "RiiFS: cannot store " + path;
            ok = false;
            break;
        }
        done += static_cast<std::uint64_t>(got);
        if (static_cast<std::size_t>(got) < want) break;  // end of file
    }
    if (ok && done != expected) {
        error = "RiiFS: " + path + " is shorter than the server said; it changed during the copy";
        ok = false;
    }
    close_file(fd);
    return ok;
}

void Client::goodbye() {
    std::int32_t ignored = 0;
    if (command(kCmdGoodbye)) result(ignored);
}

bool name_ok(const std::string& name) {
    if (name.empty() || name.size() > kMaxNameBytes || name == "." || name == "..") return false;
    for (char c : name) {
        if (is_control_byte(c) || std::strchr("/\\:*?\"<>|", c) != nullptr) return false;
    }
    if (name.back() == '.' || name.back() == ' ') return false;
    return !is_short_alias(name);
}

std::string join_path(const std::string& directory, const std::string& name) {
    std::string out = directory;
    for (char& c : out) {
        if (c == '\\') c = '/';
    }
    if (out.empty() || out.back() != '/') out += '/';
    out += name;
    return out;
}

}  // namespace riftwii::riifs
