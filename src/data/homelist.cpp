// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/homelist.hpp"

#include <string_view>

#include "riftwii/checkedalloc.hpp"
#include "riftwii/imagevolume.hpp"
#include "riftwii/nandchannel.hpp"

namespace riftwii {
namespace {

// Room kept for the last line ("end " and a count of up to 20 digits).
constexpr std::size_t kFooterRoom = 32;

constexpr const char* kGamesOnlyFirstLine = "homelist 1";
constexpr const char* kNoUsbLineFirstLine = "homelist 2";
constexpr const char* kFirstLine = "homelist 3";
constexpr const char* kUsbLineStart = "usb-drive\t";
constexpr const char* kLastLineStart = "end ";
constexpr char kHexDigits[] = "0123456789abcdef";

bool has_control_character(const std::string& text) {
    for (const char c : text) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || byte == 0x7F) return true;
    }
    return false;
}

bool valid_id(const std::string& id) {
    if (id.empty() || id.size() > 6) return false;
    for (const char c : id) {
        const unsigned char byte = static_cast<unsigned char>(c);
        // Printable ASCII, and nothing that separates folders: the ID names
        // files elsewhere (a cover, a game's choices).
        if (byte <= 0x20 || byte >= 0x7F || c == '/' || c == '\\') return false;
    }
    return true;
}

bool valid_path(const std::string& path) {
    return !path.empty() && path.size() <= kHomeListMaxPath && !has_control_character(path);
}

bool path_on_sd(const std::string& path) { return path.compare(0, 4, "sd:/") == 0; }

struct UsbName {
    RememberedUsb usb;
    const char* name;
};
constexpr UsbName kUsbNames[] = {
    {RememberedUsb::Unread, "unread"},
    {RememberedUsb::None, "none"},
    {RememberedUsb::Games, "games"},
    {RememberedUsb::Extras, "extras"},
};

const char* usb_name(RememberedUsb usb) {
    for (const UsbName& known : kUsbNames)
        if (known.usb == usb) return known.name;
    return kUsbNames[0].name;
}

bool parse_usb_name(const std::string& name, RememberedUsb& out) {
    for (const UsbName& known : kUsbNames) {
        if (name != known.name) continue;
        out = known.usb;
        return true;
    }
    return false;
}

// The decimal number `text` is, when it is one of at most `max`.
bool parse_number(const std::string& text, std::size_t max, std::size_t& out) {
    if (text.empty() || text.size() > 9) return false;
    std::size_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        value = value * 10 + static_cast<std::size_t>(c - '0');
    }
    if (value > max) return false;
    // "007" is not how a number is written here.
    if (text.size() > 1 && text[0] == '0') return false;
    out = value;
    return true;
}

bool parse_marks(const std::string& marks, RememberedGame& game) {
    if (marks == "-") return true;
    if (marks.empty()) return false;
    for (const char mark : marks) {
        if (mark == 'g' && !game.gamecube) game.gamecube = true;
        else if (mark == 'm' && !game.has_mods) game.has_mods = true;
        else return false;  // an unknown mark, or one given twice
    }
    return true;
}

template <std::size_t Count>
bool split_fields(const std::string& line, std::string (&fields)[Count]) {
    std::size_t field = 0;
    std::size_t start = 0;
    for (;;) {
        const std::size_t tab = line.find('\t', start);
        if (field == Count) return false;
        fields[field++] = line.substr(start, tab == std::string::npos ? std::string::npos : tab - start);
        if (tab == std::string::npos) break;
        start = tab + 1;
    }
    return field == Count;
}

bool valid_name(const std::string& name) {
    return !name.empty() && name.size() <= kHomeListMaxName && !has_control_character(name);
}

bool valid_wad(const RememberedWad& wad) {
    return classify_channel(wad.title_id).kind != ChannelKind::None &&
           wad.game_id.size() == 6 && valid_id(wad.game_id) &&
           wad.game_id.compare(0, 4, channel_code(wad.title_id)) == 0 && valid_name(wad.name);
}

