// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/homelist.hpp"

#include <cstdint>
#include <string_view>

#include "riftwii/checkedalloc.hpp"
#include "riftwii/imagevolume.hpp"
#include "riftwii/nandchannel.hpp"
#include "riftwii/textlines.hpp"

namespace riftwii {
namespace {

// Room kept for the last line ("end " and a count of up to 20 digits).
constexpr std::size_t kFooterRoom = 32;

constexpr const char* kGamesOnlyFirstLine = "homelist 1";
constexpr const char* kNoUsbLineFirstLine = "homelist 2";
constexpr const char* kNoChannelsFirstLine = "homelist 3";
constexpr const char* kFirstLine = "homelist 4";
constexpr const char* kWholeLine = "library\twhole";
constexpr const char* kPartLine = "library\tpart";
constexpr const char* kUsbLineStart = "usb-drive\t";
constexpr const char* kNamesLineStart = "names\t";
constexpr const char* kEmulatorLineStart = "emulator\t";
constexpr const char* kLastLineStart = "end ";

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
    // Versions 3 and older: a drive with more than the list held.
    {RememberedUsb::Games, "extras"},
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

bool valid_name(const std::string& name) {
    return !name.empty() && name.size() <= kHomeListMaxName && !has_control_character(name);
}

struct PlaceName {
    ChannelPlace place;
    const char* name;
};
constexpr PlaceName kPlaceNames[] = {
    {ChannelPlace::Wii, "wii"},
    {ChannelPlace::EmuNand, "nand"},
    {ChannelPlace::Wad, "wad"},
    {ChannelPlace::MovedToCard, "card"},
};

const char* place_name(ChannelPlace place) {
    for (const PlaceName& known : kPlaceNames)
        if (known.place == place) return known.name;
    return kPlaceNames[0].name;
}

bool parse_place_name(const std::string& name, ChannelPlace& out) {
    for (const PlaceName& known : kPlaceNames) {
        if (name != known.name) continue;
        out = known.place;
        return true;
    }
    return false;
}

bool on_a_drive(const std::string& path) { return valid_path(path) && (path_on_sd(path) || is_usb_path(path)); }

// What every version's channels have; the place and path are version 4's.
bool valid_channel_names(const RememberedChannel& channel) {
    const bool listed = channel.wfs || classify_channel(channel.title_id).kind != ChannelKind::None ||
                        (channel.non_game && is_nintendo_channel(channel.title_id));
    return listed && channel.game_id.size() == 6 && valid_id(channel.game_id) &&
           channel.game_id.compare(0, 4, channel_code(channel.title_id)) == 0 && valid_name(channel.name);
}

bool parse_title_id(const std::string& digits, std::uint64_t& title_id) {
    if (digits.size() != 16) return false;
    title_id = 0;
    for (const char digit : digits) {
        const int value = lower_hex_digit(digit);
        if (value < 0) return false;
        title_id = (title_id << 4) | static_cast<std::uint64_t>(value);
    }
    return true;
}

// Versions 2 and 3: a WAD's names without its path.
bool parse_wad_line(const std::string& line, RememberedChannel& wad) {
    std::string fields[4];
    if (!split_tab_fields(line, fields) || !parse_title_id(fields[1], wad.title_id)) return false;
    wad.place = ChannelPlace::Wad;
    wad.game_id = std::move(fields[2]);
    wad.name = std::move(fields[3]);
    return valid_channel_names(wad);
}

bool parse_channel_line(const std::string& line, RememberedChannel& channel) {
    std::string fields[11];
    if (!split_tab_fields(line, fields) || !parse_title_id(fields[1], channel.title_id)) return false;
    channel.game_id = std::move(fields[2]);
    channel.playable = false;
    if (fields[3].empty()) return false;
    if (fields[3] != "-") {
        for (const char mark : fields[3]) {
            bool* const flag = mark == 'p' ? &channel.playable : mark == 'n' ? &channel.non_game
                             : mark == 'w' ? &channel.wfs : mark == 'h' ? &channel.hidden : nullptr;
            if (!flag || *flag) return false;  // an unknown mark, or one given twice
            *flag = true;
        }
    }
    if (!parse_place_name(fields[4], channel.place)) return false;
    channel.name = std::move(fields[5]);
    channel.path = std::move(fields[6]);
    channel.banner = std::move(fields[7]);
    channel.folder = std::move(fields[8]);
    return parse_cache_number(fields[9], UINT64_MAX, channel.size) &&
           parse_cache_number(fields[10], UINT64_MAX, channel.modified) && remembered_channel_valid(channel);
}

std::string channel_line(const RememberedChannel& channel) {
    std::string marks;
    if (channel.playable) marks += 'p';
    if (channel.non_game) marks += 'n';
    if (channel.wfs) marks += 'w';
    if (channel.hidden) marks += 'h';
    if (marks.empty()) marks = "-";
    std::string line = "channel\t";
    append_hex(line, channel.title_id, 16);
    for (const std::string& field : {channel.game_id, marks, std::string(place_name(channel.place)), channel.name,
                                     channel.path, channel.banner, channel.folder, std::to_string(channel.size),
                                     std::to_string(channel.modified)}) {
        line += '\t';
        line += field;
    }
    line += '\n';
    return line;
}

// An emulator's description is a text file of its own: its line breaks,
// tabs and other control characters are written as \n, \t and \x01.
std::string escape_text(const std::string& text) {
    std::string out;
    out.reserve(text.size() + text.size() / 16);
    for (const char c : text) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (byte < 0x20 || byte == 0x7F) {
            out += "\\x";
            append_hex(out, byte, 2);
        } else out += c;
    }
    return out;
}

bool unescape_text(const std::string& text, std::string& out) {
    out.clear();
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\\') {
            out += text[i];
            continue;
        }
        if (++i == text.size()) return false;
        if (text[i] == '\\') out += '\\';
        else if (text[i] == 'n') out += '\n';
        else if (text[i] == 't') out += '\t';
        else if (text[i] == 'x' && i + 2 < text.size()) {
            const int high = lower_hex_digit(text[i + 1]);
            const int low = lower_hex_digit(text[i + 2]);
            if (high < 0 || low < 0) return false;
            out += static_cast<char>(high * 16 + low);
            i += 2;
        } else return false;
    }
    return true;
}

