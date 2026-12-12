// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "credits.hpp"
#include "i18n.hpp"
#include "stash.hpp"

#include <iostream>
#include <string>
#include <vector>

namespace {

int failures = 0;
std::string attribution;
// The translation of credits.txt's "RiftWii {version}" line; empty leaves
// that line out, so the other tests see the attribution alone.
std::string version_line;
// When set, the stash gives this as credits.txt and tr() hands every key
// back unchanged (StyledSections).
std::string styled_text;

#define EXPECT(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

std::vector<std::string> Wrapped(const std::string& text, std::size_t width) {
    attribution = text;
    auto lines = riftwii::wii::CreditsLines(width);
    // The absent stash appends a fixed license-download message after the credits.
    lines.pop_back();
    if (!lines.empty() && lines.back().empty()) lines.pop_back();
    return lines;
}

bool CompleteUtf8(const std::string& text) {
    unsigned remaining = 0;
    for (const unsigned char byte : text) {
        if (remaining) {
            if ((byte & 0xc0) != 0x80) return false;
            --remaining;
        } else if (byte < 0x80) {
            continue;
        } else if ((byte & 0xe0) == 0xc0) {
            remaining = 1;
        } else if ((byte & 0xf0) == 0xe0) {
            remaining = 2;
        } else if ((byte & 0xf8) == 0xf0) {
            remaining = 3;
        } else {
            return false;
        }
    }
    return remaining == 0;
}

void TranslatedAttribution() {
    const std::string japanese =
        "エミュレータのカバー：libretro-thumbnailsの参加者、MobyGames、Fandom。予備のカバー："
        "SteamGridDBの参加者。元の画像はゲームの開発者と発売元のものです。";
    const auto lines = Wrapped(japanese, 60);
    std::string joined;
    for (const auto& line : lines) {
        EXPECT(line.size() <= 60);
        EXPECT(CompleteUtf8(line));
        joined += line;
    }
    EXPECT(joined == japanese);
}

void CharacterBoundaries() {
    for (const std::string& character : {std::string("é"), std::string("字"), std::string("😀")}) {
        for (std::size_t prefix = 57; prefix < 60; ++prefix) {
            const std::string text = std::string(prefix, 'a') + character + "tail";
            const auto lines = Wrapped(text, 60);
            std::string joined;
            for (const auto& line : lines) {
                EXPECT(line.size() <= 60);
                EXPECT(CompleteUtf8(line));
                joined += line;
            }
            EXPECT(joined == text);
        }
        // Narrow widths must keep a character whole and finish the paragraph.
        EXPECT(Wrapped(character + character, 1) == (std::vector<std::string>{character, character}));
        EXPECT(Wrapped(character, 0) == (std::vector<std::string>{character}));
    }
}

// A translation keeps {version}, and the version goes into the translated
// text: the table's key has the mark, not this build's version.
void VersionAfterTranslation() {
    version_line = "Version {version}";
    attribution = "covers";
    const auto lines = riftwii::wii::CreditsLines(80);
    version_line.clear();
    EXPECT(!lines.empty() && lines.front() == "Version " RIFTWII_VERSION);
}

// Headings, names and descriptions: the notice stays plain, a "# " line is
// a heading without its mark, and from there on "Name // what" splits into
// the name and its indented description, a colon in the name or the
// description staying where it is; a paragraph with no mark is all names.
void StyledSections() {
    using riftwii::wii::CreditLine;
    using Style = CreditLine::Style;
    styled_text =
        "Notice: stays one paragraph\n\n# Code\n\nTool by Someone (MIT) // the boot: all of it\n\n"
        "Mario Kart: Double Dash!! // reference\n\n\xE3\x83\x95\xE3\x82\xA9\xE3\x83\xB3\xE3\x83\x88 // "
        "M PLUS\n\nNo mark here: just names\n";
    const auto rows = riftwii::wii::CreditsRows(80);
    styled_text.clear();
    // The license's absent-stash message follows the credits.
    const std::vector<std::pair<std::string, Style>> expected = {
        {"Notice: stays one paragraph", Style::Plain},
        {"", Style::Plain},
        {"Code", Style::Heading},
        {"Tool by Someone (MIT)", Style::Name},
        {"the boot: all of it", Style::Detail},
        {"", Style::Plain},
        {"Mario Kart: Double Dash!!", Style::Name},
        {"reference", Style::Detail},
        {"", Style::Plain},
        {"\xE3\x83\x95\xE3\x82\xA9\xE3\x83\xB3\xE3\x83\x88", Style::Name},
        {"M PLUS", Style::Detail},
        {"", Style::Plain},
        {"No mark here: just names", Style::Name},
    };
    EXPECT(rows.size() > expected.size());
    for (std::size_t i = 0; i < expected.size() && i < rows.size(); ++i) {
        EXPECT(rows[i].text == expected[i].first);
        EXPECT(rows[i].style == expected[i].second);
    }
    // The plain list is the same lines without their styles.
    styled_text = "# Code\n\nTool // the boot\n";
    const auto plain = riftwii::wii::CreditsLines(80);
    styled_text.clear();
    EXPECT(plain.size() >= 3 && plain[0] == "Code" && plain[1] == "Tool" && plain[2] == "the boot");
}

}  // namespace

namespace riftwii::wii {

const char* tr(const char* english) {
    // Isolate the translated attribution while still exercising CreditsLines.
    const std::string key = english;
    if (!styled_text.empty()) return english;
    if (key == "RiftWii {version}") return version_line.c_str();
    return key.rfind("Emulator covers:", 0) == 0 ? attribution.c_str() : "";
}

namespace stash {
// credits.txt as the stash would give it: one paragraph per line. The
// license is left out, so its fixed download message follows.
bool UnpackText(const char* name, std::string& text, bool* no_memory) {
    if (no_memory != nullptr) *no_memory = false;
    if (std::string(name) != "credits.zst") return false;
    if (!styled_text.empty()) {
        text = styled_text;
        return true;
    }
    // CRLF after one line and a lone CR after the other: both end a line.
    text = "RiftWii {version}\r\nEmulator covers: libretro-thumbnails contributors.\r";
    return true;
}
}  // namespace stash

}  // namespace riftwii::wii

int main() {
    TranslatedAttribution();
    CharacterBoundaries();
    VersionAfterTranslation();
    StyledSections();
    EXPECT(Wrapped("one two three", 7) == (std::vector<std::string>{"one two", "three"}));
    EXPECT(Wrapped("longword", 4) == (std::vector<std::string>{"long", "word"}));
    return failures ? 1 : 0;
}
