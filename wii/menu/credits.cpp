// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "credits.hpp"

#include "stash.hpp"
#include "i18n.hpp"

namespace riftwii::wii {
namespace {

// The notice and the credits: wii/menu/credits.txt, zstd-compressed in the
// start-up stash (Makefile.wii), so their 9 KiB take no MEM1 below the
// 16 MiB line. One paragraph per line, an empty line for a gap, and
// {version} for this build's version.
constexpr const char* kVersionMark = "{version}";
// A section's heading in credits.txt (and in its translations).
constexpr const char* kHeadingMark = "# ";
// An entry's name ends at its first ": "; one longer than this is a
// sentence that happens to hold a colon, and stays one paragraph.
constexpr std::size_t kLongestName = 90;
// An entry's description is indented under its name: about three
// characters of the line's width.
constexpr std::size_t kDetailIndent = 3;

using Style = CreditLine::Style;

// Wraps `text` and adds its lines in `style`.
void AddStyled(const std::string& text, std::size_t width, Style style, std::vector<CreditLine>& out);

// Word-wrapped to `width` bytes; long words are cut between UTF-8 characters.
void Wrap(const std::string& text, std::size_t width, std::vector<std::string>& out) {
    if (width == 0) width = 1;
    if (text.empty()) {
        out.emplace_back();
        return;
    }
    std::size_t at = 0;
    while (at < text.size()) {
        while (at < text.size() && text[at] == ' ') ++at;
        if (at >= text.size()) break;
        std::size_t end = at + width;
        if (end >= text.size()) {
            out.push_back(text.substr(at));
            break;
        }
        std::size_t cut = text.rfind(' ', end);
        if (cut == std::string::npos || cut <= at) {
            cut = end;
            while (cut > at && (static_cast<unsigned char>(text[cut]) & 0xc0) == 0x80) --cut;
            // A character wider than the line still has to make progress.
            if (cut == at) {
                cut = end;
                while (cut < text.size() && (static_cast<unsigned char>(text[cut]) & 0xc0) == 0x80) ++cut;
            }
        }
        out.push_back(text.substr(at, cut - at));
        at = cut;
    }
}

// The license's paragraphs, rewrapped: a paragraph starts after a blank
// line or at an indented line (the license indents each paragraph's
// first line, and every line of its title block and sample notice).
void AddLicence(std::size_t width, std::vector<CreditLine>& styled) {
    std::vector<std::string> out;
    // LICENSE, zstd-compressed in the start-up stash (Makefile.wii).
    std::string text;
    if (!stash::UnpackText("licence.zst", text)) {
        styled.push_back({"The license could not be unpacked. It is at https://www.gnu.org/licenses/gpl-3.0.txt",
                          Style::Plain});
        return;
    }
    std::string paragraph;
    const auto flush = [&]() {
        if (!paragraph.empty()) Wrap(paragraph, width, out);
        paragraph.clear();
    };
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(at, end - at);
        at = end + 1;
        if (line.find_first_not_of(' ') == std::string::npos) {
            flush();
            out.emplace_back();
        } else if (line[0] == ' ') {
            flush();  // an indented line starts a paragraph
            paragraph = line.substr(line.find_first_not_of(' '));
        } else {
            if (!paragraph.empty()) paragraph += ' ';
            paragraph += line.substr(line.find_first_not_of(' '));
        }
    }
    flush();
    for (std::string& line : out) styled.push_back({std::move(line), Style::Plain});
}

void AddStyled(const std::string& text, std::size_t width, Style style, std::vector<CreditLine>& out) {
    std::vector<std::string> lines;
    Wrap(text, width, lines);
    for (std::string& line : lines) out.push_back({std::move(line), style});
}

// One credit inside a section: "Name: what it gave" as the name's line and
// the rest indented under it; a paragraph with no colon as names alone.
void AddEntry(const std::string& shown, std::size_t width, std::vector<CreditLine>& out) {
    // Japanese writes the colon full width (U+FF1A, three bytes).
    static const std::string kWideColon = "\xEF\xBC\x9A";
    std::size_t colon = shown.find(": ");
    std::size_t after = 2;
    const std::size_t wide = shown.find(kWideColon);
    if (wide != std::string::npos && (colon == std::string::npos || wide < colon)) {
        colon = wide;
        after = kWideColon.size();
    }
    if (colon == std::string::npos || colon == 0 || colon > kLongestName) {
        // A list of names with nothing after it (the libraries RiftWii
        // links): all of it is names.
        AddStyled(shown, width, Style::Name, out);
        return;
    }
    std::string name = shown.substr(0, colon);
    // French sets its colon off with a space ("libogc : ...").
    while (!name.empty() && name.back() == ' ') name.pop_back();
    const std::size_t detail_width = width > kDetailIndent ? width - kDetailIndent : width;
    AddStyled(name, width, Style::Name, out);
    AddStyled(shown.substr(colon + after), detail_width, Style::Detail, out);
}

// credits.txt's paragraphs, each through tr() so a translation can stand
// in for one, with {version} filled in.
void AddCredits(std::size_t width, std::vector<CreditLine>& out) {
    std::string text;
    if (!stash::UnpackText("credits.zst", text)) {
        AddStyled("RiftWii " RIFTWII_VERSION, width, Style::Plain, out);
        out.push_back({});
        const char* message = tr(
            "The credits could not be unpacked. NOTICE.md, in the source and in each release, lists every piece of RiftWii with its origin and license.");
        AddStyled(message, width, Style::Plain, out);
        out.push_back({});
        return;
    }
    const std::string version_mark = kVersionMark;
    const std::string heading_mark = kHeadingMark;
    // The notice comes first, as plain text; entries are split into name
    // and description only from the first heading on.
    bool in_sections = false;
    std::size_t at = 0;
    while (at < text.size()) {
        // A line ends at LF, CRLF (a Windows checkout) or a lone CR (an old
        // Mac editor), as tools/lang_source.py splits it for the keys.
        std::size_t end = text.find_first_of("\r\n", at);
        if (end == std::string::npos) end = text.size();
        std::string paragraph = text.substr(at, end - at);
        at = end + 1;
        if (end + 1 < text.size() && text[end] == '\r' && text[end + 1] == '\n') ++at;
        // Translated first: the table's keys keep {version}, which a
        // translation keeps too, so the version goes in afterwards.
        std::string shown = tr(paragraph.c_str());
        for (std::size_t mark = shown.find(version_mark); mark != std::string::npos;
             mark = shown.find(version_mark, mark)) {
            shown.replace(mark, version_mark.size(), RIFTWII_VERSION);
            mark += sizeof(RIFTWII_VERSION) - 1;
        }
        if (paragraph.empty()) {
            out.push_back({});
        } else if (paragraph.compare(0, heading_mark.size(), heading_mark) == 0) {
            // The mark is the key's; a translation may keep it or not.
            if (shown.compare(0, heading_mark.size(), heading_mark) == 0) shown.erase(0, heading_mark.size());
            in_sections = true;
            AddStyled(shown, width, Style::Heading, out);
        } else if (in_sections) {
            AddEntry(shown, width, out);
        } else {
            AddStyled(shown, width, Style::Plain, out);
        }
    }
}

}  // namespace

std::vector<CreditLine> CreditsRows(std::size_t width) {
    std::vector<CreditLine> out;
    AddCredits(width, out);
    AddLicence(width, out);
    // No run of blank rows, and none straight under a heading.
    std::vector<CreditLine> lines;
    for (CreditLine& line : out) {
        if (line.text.empty() &&
            (lines.empty() || lines.back().text.empty() || lines.back().style == Style::Heading)) {
            continue;
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

std::vector<std::string> CreditsLines(std::size_t width) {
    std::vector<std::string> lines;
    for (CreditLine& line : CreditsRows(width)) lines.push_back(std::move(line.text));
    return lines;
}

}  // namespace riftwii::wii