bool parse_emulator_line(const std::string& line, RememberedEmulator& emulator) {
    std::string fields[5];
    if (!split_tab_fields(line, fields)) return false;
    emulator.wiiflow = fields[1] == "wiiflow";
    if (!emulator.wiiflow && fields[1] != "app") return false;
    emulator.folder = std::move(fields[2]);
    emulator.program = std::move(fields[3]);
    return unescape_text(fields[4], emulator.description) && remembered_emulator_valid(emulator);
}

bool parse_rom_line(const std::string& line, std::size_t emulators, RememberedRom& rom) {
    std::string fields[3];
    std::uint64_t emulator = 0;
    if (!split_tab_fields(line, fields) || emulators == 0 || !parse_cache_number(fields[1], emulators - 1, emulator))
        return false;
    rom.emulator = static_cast<std::size_t>(emulator);
    rom.path = std::move(fields[2]);
    return on_a_drive(rom.path);
}

bool valid_language(const std::string& language) {
    if (language.size() > 15) return false;
    for (const char c : language)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_')) return false;
    return true;
}

// A disc header's title may hold any bytes: one that can't be written in a
// line is left empty, as the game is still found by its path.
bool valid_title(const std::string& title) {
    return title.size() <= kHomeListMaxName && !has_control_character(title);
}

