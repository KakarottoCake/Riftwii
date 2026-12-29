#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Write a binary as big-endian words for a C++ array (Makefile.iosrt).

    words_inc.py <binary> <output .inc> <what it is>
"""

import sys


def words_text(data, title):
    if not data or len(data) % 4 != 0:
        raise ValueError("the binary is not made of whole words")
    lines = ["// SPDX-FileCopyrightText: 2026 RiftWii contributors",
             "// SPDX-License-Identifier: GPL-3.0-or-later",
             f"// {title}",
             "// Generated: change the source, not this file."]
    words = [data[at:at + 4].hex().upper() for at in range(0, len(data), 4)]
    for at in range(0, len(words), 8):
        lines.append(" ".join(f"0x{word}," for word in words[at:at + 8]))
    return "\n".join(lines) + "\n"


def main():
    if len(sys.argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    with open(sys.argv[1], "rb") as file:
        text = words_text(file.read(), sys.argv[3])
    with open(sys.argv[2], "w", encoding="utf-8", newline="\n") as file:
        file.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
