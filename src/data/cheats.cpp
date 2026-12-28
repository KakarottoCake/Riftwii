// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/cheats.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>

#include "riftwii/byteorder.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/imagevolume.hpp"
#include "riftwii/launch.hpp"
#include "riftwii/loaderfiles.hpp"
#include "riftwii/textlines.hpp"

namespace riftwii {
namespace {

// "XXXXXXXX XXXXXXXX": 1 with the two words, 2 when it has that shape
// with placeholders (letters beyond F) in it, 0 otherwise.
int code_line(const std::string& line, std::uint32_t& a, std::uint32_t& b) {
    if (line.size() != 17 || line[8] != ' ') return 0;
    bool placeholder = false;
    std::uint32_t words[2] = {0, 0};
    for (std::size_t i = 0; i < 17; ++i) {
        if (i == 8) continue;
        const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(line[i])));
        unsigned v = 0;
        if (c >= '0' && c <= '9') {
            v = static_cast<unsigned>(c - '0');
        } else if (c >= 'A' && c <= 'F') {
            v = static_cast<unsigned>(c - 'A' + 10);
        } else if (c >= 'G' && c <= 'Z') {
            placeholder = true;
        } else {
            return 0;
        }
        std::uint32_t& w = words[i < 8 ? 0 : 1];
        w = (w << 4) | v;
    }
    a = words[0];
    b = words[1];
    return placeholder ? 2 : 1;
}

void put32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v >> 24));
    out.push_back(static_cast<std::uint8_t>(v >> 16));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
    out.push_back(static_cast<std::uint8_t>(v));
}

// Whether lines[i] is a cheat file's game ID line: 4 or 6 capitals and
// digits, and a code line never follows it. A file without a header may
// start with a cheat named "Speed2", whose first code line would otherwise
// be taken as the game's name.
bool is_id_line(const std::vector<std::string>& lines, std::size_t i) {
    if (i >= lines.size() || (lines[i].size() != 6 && lines[i].size() != 4)) return false;
    for (char c : lines[i]) {
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
    }
    std::uint32_t a, b;
    std::size_t next = i + 1;
    while (next < lines.size() && lines[next].empty()) ++next;
    return !(next < lines.size() && code_line(lines[next], a, b) != 0);
}

// A heading's words, lower case, longest first so "version" is not read
// as "v": the region a release was for, then what its number is called.
const char* const kHeadingRegions[] = {"ntsc-u", "ntsc-j", "ntsc-k", "ntsc", "pal"};
const char* const kHeadingVersionWords[] = {"version", "ver.", "ver", "v"};
const char* const kHeadingRevisionWords[] = {"revision", "rev.", "rev"};
// Longer lines are never headings (a cheat's name or a note).
constexpr std::size_t kMaxHeadingLength = 40;

// Whether `word` is at `at` in `s`, followed by a space, a digit or the
// end; `at` then moves past it and the spaces after it.
bool take_word(const std::string& s, std::size_t& at, const char* word) {
    const std::size_t n = std::char_traits<char>::length(word);
    if (s.compare(at, n, word) != 0) return false;
    const std::size_t after = at + n;
    if (after < s.size() && s[after] != ' ' && !std::isdigit(static_cast<unsigned char>(s[after]))) return false;
    at = after;
    while (at < s.size() && s[at] == ' ') ++at;
    return true;
}

template <std::size_t N>
bool take_any_word(const std::string& s, std::size_t& at, const char* const (&words)[N]) {
    for (const char* word : words) {
        if (take_word(s, at, word)) return true;
    }
    return false;
}

// Digits at `at`, at most `max_digits` of them; -1 when there are none or
// too many.
int take_number(const std::string& s, std::size_t& at, std::size_t max_digits) {
    const std::size_t from = at;
    int value = 0;
    while (at < s.size() && std::isdigit(static_cast<unsigned char>(s[at]))) {
        if (at - from == max_digits) return -1;
        value = value * 10 + (s[at] - '0');
        ++at;
    }
    return at == from ? -1 : value;
}

// The lines between headings carry the revision of the heading above them
// (kAnyRevision before the first one).
bool shown_for(int section, int revision) {
    return revision == kAnyRevision || section == kAnyRevision || section == revision;
}

// The names the cheat list gives cheats titled `titles`, in file order.
// A repeat gets " (2)", " (3)"; a number another cheat already has as its
// title (a file with "A", "A" and "A (2)") moves on to the next free one,
// so every name picks out one block: names are how choices are saved, and
// how the code editor finds the block it writes.
std::vector<std::string> numbered_cheat_names(const std::vector<std::string>& titles) {
    std::vector<std::string> names;
    names.reserve(titles.size());
    std::map<std::string, int> repeats;
    std::set<std::string> taken;
    for (const std::string& title : titles) {
        int occurrence = ++repeats[title];
        std::string name = occurrence > 1 ? title + " (" + std::to_string(occurrence) + ")" : title;
        while (taken.count(name)) {
            ++occurrence;
            name = title + " (" + std::to_string(occurrence) + ")";
        }
        // The next one of this title starts after it: the numbers before are
        // all taken, and trying them again each time adds up in a long file.
        repeats[title] = occurrence;
        taken.insert(name);
        names.push_back(name);
    }
    return names;
}

// A cheat file as text: its header lines, then its blocks (one cheat or
// note each, as the lines between blank lines), trimmed. `section[i]` is
// the revision heading block i is under (a heading is under itself).
struct CheatBlocks {
    std::vector<std::string> header;
    std::vector<std::vector<std::string>> blocks;
    std::vector<int> section;
};

CheatBlocks split_blocks(const std::string& text) {
    CheatBlocks out;
    LineReader in(text);
    std::string raw;
    std::vector<std::string> lines;
    while (in.next(raw)) lines.push_back(trim_text(raw));
    if (!lines.empty() && lines[0].compare(0, 3, "\xEF\xBB\xBF") == 0) lines[0] = lines[0].substr(3);
    std::size_t i = 0;
    // As parse_cheat_text reads the header.
    if (is_id_line(lines, i)) out.header.push_back(lines[i++]);
    if (!out.header.empty() && i < lines.size() && !lines[i].empty()) out.header.push_back(lines[i++]);
    std::vector<std::string> block;
    int section = kAnyRevision;
    for (; i <= lines.size(); ++i) {
        if (i == lines.size() || lines[i].empty()) {
            if (!block.empty()) {
                if (block.size() == 1 && cheat_revision_heading(block[0]) >= 0)
                    section = cheat_revision_heading(block[0]);
                out.blocks.push_back(block);
                out.section.push_back(section);
            }
            block.clear();
        } else {
            block.push_back(lines[i]);
        }
    }
    return out;
}

// A block that is a cheat: a name, then at least one code line.
bool is_cheat(const std::vector<std::string>& block) {
    if (block.size() < 2) return false;
    std::uint32_t a, b;
    if (code_line(block[0], a, b) != 0) return false;
    for (std::size_t k = 1; k < block.size(); ++k) {
        if (code_line(block[k], a, b) != 0) return true;
    }
    return false;
}

bool has_placeholders(const std::vector<std::string>& block) {
    std::uint32_t a, b;
    for (const std::string& line : block) {
        if (code_line(line, a, b) == 2) return true;
    }
    return false;
}

std::string join_blocks(const CheatBlocks& file) {
    std::string out;
    for (const std::string& line : file.header) out += line + "\n";
    for (const std::vector<std::string>& block : file.blocks) {
        if (!out.empty()) out += "\n";
        for (const std::string& line : block) out += line + "\n";
    }
    return out;
}

bool is_template(const std::string& line) {
    const std::size_t n = std::char_traits<char>::length(kCheatTemplateNote);
    return line.compare(0, n, kCheatTemplateNote) == 0;
}

// The names of the cheats in `file` that the list shows for `revision`,
// one per block (empty for a block it doesn't show), as parse_cheat_text
// names them.
std::vector<std::string> block_names(const CheatBlocks& file, int revision) {
    std::vector<std::string> titles;
    std::vector<std::size_t> shown;
    for (std::size_t k = 0; k < file.blocks.size(); ++k) {
        if (!is_cheat(file.blocks[k]) || !shown_for(file.section[k], revision)) continue;
        titles.push_back(file.blocks[k][0]);
        shown.push_back(k);
    }
    const std::vector<std::string> names = numbered_cheat_names(titles);
    std::vector<std::string> by_block(file.blocks.size());
    for (std::size_t s = 0; s < shown.size(); ++s) by_block[shown[s]] = names[s];
    return by_block;
}

// The block of cheat `name`, named as parse_cheat_text names cheats for
// `revision` ("Name (2)" for a second one of the same name); nullptr when
// none.
std::vector<std::string>* find_cheat(CheatBlocks& file, const std::string& name, int revision) {
    const std::vector<std::string> names = block_names(file, revision);
    for (std::size_t k = 0; k < names.size(); ++k) {
        if (!names[k].empty() && names[k] == name) return &file.blocks[k];
    }
    return nullptr;
}

bool is_placeholder(char c) {
    const char u = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return u >= 'G' && u <= 'Z';
}

// The codes with their placeholders: the template lines when RiftWii
// filled them in, else the code lines themselves.
std::vector<std::string> template_of(const std::vector<std::string>& block) {
    std::vector<std::string> codes, kept;
    const std::size_t n = std::char_traits<char>::length(kCheatTemplateNote);
    std::uint32_t a, b;
    for (std::size_t k = 1; k < block.size(); ++k) {
        if (is_template(block[k])) kept.push_back(trim_text(block[k].substr(n)));
        else if (code_line(block[k], a, b) != 0) codes.push_back(block[k]);
    }
    return kept.empty() ? codes : kept;
}

std::vector<std::string> codes_of(const std::vector<std::string>& block) {
    std::vector<std::string> codes;
    std::uint32_t a, b;
    for (std::size_t k = 1; k < block.size(); ++k) {
        if (!is_template(block[k]) && code_line(block[k], a, b) != 0) codes.push_back(block[k]);
    }
    return codes;
}

