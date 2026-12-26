// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/update.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <string_view>
#include <vector>

#include "riftwii/checkedalloc.hpp"
#include "riftwii/jsonreader.hpp"
#include "riftwii/pluginfile.hpp"
#include "riftwii/textlines.hpp"

namespace riftwii {

bool update_pack_memory_size(unsigned long long pack_bytes, std::size_t tls_bytes, UpdatePackMemory& out) {
    out = UpdatePackMemory{};
    // Headers, plus a chunked answer's framing: about 8 bytes a chunk, so
    // a 32nd of the body covers chunks down to 256 bytes (GitHub's release
    // files come with a Content-Length and need none of it).
    constexpr std::size_t kHttpSpareBytes = 64u << 10;
    if (pack_bytes == 0 || pack_bytes > kMaxUpdatePackBytes) return false;
    const std::size_t body_bytes = static_cast<std::size_t>(pack_bytes);
    const std::size_t response_bytes = body_bytes + kHttpSpareBytes + body_bytes / 32;
    const std::size_t tls_offset = (response_bytes + 31) & ~std::size_t(31);
    if (tls_bytes > kMaxCheckedBytes - tls_offset) return false;
    out.response_bytes = response_bytes;
    out.tls_offset = tls_offset;
    out.total_bytes = tls_offset + tls_bytes;
    return true;
}

namespace {

// Calls member(key) with the reader at each member's value, which it reads
// or skips.
template <typename Member>
bool read_object(JsonReader& reader, Member member) {
    if (!reader.take('{')) return false;
    if (reader.take('}')) return true;
    do {
        std::string key;
        if (!reader.string(key) || !reader.take(':') || !member(key)) return false;
    } while (reader.take(','));
    return reader.take('}');
}

struct AssetEntry {
    std::string name;
    ReleaseAsset asset;
    bool refused = false;  // a digest or size GitHub wouldn't send
};

// One entry of the release's "assets". An uploader's own members are
// skipped with it, so they never count as the asset's.
bool read_asset(JsonReader& reader, AssetEntry& entry) {
    constexpr int kMemberDepth = 3;
    return read_object(reader, [&](const std::string& key) {
        const char first = reader.peek();
        if (key == "name" && first == '"') return reader.string(entry.name);
        if (key == "browser_download_url" && first == '"') return reader.string(entry.asset.url);
        if (first == 'n') return reader.skip_value(kMemberDepth);  // null: GitHub has none
        if (key == "digest") {
            std::string digest;
            if (first != '"') {
                entry.refused = true;
                return reader.skip_value(kMemberDepth);
            }
            if (!reader.string(digest)) return false;
            for (char& letter : digest) letter = ascii_lower(letter);
            if (digest.compare(0, 7, "sha256:") == 0) entry.asset.sha256 = digest.substr(7);
            if (!sha256_hex_ok(entry.asset.sha256)) entry.refused = true;
            return true;
        }
        if (key == "size") {
            std::uint64_t size = 0;
            bool whole = false;
            if (!reader.number(size, whole)) return false;
            if (!whole || size == 0) entry.refused = true;
            entry.asset.size = size;
            return true;
        }
        return reader.skip_value(kMemberDepth);
    });
}

// Reads the whole answer: read_member gets each of the release's own
// members, and nothing may follow the release.
template <typename Member>
bool read_release(const std::string& json, Member read_member) {
    JsonReader reader(json.data(), json.size());
    return read_object(reader, [&](const std::string& key) { return read_member(reader, key); }) && reader.at_end();
}

}  // namespace

bool release_tag_from_json(const std::string& json, std::string& tag) {
    std::string text;
    const bool read = read_release(json, [&](JsonReader& reader, const std::string& key) {
        if (key == "tag_name" && text.empty() && reader.peek() == '"') return reader.string(text);
        return reader.skip_value(1);
    });
    if (!read) return false;
    // Tags are stored and later appended to a GitHub API URL (releases look like "v2610-691"),
    // so only A-Z a-z 0-9 . _ + - pass.
    if (text.empty() || text.size() > 64) return false;
    for (const char c : text) {
        const unsigned char u = static_cast<unsigned char>(c);
        const bool ok = (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9') ||
                        u == '.' || u == '_' || u == '+' || u == '-';
        if (!ok) return false;
    }
    // "." and ".." would climb out of tags/ once normalised.
    if (text == "." || text == "..") return false;
    tag = text;
    return true;
}

bool riftwii_release_asset_url(const std::string& url) {
    // Owner and repository names are not case-sensitive on GitHub.
    std::string lowered;
    for (const char c : url) {
        // No address has a blank or a control character; a NUL would cut it short later.
        if (static_cast<unsigned char>(c) <= ' ') return false;
        lowered += ascii_lower(c);
    }
    static const char* const kReleaseFiles[] = {
        "https://github.com/kakarottocake/riftwii/releases/download/",
        "https://github.com/riftwii/riftwii/releases/download/",
    };
    for (const char* prefix : kReleaseFiles) {
        const std::size_t n = std::char_traits<char>::length(prefix);
        // A tag and a file name after the prefix, both there, nothing more,
        // and never another level up.
        if (lowered.size() <= n || lowered.compare(0, n, prefix) != 0) continue;
        const std::string rest = lowered.substr(n);
        const std::size_t slash = rest.find('/');
        if (slash == std::string::npos || slash == 0 || slash + 1 == rest.size()) return false;
        if (rest.find('/', slash + 1) != std::string::npos || rest.find("..") != std::string::npos) return false;
        return true;
    }
    return false;
}

bool release_asset_from_json(const std::string& json, const std::string& name, ReleaseAsset& out) {
    AssetEntry found;
    const bool read = read_release(json, [&](JsonReader& reader, const std::string& key) {
        if (key != "assets" || !reader.take('[')) return reader.skip_value(1);
        if (reader.take(']')) return true;
        do {
            AssetEntry entry;
            if (reader.peek() != '{') {
                if (!reader.skip_value(2)) return false;
            } else if (!read_asset(reader, entry)) {
                return false;
            }
            if (found.name.empty() && entry.name == name) found = entry;
        } while (reader.take(','));
        return reader.take(']');
    });
    if (!read || found.name.empty() || found.refused || !riftwii_release_asset_url(found.asset.url)) return false;
    out = found.asset;
    return true;
}

namespace {

// Compare decimal runs by length first so a long tag cannot overflow a counter.
std::string_view version_number(std::string_view& text) {
    const auto digits = text.substr(0, text.find_first_not_of("0123456789"));
    text.remove_prefix(digits.size());
    const auto first = digits.find_first_not_of('0');
    if (first == std::string_view::npos) return digits.substr(0, 1);
    return digits.substr(first);
}

int compare_number(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return left.size() < right.size() ? -1 : 1;
    if (left == right) return 0;
    return left < right ? -1 : 1;
}

}  // namespace

int compare_versions(const std::string& a, const std::string& b) {
    std::string_view left = a, right = b;
    if (!left.empty() && (left.front() == 'v' || left.front() == 'V')) left.remove_prefix(1);
    if (!right.empty() && (right.front() == 'v' || right.front() == 'V')) right.remove_prefix(1);
    const int month = compare_number(version_number(left), version_number(right));
    if (month != 0) return month;
    if (!left.empty() && left.front() == '-') left.remove_prefix(1);
    if (!right.empty() && right.front() == '-') right.remove_prefix(1);
    return compare_number(version_number(left), version_number(right));
}

namespace {

// A DOL on the SD card as running_dol_path takes one: "sd:/...", ending
// ".dol" (any case), not climbing out with "..".
bool card_dol_path(const std::string& path) {
    if (path.rfind("sd:/", 0) != 0 || path.size() < 8) return false;
    std::string tail = path.substr(path.size() - 4);
    for (char& c : tail) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const bool climbs = path.find("/../") != std::string::npos ||
                        (path.size() >= 3 && path.compare(path.size() - 3, 3, "/..") == 0);
    return tail == ".dol" && !climbs && path.find('\0') == std::string::npos;
}

constexpr std::size_t kReturnNotePathMax = 255;

}  // namespace

std::string ctgpr_return_note_text(const std::string& dol_path, const std::string& version) {
    if (!card_dol_path(dol_path) || dol_path.size() > kReturnNotePathMax || version.empty() ||
        dol_path.find('\n') != std::string::npos || version.find('\n') != std::string::npos)
        return "";
    return dol_path + "\n" + version + "\n";
}

std::string ctgpr_return_note_path(const std::string& text, const std::string& version,
                                   const std::function<bool(const std::string&)>& is_file) {
    const auto trimmed = [](std::string s) {
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
        return s;
    };
    const std::size_t line = text.find('\n');
    if (line == std::string::npos) return "";
    const std::string path = trimmed(text.substr(0, line));
    const std::string build = trimmed(text.substr(line + 1));
    if (version.empty() || build != version || path.size() > kReturnNotePathMax || !card_dol_path(path)) return "";
    return is_file(path) ? path : "";
}

std::string running_dol_path(const char* launch_path, const std::function<bool(const std::string&)>& is_file) {
    constexpr const char* kDefaultDol = "sd:/apps/riftwii/boot.dol";
    std::string path = launch_path != nullptr ? launch_path : "";
    if (!path.empty()) {
        if (path.rfind("/apps/", 0) == 0) path = "sd:" + path;
        // A device other than the card ("usb:/apps/riftwii/boot.dol"): the
        // SD copy, if there is one, is not what is running.
        const std::size_t colon = path.find(':');
        const bool on_sd = path.rfind("sd:/", 0) == 0;
        if (colon != std::string::npos && !on_sd) return "";
        std::string tail = path.size() >= 4 ? path.substr(path.size() - 4) : std::string();
        for (char& c : tail) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        // argv[0] is the loader's, but it names the file an update replaces
        // and CTGP-R's way back: a path that climbs out with ".." is not used.
        const bool climbs = path.find("/../") != std::string::npos ||
                            (path.size() >= 3 && path.compare(path.size() - 3, 3, "/..") == 0);
        if (on_sd && !climbs && tail == ".dol" && is_file(path)) return path;
    }
    return is_file(kDefaultDol) ? kDefaultDol : "";
}

bool plan_update_writes(const ThemePack& apps, const std::string& release, const std::string& plugin_dir,
                        const std::string& dol_path, std::vector<UpdateWrite>& out, std::string& error) {
    out.clear();
    static const std::string kPluginsFolder = "riftwii/plugins/";
    // The releases' tags are "v2610-500"; the version in a file name is
    // the build's own, "2610-500".
    const bool tagged = !release.empty() && (release[0] == 'v' || release[0] == 'V');
    const std::string version = tagged ? release.substr(1) : release;
    if (version.empty() || dol_path.empty() || plugin_dir.empty() || plugin_dir.back() != '/') {
        error = "the update has no version, DOL path or plugin folder to write to";
        return false;
    }
    std::vector<UpdateWrite> plugins;
    std::vector<UpdateWrite> fonts;
    for (const ThemePackFile& file : apps.files) {
        // Both external fonts and their license follow the renamed DOL,
        // before that DOL replaces the old version.
        if (is_menu_font_file(file.path)) {
            UpdateWrite font;
            const std::string filename = file.path.substr(file.path.rfind('/') + 1);
            font.path = dol_path.substr(0, dol_path.rfind('/') + 1) + filename;
            font.offset = file.offset;
            font.size = file.size;
            if (!try_push_back(fonts, std::move(font))) {
                error = "not enough memory for the update's font list";
                return false;
            }
            continue;
        }
        if (file.path.compare(0, kPluginsFolder.size(), kPluginsFolder) != 0) continue;  // the next start's
        const std::string name = file.path.substr(kPluginsFolder.size());
        std::string plugin;
        std::string its_version;
        if (name.find('/') != std::string::npos || !plugin_file_parse(name, plugin, its_version)) {
            error = "the update's apps pack has a plugin file RiftWii does not write: " + file.path;
            return false;
        }
        if (its_version != version) {
            error = "the update's plugin " + name + " is not for " + version + ", the version being installed";
            return false;
        }
        UpdateWrite write;
        write.path = plugin_dir + name;
        write.offset = file.offset;
        write.size = file.size;
        if (!try_push_back(plugins, std::move(write))) {
            error = "not enough memory for the update's plugin list";
            return false;
        }
    }
    if (!try_reserve(out, plugins.size() + fonts.size() + 1)) {
        error = "not enough memory for the update's file list";
        return false;
    }
    out.insert(out.end(), std::make_move_iterator(plugins.begin()), std::make_move_iterator(plugins.end()));
    out.insert(out.end(), std::make_move_iterator(fonts.begin()), std::make_move_iterator(fonts.end()));
    UpdateWrite dol;
    dol.path = dol_path;
    dol.dol = true;
    out.push_back(dol);
    return true;
}

}  // namespace riftwii
