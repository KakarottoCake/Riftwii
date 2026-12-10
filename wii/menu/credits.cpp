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
void AddLicence(std::size_t width, std::vector<std::string>& out) {
    // LICENSE, zstd-compressed in the start-up stash (Makefile.wii).
    std::string text;
    if (!stash::UnpackText("licence.zst", text)) {
        out.push_back("The license could not be unpacked. It is at https://www.gnu.org/licenses/gpl-3.0.txt");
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
}

// credits.txt's paragraphs, each through tr() so a translation can stand
// in for one, with {version} filled in.
void AddCredits(std::size_t width, std::vector<std::string>& out) {
    std::string text;
    if (!stash::UnpackText("credits.zst", text)) {
        Wrap("RiftWii " RIFTWII_VERSION, width, out);
        out.emplace_back();
        const char* message = tr(
            "The credits could not be unpacked. NOTICE.md, in the source and in each release, lists every piece of RiftWii with its origin and license.");
        Wrap(message, width, out);
        out.emplace_back();
        return;
    }
    const std::string version_mark = kVersionMark;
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
        Wrap(shown, width, out);
    }
}

}  // namespace

std::vector<std::string> CreditsLines(std::size_t width) {
    std::vector<std::string> out;
    AddCredits(width, out);
    AddLicence(width, out);
    // No run of blank rows.
    std::vector<std::string> lines;
    for (const std::string& line : out) {
        if (line.empty() && (lines.empty() || lines.back().empty())) continue;
        lines.push_back(line);
    }
    return lines;
}

}  // namespace riftwii::wii