// `whole`: the nine fields since version 3, with the revision and title.
bool parse_game_line(const std::string& line, bool whole, RememberedGame& game) {
    std::string fields[9];
    game = RememberedGame{};
    if (whole) {
        if (!split_tab_fields(line, fields)) return false;
        std::uint64_t revision = 0;
        if (!parse_cache_number(fields[7], 255, revision, 9) || !valid_title(fields[8])) return false;
        game.revision = static_cast<std::uint8_t>(revision);
        game.title = fields[8];
    } else {
        std::string older[7];
        if (!split_tab_fields(line, older)) return false;
        for (std::size_t i = 0; i < 7; ++i) fields[i] = std::move(older[i]);
    }
    if (fields[0] == "usb") game.usb = true;
    else if (fields[0] != "sd") return false;
    game.id = fields[1];
    std::uint64_t disc_number = 0;
    if (!parse_cache_number(fields[2], 255, disc_number, 9)) return false;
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

bool remembered_channel_valid(const RememberedChannel& channel) {
    if (!valid_channel_names(channel)) return false;
    if (!channel.banner.empty() && (channel.banner[0] != '/' || !valid_path(channel.banner))) return false;
    if (!channel.folder.empty() &&
        (channel.place != ChannelPlace::Wad || !valid_path(channel.folder) || !path_on_sd(channel.folder)))
        return false;
    switch (channel.place) {
        case ChannelPlace::Wii: return channel.path.empty();
        case ChannelPlace::Wad: return on_a_drive(channel.path);
        default: return valid_path(channel.path) && path_on_sd(channel.path);
    }
}

bool remembered_emulator_valid(const RememberedEmulator& emulator) {
    return on_a_drive(emulator.folder) && on_a_drive(emulator.program) && !emulator.description.empty() &&
           emulator.description.size() <= kHomeListMaxDescription;
}

RememberedUsb remembered_usb_after_look(bool off, bool read, bool disc, const RememberedHome* before) {
    if (off) return RememberedUsb::None;
    if (read) return disc ? RememberedUsb::Unread : RememberedUsb::Games;
    if (!before) return RememberedUsb::None;
    if (before->usb == RememberedUsb::Games) return RememberedUsb::Unread;
    for (const RememberedGame& game : before->games)
        if (game.usb) return RememberedUsb::Unread;
    return RememberedUsb::None;
}

namespace {

std::string game_line(const RememberedGame& game) {
    std::string marks;
    if (game.gamecube) marks += 'g';
    if (game.has_mods) marks += 'm';
    if (marks.empty()) marks = "-";
    std::string line = game.usb ? "usb" : "sd";
    for (const std::string& field : {game.id, std::to_string(static_cast<unsigned>(game.disc_number)), marks, game.name,
                                     game.path, game.patch_source, std::to_string(static_cast<unsigned>(game.revision)),
                                     valid_title(game.title) ? game.title : std::string()}) {
        line += '\t';
        line += field;
    }
    line += '\n';
    return line;
}

}  // namespace

std::string serialize_home_list(const RememberedHome& home) {
    std::string text =
        "# RiftWii: what Home listed last time it read the drives. Home shows it at once at the\n"
        "# next start and checks the drives behind it. Safe to delete.\n";
    text += kFirstLine;
    text += '\n';
    // Changed below when an entry is left out: "part" is the shorter.
    const std::size_t library_at = text.size();
    const std::string library_line = home.complete ? kWholeLine : kPartLine;
    text += library_line;
    text += '\n';
    text += kUsbLineStart;
    text += usb_name(home.usb);
    text += '\n';
    text += kNamesLineStart;
    if (valid_language(home.language)) text += home.language;
    text += '\n';
    std::size_t written = 0;
    bool lost = false;
    // The file must stay readable: a line that would take it past the byte
    // limit, footer included, is not written.
    const auto add = [&](bool valid, const std::string& line) {
        if (!valid || text.size() + line.size() + kFooterRoom > kHomeListMaxBytes) {
            lost = true;
            return false;
        }
        text += line;
        ++written;
        return true;
    };
    for (std::size_t i = 0; i < home.channels.size(); ++i) {
        const RememberedChannel& channel = home.channels[i];
        const bool valid = i < kHomeListMaxChannels && remembered_channel_valid(channel);
        add(valid, valid ? channel_line(channel) : std::string());
    }
    // A game names its emulator by its place among the ones written.
    std::vector<std::size_t> places(home.emulators.size(), SIZE_MAX);
    std::size_t emulators_written = 0;
    for (std::size_t i = 0; i < home.emulators.size(); ++i) {
        const RememberedEmulator& emulator = home.emulators[i];
        const bool valid = emulators_written < kHomeListMaxEmulators && remembered_emulator_valid(emulator);
        const std::string line = valid ? kEmulatorLineStart + std::string(emulator.wiiflow ? "wiiflow" : "app") + '\t' +
                                             emulator.folder + '\t' + emulator.program + '\t' +
                                             escape_text(emulator.description) + '\n'
                                       : std::string();
        if (add(valid, line)) places[i] = emulators_written++;
    }
    for (std::size_t i = 0; i < home.roms.size(); ++i) {
        const RememberedRom& rom = home.roms[i];
        const bool valid = i < kHomeListMaxRoms && rom.emulator < places.size() && places[rom.emulator] != SIZE_MAX &&
                           on_a_drive(rom.path);
        add(valid, valid ? "rom\t" + std::to_string(places[rom.emulator]) + '\t' + rom.path + '\n' : std::string());
    }
    std::size_t games_written = 0;
    for (const RememberedGame& game : home.games) {
        const bool valid = games_written < kHomeListMaxGames && remembered_game_valid(game);
        if (add(valid, valid ? game_line(game) : std::string())) ++games_written;
    }
    if (lost) text.replace(library_at, library_line.size(), kPartLine);
    text += kLastLineStart;
    text += std::to_string(written);
    text += '\n';
    return text;
}

bool parse_home_list(const std::string& text, RememberedHome& out) {
    out = RememberedHome{};
    if (text.size() > kHomeListMaxBytes) return false;
    constexpr std::size_t kMostEntries =
        kHomeListMaxGames + kHomeListMaxChannels + kHomeListMaxEmulators + kHomeListMaxRoms;
    constexpr std::size_t kLongestLine = 2 * (kHomeListMaxPath + kHomeListMaxName) + 64;
    // Every byte of a description may be written as four.
    constexpr std::size_t kLongestEmulatorLine = kLongestLine + 4 * kHomeListMaxDescription;
    RememberedHome home;
    int version = 0;
    bool library_line_seen = false;
    bool usb_line_seen = false;
    bool names_line_seen = false;
    bool last_line_seen = false;
    std::size_t start = 0;
    const auto starts_with = [](const std::string& line, std::string_view with) {
        return line.compare(0, with.size(), with) == 0;
    };
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        const std::size_t length = end - start;
        const bool emulator_line = version == 4 && text.compare(start, 9, kEmulatorLineStart) == 0;
        if (length > (emulator_line ? kLongestEmulatorLine : kLongestLine)) return false;
        std::string line = text.substr(start, length);
        start = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        if (last_line_seen) return false;  // something after the count
        if (version == 0) {
            version = line == kFirstLine ? 4 : line == kNoChannelsFirstLine ? 3 : line == kNoUsbLineFirstLine ? 2
                    : line == kGamesOnlyFirstLine ? 1 : 0;
            if (version == 0) return false;
            continue;
        }
        if (starts_with(line, kLastLineStart) && line.find('\t') == std::string::npos) {
            std::uint64_t counted = 0;
            const std::size_t read =
                home.games.size() + home.channels.size() + home.emulators.size() + home.roms.size();
            if (!parse_cache_number(line.substr(4), kMostEntries, counted, 9) || counted != read) return false;
            last_line_seen = true;
            continue;
        }
        if (version == 4 && !library_line_seen) {
            home.complete = line == kWholeLine;
            if (!home.complete && line != kPartLine) return false;
            library_line_seen = true;
            continue;
        }
        if (version >= 3 && !usb_line_seen) {
            const std::string start_text = kUsbLineStart;
            if (!starts_with(line, start_text) || !parse_usb_name(line.substr(start_text.size()), home.usb)) return false;
            usb_line_seen = true;
            continue;
        }
        if (version == 4 && !names_line_seen) {
            const std::string start_text = kNamesLineStart;
            if (!starts_with(line, start_text) || !valid_language(line.substr(start_text.size()))) return false;
            home.language = line.substr(start_text.size());
            names_line_seen = true;
            continue;
        }
        if (version == 4 ? starts_with(line, "channel\t") : version >= 2 && starts_with(line, "wad\t")) {
            RememberedChannel channel;
            if (home.channels.size() == kHomeListMaxChannels ||
                !(version == 4 ? parse_channel_line(line, channel) : parse_wad_line(line, channel)) ||
                !try_push_back(home.channels, std::move(channel)))
                return false;
        } else if (emulator_line) {
            RememberedEmulator emulator;
            if (home.emulators.size() == kHomeListMaxEmulators || !parse_emulator_line(line, emulator) ||
                !try_push_back(home.emulators, std::move(emulator)))
                return false;
        } else if (version == 4 && starts_with(line, "rom\t")) {
            RememberedRom rom;
            if (home.roms.size() == kHomeListMaxRoms || !parse_rom_line(line, home.emulators.size(), rom) ||
                !try_push_back(home.roms, std::move(rom)))
                return false;
        } else {
            RememberedGame game;
            if (home.games.size() == kHomeListMaxGames || !parse_game_line(line, version >= 3, game)) return false;
            if (!try_push_back(home.games, std::move(game))) return false;
        }
    }
    if (!last_line_seen || (version >= 3 && !usb_line_seen) || (version == 4 && !names_line_seen)) return false;
    out = std::move(home);
    return true;
}

}  // namespace riftwii