// Puts `from`'s block `m` (a player's own cheat) at the end of the same
// revision's part of `into`, so it stays under its heading: the cheats
// before any heading stay before the first one, and a revision `into` has
// no heading for gets `from`'s heading at the end.
void insert_in_section(CheatBlocks& into, const CheatBlocks& from, std::size_t m) {
    const int section = from.section[m];
    std::size_t at = into.blocks.size();
    bool has_section = false;
    for (std::size_t k = 0; k < into.blocks.size(); ++k) {
        if (into.section[k] == section) {
            has_section = true;
            at = k + 1;
        }
    }
    if (section == kAnyRevision && !has_section) at = 0;  // every block is under a heading
    if (!has_section && section != kAnyRevision) {
        for (std::size_t k = 0; k < from.blocks.size(); ++k) {
            const bool its_heading = from.section[k] == section && from.blocks[k].size() == 1 &&
                                     cheat_revision_heading(from.blocks[k][0]) == section;
            if (!its_heading) continue;
            into.blocks.push_back(from.blocks[k]);
            into.section.push_back(section);
            break;
        }
        at = into.blocks.size();
    }
    into.blocks.insert(into.blocks.begin() + static_cast<std::ptrdiff_t>(at), from.blocks[m]);
    into.section.insert(into.section.begin() + static_cast<std::ptrdiff_t>(at), section);
}

}  // namespace

namespace {

// Where `word` next is in `name` from `from`, ASCII case ignored (names come
// from downloaded files in whatever encoding, so other bytes must be the
// same); npos when not.
// Reads in place: it runs for thousands of names at each key.
std::size_t find_word(const std::string& name, const std::string& word, std::size_t from) {
    const auto same = [](char a, char b) { return ascii_lower(a) == ascii_lower(b); };
    const auto at = std::search(name.begin() + static_cast<std::ptrdiff_t>(from), name.end(),
                                word.begin(), word.end(), same);
    return at == name.end() ? std::string::npos : static_cast<std::size_t>(at - name.begin());
}

}  // namespace

std::vector<std::string> cheat_search_words(const std::string& typed) {
    std::vector<std::string> words;
    WordReader reader(typed);
    std::string word;
    while (reader.next(word)) words.push_back(word);
    return words;
}

bool cheat_name_matches(const std::string& name, const std::vector<std::string>& words) {
    for (const std::string& word : words) {
        if (find_word(name, word, 0) == std::string::npos) return false;
    }
    return true;
}

std::string cheat_search_next(const std::vector<Cheat>& cheats, const std::string& typed) {
    const std::vector<std::string> words = cheat_search_words(typed);
    // After a space (or with nothing typed) a new word starts, which may be
    // anywhere in a name; otherwise the last word grows where it is found.
    const bool new_word = typed.empty() || std::isspace(static_cast<unsigned char>(typed.back()));
    bool follows[256] = {};
    bool found = false;
    for (const Cheat& cheat : cheats) {
        const std::string& name = cheat.name;
        if (!cheat_name_matches(name, words)) continue;
        found = true;
        if (new_word) {
            for (const char c : name) follows[static_cast<unsigned char>(ascii_lower(c))] = true;
            continue;
        }
        const std::string& last = words.back();
        for (std::size_t at = find_word(name, last, 0); at != std::string::npos; at = find_word(name, last, at + 1)) {
            const std::size_t after = at + last.size();
            if (after < name.size()) follows[static_cast<unsigned char>(ascii_lower(name[after]))] = true;
        }
    }
    // A space takes nothing away, but two in a row say nothing.
    follows[static_cast<unsigned char>(' ')] = found && !new_word;
    std::string next;
    for (const char c : std::string("abcdefghijklmnopqrstuvwxyz0123456789-'. ")) {
        if (follows[static_cast<unsigned char>(c)]) next += c;
    }
    return next;
}

bool cheat_file_name(const std::string& game_id, const std::string& name) {
    if (!loader_file_id(game_id) || name.size() > kMaxCheatFileName ||
        name.size() < game_id.size() + 4 || name.compare(0, game_id.size(), game_id) != 0) return false;
    std::string extension = name.substr(name.size() - 4);
    for (char& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (extension != ".txt") return false;
    for (unsigned char c : name) {
        if (c < 0x20 || c == 0x7f || c == '/' || c == '\\' || c == ':' || c == '*'
            || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') return false;
    }
    return name.find("..") == std::string::npos;
}

bool valid_cheat_source(const std::string& path) {
    if (path.size() > kMaxCheatFileName + 40 ||
        (path.compare(0, 4, "sd:/") != 0 && !is_usb_path(path))) return false;
    const std::size_t folder = path.find(':') + 2;
    const std::size_t slash = path.rfind('/');
    if (slash == std::string::npos || slash < folder) return false;
    const std::string relative = path.substr(folder, slash - folder + 1);
    if (relative != "riftwii/cheats/" && relative != "txtcodes/" && relative != "codes/") return false;
    const std::string name = path.substr(slash + 1);
    return (name.size() >= 10 && cheat_file_name(name.substr(0, 6), name)) ||
           (name.size() >= 8 && cheat_file_name(name.substr(0, 4), name));
}

std::vector<std::string> sort_cheat_sources(const std::string& game_id,
                                           const std::vector<std::string>& paths) {
    std::vector<std::string> sorted;
    if (!try_reserve(sorted, std::min(paths.size(), kMaxCheatFiles))) return sorted;
    const std::string main = "sd:/riftwii/cheats/" + game_id + ".txt";
    const auto less = [&](const std::string& a, const std::string& b) {
        if (a == main || b == main) return a == main && b != main;
        return a < b;
    };
    // Retain the first 64 in sorted order, independent of directory order.
    for (const std::string& candidate : paths) {
        if (!valid_cheat_source(candidate)) continue;
        const std::string name = candidate.substr(candidate.rfind('/') + 1);
        if (!cheat_file_name(game_id, name) || !can_allocate(candidate.size() + 1)) continue;
        std::string path = candidate;
        // FAT32 and NTFS are case-insensitive. The direct probe uses
        // .txt, so an on-disk .TXT must not appear as a second main file.
        if (name.size() == game_id.size() + 4) path.replace(path.size() - 4, 4, ".txt");
        const auto at = std::lower_bound(sorted.begin(), sorted.end(), path, less);
        if (at != sorted.end() && *at == path) continue;
        if (sorted.size() == kMaxCheatFiles) {
            if (at == sorted.end()) continue;
            sorted.pop_back();
        }
        if (!can_allocate(path.size() + 1)) return {};
        sorted.insert(std::lower_bound(sorted.begin(), sorted.end(), path, less), path);
    }
    return sorted;
}

std::string resolve_cheat_source(const std::string& game_id, const std::string& saved,
                                 const std::vector<std::string>& paths, bool& missing) {
    missing = !saved.empty() && std::find(paths.begin(), paths.end(), saved) == paths.end();
    if (!saved.empty() && !missing && valid_cheat_source(saved) &&
        cheat_file_name(game_id, saved.substr(saved.rfind('/') + 1))) return saved;
    const std::string main = "sd:/riftwii/cheats/" + game_id + ".txt";
    const bool main_there = std::find(paths.begin(), paths.end(), main) != paths.end();
    if (missing && !main_there && !paths.empty()) return paths.front();
    return main;
}

void GameSettings::select_cheat_source(const std::string& path) {
    if (cheat_source == path || !valid_cheat_source(path)) return;
    // Old choices belonged to RiftWii's file; callers migrate its empty key.
    cheat_picks[cheat_source] = cheat_names;
    const auto saved = cheat_picks.find(path);
    cheat_names = saved == cheat_picks.end() ? std::set<std::string>{} : saved->second;
    cheat_source = path;
}

std::string serialize_cheat_choices(const GameSettings& game) {
    std::string text;
    if (!game.cheat_source.empty() && valid_cheat_source(game.cheat_source))
        text += "*riftwii*\tcheat_source\t" + game.cheat_source + "\n";
    for (const auto& source : game.cheat_picks) {
        if (source.first == game.cheat_source || !valid_cheat_source(source.first)) continue;
        for (const std::string& name : source.second) {
            if (name.find_first_of("\t\r\n") != std::string::npos) continue;
            text += "*riftwii*\tcheat_pick\t" + source.first + "\t" + name + "\n";
        }
    }
    return text;
}

bool restore_cheat_choice(GameSettings& game, const std::string& key, const std::string& value) {
    if (key == "cheat_source") {
        if (valid_cheat_source(value)) game.cheat_source = value;
        return true;
    }
    if (key != "cheat_pick") return false;
    const std::size_t tab = value.find('\t');
    if (tab == std::string::npos || tab + 1 == value.size()) return true;
    const std::string path = value.substr(0, tab);
    if (!valid_cheat_source(path) || value.find_first_of("\t\r\n", tab + 1) != std::string::npos) return true;
    if (game.cheat_picks.count(path) == 0 && game.cheat_picks.size() >= kMaxCheatFiles) return true;
    if (can_allocate(value.size() + 256)) game.cheat_picks[path].insert(value.substr(tab + 1));
    return true;
}

int cheat_revision_heading(const std::string& line) {
    if (line.size() > kMaxHeadingLength) return -1;
    // Decoration around it ("-- Version 1.0 --", "[v1.1]", "Version 1.0:").
    static const char kDecoration[] = " -=*#[]():";
    const std::size_t first = line.find_first_not_of(kDecoration);
    if (first == std::string::npos) return -1;
    const std::size_t last = line.find_last_not_of(kDecoration);
    std::string s = line.substr(first, last - first + 1);
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    std::size_t at = 0;
    const bool region = take_any_word(s, at, kHeadingRegions);
    const bool version_word = take_any_word(s, at, kHeadingVersionWords);
    const bool revision_word = !version_word && take_any_word(s, at, kHeadingRevisionWords);
    if (!region && !version_word && !revision_word) return -1;  // a bare number is a note

    const int major = take_number(s, at, 3);
    if (major < 0) return -1;
    int revision = -1;
    if (at < s.size() && s[at] == '.') {
        // A release number: 1.0 and 1.00 are the first release (revision
        // 0), 1.1 and 1.01 the next, 1.02 the one after.
        ++at;
        const int minor = take_number(s, at, 2);
        if (major != 1 || minor < 0) return -1;
        revision = minor;
    } else if (revision_word) {
        revision = major;  // "Rev 1": the revision byte itself
    } else {
        return -1;  // "v1" alone could be 1.0 or revision 1
    }
    if (at != s.size() || revision > 255) return -1;
    return revision;
}

std::vector<CheatField> cheat_fields(const std::string& text, const std::string& name, int revision) {
    std::vector<CheatField> fields;
    CheatBlocks file = split_blocks(text);
    const std::vector<std::string>* block = find_cheat(file, name, revision);
    if (!block) return fields;
    const std::vector<std::string> tmpl = template_of(*block);
    const std::vector<std::string> codes = codes_of(*block);
    // Values now: read where the placeholders are, once they are filled.
    const bool filled = codes.size() == tmpl.size() && !has_placeholders(codes);
    for (std::size_t l = 0; l < tmpl.size(); ++l) {
        const std::string& line = tmpl[l];
        for (std::size_t i = 0; i < line.size();) {
            if (!is_placeholder(line[i])) {
                ++i;
                continue;
            }
            const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(line[i])));
            std::size_t j = i;
            while (j < line.size() && std::toupper(static_cast<unsigned char>(line[j])) == letter) ++j;
            CheatField* field = nullptr;
            for (CheatField& f : fields) {
                if (f.letter == letter) field = &f;
            }
            if (!field) {
                fields.push_back(CheatField{letter, 0, ""});
                field = &fields.back();
                if (filled && codes[l].size() >= j) field->value = codes[l].substr(i, j - i);
            }
            field->digits = std::max(field->digits, j - i);
            i = j;
        }
    }
    return fields;
}

