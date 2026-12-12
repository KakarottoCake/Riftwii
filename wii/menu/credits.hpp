// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

namespace riftwii::wii {

// Settings > Credits and licence, as lines for a list: RiftWii's copyright
// and licence notice (GPLv3 section 5(d)'s "Appropriate Legal Notices":
// the notice, the lack of warranty, where the source and the licence
// are), who its parts come from (NOTICE.md has the detail), then the GNU
// GPL version 3 in full, unpacked from the copy built into the program.
// Each line is at most `width` bytes, without splitting UTF-8 characters.
// A character wider than `width` is kept whole on its own line.
std::vector<std::string> CreditsLines(std::size_t width);

// The same lines with how each is shown. In credits.txt a line starting
// with "# " is a section's heading; inside the sections, an entry
// "Name // what it gave" shows its name on a line of its own and the rest,
// wrapped `width` - 3 bytes wide, indented under it, and one with no " // "
// is all names. The notice above the first heading and the license are
// plain text.
struct CreditLine {
    enum class Style { Plain, Heading, Name, Detail };
    std::string text;
    Style style = Style::Plain;
};
std::vector<CreditLine> CreditsRows(std::size_t width);

}  // namespace riftwii::wii
