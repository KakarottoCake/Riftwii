# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Bound the stack each pad build's hooks take on the game's own stack.

The pad code runs inside the game, on whatever thread called the hooked
function, so its frames come out of that thread's stack. LTO can merge
functions into bigger frames, so every pad build is measured as linked:
the frames come from -fstack-usage (the LTO link's reports and rtnative.o's,
which stays out of LTO), the calls from the disassembly, and each hook's
deepest path is added up from its entry in the build's header (pad_entry.S).

Calls through a register (the game's own functions: IOS, KPAD and the like)
are the game's frames, not RiftWii's, and so is the original function a
replay slot runs; they count as nothing here. A path through RiftWii's own
code that calls itself fails the check, and so does a hook deeper than
LIMIT.

Usage: check_pad_stack.py <name> <elf> <objdump> <pad_entry.S> [extra.su ...]
"""
from pathlib import Path
import re
import subprocess
import sys

# The most stack one hook may take, its entry's own frame included. Before
# LTO the deepest was 928 bytes (padgc's KPAD read hook, in the builds the
# console ran until 8 Dec 2026); with LTO it is 968. Raising this needs a
# console run of the deepest hook's builds first.
LIMIT = 1024


def base_name(symbol):
    """A function's name with its clone numbers taken out, the same for the symbol and the
    report (the ELF's send_out.constprop.0.isra.0 is send_out.constprop.isra in its report,
    pad_classic_formats.part.0 keeps its number there), and without the suffix of one LTO
    made local (rtpadcal_apply.lto_priv.0)."""
    return re.sub(r"\.\d+", "", symbol.replace(".lto_priv", ""))


def read_frames(reports):
    frames = {}
    for report in reports:
        for line in report.read_text().splitlines():
            location, size, kind = line.split("\t")
            name = base_name(location.rsplit(":", 1)[1])
            if kind != "static":
                raise ValueError("an unbounded stack frame: %s" % line)
            # Two clones of one function (part.0 and part.1) share a name
            # here: the bigger frame counts.
            frames[name] = max(frames.get(name, 0), int(size))
    if not frames:
        raise ValueError("no stack reports were found")
    return frames


def read_code(elf, objdump):
    assembly = subprocess.check_output([str(objdump), "-d", str(elf)], text=True)
    calls, own_frame, name = {}, {}, None
    for line in assembly.splitlines():
        symbol = re.match(r"^[0-9a-f]+ <([^>]+)>:", line)
        if symbol:
            name = symbol[1]
            calls[name] = set()
            continue
        if name is None:
            continue
        # The frame a function without a report (assembly, libgcc's
        # helpers) makes for itself: its first stwu r1,-N(r1).
        stwu = re.search(r"\sstwu\s+r1,-(\d+)\(r1\)", line)
        if stwu and name not in own_frame:
            own_frame[name] = int(stwu[1])
        branch = re.search(r"\s(?:b|bl|beq|bne|blt|bgt|ble|bge|bdnz|bdz)[+-]?\s+[0-9a-f]+ <([^>]+)>", line)
        if branch:
            target = branch[1].split("+")[0]
            if target != name:
                calls[name].add(target)
    return calls, own_frame


def entries(entry_source):
    """The functions the build's header names (its hooks and the IPC callback), and every
    label the entry's assembly defines, which has no stack report."""
    text = Path(entry_source).read_text()
    hooks = sorted(set(re.findall(r"\b(pad_hook_\w+|pad_complete)\s*-\s*_pad_blob_start", text)))
    labels = set(re.findall(r"^(\w+):", text, re.MULTILINE))
    return hooks, labels


def without_report(symbol, labels):
    """Code with no stack report of its own: the entry's assembly, the replay slots and the way
    back into the game, and libgcc's register save and restore helpers."""
    return (symbol in labels or symbol.startswith(("pad_replay_", "pad_continue_"))
            or re.match(r"_(save|rest)[gf]pr", symbol) is not None)


def check(name, elf, objdump, entry_source, extra):
    elf = Path(elf)
    frames = read_frames(sorted(elf.parent.glob(elf.name + "*.su")) + [Path(p) for p in extra])
    calls, own_frame = read_code(elf, objdump)

    hooks, labels = entries(entry_source)

    def frame(symbol):
        if base_name(symbol) in frames:
            return frames[base_name(symbol)]
        if not without_report(symbol, labels):
            raise ValueError("no stack report for %s: build the pad objects with -fstack-usage" % symbol)
        return own_frame.get(symbol, 0)

    def deepest(symbol, ancestors=()):
        if symbol in ancestors:
            raise ValueError("a call path that calls itself: %s" % " -> ".join(ancestors + (symbol,)))
        if symbol.startswith("pad_replay_") or symbol not in calls:
            return 0, ()
        below = [deepest(child, ancestors + (symbol,)) for child in calls[symbol]]
        used, path = max(below, default=(0, ()))
        return frame(symbol) + used, (symbol,) + path

    results = []
    for hook in hooks:
        if hook in calls:
            used, path = deepest(hook)
            results.append((used, hook, path))
    if not results:
        raise ValueError("none of the header's hooks was found in %s" % elf)
    results.sort(reverse=True)
    used, hook, path = results[0]
    if used > LIMIT:
        raise ValueError("%s's deepest hook, %s, takes %d bytes of the game's stack, over the %d allowed: %s"
                         % (name, hook, used, LIMIT, " -> ".join(path)))
    print("  %-7s deepest hook %s: %d bytes of RiftWii's own frames on the game's stack (limit %d)"
          % (name, hook, used, LIMIT))
    return results


def main(argv):
    if len(argv) < 5:
        print(__doc__.strip().splitlines()[-1], file=sys.stderr)
        return 2
    try:
        check(argv[1], argv[2], argv[3], argv[4], argv[5:])
    except ValueError as e:
        print("check_pad_stack: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