bool fill_cheat_values(std::string& text, const std::string& name, const std::vector<CheatField>& fields,
                       std::string& error, int revision) {
    CheatBlocks file = split_blocks(text);
    std::vector<std::string>* block = find_cheat(file, name, revision);
    if (!block) {
        error = "no cheat called " + name;
        return false;
    }
    const std::vector<std::string> tmpl = template_of(*block);
    // Each letter's value, as many digits as its longest run.
    std::vector<CheatField> want = cheat_fields(text, name, revision);
    for (CheatField& w : want) {
        w.value.clear();
        for (const CheatField& f : fields) {
            if (f.letter == w.letter) w.value = f.value;
        }
        if (w.value.empty() || w.value.size() > w.digits) {
            error = std::string("a value for ") + w.letter + " of 1 to " + std::to_string(w.digits) + " digits";
            return false;
        }
        for (char& c : w.value) {
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if (!std::isxdigit(static_cast<unsigned char>(c))) {
                error = std::string("the value for ") + w.letter + " is not hex";
                return false;
            }
        }
        w.value = std::string(w.digits - w.value.size(), '0') + w.value;
    }
    std::vector<std::string> out{(*block)[0]};
    for (const std::string& line : tmpl) {
        std::string code = line;
        for (std::size_t i = 0; i < code.size();) {
            if (!is_placeholder(code[i])) {
                ++i;
                continue;
            }
            const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(code[i])));
            std::size_t j = i;
            while (j < code.size() && std::toupper(static_cast<unsigned char>(code[j])) == letter) ++j;
            for (const CheatField& w : want) {
                // A shorter run of a letter takes the value's last digits.
                if (w.letter == letter) code.replace(i, j - i, w.value.substr(w.value.size() - (j - i)));
            }
            i = j;
        }
        out.push_back(code);
    }
    std::uint32_t a, b;
    for (std::size_t k = 1; k < block->size(); ++k) {
        const std::string& line = (*block)[k];
        if (!is_template(line) && code_line(line, a, b) == 0) out.push_back(line);  // its notes
    }
    for (const std::string& line : tmpl) out.push_back(kCheatTemplateNote + line);
    *block = out;
    text = join_blocks(file);
    return true;
}

namespace {

// Whether a turned-on cheat's name would run other code in `after` than
// in `before`. Names are numbered across the whole file ("Name (2)"), so a
// download that adds a block of the same name earlier moves the player's
// block to the next number, and the name turned on would then run the
// download's code, whatever the merge kept (FU-02). Checked for every
// revision either file has a heading for, for the game's own revision
// when neither has one (a number no heading uses), and for no revision.
// A name turned on that the old file has under no revision at all (kept
// from a file for another release) would run whatever the download names
// so: that counts too. One the old file has for some revision only may
// come for another, as a download adding a release's heading does.
bool enabled_code_moved(const CheatBlocks& before, const CheatBlocks& after, const std::set<std::string>& enabled) {
    constexpr int kUnheadedRevision = 256;  // headings name 0..255
    std::set<int> revisions = {kAnyRevision, kUnheadedRevision};
    for (int section : before.section) revisions.insert(section);
    for (int section : after.section) revisions.insert(section);
    CheatBlocks after_copy = after;  // find_cheat takes a mutable file
    CheatBlocks before_copy = before;
    for (const std::string& name : enabled) {
        bool in_before = false;
        bool in_after = false;
        for (int revision : revisions) {
            const std::vector<std::string>* was = find_cheat(before_copy, name, revision);
            const std::vector<std::string>* now = find_cheat(after_copy, name, revision);
            if (now) in_after = true;
            if (!was) continue;
            in_before = true;
            if (now && codes_of(*now) != codes_of(*was)) return true;
        }
        if (!in_before && in_after) return true;
    }
    return false;
}

}  // namespace

std::string merge_cheat_text(const std::string& fresh, const std::string& old, std::size_t& kept,
                             const std::set<std::string>& enabled, std::size_t* held, bool* kept_old,
                             bool* too_big) {
    kept = 0;
    if (held) *held = 0;
    if (kept_old) *kept_old = false;
    if (too_big) *too_big = false;
    CheatBlocks merged = split_blocks(fresh);
    const CheatBlocks before = split_blocks(old);
    std::vector<std::size_t> added;  // indexes into before.blocks
    // The names the list gives the old file's blocks, by the revision they
    // are listed for: their own heading's, or for a block under no heading
    // those under no heading only (a number no heading uses), as before.
    constexpr int kUnheadedRevision = 256;  // headings name 0..255
    std::map<int, std::vector<std::string>> listed_names;
    const auto listed_name = [&](std::size_t m) -> const std::string& {
        const int revision = before.section[m] == kAnyRevision ? kUnheadedRevision : before.section[m];
        auto it = listed_names.find(revision);
        if (it == listed_names.end()) it = listed_names.emplace(revision, block_names(before, revision)).first;
        return it->second[m];
    };
    for (std::size_t m = 0; m < before.blocks.size(); ++m) {
        const std::vector<std::string>& mine = before.blocks[m];
        if (!is_cheat(mine)) continue;
        // Which of its name this is within its heading (paired with the
        // download's block in the same place).
        int in_section = 0;
        for (std::size_t e = 0; e < m; ++e) {
            if (!is_cheat(before.blocks[e]) || before.blocks[e][0] != mine[0]) continue;
            if (before.section[e] == before.section[m]) ++in_section;
        }
        bool found = false;
        int match = 0;
        for (std::size_t t = 0; t < merged.blocks.size(); ++t) {
            std::vector<std::string>& theirs = merged.blocks[t];
            // Two releases' cheats of the same name are different codes.
            if (!is_cheat(theirs) || theirs[0] != mine[0] || merged.section[t] != before.section[m]) continue;
            if (match++ != in_section) continue;
            found = true;
            // Values filled in by hand stay filled in.
            if (has_placeholders(theirs) && !has_placeholders(mine)) {
                theirs = mine;
                ++kept;
            } else if (codes_of(theirs) != codes_of(mine) && enabled.count(listed_name(m))) {
                // Turned on, and the code changed: the player's code stays
                // (notes alone changing take the download's).
                theirs = mine;
                ++kept;
                if (held) ++*held;
            }
            break;
        }
        if (!found) {
            added.push_back(m);
            ++kept;
        }
    }
    for (std::size_t m : added) insert_in_section(merged, before, m);
    if (enabled_code_moved(before, merged, enabled)) {
        kept = 0;
        if (held) *held = 0;
        if (kept_old) *kept_old = true;
        return old;
    }
    std::string text = join_blocks(merged);
    merged = CheatBlocks{};  // room for the check
    // The reader itself decides: what it would refuse must not replace the
    // player's file.
    CheatFile read_back;
    std::string why;
    if (text.size() > kMaxCheatText || !parse_cheat_text(text, read_back, why)) {
        kept = 0;
        if (held) *held = 0;
        if (kept_old) *kept_old = true;
        if (too_big) *too_big = true;
        return old;
    }
    return text;
}

