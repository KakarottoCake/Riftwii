#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes src/art/disccase_data.cpp, the Disc drive's box, from its picture.

    python tools/make_disc_case.py            # from tools/art/disc_case.png
    python tools/make_disc_case.py --check    # exit 1 when the file is stale
    python tools/make_disc_case.py --rgba FILE  # Wii stash, from the checked-in arrays

tools/art/disc_case.png is the picture at twice the box's size (256x352).
It is halved to the box's 128x176, given the rounded corners and the thin
edge the painted boxes have, and stored as 256 colours: a palette and one
byte a pixel, decoded by src/art/skinpaint.cpp on the host. On the Wii
the same pixels are compressed into the start-up stash.
The menu's texture is the same 128x176 RGBA8 as before (88 KB in MEM2).
Only regenerating or checking the arrays needs Pillow.
"""

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "tools" / "art" / "disc_case.png"
OUTPUT = ROOT / "src" / "art" / "disccase_data.cpp"

WIDTH, HEIGHT = 128, 176
CORNER = 7            # the painted boxes' corner radius (skinpaint.cpp)
EDGE = (0x8E, 0xA8, 0xC8)  # their edge colour
SUPERSAMPLE = 4       # for smooth corners


def rounded_mask(width, height, radius, inset=0):
    """A soft-edged rounded rectangle as an 8-bit mask."""
    from PIL import Image, ImageDraw

    big = Image.new("L", (width * SUPERSAMPLE, height * SUPERSAMPLE), 0)
    s = SUPERSAMPLE
    ImageDraw.Draw(big).rounded_rectangle(
        (inset * s, inset * s, (width - inset) * s - 1, (height - inset) * s - 1),
        radius=max(0, radius - inset) * s, fill=255)
    return big.resize((width, height), Image.LANCZOS)


def make_box():
    from PIL import Image

    picture = Image.open(SOURCE).convert("RGB")
    if picture.size != (WIDTH * 2, HEIGHT * 2):
        sys.exit(f"{SOURCE} must be {WIDTH * 2}x{HEIGHT * 2}, not {picture.size[0]}x{picture.size[1]}")
    box = picture.resize((WIDTH, HEIGHT), Image.LANCZOS)
    # The thin edge: the edge colour where the outer shape is and the
    # inner one (1 pixel in) is not.
    outer = rounded_mask(WIDTH, HEIGHT, CORNER)
    inner = rounded_mask(WIDTH, HEIGHT, CORNER, inset=1)
    edge = Image.new("RGB", box.size, EDGE)
    box = Image.composite(box, edge, inner)
    box.putalpha(outer)
    return box


def quantize(box):
    """255 colours for the opaque and half-clear pixels, index 0 clear."""
    from PIL import Image

    rgb = box.convert("RGB").quantize(colors=255, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG)
    palette = rgb.getpalette()[:255 * 3]
    alpha = box.getchannel("A")
    # The palette has no alpha: a fully clear pixel is index 0, and the few
    # half-clear ones at the rounded corners are listed with their alpha.
    indices = [i + 1 for i in rgb.getdata()]
    alphas = list(alpha.getdata())
    for n, a in enumerate(alphas):
        if a == 0:
            indices[n] = 0
    colours = [(0, 0, 0)] + [tuple(palette[i:i + 3]) for i in range(0, len(palette), 3)]
    while len(colours) < 256:
        colours.append((0, 0, 0))
    # The pixels neither clear nor opaque (the corners' soft edge).
    partial = [(n, a) for n, a in enumerate(alphas) if 0 < a < 255]
    return colours, indices, partial


def render(colours, indices, partial):
    lines = [
        "// SPDX-FileCopyrightText: 2026 RiftWii contributors",
        "// SPDX-License-Identifier: GPL-3.0-or-later",
        "// Made by tools/make_disc_case.py from tools/art/disc_case.png: do not edit.",
        '#include "disccase_data.hpp"',
        "",
        "namespace riftwii {",
        "",
        "const unsigned char kDiscCasePalette[256 * 3] = {",
    ]
    flat = [v for c in colours for v in c]
    for i in range(0, len(flat), 24):
        lines.append("    " + ", ".join(str(v) for v in flat[i:i + 24]) + ",")
    lines += ["};", "", f"const unsigned char kDiscCaseIndices[{WIDTH} * {HEIGHT}] = {{"]
    for i in range(0, len(indices), 32):
        lines.append("    " + ", ".join(str(v) for v in indices[i:i + 32]) + ",")
    lines += ["};", "", "const DiscCaseEdge kDiscCaseEdge[] = {"]
    for i in range(0, len(partial), 8):
        lines.append("    " + ", ".join(f"{{{n}, {a}}}" for n, a in partial[i:i + 8]) + ",")
    lines += ["};", f"const unsigned kDiscCaseEdgeCount = {len(partial)};", "", "}  // namespace riftwii", ""]
    return "\n".join(lines)


def stash_pixels():
    """Expand the host's exact palette and soft corners without requantizing."""
    source = OUTPUT.read_text(encoding="utf-8")

    def values(name):
        body = source.split(name + "[", 1)[1].split("= {", 1)[1].split("};", 1)[0]
        return [int(number) for number in re.findall(r"\d+", body)]

    palette = bytes(values("kDiscCasePalette"))
    indices = bytes(values("kDiscCaseIndices"))
    if len(palette) != 256 * 3 or len(indices) != WIDTH * HEIGHT:
        raise ValueError("wrong disc case palette or image size")
    colours = [palette[offset:offset + 3] + b"\xff" for offset in range(0, len(palette), 3)]
    colours[0] = bytes(4)
    pixels = bytearray().join(colours[index] for index in indices)
    edges = values("kDiscCaseEdge")
    for offset in range(0, len(edges), 2):
        pixel, alpha = edges[offset:offset + 2]
        pixels[4 * pixel + 3] = alpha
    return pixels


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="exit 1 when disccase_data.cpp is stale")
    parser.add_argument("--rgba", type=Path, help="write the flat box's RGBA pixels for the Wii stash")
    args = parser.parse_args()
    if args.rgba:
        args.rgba.write_bytes(stash_pixels())
        return 0
    text = render(*quantize(make_box()))
    if args.check:
        current = OUTPUT.read_text(encoding="utf-8") if OUTPUT.exists() else ""
        if current != text:
            print(f"{OUTPUT.relative_to(ROOT)} is stale: run tools/make_disc_case.py")
            return 1
        return 0
    OUTPUT.write_text(text, encoding="utf-8", newline="\n")
    print(f"wrote {OUTPUT.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
