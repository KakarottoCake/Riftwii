// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netshare.hpp"

#include "riftwii/checkedalloc.hpp"
#include "riftwii/source.hpp"
#include "riftwii/sha256.hpp"
#include "riftwii/usbgame.hpp"
#include "riftwii/wbfspart.hpp"

#include <algorithm>
#include <cstring>
#include <set>

namespace riftwii::netshare {
namespace {

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool utf8_valid(const std::string& text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const unsigned char first = text[i++];
        if (first < 0x80) continue;
        unsigned continuation = 0;
        std::uint32_t code = 0;
        std::uint32_t minimum = 0;
        if (first >= 0xc2 && first <= 0xdf) {
            continuation = 1;
            code = first & 0x1f;
            minimum = 0x80;
        } else if (first >= 0xe0 && first <= 0xef) {
            continuation = 2;
            code = first & 0x0f;
            minimum = 0x800;
        } else if (first >= 0xf0 && first <= 0xf4) {
            continuation = 3;
            code = first & 7;
            minimum = 0x10000;
        } else {
            return false;
        }
        if (continuation > text.size() - i) return false;
        for (unsigned j = 0; j < continuation; ++j) {
            const unsigned char next = text[i++];
            if ((next & 0xc0) != 0x80) return false;
            code = (code << 6) | (next & 0x3f);
        }
        if (code < minimum || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return false;
    }
    return true;
}

bool decode(const std::string& encoded, std::size_t limit, std::string& out) {
    out.clear();
    for (std::size_t i = 0; i < encoded.size(); ++i) {
        unsigned char c = encoded[i];
        if (c == '%') {
            if (encoded.size() - i < 3) return false;
            const int high = hex_digit(encoded[i + 1]);
            const int low = hex_digit(encoded[i + 2]);
            if (high < 0 || low < 0) return false;
            c = static_cast<unsigned char>((high << 4) | low);
            i += 2;
        }
        if (c < 32 || c == 127 || out.size() == limit) return false;
        out += static_cast<char>(c);
    }
    return true;
}

std::string escape(const std::string& text, bool keep_slashes = false) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : text) {
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                           (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
        if (plain || (keep_slashes && c == '/')) {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += digits[c >> 4];
            out += digits[c & 15];
        }
    }
    return out;
}

bool valid_host(const std::string& host) {
    if (host.empty() || host.size() > 253) return false;
    bool numeric = true;
    std::size_t label_length = 0;
    unsigned char previous = 0;
    for (unsigned char c : host) {
        if (c == '.') {
            if (label_length == 0 || label_length > 63 || previous == '-') return false;
            label_length = 0;
            continue;
        }
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-')) return false;
        if (label_length == 0 && c == '-') return false;
        numeric = numeric && c >= '0' && c <= '9';
        previous = c;
        ++label_length;
    }
    if (label_length == 0 || label_length > 63) return false;
    if (!numeric) return host.front() != '-' && host.back() != '-';
    unsigned parts = 0;
    std::size_t start = 0;
    while (start < host.size()) {
        const auto end = host.find('.', start);
        const auto length = (end == std::string::npos ? host.size() : end) - start;
        if (length > 3) return false;
        unsigned value = 0;
        for (std::size_t i = 0; i < length; ++i) value = value * 10 + unsigned(host[start + i] - '0');
        if (value > 255) return false;
        ++parts;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return parts == 4;
}

bool ascii_credentials(const std::string& text) {
    return std::all_of(text.begin(), text.end(), [](unsigned char c) { return c >= 32 && c < 127; });
}

void note(Log log, void* context, const std::string& message) {
    if (log) log(message, context);
}

bool extension(const std::string& name, const std::string& suffix) {
    if (name.size() < suffix.size()) return false;
    return path_fold_case(name.substr(name.size() - suffix.size())) == suffix;
}

bool split_piece(const std::string& name) {
    const auto dot = name.find_last_of('.');
    if (dot == std::string::npos) return false;
    const std::string suffix = path_fold_case(name.substr(dot));
    if (suffix.size() < 5 || suffix.compare(0, 4, ".wbf") != 0) return false;
    return std::all_of(suffix.begin() + 4, suffix.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// Header checks use the same bounded ranged reads as discovery; no image
// data is downloaded or decompressed just to list a game.
class ShareSource final : public ByteSource {
public:
    ShareSource(Share& share, const std::string& path, std::uint64_t size)
        : share_(share), path_(path), size_(size) {}

    std::uint64_t size() const override { return size_; }

    bool read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const override {
        if (offset > size_ || length > size_ - offset) return false;
        std::string error;
        if (share_.read(path_, offset, destination, length, error)) return true;
        error_ = error;
        return false;
    }

    // Why the last read failed, for a caller whose parser only says "too short".
    const std::string& error() const { return error_; }

private:
    Share& share_;
    const std::string& path_;
    std::uint64_t size_;
    mutable std::string error_;
};

bool disc_header(Share& share, const std::string& path, const Entry& entry, Format format,
                 DiscHeader& header, RvzVerdict& verdict, std::string& error) {
    std::uint8_t bytes[512] = {};
    std::uint64_t offset = 0;
    if (format == Format::Rvz) {
        ShareSource source(share, path, entry.size);
        RvzHead head;
        if (!read_rvz_head(source, head, error)) {
            // A read that failed its signature is the reason, not a file
            // that is too short; a malformed file keeps the parser's own.
            if (share.signing_failed() && !source.error().empty()) error = source.error();
            return false;
        }
        verdict = check_rvz(head, entry.size);
        std::copy(head.disc_header.begin(), head.disc_header.end(), bytes);
    } else if (format == Format::Wbfs) {
        if (entry.size < sizeof(bytes) || !share.read(path, 0, bytes, sizeof(bytes), error)) return false;
        WbfsLayout layout;
        if (!parse_wbfs_header(bytes, layout, error)) return false;
        // A .wbfs file's game is in the first disc-info record. Reuse the
        // USB parser's layout checks and the common disc-header decoder.
        if (layout.used.size() != 1 || layout.used[0] != 0) {
            error = "the WBFS file does not contain one game in its first slot";
            return false;
        }
        offset = 512;
    }
    if (format != Format::Rvz) {
        if (offset > entry.size || kDiscHeaderBytes > entry.size - offset) {
            error = "the disc header is truncated";
            return false;
        }
        if (!share.read(path, offset, bytes, kDiscHeaderBytes, error)) return false;
    }
    if (!parse_disc_header(bytes, kDiscHeaderBytes, header, error)) return false;
    if (!header.wii_magic && !(format == Format::Rvz && header.gamecube_magic)) {
        error = "the image is not a Wii disc";
        return false;
    }
    // Titles go to logs as well as the future menu. Disallow line controls.
    for (char& c : header.title) {
        if (static_cast<unsigned char>(c) < 32 || c == 127) c = ' ';
    }
    return true;
}

}  // namespace

std::string Address::label() const {
    if (protocol == Protocol::Nfs4) return "nfs://" + host;
    return "smb://" + (user.empty() ? std::string() : escape(user) + "@") + host + "/" + escape(share);
}

std::string Address::menu_label() const {
    return label() + (folder.empty() ? "" : "/" + escape(folder, true));
}

std::string game_key(const Game& game) {
    Sha256 hash;
    const std::string label = game.share.label();
    for (const std::string* field : {&label, &game.share.folder, &game.path}) {
        hash.update(reinterpret_cast<const std::uint8_t*>(field->data()), field->size());
        const std::uint8_t separator = 0;
        hash.update(&separator, 1);
    }
    constexpr char digits[] = "0123456789abcdef";
    std::string key = "net-";
    for (std::uint8_t byte : hash.finish()) {
        key += digits[byte >> 4];
        key += digits[byte & 15];
    }
    return key;
}

bool valid_name(const std::string& name) {
    if (name.empty() || name.size() > 255 || name == "." || name == "..") return false;
    for (unsigned char c : name) {
        if (c < 32 || c == 127 || c == '/' || c == '\\' || c == ':') return false;
    }
    return utf8_valid(name);
}

bool valid_path(const std::string& path) {
    if (path.size() > kMaxPath) return false;
    if (path.empty()) return true;
    std::size_t start = 0;
    std::size_t depth = 0;
    for (;;) {
        const auto end = path.find('/', start);
        const auto count = (end == std::string::npos ? path.size() : end) - start;
        if (++depth > kMaxDepth || !valid_name(path.substr(start, count))) return false;
        if (end == std::string::npos) return true;
        start = end + 1;
    }
}

bool parse_address(const std::string& text, Address& out, std::string& error) {
    out = {};
    error = "invalid share address";
    if (text.size() > kMaxAddress || text.find_first_of("\r\n\t") != std::string::npos ||
        text.find('\0') != std::string::npos) return false;
    Address parsed;
    std::size_t start = 0;
    if (text.compare(0, 6, "smb://") == 0) {
        start = 6;
    } else if (text.compare(0, 6, "nfs://") == 0) {
        parsed.protocol = Protocol::Nfs4;
        start = 6;
    } else {
        error = "expected smb:// or nfs://";
        return false;
    }
    const auto slash = text.find('/', start);
    if (slash == std::string::npos || slash + 1 == text.size()) return false;
    const std::string authority = text.substr(start, slash - start);
    const auto at = authority.find('@');
    std::string host = authority;
    if (at != std::string::npos) {
        if (parsed.protocol != Protocol::Smb2 || authority.find('@', at + 1) != std::string::npos) return false;
        const auto colon = authority.find(':');
        const bool has_password = colon != std::string::npos && colon < at;
        const auto user_end = has_password ? colon : at;
        if (!decode(authority.substr(0, user_end), 31, parsed.user) || parsed.user.empty()) return false;
        if (has_password && !decode(authority.substr(colon + 1, at - colon - 1), 31, parsed.password)) return false;
        if (!ascii_credentials(parsed.user) || !ascii_credentials(parsed.password)) {
            error = "SMB credentials must use ASCII characters";
            return false;
        }
        host = authority.substr(at + 1);
    }
    if (!valid_host(host)) {
        error = "invalid IPv4 address or host name";
        return false;
    }
    parsed.host = host;
    // Split on the literal slashes first and decode each part on its own,
    // so "Team%2FGames" stays one name (and is refused) instead of turning
    // into share "Team" and folder "Games".
    std::string raw = text.substr(slash + 1);
    if (!raw.empty() && raw.back() == '/') raw.pop_back();
    std::string path;
    for (std::size_t part_start = 0;;) {
        const auto part_end = raw.find('/', part_start);
        const auto part_length = (part_end == std::string::npos ? raw.size() : part_end) - part_start;
        std::string part;
        if (!decode(raw.substr(part_start, part_length), kMaxPath, part)) return false;
        if (part.find('/') != std::string::npos || path.size() + part.size() + 1 > kMaxPath) {
            error = "invalid share path";
            return false;
        }
        if (part_start != 0) path += '/';
        path += part;
        if (part_end == std::string::npos) break;
        part_start = part_end + 1;
    }
    if (path.empty() || !valid_path(path)) {
        error = "invalid share path";
        return false;
    }
    if (parsed.protocol == Protocol::Smb2) {
        const auto separator = path.find('/');
        parsed.share = path.substr(0, separator);
        if (separator != std::string::npos) parsed.folder = path.substr(separator + 1);
    } else {
        parsed.folder = path;
    }
    out = std::move(parsed);
    error.clear();
    return true;
}

bool encode_address(const Address& address, std::string& out, std::string& error) {
    out.clear();
    if (!valid_host(address.host)) {
        error = "Enter a valid server IP address or name (up to 253 bytes).";
        return false;
    }
    if (address.user.size() > 31 || address.password.size() > 31 ||
        !ascii_credentials(address.user) || !ascii_credentials(address.password)) {
        error = "User name and password must each use at most 31 ASCII characters, with no control characters.";
        return false;
    }
    if ((address.protocol == Protocol::Nfs4 && (!address.user.empty() || !address.password.empty())) ||
        (address.user.empty() && !address.password.empty())) {
        error = "Leave the password empty for guest access. NFS does not use a user name or password.";
        return false;
    }
    if (address.share.size() > 255 || address.folder.size() > kMaxPath) {
        error = "The share name must fit in 255 bytes and the folder must fit in 768 bytes.";
        return false;
    }
    if (!can_allocate(4 * kMaxAddress)) {
        error = "There is not enough free memory.";
        return false;
    }
    const bool smb = address.protocol == Protocol::Smb2;
    if ((!smb && address.protocol != Protocol::Nfs4) || (!smb && !address.share.empty())) {
        error = "The encoded share address must fit in 2048 bytes and use valid text.";
        return false;
    }
    const std::string path = smb ? address.share + (address.folder.empty() ? "" : "/" + address.folder)
                                 : address.folder;
    // The SMB share is the first component of the same bounded path.
    if ((smb && !valid_name(address.share)) || path.empty() ||
        path.size() > kMaxPath || !valid_path(path)) {
        error = "Use a share and folder path of at most 768 bytes, with at most 32 names of 255 bytes. No empty names, dot names, colons, backslashes or control characters.";
        return false;
    }
    std::string encoded = smb ? "smb://" : "nfs://";
    if (!address.user.empty()) encoded += escape(address.user) + ":" + escape(address.password) + "@";
    encoded += address.host + "/";
    for (char c : path) {
        encoded += c == '/' ? "/" : escape(std::string(1, c));
    }
    Address checked;
    if (!parse_address(encoded, checked, error)) {
        error = "The encoded share address must fit in 2048 bytes and use valid text.";
        return false;
    }
    out = std::move(encoded);
    error.clear();
    return true;
}

bool parse_config(const std::string& text, std::vector<Address>& out,
                  std::vector<ConfigError>& errors, std::string& error,
                  std::vector<std::size_t>* lines) {
    out.clear();
    errors.clear();
    error.clear();
    if (lines) lines->clear();
    if (text.size() > kMaxConfigBytes) {
        error = "shares.txt exceeds 64 KiB";
        return false;
    }
    std::size_t start = 0;
    std::size_t number = 0;
    while (start < text.size()) {
        ++number;
        const auto newline = text.find('\n', start);
        const auto end = newline == std::string::npos ? text.size() : newline;
        const auto first = text.find_first_not_of(" \t\r", start);
        if (first != std::string::npos && first < end && text[first] != '#') {
            const auto last = text.find_last_not_of(" \t\r", end - 1);
            Address address;
            std::string reason;
            const auto length = last - first + 1;
            if (length > kMaxAddress) {
                reason = "the share address exceeds 2048 bytes";
            } else if (parse_address(text.substr(first, length), address, reason)) {
                if (out.size() == kMaxShares) {
                    reason = "at most 32 shares may be configured";
                } else if (!try_push_back(out, std::move(address))) {
                    error = "not enough memory for the share list";
                    return false;
                } else if (lines && !try_push_back(*lines, number)) {
                    error = "not enough memory for the share lines";
                    return false;
                }
            }
            if (!reason.empty() && !try_push_back(errors, ConfigError{number, reason})) {
                error = "not enough memory for the share errors";
                return false;
            }
        }
        if (newline == std::string::npos) break;
        start = newline + 1;
    }
    return true;
}

bool change_config(const std::string& text, std::size_t line, const Address* replacement,
                   std::string& out, std::string& error) {
    out.clear();
    std::vector<Address> addresses;
    std::vector<ConfigError> errors;
    std::vector<std::size_t> lines;
    if (!parse_config(text, addresses, errors, error, &lines)) return false;
    if (line != 0 && std::find(lines.begin(), lines.end(), line) == lines.end()) {
        error = "The share changed. Open Network shares again.";
        return false;
    }
    if (line == 0 && (!replacement || addresses.size() >= kMaxShares)) {
        error = "At most 32 shares may be configured. Remove a share first.";
        return false;
    }
    std::string encoded;
    if (replacement && !encode_address(*replacement, encoded, error)) return false;
    if (!can_allocate(kMaxConfigBytes + kMaxAddress + 3)) {
        error = "There is not enough free memory.";
        return false;
    }
    std::string changed = text;
    if (line == 0) {
        const std::string ending = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
        if (!changed.empty() && changed.back() != '\n') changed += ending;
        changed += encoded + ending;
    } else {
        std::size_t start = 0;
        for (std::size_t number = 1; number < line; ++number) start = text.find('\n', start) + 1;
        const auto newline = text.find('\n', start);
        const auto end = newline == std::string::npos ? text.size() : newline;
        if (replacement) {
            const auto first = text.find_first_not_of(" \t\r", start);
            const auto last = text.find_last_not_of(" \t\r", end - 1);
            changed.replace(first, last - first + 1, encoded);
        } else {
            changed.erase(start, end - start + (newline == std::string::npos ? 0 : 1));
        }
    }
    if (changed.size() > kMaxConfigBytes) {
        error = "shares.txt exceeds 64 KiB. Make room in the file on a computer.";
        return false;
    }
    out = std::move(changed);
    error.clear();
    return true;
}

bool validate_listing(const std::vector<Entry>& entries, std::string& error) {
    if (entries.size() > kMaxEntries) {
        error = "the folder has more than 4096 entries";
        return false;
    }
    std::set<std::string> seen;
    RoomBudget budget;
    for (const Entry& entry : entries) {
        if (!valid_name(entry.name)) {
            error = "the server returned an unsafe file name";
            return false;
        }
        if (!budget.need(entry.name.size() + 64)) {
            error = "not enough memory to check the folder";
            return false;
        }
        if (!seen.insert(entry.name).second) {
            error = "the server repeated a file name";
            return false;
        }
    }
    error.clear();
    return true;
}

bool discover(Share& share, const Address& address, std::vector<Game>& out, std::string& error,
              Log log, void* context, Stop stop) {
    out.clear();
    error.clear();
    std::vector<std::string> folders{std::string()};
    std::size_t examined = 0;
    for (std::size_t i = 0; i < folders.size(); ++i) {
        if (stop && stop()) {
            error = "the share scan was stopped";
            out.clear();
            return false;
        }
        std::vector<Entry> entries;
        std::string why;
        if (!share.list(folders[i], entries, why) || !validate_listing(entries, why)) {
            note(log, context, "The share folder could not be scanned: " + why + ".");
            // A reply that failed its signature ends the connection: what
            // is left of the scan would be partial, so it fails as a whole.
            if (i != 0 && !share.signing_failed()) continue;
            out.clear();
            error = why;
            return false;
        }
        if (entries.size() > kMaxScanEntries - examined) {
            error = "the share scan exceeds 16384 entries";
            out.clear();
            return false;
        }
        examined += entries.size();
        for (const Entry& entry : entries) {
            if (stop && stop()) {
                error = "the share scan was stopped";
                out.clear();
                return false;
            }
            const std::string path = folders[i].empty() ? entry.name : folders[i] + "/" + entry.name;
            if (!valid_path(path)) continue;
            if (entry.is_folder) {
                if (i == 0 && !try_push_back(folders, path)) {
                    error = "not enough memory for the game folders";
                    out.clear();
                    return false;
                }
                continue;
            }
            if (split_piece(entry.name)) {
                note(log, context, "Skipped " + path + ": split WBFS files are not supported yet.");
                continue;
            }
            Format format;
            if (extension(entry.name, ".iso")) {
                format = Format::Iso;
            } else if (extension(entry.name, ".rvz")) {
                format = Format::Rvz;
            } else if (extension(entry.name, ".wbfs")) {
                format = Format::Wbfs;
                const std::string base = path_fold_case(entry.name.substr(0, entry.name.size() - 5));
                const bool split = std::any_of(entries.begin(), entries.end(), [&](const Entry& sibling) {
                    return !sibling.is_folder && split_piece(sibling.name) &&
                           path_fold_case(sibling.name.substr(0, sibling.name.find_last_of('.'))) == base;
                });
                if (split) {
                    note(log, context, "Skipped " + path + ": split WBFS files are not supported yet.");
                    continue;
                }
            } else {
                continue;
            }
            DiscHeader header;
            RvzVerdict verdict;
            if (!disc_header(share, path, entry, format, header, verdict, why)) {
                // A reply that failed its signature closed the connection:
                // the list would be partial, so the scan fails instead.
                if (share.signing_failed()) {
                    error = why;
                    out.clear();
                    return false;
                }
                note(log, context, "Skipped " + path + ": its disc header could not be read (" + why + ").");
                continue;
            }
            Game game;
            game.share = address;
            game.path = path;
            game.size = entry.size;
            game.format = format;
            game.id = header.game_id;
            game.title = header.title;
            game.gamecube = header.gamecube_magic;
            game.rvz_support = verdict.support;
            game.rvz_reasons = std::move(verdict.reasons);
            if (out.size() == kMaxGames || !try_push_back(out, std::move(game))) {
                error = "the game list exceeds its memory or 2048-game limit";
                out.clear();
                return false;
            }
        }
    }
    // A stop asked for during the last folder's listing, which may have
    // come back empty, still discards what was found.
    if (stop && stop()) {
        error = "the share scan was stopped";
        out.clear();
        return false;
    }
    return true;
}

}  // namespace riftwii::netshare