bool parse_cheat_text(const std::string& text, CheatFile& out, std::string& error,
                       int revision, bool locate_codes) {
    out = CheatFile{};
    const std::size_t line_count = static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')) + 1;
    if (line_count > kMaxCheatLines) {
        error = "the cheat file has too many lines";
        return false;
    }
    // The lines, then their codes, names and notes again; in small pieces.
    if (!locate_codes && !have_room(text.size() * 4 + line_count * sizeof(std::string) * 3)) {
        error = "not enough memory to read the cheat file";
        return false;
    }
    if (locate_codes) {
        if (text.size() > kMaxCheatText) {
            error = "the cheat file is larger than 1 MiB";
            return false;
        }
        // Empty lines still take vector entries. Account for them as well
        // as the strings, codes and notes that the parser keeps and copies.
        const std::size_t line_bytes = line_count * (sizeof(std::string) + sizeof(std::size_t)) * 3;
        if (!can_allocate(text.size() * 12 + line_bytes + 4096)) {
            error = "not enough memory to edit the cheat file";
            return false;
        }
    }
    LineReader in(text);
    std::string raw;
    std::vector<std::string> lines;
    std::vector<std::size_t> offsets;
    std::size_t offset = 0;
    while (in.next(raw)) {
        if (locate_codes) {
            const std::size_t first = raw.find_first_not_of(kTextSpace);
            offsets.push_back(offset + (first == std::string::npos ? 0 : first));
        }
        offset += raw.size() + 1;
        lines.push_back(trim_text(raw));
    }
    // A UTF-8 byte order mark from a PC editor.
    if (!lines.empty() && lines[0].compare(0, 3, "\xEF\xBB\xBF") == 0) lines[0] = lines[0].substr(3);
    std::size_t i = 0;
    // The header: the ID line and the name line, when the file has them.
    if (is_id_line(lines, i)) out.game_id = lines[i++];
    if (!out.game_id.empty() && i < lines.size() && !lines[i].empty()) out.title = lines[i++];
    Cheat current;
    bool open = false;
    // The revision heading the lines are under, and whether they are read.
    int section = kAnyRevision;
    bool shown = true;
    const auto close = [&]() {
        if (open && (!current.words.empty() || current.needs_values)) {
            if (shown) out.cheats.push_back(current);
            else ++out.other_revision_cheats;
        }
        current = Cheat{};
        open = false;
        return out.cheats.size() + out.other_revision_cheats <= kMaxCheatsInFile;
    };
    const auto too_many = [&]() {
        out = CheatFile{};
        error = "the cheat file has more than " + std::to_string(kMaxCheatsInFile) + " cheats";
        return false;
    };
    for (; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        if (line.empty()) {
            if (!close()) return too_many();
            continue;
        }
        std::uint32_t a = 0, b = 0;
        const int kind = code_line(line, a, b);
        if (!open) {
            if (kind != 0) continue;  // code lines with no name: nothing to call them
            // A heading is a line alone between blank lines.
            const bool alone = i + 1 == lines.size() || lines[i + 1].empty();
            const int heading = alone ? cheat_revision_heading(line) : -1;
            if (heading >= 0) {
                section = heading;
                shown = shown_for(section, revision);
                continue;
            }
            current.name = line;
            open = true;
            continue;
        }
        if (kind == 1) {
            current.words.push_back(a);
            current.words.push_back(b);
        } else if (kind == 2) {
            current.needs_values = true;
        } else if (is_template(line)) {
            current.has_template = true;
        } else {
            current.notes.push_back(line);
        }
        if (locate_codes && kind != 0) current.code_lines.push_back({offsets[i], line});
    }
    if (!close()) return too_many();
    // Names must tell cheats apart: they are how choices are saved.
    std::vector<std::string> titles;
    for (const Cheat& c : out.cheats) titles.push_back(c.name);
    const std::vector<std::string> names = numbered_cheat_names(titles);
    for (std::size_t k = 0; k < out.cheats.size(); ++k) out.cheats[k].name = names[k];
    if (out.cheats.empty()) {
        error = "no cheats in the file";
        return false;
    }
    return true;
}

bool replace_cheat_code_lines(std::string& text, const std::string& name,
                               const std::vector<std::string>& lines, std::string& error, int revision) {
    CheatFile file;
    if (!parse_cheat_text(text, file, error, revision, true)) return false;
    for (const Cheat& cheat : file.cheats) {
        if (cheat.name != name) continue;
        if (lines.size() != cheat.code_lines.size()) {
            error = "the number of code lines changed";
            return false;
        }
        for (std::size_t i = 0; i < lines.size(); ++i) {
            if (lines[i] == cheat.code_lines[i].text) continue;
            std::uint32_t a = 0, b = 0;
            if (code_line(lines[i], a, b) != 1) {
                error = "each code line must be eight hex digits, a space and eight hex digits";
                return false;
            }
        }
        for (std::size_t i = 0; i < lines.size(); ++i)
            text.replace(cheat.code_lines[i].offset, 17, lines[i]);
        error.clear();
        return true;
    }
    error = "the cheat could not be found in the file";
    return false;
}

namespace {
bool truncated_cheat(const Cheat& cheat);
}

std::vector<std::uint8_t> build_gct(const CheatFile& file, const std::set<std::string>& enabled, std::size_t& count,
                                    std::string* incomplete) {
    std::vector<std::uint8_t> out;
    count = 0;
    put32(out, 0x00D0C0DE);
    put32(out, 0x00D0C0DE);
    if (incomplete) incomplete->clear();
    for (const Cheat& c : file.cheats) {
        if (c.needs_values || c.words.empty() || enabled.count(c.name) == 0) continue;
        if (incomplete && incomplete->empty() && truncated_cheat(c)) *incomplete = c.name;
        for (std::uint32_t w : c.words) put32(out, w);
        ++count;
    }
    put32(out, 0xF0000000);
    put32(out, 0x00000000);
    return out;
}

namespace {

std::uint32_t get32(const std::vector<std::uint8_t>& b, std::size_t at) {
    return (std::uint32_t(b[at]) << 24) | (std::uint32_t(b[at + 1]) << 16) | (std::uint32_t(b[at + 2]) << 8) | b[at + 3];
}

// A code list's bytes wherever they are: a file read into a vector, or the
// list as installed in memory, which codes_writing_into reads in place.
struct ListView {
    const std::uint8_t* bytes = nullptr;
    std::size_t length = 0;
    std::size_t size() const { return length; }
    std::uint8_t operator[](std::size_t at) const { return bytes[at]; }
};

std::uint32_t get32(const ListView& b, std::size_t at) {
    return (std::uint32_t(b[at]) << 24) | (std::uint32_t(b[at + 1]) << 16) | (std::uint32_t(b[at + 2]) << 8) | b[at + 3];
}

// valid_gct for a view.
bool valid_list(const ListView& gct) {
    if (gct.size() < 16 || gct.size() % 8 != 0) return false;
    const std::size_t end = gct.size() - 8;
    return get32(gct, 0) == 0x00D0C0DE && get32(gct, 4) == 0x00D0C0DE && get32(gct, end) == 0xF0000000 &&
           get32(gct, end + 4) == 0;
}

}  // namespace

bool valid_gct(const std::vector<std::uint8_t>& gct) {
    if (gct.size() < 16 || gct.size() % 8 != 0) return false;
    const std::size_t end = gct.size() - 8;
    return get32(gct, 0) == 0x00D0C0DE && get32(gct, 4) == 0x00D0C0DE && get32(gct, end) == 0xF0000000 &&
           get32(gct, end + 4) == 0;
}

std::vector<std::uint8_t> join_gct(const std::vector<std::uint8_t>& first, const std::vector<std::uint8_t>& second) {
    if (first.empty()) return second;
    if (second.empty()) return first;
    std::vector<std::uint8_t> out(first.begin(), first.end() - 8);  // without its end
    out.insert(out.end(), second.begin() + 8, second.end());       // without its header
    return out;
}

bool gct_runs_before_start(const std::vector<std::uint8_t>& gct, std::uint32_t keep_out_start,
                           std::uint32_t keep_out_end) {
    if (!valid_gct(gct)) return false;
    const std::size_t end = gct.size() - 8;
    // Whether `bytes` written at `address` land in MEM1 or MEM2 and stay
    // clear of the kept-out range (64-bit, so nothing wraps round). An
    // uncached address (0xC0000000 up, 0xD0000000 up) is the same memory
    // as the cached one 0x40000000 below it; anything else is no memory,
    // and a write there would fault before the game starts.
    const auto clear = [&](std::uint64_t address, std::uint64_t bytes) {
        if (address >= 0xC0000000u) address -= 0x40000000u;
        const std::uint64_t last = address + bytes;
        const bool mem1 = address >= 0x80000000u && last <= 0x81800000u;
        const bool mem2 = address >= 0x90000000u && last <= 0x94000000u;
        if (!mem1 && !mem2) return false;
        return last <= keep_out_start || address >= keep_out_end;
    };
    // The handler's base address, which ba codes add to: 0x80000000 until
    // an E0 or E2 sets another. The handler keeps only its top seven bits
    // for a write (codehandleronly.s: rlwinm r12,r6,0,0,6).
    std::uint32_t ba = 0x80000000u;
    std::size_t at = 8;
    while (at < end) {
        const std::uint32_t first = get32(gct, at);
        const std::uint32_t value = get32(gct, at + 4);
        // The code type, without the bit that adds 0x01000000 to the
        // address (04 and 05 are both 32-bit writes), and its address.
        const std::uint32_t type = gct[at] & 0xFEu;
        const std::uint64_t address = std::uint64_t(ba & 0xFE000000u) + (first & 0x01FFFFFFu);
        // The lines after this one, the most a code here can take.
        const std::size_t after = (end - at) / 8 - 1;
        std::size_t extra = 0;
        if (type == 0x00) {
            // A byte, written (value >> 16) + 1 times.
            if (!clear(address, (value >> 16) + 1u)) return false;
        } else if (type == 0x02) {
            // A halfword, written (value >> 16) + 1 times.
            if (!clear(address, 2u * ((value >> 16) + 1u))) return false;
        } else if (type == 0x04) {
            // Aligned down to a word, as the handler writes it.
            if (!clear(address & ~std::uint64_t(3), 4)) return false;
        } else if (type == 0x06) {
            // `value` bytes of string in the lines after, compared before
            // any rounding so a huge count can't wrap round.
            if (value > after * 8) return false;
            extra = (static_cast<std::size_t>(value) + 7) / 8;
            if (!clear(address, value)) return false;
        } else if (type == 0xC2) {
            // A branch written at the address, `value` lines of
            // instructions after it. Never none: the handler writes the
            // branch back over the last of them, which would be the next code.
            if (value == 0 || value > after) return false;
            extra = value;
            // Aligned down to a word, as the handler writes the branch.
            if (!clear(address & ~std::uint64_t(3), 4)) return false;
        } else if (type == 0xE0 || type == 0xE2) {
            // The end of conditions; a nonzero top half sets the base.
            if ((value >> 16) != 0) ba = value & 0xFFFF0000u;
        } else if ((first & 0xFFFF8000u) == 0x66200000u && value == 0) {
            // A goto, always, forward over the lines after it: how
            // switch_off_slot_b_codes switches a code off. Nothing in those
            // lines runs, so they don't count.
            extra = first & 0x7FFFu;
            if (extra == 0 || extra > after) return false;
        } else {
            return false;
        }
        at += (1 + extra) * 8;
    }
    return at == end;
}

