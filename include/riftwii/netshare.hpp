// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/disc.hpp"
#include "riftwii/rvz.hpp"

namespace riftwii::netshare {

constexpr std::size_t kMaxAddress = 2048;
constexpr std::size_t kMaxPath = 768;
constexpr std::size_t kMaxDepth = 32;
constexpr std::size_t kMaxShares = 32;
constexpr std::size_t kMaxConfigBytes = 64 * 1024;
constexpr std::size_t kMaxEntries = 4096;
constexpr std::size_t kMaxScanEntries = 16384;
constexpr std::size_t kMaxGames = 2048;

enum class Protocol { Smb2, Nfs4 };

struct Address {
    Protocol protocol = Protocol::Smb2;
    std::string host;
    std::string user;
    std::string password;  // Never print this struct or the original address.
    std::string share;     // SMB share; empty for NFS (path starts at its v4 root).
    std::string folder;    // Decoded path, without leading or trailing '/'.

    // Omits the password and folder, even when either contains '@'.
    std::string label() const;
    // The settings page also needs the configured path to distinguish shares.
    std::string menu_label() const;
};

struct ConfigError {
    std::size_t line = 0;
    std::string reason;  // Fixed explanation only; never the original line.
};

bool parse_address(const std::string& text, Address& out, std::string& error);
// Encodes decoded fields, with fixed, password-free validation errors.
bool encode_address(const Address& address, std::string& out, std::string& error);
bool parse_config(const std::string& text, std::vector<Address>& out,
                  std::vector<ConfigError>& errors, std::string& error,
                  std::vector<std::size_t>* lines = nullptr);
// One-based source line, or zero to append. A null replacement removes it.
// Other bytes, including comments, invalid lines and line endings, survive.
bool change_config(const std::string& text, std::size_t line, const Address* replacement,
                   std::string& out, std::string& error);
bool valid_name(const std::string& name);
bool valid_path(const std::string& path);  // Empty means the configured folder.

struct Entry {
    std::string name;
    std::uint64_t size = 0;
    bool is_folder = false;
    // Which version of the file this is, from a stat (0 in listings): SMB's
    // LastWriteTime and ChangeTime from the CREATE reply (FILETIMEs), NFS's
    // time_modify seconds in write_time (change_time 0).
    std::uint64_t write_time = 0;
    std::uint64_t change_time = 0;
};

// Whether a file stat'ed again, or opened for the game, is still the one
// first stat'ed as `opened`: the same size and times. A share names files
// only by path, so a same-size file put in its place since would otherwise
// be read with the first one's offsets.
inline bool same_file(const Entry& opened, std::uint64_t size, std::uint64_t write_time,
                      std::uint64_t change_time) {
    return opened.size == size && opened.write_time == write_time && opened.change_time == change_time;
}
inline bool same_file(const Entry& opened, const Entry& now) {
    return same_file(opened, now.size, now.write_time, now.change_time);
}

// Rejects an oversized listing before walking it. Servers and test shares
// use the same checks; names are never normalized into a different name.
bool validate_listing(const std::vector<Entry>& entries, std::string& error);

class Share {
public:
    virtual ~Share() = default;
    virtual bool connect(const Address& address, std::string& error) = 0;
    virtual bool list(const std::string& folder, std::vector<Entry>& out, std::string& error) = 0;
    virtual bool stat(const std::string& path, Entry& out, std::string& error) = 0;
    // Exact read. A short read, an overflowing range or a closed connection fails.
    virtual bool read(const std::string& path, std::uint64_t offset, void* buffer,
                      std::size_t length, std::string& error) = 0;
    virtual void disconnect() = 0;
    // Whether the last failure was SMB signing's (a reply that failed its
    // check, or one that should have been signed), so a scan can tell it
    // from a folder it simply cannot read (#715).
    virtual bool signing_failed() const { return false; }
};

enum class Format { Iso, Wbfs, Rvz };

struct Game {
    Address share;
    std::string path;  // Relative to the configured folder, with '/' separators.
    std::uint64_t size = 0;
    Format format = Format::Iso;
    std::string id;
    std::string title;
    bool gamecube = false;
    RvzSupport rvz_support = RvzSupport::Supported;
    std::vector<std::string> rvz_reasons;
};

// Home's stable identity for this copy, without storing its address or
// credentials in the Home order file. Changing a password keeps its place.
std::string game_key(const Game& game);

using Log = void (*)(const std::string& message, void* context);
using Stop = bool (*)();

// Connected share; root and one level of game folders.
// - The root's listing failing ends the scan with an error.
// - A game folder whose listing fails, its 4096-entry limit included or
//   not enough memory to check that listing, and a file whose header
//   cannot be read are logged and skipped; what was found so far is kept.
// - A signing failure (Share::signing_failed) on a subfolder's listing or
//   a header read is the exception: the connection is closed, so the
//   output is cleared and discover returns false with the reason.
// - Only the whole scan's 16384-entry limit, the 2048-game limit, running
//   out of memory for the list of game folders or of games, and `stop`
//   discard the output and return false.
bool discover(Share& share, const Address& address, std::vector<Game>& out, std::string& error,
              Log log = nullptr, void* context = nullptr, Stop stop = nullptr);

}  // namespace riftwii::netshare
