#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes the USB controller layouts RiftWii knows without a file on the
SD card (riftwii/builtinpads.hpp, wii/controllers/hidpads.cpp) from
vendor-nintendont-controllers:

  - src/data/builtinpads_data.cpp, the table: each layout's IDs, name,
    file and where its text is (both builds);
  - src/data/builtinpads_text.cpp, the files' text one after another (the
    host build's; the Wii build leaves it out);
  - with --text PATH, only that same text as a plain file, which
    Makefile.wii compresses into the start-up stash, so the Wii's copy
    takes no MEM1 below the 16 MiB line.

The layouts are Nintendont's controller.ini files, kept as they are. Each
becomes one entry keyed by its VID and PID. Left out:
  - Nintendo's Wii U GameCube adapter (057E:0337), which RiftWii drives
    itself (wii/controllers/gcadapter.cpp);
  - files with MultiIn=2, 3 or 4, reports that carry several pads, which
    RiftWii does not read (docs/GUIDE.md).
Two files with the same IDs: PREFERRED names the one kept.

    py -3.13 tools/make_builtin_pads.py
"""
import argparse
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "vendor-nintendont-controllers"
TABLE = ROOT / "src" / "data" / "builtinpads_data.cpp"
TEXT = ROOT / "src" / "data" / "builtinpads_text.cpp"

# The 8BitDo SNES30 Pro answers with a DualShock 4's IDs; the DualShock 4
# is the pad most people have with them.
PREFERRED = {0x054C05C4: "controller_ps4.ini"}
SKIPPED_IDS = {0x057E0337}

HEADER = [
    "// SPDX-FileCopyrightText: 2026 RiftWii contributors",
    "// SPDX-FileCopyrightText: FIX94 and the Nintendont contributors, used with permission",
    "// SPDX-License-Identifier: GPL-3.0-or-later",
    "// Made by tools/make_builtin_pads.py from vendor-nintendont-controllers: do not edit.",
]


def value(text, key):
    match = re.search(r"^\s*" + key + r"\s*=\s*([0-9A-Fa-f]+)\s*$", text, re.MULTILINE | re.IGNORECASE)
    return match.group(1) if match else None


def c_string(text):
    out = []
    for line in text.splitlines(keepends=True):
        escaped = line.replace("\\", "\\\\").replace('"', '\\"').replace("\r", "\\r").replace("\n", "\\n")
        out.append('    "' + escaped + '"')
    return "\n".join(out) if out else '    ""'


def read_layouts():
    entries = {}
    for path in sorted(SRC.glob("*.ini")):
        # Line ends as LF whatever the checkout made them, so the output is
        # the same on every machine.
        text = path.read_text(encoding="ascii").replace("\r\n", "\n")
        vid, pid = value(text, "VID"), value(text, "PID")
        if vid is None or pid is None:
            raise SystemExit(f"{path.name}: no VID or PID")
        multi = value(text, "MultiIn")
        if multi is not None and int(multi, 16) >= 2:
            continue
        key = int(vid, 16) << 16 | int(pid, 16)
        if key in SKIPPED_IDS:
            continue
        if key in entries and PREFERRED.get(key) != path.name:
            if PREFERRED.get(key) != entries[key][0]:
                raise SystemExit(f"{path.name}: {key:08X} again, and PREFERRED names neither file")
            continue
        header = re.search(r"^\[(.+?)\]", text, re.MULTILINE)
        name = (header.group(1).strip() if header else path.stem).replace("\\", "\\\\").replace("\"", "\\\"")
        entries[key] = (path.name, name, text)
    return [(key,) + entries[key] for key in sorted(entries)]


def all_text(layouts):
    """The files' text in the table's order: the one both builds share."""
    return "".join(text for _, _, _, text in layouts)


def table_source(layouts):
    lines = HEADER + [
        '#include "riftwii/builtinpads.hpp"',
        "",
        "namespace riftwii {",
        "",
        "const BuiltinPad kBuiltinPads[] = {",
    ]
    offset = 0
    for key, file_name, name, text in layouts:
        size = len(text.encode("ascii"))
        lines.append(f"    {{0x{key:08X}u, \"{name}\", \"{file_name}\", {offset}u, {size}u}},")
        offset += size
    lines += [
        "};",
        "",
        "const std::size_t kBuiltinPadCount = sizeof(kBuiltinPads) / sizeof(kBuiltinPads[0]);",
        f"const std::size_t kBuiltinPadTextBytes = {offset}u;",
        "",
        "}  // namespace riftwii",
        "",
    ]
    return "\n".join(lines)


def host_text_source(layouts):
    lines = HEADER + [
        "// The host build's copy of the layouts' text (riftwii/builtinpads.hpp); the",
        "// Wii build reads the same text from its start-up stash instead.",
        "#include <cstddef>",
        "",
        "namespace riftwii {",
        "",
        "extern const char kBuiltinPadText[];",
        "const char kBuiltinPadText[] =",
        c_string(all_text(layouts)) + ";",
        "",
        "}  // namespace riftwii",
        "",
    ]
    return "\n".join(lines)


def committed(path):
    """The file as committed, with a Windows checkout's CRLF undone."""
    if not path.exists():
        return None
    return path.read_text(encoding="ascii").replace("\r\n", "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--text", type=pathlib.Path, help="write only the layouts' text, to this file")
    args = parser.parse_args()
    layouts = read_layouts()
    if args.text:
        # The Wii build compiles the committed table and packs this text;
        # the table's offsets point into it, so both must come from the
        # same .ini files. A layout edited without rerunning this script
        # would otherwise make the Wii refuse every built-in layout.
        stale = [path.relative_to(ROOT).as_posix()
                 for path, source in ((TABLE, table_source(layouts)), (TEXT, host_text_source(layouts)))
                 if committed(path) != source]
        if stale:
            verb = "no longer match" if len(stale) > 1 else "no longer matches"
            sys.exit("make_builtin_pads.py: " + " and ".join(stale) + f" {verb} the controller files; "
                     "run py tools/make_builtin_pads.py and commit the result")
        args.text.write_bytes(all_text(layouts).encode("ascii"))
        return
    TABLE.write_text(table_source(layouts), encoding="ascii", newline="\n")
    TEXT.write_text(host_text_source(layouts), encoding="ascii", newline="\n")
    print(f"{TABLE.relative_to(ROOT)}, {TEXT.relative_to(ROOT)}: {len(layouts)} layouts")


if __name__ == "__main__":
    main()
