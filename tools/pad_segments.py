#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""The pad builds' droppable segments (runtime/pad/pad.ld): finds the words a
launch must correct when it leaves segments out, checks that nothing calls
into a segment, and appends the table the DOL's close-up reads
(src/patching/padseg.cpp) after the build's bytes.

Usage: pad_segments.py <name> <image> <elf> <nm> <objcopy> <out>
           [--guarded <symbol> ...] -- <link command>

<image> is the build linked as it ships (objcopy -O binary of <elf>). The
link command is the one that made <elf>, without its -o: it is run again
with PAD_GAPn bytes inserted at each segment boundary, and with chosen
segments linked outside the build to check the close-up.

How: a gap inserted at a boundary moves everything after it, so every word
that changes is a reference across that boundary (a branch, or an offset
from the header or from a trampoline's own address). Each must change by
exactly the gap, up or down: a field that doesn't (a split high/low
offset, a short branch that would overflow) fails the build. A word outside
a segment that changes with one of its two boundaries but not the other
points into it: that is allowed only for the header's hook words (zeroed
when the segment is left out, with the hook's replay and way-back words),
for another header word that names a place in the segment, such as the
ports' native_from (zeroed too, so it reads 0 once the segment is left
out), and for a call to a guarded entry (a direct call the core only makes
while the segment's code can run: pad_native_read, and the gesture
player's three entries, called only where the stand-in has gestures). Anything else fails
the build. A word changed by both is a reference across the whole segment: it
is corrected by the segment's size when the segment is left out.

The table (big-endian words, after the build's bytes; the header's size
still ends before it):
  'PSEG', 1, segments, entries
  each segment: start, end (offsets, 32-byte aligned, in pad.ld's order)
  each entry: segment << 28 | zero << 27 | down << 26 | offset
    zero: the word becomes 0 when the segment is left out;
    otherwise it is corrected by the segment's size: minus, or plus with
    down (a word that went down when a gap was inserted).

Before writing it, the close-up (close_up below, which padseg.cpp follows)
is checked for every set of segments a launch can leave out against a link
with those segments placed outside the build: the two must be the same
word for word, except the words the close-up zeroes and guarded calls into
a segment left out.
"""
import argparse
import itertools
import os
import re
import struct
import subprocess
import sys
import tempfile

SEGMENTS = ("info", "wread", "unified", "native", "gesture")  # pad.ld's order; padseg.hpp's PadSegment
GAP = 32
MAGIC = 0x50534547  # 'PSEG'
VERSION = 1
OFFSET_MASK = (1 << 26) - 1
ZERO = 1 << 27
DOWN = 1 << 26
FAR = 0x100000  # where the check's links put the segments left out
NOP = 0x60000000


class SegmentError(Exception):
    pass


def words(data):
    return list(struct.unpack(">%dI" % (len(data) // 4), data[: len(data) // 4 * 4]))


def symbols(nm, elf):
    """name -> address, and address -> names, of the ELF's symbols."""
    out = subprocess.run([nm, elf], capture_output=True, text=True, check=True).stdout
    by_name, by_address = {}, {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) != 3:
            continue
        address, kind, name = int(parts[0], 16), parts[1], parts[2]
        by_name[name] = address
        if kind in "tTwW":
            by_address.setdefault(address, []).append(name)
    return by_name, by_address


def link(command, out, objcopy, defsyms=(), script=None):
    """The link command again, to out, with extra symbols or another script;
    returns its .text bytes."""
    cmd = list(command)
    if script is not None:
        at = cmd.index("-T")
        cmd[at + 1] = script
    cmd += ["-Wl,--defsym,%s=%d" % pair for pair in defsyms] + ["-o", out]
    subprocess.run(cmd, check=True)
    image = out + ".bin"
    subprocess.run([objcopy, "-O", "binary", "-j", ".text", out, image], check=True)
    with open(image, "rb") as f:
        return f.read()


def changed_words(base, padded, at):
    """offset -> +1 or -1 for every word of base that the gap at `at` moved
    the value of; fails on a word that changed by anything else."""
    if len(padded) != len(base) + GAP:
        raise SegmentError("a gap at 0x%x grew the build by %d bytes, not %d" % (at, len(padded) - len(base), GAP))
    a, b = words(base), words(padded)
    gap_words = GAP // 4
    # The linker fills a gap in code with no-ops (or zeros).
    if any(b[at // 4 + i] not in (0, NOP) for i in range(gap_words)):
        raise SegmentError("the gap at 0x%x isn't the linker's fill" % at)
    out = {}
    for i, word in enumerate(a):
        moved = b[i + (gap_words if i * 4 >= at else 0)]
        delta = (moved - word) & 0xFFFFFFFF
        if delta == 0:
            continue
        if delta == GAP:
            out[i * 4] = 1
        elif delta == (-GAP) & 0xFFFFFFFF:
            out[i * 4] = -1
        else:
            raise SegmentError("the word at 0x%x changes by 0x%x with a gap at 0x%x, not by the gap: a reference "
                               "the close-up can't correct" % (i * 4, delta, at))
    return out


def branch_target(word, at):
    """The target of a relative b/bl at `at`, or None."""
    if word >> 26 != 18 or word & 2:
        return None
    li = word & 0x03FFFFFC
    if li & 0x02000000:
        li -= 0x04000000
    return at + li


def close_up(data, drop):
    """The build with the segments in `drop` (a set of indexes) left out, as
    padseg.cpp does it: from its table, the bytes the game gets."""
    w = words(data)
    size = w[2]
    t = size // 4
    if w[t] != MAGIC or w[t + 1] != VERSION:
        raise SegmentError("no segment table")
    count, entries = w[t + 2], w[t + 3]
    spans = [(w[t + 4 + 2 * i], w[t + 5 + 2 * i]) for i in range(count)]
    out = list(w[: size // 4])

    def dropped(offset):
        return any(start <= offset < end for i, (start, end) in enumerate(spans) if i in drop)

    for e in w[t + 4 + 2 * count : t + 4 + 2 * count + entries]:
        seg, offset = e >> 28, e & OFFSET_MASK
        if seg not in drop or dropped(offset):
            continue
        start, end = spans[seg]
        if e & ZERO:
            out[offset // 4] = 0
        elif e & DOWN:
            out[offset // 4] = (out[offset // 4] + (end - start)) & 0xFFFFFFFF
        else:
            out[offset // 4] = (out[offset // 4] - (end - start)) & 0xFFFFFFFF
    kept = [word for i, word in enumerate(out) if not dropped(i * 4)]
    return struct.pack(">%dI" % len(kept), *kept)


def build_table(name, image, elf, nm, objcopy, guarded, command, work):
    by_name, by_address = symbols(nm, elf)
    base = by_name["_pad_blob_start"]
    spans = []
    for seg in SEGMENTS:
        start = by_name["_pad_seg_%s_start" % seg] - base
        end = by_name["_pad_seg_%s_end" % seg] - base
        if start % 32 or end % 32 or end < start or (spans and start < spans[-1][1]):
            raise SegmentError("segment %s at 0x%x-0x%x isn't where pad.ld puts it" % (seg, start, end))
        spans.append((start, end))
    blob_end = by_name["_pad_blob_end"] - base
    if blob_end != len(image) or spans[-1][1] != blob_end:
        raise SegmentError("the build's end (0x%x) isn't its last segment's (0x%x) and its size (0x%x)" %
                           (blob_end, spans[-1][1], len(image)))
    entries = []
    if all(start == end for start, end in spans):
        return spans, entries, 0
    # The boundaries, where pad.ld's gaps go: each segment's start, and the
    # last one's end. The header: its words up to the first code.
    bounds = [start for start, _ in spans] + [blob_end]
    header_end = min(a - base for a in by_address if a > base)
    names = {a - base: n for a, n in by_address.items()}
    hook_words = {}
    for offset in range(16, header_end, 4):  # after magic, version, size, context
        value = words(image[offset : offset + 4])[0]
        for symbol in names.get(value, []):
            hook_words.setdefault(symbol, []).append(offset)
    changed = [changed_words(image, link(command, os.path.join(work, "gap%d.elf" % k), objcopy,
                                         [("PAD_GAP%d" % k, GAP)]), at)
               for k, at in enumerate(bounds)]
    # A guarded entry by its name, or LTO's for it (pad_native_read.lto_priv.0).
    guarded_at = {}
    for symbol in guarded:
        for found, address in by_name.items():
            if found == symbol or found.startswith(symbol + "."):
                guarded_at[address - base] = symbol
    image_words = words(image)
    for seg, (start, end) in enumerate(spans):
        if start == end:
            continue
        before, after = changed[seg], changed[seg + 1]
        zeroed = set()
        for offset in sorted(set(before) | set(after)):
            if start <= offset < end:
                continue
            if offset in before and offset in after:
                if before[offset] != after[offset]:
                    raise SegmentError("the word at 0x%x moves both ways across segment %s" % (offset, SEGMENTS[seg]))
                entries.append(seg << 28 | (DOWN if after[offset] < 0 else 0) | offset)
                continue
            # Into the segment: a header hook word, or a guarded call.
            target = branch_target(image_words[offset // 4], offset)
            if target is not None and target in guarded_at and start <= target < end:
                continue
            if offset < header_end and offset >= 16:
                value = image_words[offset // 4]
                hooks = [s for s in names.get(value, []) if s.startswith("pad_hook_")]
                if start <= value < end and hooks:
                    zeroed.add(offset)
                    site = hooks[0][len("pad_hook_"):]
                    for partner in ("pad_replay_" + site, "pad_continue_" + site):
                        zeroed.update(hook_words.get(partner, []))
                    continue
                if start <= value <= end and offset != 8:
                    # Another header word naming the segment's start (the
                    # ports' native_from): it reads 0 once it is left out.
                    zeroed.add(offset)
                    continue
            symbol = [n for a, ns in names.items() for n in ns if a <= offset][-1:] or ["?"]
            raise SegmentError("the word at 0x%x (in %s) refers into segment %s from outside it: only its hook "
                               "trampoline (through the header) and guarded entries may" %
                               (offset, symbol[0], SEGMENTS[seg]))
        entries = [e for e in entries if not (e >> 28 == seg and (e & OFFSET_MASK) in zeroed)]
        entries += [seg << 28 | ZERO | offset for offset in sorted(zeroed)]
    if len(entries) and max(e & OFFSET_MASK for e in entries) >= blob_end:
        raise SegmentError("an entry past the build's end")
    return spans, entries, header_end


def check(name, image, table, spans, header_end, objcopy, command, script, work):
    """The close-up against links with the segments outside the build."""
    data = image + table
    present = [i for i, (start, end) in enumerate(spans) if end > start]
    with open(script, encoding="utf-8") as f:
        text = f.read()
    anchor = "    .rodata :"
    if anchor not in text:
        raise SegmentError("pad.ld has no line starting %r, where the check puts the segments it leaves out" % anchor)
    for count in range(1, len(present) + 1):
        for drop in itertools.combinations(present, count):
            moved = text
            for seg in drop:
                pattern = "*(.seg.%s .seg.%s.*)" % (SEGMENTS[seg], SEGMENTS[seg])
                if pattern not in moved:
                    raise SegmentError("pad.ld has no line %s" % pattern)
                moved = moved.replace(pattern, "")
            far = "".join("    .far_%s RT_BASE + 0x%x : { *(.seg.%s .seg.%s.*) }\n" %
                          (SEGMENTS[seg], FAR + 0x10000 * i, SEGMENTS[seg], SEGMENTS[seg])
                          for i, seg in enumerate(drop))
            moved = moved.replace(anchor, far + anchor, 1)
            path = os.path.join(work, "drop%s.ld" % "".join(str(s) for s in drop))
            with open(path, "w", encoding="utf-8") as f:
                f.write(moved)
            expected = link(command, os.path.join(work, "drop%s.elf" % "".join(str(s) for s in drop)), objcopy,
                            script=path)
            got = close_up(data, set(drop))
            if len(got) != len(expected):
                raise SegmentError("leaving out %s: the close-up has %d bytes, a link without them %d" %
                                   ("+".join(SEGMENTS[s] for s in drop), len(got), len(expected)))
            g, e = words(got), words(expected)
            for i, (a, b) in enumerate(zip(g, e)):
                if a == b:
                    continue
                # Zeroed header words point far away in the link; a guarded
                # call into a segment left out branches far away there and
                # nowhere useful in the close-up (it never runs).
                if a == 0 and i * 4 < header_end:
                    continue
                target = branch_target(b, i * 4)
                if target is not None and target >= FAR:
                    continue
                raise SegmentError("leaving out %s: word 0x%x is 0x%08x, a link without them has 0x%08x" %
                                   ("+".join(SEGMENTS[s] for s in drop), i * 4, a, b))


def main():
    argv = sys.argv[1:]
    if "--" not in argv:
        print(__doc__, file=sys.stderr)
        return 2
    split = argv.index("--")
    parser = argparse.ArgumentParser()
    parser.add_argument("name")
    parser.add_argument("image")
    parser.add_argument("elf")
    parser.add_argument("nm")
    parser.add_argument("objcopy")
    parser.add_argument("out")
    parser.add_argument("--guarded", nargs="*", default=[])
    args = parser.parse_args(argv[:split])
    command = argv[split + 1 :]
    with open(args.image, "rb") as f:
        image = f.read()
    try:
        with tempfile.TemporaryDirectory() as work:
            spans, entries, header_end = build_table(args.name, image, args.elf, args.nm, args.objcopy, args.guarded, command, work)
            table = struct.pack(">4I", MAGIC, VERSION, len(spans), len(entries))
            table += b"".join(struct.pack(">2I", start, end) for start, end in spans)
            table += b"".join(struct.pack(">I", e) for e in entries)
            if entries:
                script = command[command.index("-T") + 1]
                check(args.name, image, table, spans, header_end, args.objcopy, command, script, work)
    except (SegmentError, subprocess.CalledProcessError, KeyError) as e:
        print("pad_segments.py: %s: %s" % (args.name, e), file=sys.stderr)
        return 1
    with open(args.out + ".tmp", "wb") as f:
        f.write(image + table)
    os.replace(args.out + ".tmp", args.out)
    dropped = [SEGMENTS[i] + " %d" % (end - start) for i, (start, end) in enumerate(spans) if end > start]
    print("%s pad segments: %s; %d words to correct" % (args.name, ", ".join(dropped) or "none", len(entries)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