bool parse_wad_line(const std::string& line, RememberedWad& wad) {
    std::string fields[4];
    if (!split_fields(line, fields) || fields[1].size() != 16) return false;
    for (const char digit : fields[1]) {
        const std::size_t value = std::string_view(kHexDigits).find(digit);
        if (value == std::string_view::npos) return false;
        wad.title_id = (wad.title_id << 4) | value;
    }
    wad.game_id = std::move(fields[2]);
    wad.name = std::move(fields[3]);
    return valid_wad(wad);
}

// A disc header's title may hold any bytes: one that can't be written in a
// line is left empty, as the game is still found by its path.
bool valid_title(const std::string& title) {
    return title.size() <= kHomeListMaxName && !has_control_character(title);
}

// `whole`: version 3's nine fields, with the revision and title.
bool parse_game_line(const std::string& line, bool whole, RememberedGame& game) {
    std::string fields[9];
    game = RememberedGame{};
    if (whole) {
        if (!split_fields(line, fields)) return false;
        std::size_t revision = 0;
        if (!parse_number(fields[7], 255, revision) || !valid_title(fields[8])) return false;
        game.revision = static_cast<std::uint8_t>(revision);
        game.title = fields[8];
    } else {
        std::string older[7];
        if (!split_fields(line, older)) return false;
        for (std::size_t i = 0; i < 7; ++i) fields[i] = std::move(older[i]);
    }
    if (fields[0] == "usb") game.usb = true;
    else if (fields[0] != "sd") return false;
    game.id = fields[1];
    std::size_t disc_number = 0;
    if (!parse_number(fields[2], 255, disc_number)) return false;
    game.disc_number = static_cast<std::uint8_t>(disc_number);
    if (!parse_marks(fields[3], game)) return false;
    game.name = fields[4];
    game.path = fields[5];
    game.patch_source = fields[6];
    return remembered_game_valid(game);
}

}  // namespace

bool remembered_game_valid(const RememberedGame& game) {
    if (!valid_id(game.id)) return false;
    if (!valid_name(game.name)) return false;
    if (!valid_path(game.path)) return false;
    if (game.usb ? !is_usb_path(game.path) : !path_on_sd(game.path)) return false;
    // The original a patch is made from may be on either drive.
    if (!game.patch_source.empty() &&
        (!valid_path(game.patch_source) || (!is_usb_path(game.patch_source) && !path_on_sd(game.patch_source)))) {
        return false;
    }
    return true;
}

RememberedUsb remembered_usb_after_look(bool off, bool read, bool disc, bool extras, const RememberedHome* before) {
    if (off) return RememberedUsb::None;
    if (read) {
        if (disc) return RememberedUsb::Unread;
        return extras ? RememberedUsb::Extras : RememberedUsb::Games;
    }
    if (!before) return RememberedUsb::None;
    if (before->usb == RememberedUsb::Games || before->usb == RememberedUsb::Extras) return RememberedUsb::Unread;
    for (const RememberedGame& game : before->games)
        if (game.usb) return RememberedUsb::Unread;
    return RememberedUsb::None;
}