namespace {

// Memory card slot B's bus (EXI channel 1): its five registers, as the
// low half of an address whose high half is 0xCC00 or 0xCD00.
constexpr std::uint32_t kSlotBFirstRegister = 0x6814;
constexpr std::uint32_t kSlotBLastRegister = 0x6827;

bool slot_b_register(std::uint32_t low_half) {
    return low_half >= kSlotBFirstRegister && low_half <= kSlotBLastRegister;
}

bool slot_b_address(std::uint32_t address) {
    const std::uint32_t high = address >> 16;
    return (high == 0xCC00 || high == 0xCD00) && slot_b_register(address & 0xFFFFu);
}

std::uint32_t sign_extended(std::uint32_t immediate) {
    return (immediate & 0x8000u) != 0 ? (immediate | 0xFFFF0000u) : immediate;
}

// Whether a code's instructions reach slot B's bus. Two ways, either is enough:
//  - the register values the code builds, followed in order: lis/addis,
//    addi, ori/oris, and a load or store whose base register plus offset
//    lands on a slot B register (so `lis r8,0xCD00; ori r8,r8,0x6800;
//    stw r12,0x14(r8)` counts, while slot A's 0x6800 alone doesn't);
//  - the hardware's high half (lis rX, 0xCC00 or 0xCD00) anywhere in the
//    code together with a slot B register's low half as an ori, addi or
//    offset (REX's USBGecko.asm keeps each register in its own register).
// A whole slot B address held as data counts too. What it can't see:
// branches aren't followed (the values are taken in the order the words
// come), a value loaded from memory is unknown, and only the integer
// instructions that build addresses (addi, addis, ori, oris, or/mr) are
// followed; every other instruction that writes a register makes it
// unknown. Indexed (rA + rB) and floating-point loads and stores count.
bool reaches_slot_b(const std::vector<std::uint8_t>& gct, std::size_t first, std::size_t words) {
    bool hardware_high_half = false;
    bool slot_b_low_half = false;
    bool known[32] = {};
    std::uint32_t value[32] = {};
    for (std::size_t i = 0; i < words; ++i) {
        const std::uint32_t word = get32(gct, first + i * 4);
        const std::uint32_t opcode = word >> 26;
        const std::uint32_t target = (word >> 21) & 31u;  // rD (or rS for ori, oris and the stores)
        const std::uint32_t source = (word >> 16) & 31u;  // rA
        const std::uint32_t immediate = word & 0xFFFFu;
        if (slot_b_address(word)) return true;  // the address as data
        // The heuristic: lis rX, imm is addis rX, 0, imm.
        if (opcode == 15 && source == 0 && (immediate == 0xCC00 || immediate == 0xCD00)) hardware_high_half = true;
        // addi (14), ori (24), and the loads and stores with an offset
        // (32 lwz to 45 sthu).
        const bool takes_low_half = opcode == 14 || opcode == 24 || (opcode >= 32 && opcode <= 45);
        if (takes_low_half && slot_b_register(immediate)) slot_b_low_half = true;
        // The register values. Anything not modelled below that writes a
        // general register makes its value unknown, so a stale value can't
        // turn a store to RAM into a slot B one.
        if (opcode == 14 || opcode == 15) {  // addi, addis (li and lis when rA is 0)
            const std::uint32_t add = opcode == 15 ? immediate << 16 : sign_extended(immediate);
            if (source == 0) {
                known[target] = true;
                value[target] = add;
            } else {
                known[target] = known[source];
                value[target] = value[source] + add;
            }
        } else if (opcode == 24 || opcode == 25) {  // ori, oris: rA = rS | imm
            const std::uint32_t mask = opcode == 25 ? immediate << 16 : immediate;
            known[source] = known[target];
            value[source] = value[target] | mask;
        } else if ((opcode >= 32 && opcode <= 47) || (opcode >= 48 && opcode <= 55)) {
            // lwz to stmw, and the floating-point loads and stores: rA + offset.
            if (source != 0 && known[source]) {
                const std::uint32_t address = value[source] + sign_extended(immediate);
                if (slot_b_address(address)) return true;
                if ((opcode & 1u) != 0 && opcode != 47) value[source] = address;  // the update forms (lwzu, stwu...)
            } else if ((opcode & 1u) != 0 && opcode != 47 && source != 0) {
                known[source] = false;
            }
            const bool load = opcode <= 35 || (opcode >= 40 && opcode <= 43);
            if (load) known[target] = false;
            if (opcode == 46) {  // lmw: rD to r31
                for (std::uint32_t r = target; r < 32; ++r) known[r] = false;
            }
        } else if (opcode == 31) {
            // The X-form instructions: rB is the third register.
            const std::uint32_t operand_b = (word >> 11) & 31u;
            const std::uint32_t xo = (word >> 1) & 0x3FFu;
            const std::uint32_t base = source == 0 ? 0u : value[source];
            const bool base_known = source == 0 || known[source];
            switch (xo) {
            case 444:  // or (mr when rS and rB are the same): rA = rS | rB
                known[source] = known[target] && known[operand_b];
                value[source] = value[target] | value[operand_b];
                break;
            // The indexed loads and stores: rA (or 0) + rB.
            case 23: case 55: case 87: case 119: case 279: case 311: case 343: case 375: case 534: case 790:  // loads
            case 151: case 183: case 215: case 247: case 407: case 439: case 662: case 918:                // stores
            case 535: case 567: case 599: case 631: case 663: case 695: case 727: case 759: case 983: {     // floating point
                const bool update = xo == 55 || xo == 119 || xo == 311 || xo == 375 || xo == 183 || xo == 247 ||
                                    xo == 439 || xo == 567 || xo == 631 || xo == 695 || xo == 759;
                if (base_known && known[operand_b]) {
                    const std::uint32_t address = base + value[operand_b];
                    if (slot_b_address(address)) return true;
                    if (update && source != 0) value[source] = address;
                } else if (update && source != 0) {
                    known[source] = false;
                }
                const bool integer_load = xo == 23 || xo == 55 || xo == 87 || xo == 119 || xo == 279 || xo == 311 ||
                                          xo == 343 || xo == 375 || xo == 534 || xo == 790;
                if (integer_load) known[target] = false;
                break;
            }
            // Writing nothing to a general register: compares, cache
            // operations, sync, moves to special registers.
            case 0: case 32: case 54: case 86: case 146: case 144: case 278: case 470: case 467: case 598:
            case 854: case 982: case 1014:
                break;
            // The logical and shift instructions write rA.
            case 24: case 26: case 28: case 60: case 124: case 284: case 316: case 412: case 476: case 536:
            case 792: case 824: case 922: case 954:
                known[source] = false;
                break;
            default:  // the rest (arithmetic, mfspr...) write rD
                known[target] = false;
                break;
            }
        } else if (opcode == 7 || opcode == 8 || opcode == 12 || opcode == 13) {  // mulli, subfic, addic: rD
            known[target] = false;
        } else if ((opcode >= 20 && opcode <= 23) || (opcode >= 26 && opcode <= 29)) {  // rotates, xori, andi...: rA
            known[source] = false;
        }
    }
    return hardware_high_half && slot_b_low_half;
}

// The lines after a code's first, for the code types whose size is known
// (Gecko's code type list); false for any other.
bool lines_after(std::uint32_t type, std::uint32_t value, std::size_t& extra) {
    extra = 0;
    // Bit 0x10 makes a code work through the pointer instead of the base
    // address (Gecko's po codes: 14 a word write, 16 a string, 30 to 3E
    // conditions, 94 a Gecko register stored, D2 instructions put in, DE a
    // range check): the same size as the code without it. Brawl builds
    // have many, often before the USBGecko.asm hook, and Brawl's own cheats
    // use 9x and Dx ones. On 70 to 7E it changes nothing (the handler runs
    // them as 60 to 6E). Not on the ends (E0 up), where it picks the F types.
    if (type < 0xE0) type &= ~0x10u;
    if (type == 0x06) {
        // A string of `value` bytes, rounded up without overflowing a
        // 32-bit size (a count of 0xFFFFFFFF wrapped to 0 on the Wii).
        extra = static_cast<std::size_t>(value / 8u + (value % 8u != 0 ? 1u : 0u));
        return true;
    }
    if (type == 0x08) {
        extra = 1;  // a serial write's second line
        return true;
    }
    if (type == 0xC0 || type == 0xC2 || type == 0xC4) {
        // Instructions. The handler puts a C4's in as a C2's
        // (codehandleronly.s, _hook_addresscheck: subs 1 and 2 go to _hook1).
        extra = value;
        return true;
    }
    // One line each: writes (00 to 04), conditions (20 to 2E), base and
    // pointer codes (40 to 5E), repeats, gotos and gosubs (60 to 6E),
    // Gecko registers and memory copies (80 to 8E), register conditions
    // (A0 to AE), a branch (C6), range checks (C8, CA, CE), the on/off
    // switch (CC) and the ends (E0, E2).
    if (type <= 0x04) return true;
    if (type >= 0x20 && type <= 0x2E) return true;
    if (type >= 0x40 && type <= 0x6E) return true;
    if (type >= 0x80 && type <= 0x8E) return true;
    if (type >= 0xA0 && type <= 0xAE) return true;
    if ((type >= 0xC6 && type <= 0xCE) || type == 0xE0 || type == 0xE2) return true;
    return false;
}

// Check each pick before joining them. Otherwise missing instructions
// can consume the next cheat or the list terminator. Leave unfamiliar
// formats alone since we cannot tell where their next header starts.
bool truncated_cheat(const Cheat& cheat) {
    const auto& words = cheat.words;
    if (words.size() % 2 != 0) return true;
    for (std::size_t line = 0; line < words.size() / 2; ++line) {
        const auto first = words[2 * line];
        const auto value = words[2 * line + 1];
        const auto type = (first >> 24) & 0xFEu;
        // Without the bit that changes nothing on a goto (66) or a gosub (68
        // to 6E, all four to the handler).
        const auto jump = type & ~0x10u;
        std::size_t extra = 0;
        if (type == 0xF2 || type == 0xF4) extra = value & 0xFFu;
        else if (type == 0xF6) extra = first & 0xFFu;
        // A jump can skip data or lead into another pick. Its offset
        // isn't a block length, and the following lines may be data.
        else if (jump == 0x66 || (jump >= 0x68 && jump <= 0x6E)) return false;
        else if (!lines_after(type, value, extra)) return false;
        if (extra > words.size() / 2 - line - 1) return true;
        line += extra;
    }
    return false;
}

// How a code changes the handler's base address: not at all, to `to`, or
// to something the list alone can't tell. Gecko's 5x codes are its 4x
// ones with the pointer in place of the base for the Y flag's addition
// (codehandleronly.s, _ba_pointer): 50 loads the base as 40 does, 52 sets
// it as 42 does, 56 sets it to the list's own address as 46 does.
enum class BaseChange { None, Set, Unknown };

BaseChange base_change(std::uint32_t type, std::uint32_t first, std::uint32_t value, std::uint32_t& to) {
    const std::uint32_t family = (type >= 0x50 && type <= 0x5E) ? type - 0x10u : type;
    if (family == 0x42 && (first & 0x00111000u) == 0) {
        // The base set to the address in the list: no flag to add the base
        // or pointer (Y, 0x00010000) or a Gecko register (Z, 0x00001000)
        // to it, or to add the result to the base (T, 0x00100000).
        to = value;
        return BaseChange::Set;
    }
    if (family == 0x46) {
        // The base set to an address in the code list itself, which is in
        // MEM1: 0x80000000 as far as a write goes.
        to = 0x80000000u;
        return BaseChange::Set;
    }
    if (family == 0x40 || family == 0x42) return BaseChange::Unknown;  // loaded from memory, or added to
    if ((type == 0xE0 || type == 0xE2) && (value >> 16) != 0) {
        // The end of conditions with a nonzero top half resets the base.
        to = value & 0xFFFF0000u;
        return BaseChange::Set;
    }
    return BaseChange::None;
}

// What the walk calls for each code: at its byte offset, its two words,
// its type and the lines after its first. A plain function with a context
// rather than a template, so the walk is built once, not once per caller.
using CodeVisit = void (*)(void* context, std::size_t at, std::uint32_t first, std::uint32_t value,
                           std::uint32_t type, std::size_t extra);

// The walk itself, given `entries`: the byte offsets a goto or gosub
// elsewhere in the list may land on, sorted, each once. A code whose
// lines after its first one of them lands among stops the walk there, as
// the handler then runs those lines as codes: a skip-goto's (an if/else
// built from gotos) or a code's own data, such as a string's bytes.
std::size_t walk_listed_codes(const ListView& gct, CodeVisit visit, void* context,
                              const std::vector<std::size_t>& entries) {
    const std::size_t end = gct.size() - 8;
    std::size_t at = 8;
    while (at < end) {
        const std::uint32_t first = get32(gct, at);
        const std::uint32_t value = get32(gct, at + 4);
        // Without the bit that adds 0x01000000 to the address. 70 to 7E
        // are 60 to 6E (the handler ignores the pointer bit there), so the
        // jumps reach every visitor as one type.
        std::uint32_t type = gct[at] & 0xFEu;
        if (type >= 0x70 && type <= 0x7E) type -= 0x10u;
        std::size_t extra = 0;
        const std::size_t lines_left = (end - at) / 8 - 1;
        if (type == 0xF2 || type == 0xF4) {
            // Instructions put in as a C2's, once their check passes
            // (codehandleronly.s, _asmTypeba/_asmTypepo): the value's last
            // byte is their line count.
            extra = value & 0xFFu;
        } else if (type == 0xF6) {
            // A search for the lines after it (_patchType): the first
            // word's last byte is their count.
            extra = first & 0xFFu;
        } else if (!lines_after(type, value, extra)) {
            return at;
        }
        if (extra > lines_left) return at;
        // A goto, always, forward over lines that never run.
        const bool skip = (first & 0xFFFF8000u) == 0x66200000u && value == 0;
        if (skip) {
            extra = first & 0x7FFFu;
            if (extra > lines_left) return at;
        }
        const std::size_t after = at + (1 + extra) * 8;
        const auto landing = std::upper_bound(entries.begin(), entries.end(), at);
        if (landing != entries.end() && *landing < after) return at;
        if (!skip) visit(context, at, first, value, type, extra);
        at = after;
    }
    return end;
}

// Where this handler takes the goto or gosub at byte `at` (the second of
// note_jump_entries' landings): never back, and past the list's end code
// for a count that reaches it.
std::uint64_t handler_landing(std::size_t at, std::uint32_t first) {
    const std::int32_t count = static_cast<std::int16_t>(first & 0xFFFFu);
    return std::uint64_t(at) + 8 + ((static_cast<std::uint32_t>(count) << 3) & 0x007FFFF8u);
}

// Where a goto (66) or gosub (68 to 6E) may land, added to `entries`
// (a std::vector<std::size_t>), from the line after it: the count as a
// signed 16-bit number (for a list made for a handler that goes back), and
// as this handler reads it (codehandleronly.s, _b: the count sign-extended,
// times 8, masked to bits 9 to 28, so a negative count goes far forward,
// to 8 * count mod 0x800000). A repeat (62)
// and a return (64) land on the line after a 60 or a gosub, which the walk
// visits anyway.
void note_jump_entries(void* entries, std::size_t at, std::uint32_t first, std::uint32_t, std::uint32_t type,
                       std::size_t) {
    if (type != 0x66 && (type < 0x68 || type > 0x6E)) return;
    std::vector<std::size_t>& list = *static_cast<std::vector<std::size_t>*>(entries);
    const std::int64_t next = static_cast<std::int64_t>(at) + 8;
    const std::int32_t count = static_cast<std::int16_t>(first & 0xFFFFu);
    const std::int64_t targets[] = {next + 8 * std::int64_t(count),
                                    static_cast<std::int64_t>(handler_landing(at, first))};
    for (const std::int64_t target : targets) {
        if (target >= 8) list.push_back(static_cast<std::size_t>(target));
    }
}

// Counts the gotos and gosubs (a std::size_t), for the room
// note_jump_entries needs: two landings each.
void count_jumps(void* jumps, std::size_t, std::uint32_t, std::uint32_t, std::uint32_t type, std::size_t) {
    if (type == 0x66 || (type >= 0x68 && type <= 0x6E)) ++*static_cast<std::size_t*>(jumps);
}

// What walk_codes_with returns when there was no room for the landings:
// nothing was walked.
constexpr std::size_t kWalkOutOfMemory = SIZE_MAX;

std::size_t walk_codes_with(const ListView& gct, CodeVisit visit, void* context) {
    const std::vector<std::size_t> none;
    // The landings grow with the list's jumps, and a failed growth would
    // stop RiftWii (no exceptions on the Wii): counted first, their room
    // tried for once (checkedalloc.hpp; no larger than the list, as each
    // jump is a line of 8 bytes) and kept, so the vector never grows.
    std::size_t jumps = 0;
    walk_listed_codes(gct, count_jumps, &jumps, none);
    std::vector<std::size_t> entries;
    if (!detail::fits_now(2 * jumps * sizeof(std::size_t))) return kWalkOutOfMemory;
    entries.reserve(2 * jumps);
    // Found with every skip taken (none checked yet), so a jump later in
    // the list back among an earlier skip-goto's lines is found too.
    walk_listed_codes(gct, note_jump_entries, &entries, none);
    // Sorted for the walk's binary search; a heap sort, as it builds much
    // smaller than std::sort and the loader's MEM1 is tight.
    std::make_heap(entries.begin(), entries.end());
    std::sort_heap(entries.begin(), entries.end());
    entries.erase(std::unique(entries.begin(), entries.end()), entries.end());
    return walk_listed_codes(gct, visit, context, entries);
}

// Walks `gct` in the list's order, calling visit(at, first, value, type,
// extra) for each code it can size (at its byte offset, with the lines
// after its first), past the gotos that switch a code off on a Wii U
// (switch_off_slot_b_codes): what one of those skips isn't codes (a C2's
// instructions). Returns the offset it stopped at: the list's end code
// when it got through, else a code it can't size, a goto past the end,
// or a skip-goto whose lines another goto or gosub may land among.
template <typename Visit>
std::size_t walk_codes(const ListView& gct, Visit visit) {
    const CodeVisit call = [](void* context, std::size_t at, std::uint32_t first, std::uint32_t value,
                              std::uint32_t type, std::size_t extra) {
        (*static_cast<Visit*>(context))(at, first, value, type, extra);
    };
    return walk_codes_with(gct, call, &visit);
}

// A set of bases by their top seven bits (all a write uses), kept in the
// order they were added: the landing search takes the first base that
// lands, so the order decides the address it names. At most 128 of them,
// held in place: no allocation, so a full heap can't end the scan here.
class TopSet {
public:
    bool add(std::uint32_t top) {
        const unsigned index = top >> 25;
        const std::uint32_t mask = 1u << (index & 31u);
        if ((present_[index >> 5] & mask) != 0) return false;
        present_[index >> 5] |= mask;
        order_[count_++] = top;
        return true;
    }
    void clear() {
        for (std::uint32_t& word : present_) word = 0;
        count_ = 0;
    }
    std::size_t size() const { return count_; }
    const std::uint32_t* data() const { return order_; }
    const std::uint32_t* begin() const { return order_; }
    const std::uint32_t* end() const { return order_ + count_; }

private:
    std::uint32_t order_[128] = {};
    std::uint32_t present_[4] = {};
    std::size_t count_ = 0;
};

// Where, within one run, the handler may run lines again or out of the
// list's order (codehandleronly.s, _repeat_goto), and what the base may
// be there. Only a list with a code that goes back has such a stretch: a
// repeat's execute (62), a return (64), a gosub (68 to 6E) or a goto or
// gosub with a negative count (this handler masks the count so it never
// goes back, but a list made for another handler may expect it to; where
// this handler takes it past the list's end, codes_writing_into also says
// the list may be left). It starts at the first repeat or gosub, or
// at the line a code going back lands on if that comes first; a return
// with no repeat or gosub before it goes back to an address saved on an
// earlier frame, so its stretch is the whole list. The lists of Project+
// and REX have none: their gotos all go forward. Codes past a type the
// walk can't size aren't looked at, as in the walk itself.
struct Revisits {
    std::size_t from = 0;             // its first byte; the list's end when there is none
    TopSet tops;                      // the top bits of every base set in it
    bool unknown = false;             // a base in it that the list can't tell
    bool out_of_memory = false;       // no room for the walk's landings: nothing was looked at
};

Revisits find_revisits(const ListView& gct) {
    Revisits found;
    const std::size_t end = gct.size() - 8;
    std::size_t from = end;
    bool goes_back = false;
    const std::size_t first_walk = walk_codes(gct, [&](std::size_t at, std::uint32_t first, std::uint32_t,
                                                       std::uint32_t type, std::size_t) {
        if (type < 0x60 || type > 0x6E) return;
        if (type == 0x60 || type >= 0x68) from = std::min(from, at);
        if (type == 0x62 || type >= 0x68) goes_back = true;
        if (type == 0x64) {
            goes_back = true;
            if (from == end) from = 8;  // nothing before it saved where it returns to
        }
        // A goto or gosub's count is a signed 16-bit number of lines, from
        // the line after it.
        const std::int32_t count = static_cast<std::int16_t>(first & 0xFFFFu);
        if ((type == 0x66 || type >= 0x68) && count < 0) {
            goes_back = true;
            const std::int64_t target = static_cast<std::int64_t>(at) + 8 + 8 * std::int64_t(count);
            from = std::min(from, target < 8 ? std::size_t(8) : static_cast<std::size_t>(target));
        }
    });
    if (first_walk == kWalkOutOfMemory) {
        found.out_of_memory = true;
        return found;
    }
    if (!goes_back) {
        found.from = end;
        return found;
    }
    found.from = from;
    const std::size_t second_walk = walk_codes(gct, [&](std::size_t at, std::uint32_t first, std::uint32_t value, std::uint32_t type, std::size_t) {
        if (at < found.from) return;
        std::uint32_t to = 0;
        const BaseChange change = base_change(type, first, value, to);
        if (change == BaseChange::Unknown) found.unknown = true;
        const std::uint32_t top = to & 0xFE000000u;
        if (change == BaseChange::Set) found.tops.add(top);
    });
    if (second_walk == kWalkOutOfMemory) found.out_of_memory = true;
    return found;
}

}  // namespace