std::string serialize_home_list(const RememberedHome& home) {
    std::string text =
        "# RiftWii: the games and SD WADs Home found last time it read the drives. Home shows them\n"
        "# at once at the next start. Safe to delete.\n";
    text += kFirstLine;
    text += '\n';
    text += kUsbLineStart;
    // Changed below when a game is left out ("unread" may be longer than
    // what is written here: kFooterRoom has the room for it).
    const std::size_t usb_name_at = text.size();
    const std::string usb_written = usb_name(home.usb);
    text += usb_written;
    text += '\n';
    std::size_t wads_written = 0;
    for (const RememberedWad& wad : home.wads) {
        if (wads_written == kHomeListMaxWads) break;
        if (!valid_wad(wad)) continue;
        std::string title_id(16, '0');
        std::uint64_t digits = wad.title_id;
        for (std::size_t end = title_id.size(); end > 0; --end) {
            title_id[end - 1] = kHexDigits[digits & 0xf];
            digits >>= 4;
        }
        const std::string line = "wad\t" + title_id + '\t' + wad.game_id + '\t' + wad.name + '\n';
        if (text.size() + line.size() + kFooterRoom > kHomeListMaxBytes) break;
        text += line;
        ++wads_written;
    }
    std::size_t games_written = 0;
    for (const RememberedGame& game : home.games) {
        if (games_written == kHomeListMaxGames) break;
        if (!remembered_game_valid(game)) continue;
        std::string line;
        std::string marks;
        if (game.gamecube) marks += 'g';
        if (game.has_mods) marks += 'm';
        if (marks.empty()) marks = "-";
        line += game.usb ? "usb" : "sd";
        line += '\t';
        line += game.id;
        line += '\t';
        line += std::to_string(static_cast<unsigned>(game.disc_number));
        line += '\t';
        line += marks;
        line += '\t';
        line += game.name;
        line += '\t';
        line += game.path;
        line += '\t';
        line += game.patch_source;
        line += '\t';
        line += std::to_string(static_cast<unsigned>(game.revision));
        line += '\t';
        if (valid_title(game.title)) line += game.title;
        line += '\n';
        // The file must stay readable: a record that would take it past
        // the byte limit, footer included, is not written, nor any after it.
        if (text.size() + line.size() + kFooterRoom > kHomeListMaxBytes) break;
        text += line;
        ++games_written;
    }
    if (games_written != home.games.size())
        text.replace(usb_name_at, usb_written.size(), usb_name(RememberedUsb::Unread));
    text += kLastLineStart;
    text += std::to_string(games_written + wads_written);
    text += '\n';
    return text;
}

bool parse_home_list(const std::string& text, RememberedHome& out) {
    out = RememberedHome{};
    if (text.size() > kHomeListMaxBytes) return false;
    RememberedHome home;
    bool first_line_seen = false;
    bool allows_wads = false;
    bool whole = false;  // version 3
    bool usb_line_seen = false;
    bool last_line_seen = false;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        const std::size_t length = end - start;
        if (length > 2 * (kHomeListMaxPath + kHomeListMaxName) + 64) return false;
        std::string line = text.substr(start, length);
        start = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        if (last_line_seen) return false;  // something after the count
        if (!first_line_seen) {
            whole = line == kFirstLine;
            allows_wads = whole || line == kNoUsbLineFirstLine;
            if (!allows_wads && line != kGamesOnlyFirstLine) return false;
            first_line_seen = true;
            continue;
        }
        if (line.compare(0, 4, kLastLineStart) == 0 && line.find('\t') == std::string::npos) {
            std::size_t counted = 0;
            if (!parse_number(line.substr(4), kHomeListMaxGames + kHomeListMaxWads, counted) ||
                counted != home.games.size() + home.wads.size()) return false;
            last_line_seen = true;
            continue;
        }
        if (whole && !usb_line_seen) {
            const std::string start_text = kUsbLineStart;
            if (line.compare(0, start_text.size(), start_text) != 0 ||
                !parse_usb_name(line.substr(start_text.size()), home.usb)) {
                return false;
            }
            usb_line_seen = true;
            continue;
        }
        if (allows_wads && line.compare(0, 4, "wad\t") == 0) {
            RememberedWad wad;
            if (home.wads.size() == kHomeListMaxWads || !parse_wad_line(line, wad)) return false;
            if (!try_push_back(home.wads, std::move(wad))) return false;
        } else {
            RememberedGame game;
            if (home.games.size() == kHomeListMaxGames || !parse_game_line(line, whole, game)) return false;
            if (!try_push_back(home.games, std::move(game))) return false;
        }
    }
    if (!last_line_seen || (whole && !usb_line_seen)) return false;
    out = std::move(home);
    return true;
}

}  // namespace riftwii