std::vector<SlotBCode> switch_off_slot_b_codes(std::vector<std::uint8_t>& gct, SlotBScan* scan) {
    std::vector<SlotBCode> switched_off;
    if (scan != nullptr) *scan = SlotBScan{};
    if (!valid_gct(gct)) {
        // Not a whole list (another loader's, without its end code): it
        // can't be walked, so it isn't checked at all.
        if (scan != nullptr) {
            scan->valid = false;
            scan->complete = false;
        }
        return switched_off;
    }
    const std::size_t end = gct.size() - 8;
    // Where the walk had to stop: the rest is still looked through, word
    // by word, for anything that reaches slot B, so a code it couldn't
    // switch off is at least reported.
    const auto stopped = [&](std::size_t at, std::uint32_t type) {
        if (scan == nullptr) return;
        scan->complete = false;
        scan->stopped_line = (at - 8) / 8 + 1;
        scan->stopped_type = type;
        scan->slot_b_after_stop = reaches_slot_b(gct, at, (end - at) / 4);
    };
    std::size_t at = 8;
    while (at < end) {
        const std::uint32_t first = get32(gct, at);
        const std::uint32_t value = get32(gct, at + 4);
        // Without the bit that adds 0x01000000 to the address.
        const std::uint32_t type = gct[at] & 0xFEu;
        std::size_t extra = 0;
        const std::size_t lines_left = (end - at) / 8 - 1;
        if (!lines_after(type, value, extra) || extra > lines_left) {
            stopped(at, type);
            break;
        }
        // C0, C2 and C4, and the same through the pointer (D0, D2, D4).
        const std::uint32_t without_pointer = type & ~0x10u;
        const bool runs_instructions = without_pointer >= 0xC0 && without_pointer <= 0xC4;
        if (runs_instructions && extra != 0 && extra <= kMaxGotoLines && reaches_slot_b(gct, at + 8, extra * 2)) {
            // 66 2 0 NNNN: goto, always, NNNN lines forward: over the
            // instructions, so a C2's branch is never written either.
            put_be32(gct.data() + at, goto_over(static_cast<std::uint32_t>(extra)));
            put_be32(gct.data() + at + 4, 0);
            // Off whatever comes next: only its line in boot.log needs
            // memory. The list grows twofold, its room tried first, so a
            // full heap leaves a code unlisted rather than stop RiftWii.
            const bool room = switched_off.size() < switched_off.capacity() ||
                              detail::reserve_quietly(switched_off, switched_off.empty() ? std::size_t{8}
                                                                                         : 2 * switched_off.size());
            if (room) {
                SlotBCode code;
                // A C0 code runs where it is, so it has no address of its
                // own, and a D code's is past the pointer, which the list
                // can't tell.
                code.address = (type == 0xC0 || type >= 0xD0) ? 0u : 0x80000000u | (first & 0x01FFFFFFu);
                code.lines = static_cast<std::uint32_t>(extra);
                switched_off.push_back(code);
            } else if (scan != nullptr) {
                ++scan->unlisted;
            }
        }
        at += (1 + extra) * 8;
    }
    return switched_off;
}

namespace {

std::vector<KeptOutCode> codes_writing_into(const ListView& gct, std::uint32_t keep_out_start,
                                            std::uint32_t keep_out_end, KeptOutScan* scan, std::size_t max_found,
                                            bool with_unknown) {
    std::vector<KeptOutCode> found;
    bool more = false;     // found more than max_found
    bool no_room = false;  // no memory to note a found code: the scan says out_of_memory
    if (scan != nullptr) *scan = KeptOutScan{};
    if (!valid_list(gct)) {
        if (scan != nullptr) {
            scan->valid = false;
            scan->complete = false;
        }
        return found;
    }
    // Whether `bytes` written at `address` touch the kept-out range (64-bit,
    // so nothing wraps round). An uncached address is the same memory as
    // the cached one 0x40000000 below it.
    const auto lands_in = [&](std::uint64_t address, std::uint64_t bytes) {
        if (address >= 0xC0000000u) address -= 0x40000000u;
        return address < keep_out_end && address + bytes > keep_out_start;
    };
    // The bases the handler may have at a line, by their top seven bits,
    // the only ones a write uses (codehandleronly.s: rlwinm r12,r6,0,0,6),
    // and whether it may also have one the list can't tell (loaded from
    // memory or added to): 0x80000000 at the start. A base change the
    // handler surely makes replaces them all; one it may not make adds to
    // them: a 42 or 46 runs only while the conditions hold, and past a
    // jump any line may have been jumped over.
    TopSet tops;
    tops.add(0x80000000u);
    bool tops_unknown = false;
    const auto change_base = [&](BaseChange change, std::uint32_t to, bool maybe_skipped) {
        if (change == BaseChange::None) return;
        if (!maybe_skipped) {
            tops.clear();
            tops_unknown = false;
        }
        if (change == BaseChange::Set) tops.add(to & 0xFE000000u);
        else tops_unknown = true;
    };
    // Conditions still open: an E2 closes its count of them, an E0 all.
    std::size_t open_conditions = 0;
    // An E2 with its else bit that left no condition open turns the codes
    // after it off until an E0 (codehandleronly.s: it inverts the status
    // the closed ones leave), and so may a CC on/off switch, so they may
    // not run either.
    bool else_off = false;
    // A jump seen (a repeat, return, goto or gosub other than the plain
    // skip): past it, any base change may have been jumped over.
    bool jumps_seen = false;
    // Where lines may run again (find_revisits), the bases set anywhere in
    // that stretch join the ones it starts with, and none is replaced.
    const Revisits revisits = find_revisits(gct);
    bool in_revisits = false;
    std::size_t unknown = 0;
    std::size_t too_long = 0;
    std::size_t jump_out_line = 0;  // the first goto or gosub that can leave the list
    const std::size_t stopped = walk_codes(gct, [&](std::size_t at, std::uint32_t first, std::uint32_t value,
                                                     std::uint32_t type, std::size_t extra) {
        if (!in_revisits && at >= revisits.from) {
            in_revisits = true;
            for (const std::uint32_t top : revisits.tops) tops.add(top);
            if (revisits.unknown) tops_unknown = true;
        }
        // How many bytes this code writes on the base address; 0 when it
        // writes nothing there.
        std::uint64_t bytes = 0;
        std::uint64_t stores = 1;        // how many times, `stride` bytes apart (a serial write)
        std::uint64_t stride = 0;
        bool word = false;               // aligned down to a word, as the handler writes it
        // Where it writes from: `offset` past the base, or at `offset`
        // itself when `absolute`.
        std::uint64_t offset = first & 0x01FFFFFFu;
        bool absolute = false;
        bool writes_elsewhere = false;   // through the pointer, a register or its own instructions
        const std::uint32_t family = (type >= 0x50 && type <= 0x5E) ? type - 0x10u : type;
        if (type == 0x00) {
            bytes = (value >> 16) + 1u;  // a byte, (value >> 16) + 1 times
        } else if (type == 0x02) {
            bytes = 2u * ((value >> 16) + 1u);  // a halfword, (value >> 16) + 1 times
        } else if (type == 0x04 || type == 0xC2 || type == 0xC4 || type == 0xC6 || type == 0xF2) {
            // A word, a C2's (or C4's or F2's) branch to its instructions or a C6 branch.
            bytes = 4;
            word = true;
        } else if (type == 0x06) {
            bytes = value;  // a string of `value` bytes
        } else if (type == 0x08) {
            // A serial write: the second line is TNNNZZZZ (T the size: 0
            // byte, 1 halfword, 2 word; NNN more writes; ZZZZ apart).
            const std::uint32_t second = get32(gct, at + 8);
            // Each store is checked on its own: a range between two
            // of them isn't written.
            bytes = 1u << std::min<std::uint32_t>(second >> 28, 2);
            stores = ((second >> 16) & 0xFFFu) + 1u;
            stride = second & 0xFFFFu;
        } else if (type == 0x84 || (type == 0x94 && (first & 0x00010000u) == 0)) {
            // A Gecko register stored ZZZ + 1 times in a row, a byte,
            // halfword or word each (U), at the value's address, or the
            // value past the base with Y (codehandleronly.s, _op12/_store).
            // A 94 is the same past the pointer; without Y it uses none.
            const std::uint64_t size = 1u << std::min<std::uint32_t>((first >> 20) & 3u, 2);
            bytes = size * (((first >> 4) & 0xFFFu) + 1u);
            offset = value;
            absolute = (first & 0x00010000u) == 0;
        } else if ((type == 0x44 || type == 0x4C) && (first & 0x00001000u) == 0) {
            // The base (44) or the pointer (4C) stored as a word at the
            // value past the base, with no Gecko register (Z) added
            // (codehandleronly.s, _p2; it adds the base whatever Y says).
            bytes = 4;
            offset = value;
        } else if ((type == 0x8A || type == 0x8C || type == 0x8E) && (first & 0xFu) == 0xFu) {
            // A copy of YYYY bytes to the base (8C) or the value past it
            // (8A): M = 0xF means the base, not a register (_op56, _load_NM).
            // The handler runs an 8E as an 8C (only sub type 5 adds the
            // value to where it copies to).
            bytes = (first >> 8) & 0xFFFFu;
            offset = type == 0x8A ? value : 0;
        } else if ((type >= 0x10 && type <= 0x18) || type == 0xC0 || family == 0x44 || family == 0x4C ||
                   (type >= 0x8A && type <= 0x8E) || type == 0x94 || (type >= 0x9A && type <= 0x9E) ||
                   (type >= 0xD0 && type <= 0xD6) || type == 0xF4 ||
                   (((type & ~0x10u) == 0x86 || (type & ~0x10u) == 0x88) && (first & 0x00010000u) != 0)) {
            // Through the pointer (po writes, 94 with Y, F4's branch and the
            // D codes), its own instructions (C0, D0), storing the base or
            // pointer past a register (44, 4C with Z) or the pointer (54,
            // 5C), a copy to an address a register holds or past the
            // pointer (8A to 8E, 9A to 9E), or a register operation whose
            // first value is the memory a register points at (86, 88, 96 or
            // 98 with its lowest Y bit: the result goes back there).
            writes_elsewhere = true;
        }
        std::uint32_t to = 0;
        const BaseChange change = base_change(type, first, value, to);
        if (type == 0xE0 || type == 0xE2) {
            // The end of conditions (an E2 ends the count in its first
            // word's low five bits, as codehandleronly.s reads it). Its
            // base reset runs whatever the conditions.
            const std::size_t ended = type == 0xE0 ? open_conditions : (first & 0x1Fu);
            open_conditions -= std::min(open_conditions, ended);
            if (type == 0xE0) else_off = false;
            else if ((first & 0x00100000u) != 0 && open_conditions == 0) else_off = true;
            change_base(change, to, jumps_seen || in_revisits);
        } else if (change != BaseChange::None) {
            change_base(change, to, open_conditions != 0 || else_off || jumps_seen || in_revisits);
        } else if ((type >= 0x20 && type <= 0x3E) || (type >= 0xA0 && type <= 0xBE) ||
                   ((type & ~0x10u) >= 0xC8 && (type & ~0x10u) <= 0xCE && (type & ~0x10u) != 0xCC)) {
            // A condition (on the base or the pointer, the Gecko registers
            // or an address range: C8, CA and CE, and D8, DA and DE on the
            // pointer). With its address's lowest bit set it ends the one
            // before it first.
            if ((first & 1u) != 0 && open_conditions != 0) --open_conditions;
            ++open_conditions;
        } else if (type == 0xF6) {
            // A search: the codes after it run only if it finds its lines,
            // up to the E2 or E0 that closes it as it would a condition.
            ++open_conditions;
        } else if ((type & ~0x10u) == 0xCC) {
            // An on/off switch (CC, or DC): it may turn the codes after it
            // off until an E0, as an else does (codehandleronly.s, _onoff).
            else_off = true;
        } else if (type >= 0x60 && type <= 0x6E) {
            jumps_seen = true;
            // A goto or gosub (its condition may hold) that lands past the
            // list's end code: the handler would run whatever is after the
            // list, where gameconfig.txt's pokes may have put codes the
            // walk never saw. (Landing on the end code itself just ends
            // the run.)
            if ((type == 0x66 || type >= 0x68) && jump_out_line == 0 && handler_landing(at, first) > gct.size() - 8)
                jump_out_line = (at - 8) / 8 + 1;
        }
        if (bytes == 0 && !writes_elsewhere) return;
        // Where it lands (the first base that puts it in the range), or
        // nothing when no base does; unknown when a base can't be told.
        bool lands = false;
        bool cannot_tell = writes_elsewhere;
        std::uint64_t address = 0;
        if (!writes_elsewhere) {
            const std::uint32_t no_base = 0;
            const std::uint32_t* const bases = absolute ? &no_base : tops.data();
            const std::size_t base_count = absolute ? 1 : tops.size();
            for (std::size_t b = 0; b < base_count; ++b) {
                // A 32-bit sum, as the handler adds (an 84's or 8A's value
                // past a base can wrap round to MEM1).
                std::uint64_t destination = std::uint32_t(bases[b] + static_cast<std::uint32_t>(offset));
                if (word) destination &= ~std::uint64_t(3);
                for (std::uint64_t store = 0; store < stores && !lands; ++store) {
                    if (lands_in(destination + store * stride, bytes)) {
                        lands = true;
                        address = destination + store * stride;
                    }
                }
                if (lands) break;
            }
            if (!lands && tops_unknown && !absolute) cannot_tell = true;
        }
        if (cannot_tell) ++unknown;
        // Returned: a code known to write there, and with `with_unknown`
        // one that may.
        const bool listed = cannot_tell ? with_unknown : lands;
        if (listed && extra > kMaxGotoLines) {
            ++too_long;  // too long for one goto
        } else if (listed && found.size() == max_found) {
            more = true;
        } else if (listed) {
            // Grown twofold up to max_found, its room tried first, so a
            // full heap ends the scan with out_of_memory instead of
            // stopping RiftWii.
            if (found.size() == found.capacity() &&
                !detail::reserve_quietly(found, std::min(max_found, found.empty() ? std::size_t{16} : 2 * found.size()))) {
                no_room = true;
            } else if (!no_room) {
                KeptOutCode code;
                code.line = (at - 8) / 8 + 1;
                code.lines = static_cast<std::uint32_t>(extra);
                code.address = cannot_tell ? 0u : static_cast<std::uint32_t>(address);
                code.unknown = cannot_tell;
                found.push_back(code);
            }
        }
    });
    if (no_room || revisits.out_of_memory || stopped == kWalkOutOfMemory) {
        // No room for a walk's landings or for the codes found: nothing
        // can be told, and the caller starts the codes with the game.
        if (scan != nullptr) {
            scan->complete = false;
            scan->out_of_memory = true;
        }
        found.clear();
        return found;
    }
    if (scan != nullptr) {
        scan->unknown = unknown;
        scan->too_long = too_long;
        scan->more = more;
        if (jump_out_line != 0) {
            scan->complete = false;
            scan->jump_out_line = jump_out_line;
        }
        if (stopped < gct.size() - 8) {
            scan->complete = false;
            scan->stopped_line = (stopped - 8) / 8 + 1;
            scan->stopped_type = gct[stopped] & 0xFEu;
        }
    }
    return found;
}

}  // namespace

std::vector<KeptOutCode> codes_writing_into(const std::uint8_t* gct, std::size_t size, std::uint32_t keep_out_start,
                                            std::uint32_t keep_out_end, KeptOutScan* scan, std::size_t max_found,
                                            bool with_unknown) {
    return codes_writing_into(ListView{gct, size}, keep_out_start, keep_out_end, scan, max_found, with_unknown);
}

bool codes_write_over(const std::uint8_t* gct, std::size_t size, std::uint32_t address) {
    if (size == 0) return false;
    KeptOutScan scan;
    const bool found = !codes_writing_into(gct, size, address, address + 4, &scan, 1).empty();
    // A code too long for one goto is only counted.
    return found || scan.more || scan.too_long != 0 || !scan.complete;
}

}  // namespace riftwii
