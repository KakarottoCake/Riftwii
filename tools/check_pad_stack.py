# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Bound the stack each pad build's hooks take on the game's own stack.

The pad code runs inside the game, on whatever thread called the hooked
function, so its frames come out of that thread's stack. LTO can merge
functions into bigger frames, so every pad build is measured as linked:
the frames come from -fstack-usage (the LTO link's reports and rtnative.o's,
which stays out of LTO), the calls from the disassembly, and each hook's
deepest path is added up from its entry in the build's header (pad_entry.S).

Calls and jumps through a register go to addresses the loader puts in the
pad context, and the entry's jumps back into the game. All but one are the
game's own functions (its IOS calls, its connect callbacks, its
PADControlMotor), whose frames are the game's, as is the original function a
replay slot runs; they count as nothing here. Two aren't: the USB
diagnostic print, the game log's print entry (padhook.cpp's
log_pad_diagnostics, set while the game log records), and the screenshot
blob's shot_take (padhook.cpp's connect_pad_screenshots, set with In-game
screenshots on, for the stand-ins' combo). The print's only caller,
gcad_env_event, may be inlined into any of its callers, and so may the
take's, pad_on_read, so the deeper of the two, measured in the game log's
builds given after --print and in the screenshot blob given after --take,
is added at every call or jump through a register in RiftWii's C code.
Every IOS request the game's functions make passes the pad's own hook on
the SDK's IPC submit routine (pad_hook_submit), the pad code's requests
and the take's NAND job's too, so that hook's depth counts on top of the
take's, and on top of nothing for the game's own functions; the print
makes no IOS call (print_depth refuses one through a register). A path
through RiftWii's own code that calls itself fails the check, and so does
a hook deeper than LIMIT.

Usage: check_pad_stack.py <name> <elf> <objdump> <pad_entry.S> [extra.su ...] --take <shot.elf>
       --print <wlog.elf> ...
"""
from pathlib import Path
import re
import subprocess
import sys

# The most stack one hook may take, its entry's own frame included. In the
# builds the console ran until 8 Dec 2026 (before LTO) the deepest path,
# counted as below, was 1,048 bytes: padgc's KPAD read hook through the USB
# driver to the game log's print, taken only when an IOS call fails while
# the log records (936 without the print). With LTO and -fconserve-stack it
# is 848 (padw's, padsw's and padpt's). Counting the IPC submit hook an IOS
# request passes on the way (12 Dec, with the screenshot take) makes theirs
# 904. Raising this needs a console run of the deepest hook's builds first.
LIMIT = 1024

# The USB driver's functions that call themselves, and how many times at
# most (runtime/rtgcad.c). The /dev/usb/hid list's owner hands a reply to
# one pad link or to the /dev/usb/ven list, ticks each of them, and
# refreshes the ven list; none of those goes on to another (a pad link has
# an owner and no links of its own; the ven list is marked ven and has no
# list of its own). Any other recursion fails the check.
RECURSION = {"gcad_on_reply": 1, "gcad_refresh_hid": 1, "gcad_tick": 1}

# A branch that links (a call): bl and bla, bcl, and a conditional branch
# with its link suffix (bltl, beql, bdnzl, bnll). blt and ble are
# conditional branches without one, and bnl is "not less", so a "bl" at the
# start or an "l" at the end doesn't tell it alone (CodeRabbit CLI).
LINKS = re.compile(r"b(?:c|dn?z[tf]?|lt|le|eq|ge|gt|nl|ne|ng|so|ns|un|nu)?la?$")

# A call or jump through a register: bctrl, blrl and bctr, conditional ones
# included (beqctrl, bdnzlrl, bcctr). The pad code is built with
# -fno-jump-tables, so a bctr in its C code is a call made last (its frame
# already gone), not a switch. blr, a return, isn't one.
REGISTER_EXIT = re.compile(r"\sb[a-z]*(?:ctrl?|lrl)[+-]?(?:\s|$)")

# The game log's print entry, in its build's header (wlog_entry.S).
PRINT_ENTRY = "wlog_hook_print"

# The screenshot blob's entry for the pad code, in its header (shot_entry.S).
TAKE_ENTRY = "shot_take"

# The pad's hook on the SDK's IPC submit routine (pad_entry.S), which every
# IOS request passes, one a register call starts included.
SUBMIT_HOOK = "pad_hook_submit"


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


def read_code(elf, objdump, *, strict=False):
    assembly = subprocess.check_output([str(objdump), "-d", str(elf)], text=True)
    calls, own_frame, register_exits, name = {}, {}, set(), None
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
        # The crash recorder refuses even an unexpected stack update in a restore helper.
        if strict and name.startswith("_restgpr_") and re.search(r"stwu\s+r1,", line):
            raise ValueError(f"Restore helper allocates a frame: {name}")
        if REGISTER_EXIT.search(line):
            register_exits.add(name)
        # Every branch with a target in the build, whatever its condition
        # operands (beq cr7,<address>, bc 12,2,<address>).
        branch = re.search(r"\s(b[a-z]*)[+-]?\s+(?:\S+,)?[0-9a-f]+ <([^>]+)>", line)
        if branch:
            mnemonic, target = branch[1], branch[2]
            # A branch inside the function is a loop, not a call; but a
            # call (bl) to its own entry is recursion, kept for deepest()
            # to reject.
            if strict and "+" in target:
                # The recorder counts jumps into another function, not its own loops.
                target = target.split("+")[0]
                if target == name:
                    continue
            inside = "+" in target or (target == name and not LINKS.match(mnemonic))
            if not inside:
                calls[name].add(target)
    return calls, own_frame, register_exits


def print_depth(wlog_elfs, objdump):
    """The deepest path from the game log's print entry, the most of its builds that have
    one. Its code is built without stack reports, so each function's frame is its first
    stwu r1,-N(r1), which is the whole frame for C with no alloca or variable-length
    arrays (the game log has neither)."""
    deepest_seen = None
    for wlog_elf in wlog_elfs:
        calls, own_frame, register_exits = read_code(wlog_elf, objdump)
        if PRINT_ENTRY not in calls:
            continue

        def deepest(symbol, ancestors=()):
            if symbol in ancestors:
                raise ValueError("the game log's print calls itself: %s" % " -> ".join(ancestors + (symbol,)))
            if symbol in register_exits:
                raise ValueError("the game log's print calls through a register in %s (%s), which this "
                                 "check can't follow" % (wlog_elf, symbol))
            below = [deepest(child, ancestors + (symbol,)) for child in calls.get(symbol, ())]
            return own_frame.get(symbol, 0) + max(below, default=0)

        used = deepest(PRINT_ENTRY)
        deepest_seen = used if deepest_seen is None else max(deepest_seen, used)
    if deepest_seen is None:
        raise ValueError("none of the game log's builds has %s" % PRINT_ENTRY)
    return deepest_seen


def take_depth(shot_elf, objdump):
    """The deepest path from the screenshot blob's shot_take. Its code is built without stack
    reports, so each function's frame is its first stwu r1,-N(r1), as for the print. Its calls
    through a register are the game's own IOS functions (the NAND job's IOS_OpenAsync and the
    rest, from the blob's context), which count as nothing here, as in the pad code."""
    calls, own_frame, _ = read_code(shot_elf, objdump)
    if TAKE_ENTRY not in calls:
        raise ValueError("the screenshot blob %s has no %s" % (shot_elf, TAKE_ENTRY))

    def deepest(symbol, ancestors=()):
        if symbol in ancestors:
            raise ValueError("the screenshot blob's take calls itself: %s" % " -> ".join(ancestors + (symbol,)))
        below = [deepest(child, ancestors + (symbol,)) for child in calls.get(symbol, ())]
        return own_frame.get(symbol, 0) + max(below, default=0)

    return deepest(TAKE_ENTRY)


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


def check(name, elf, objdump, entry_source, extra, wlog_elfs, shot_elf):
    elf = Path(elf)
    # The frames come from the build's LTO pass (riftwii_<name>.lto.o, Makefile.runtime's PAD_LINK).
    frames = read_frames(sorted(elf.parent.glob(elf.stem + ".lto.o*.su")) + [Path(p) for p in extra])
    calls, own_frame, register_exits = read_code(elf, objdump)
    print_used = print_depth(wlog_elfs, objdump)
    take_used = take_depth(shot_elf, objdump)
    # Set once the submit hook is measured, below; it has no register call
    # of its own, which would re-enter it.
    other_blob = (0, "")

    hooks, labels = entries(entry_source)

    def frame(symbol):
        if base_name(symbol) in frames:
            return frames[base_name(symbol)]
        if not without_report(symbol, labels):
            raise ValueError("no stack report for %s: build the pad objects with -fstack-usage" % symbol)
        return own_frame.get(symbol, 0)

    def deepest(symbol, ancestors=()):
        if ancestors.count(symbol) > RECURSION.get(base_name(symbol), 0):
            raise ValueError("a call path that calls itself: %s" % " -> ".join(ancestors + (symbol,)))
        if symbol.startswith("pad_replay_") or symbol not in calls:
            return 0, ()
        path = ancestors + (symbol,)
        # A listed function's call to itself is followed as many times as
        # RECURSION allows, then no further.
        children = [child for child in calls[symbol]
                    if not (base_name(child) in RECURSION and path.count(child) > RECURSION[base_name(child)])]
        below = [deepest(child, path) for child in children]
        # The print's and the take's callers can be inlined anywhere, so
        # the deeper of them counts at every call or jump through a
        # register in RiftWii's C code (the entry's assembly only jumps
        # back into the game).
        if symbol in register_exits and not without_report(symbol, labels):
            if not other_blob[1]:
                raise ValueError("%s calls through a register in %s, which the IOS requests it makes "
                                 "would enter again" % (SUBMIT_HOOK, symbol))
            below.append((other_blob[0], (other_blob[1],)))
        used, path = max(below, default=(0, ()))
        return frame(symbol) + used, (symbol,) + path

    submit_used = deepest(SUBMIT_HOOK)[0] if SUBMIT_HOOK in calls else 0
    other_blob = max((print_used, "(the game log's print)"),
                     (take_used + submit_used, "(the screenshot blob's take, then %s)" % SUBMIT_HOOK),
                     (submit_used, "(a game IOS function, then %s)" % SUBMIT_HOOK))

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
    args = argv[1:]
    split = args.index("--print") if "--print" in args else len(args)
    args, wlog_elfs = args[:split], args[split + 1:]
    shot_elf = None
    if "--take" in args:
        at = args.index("--take")
        shot_elf = args[at + 1] if at + 1 < len(args) else None
        args = args[:at] + args[at + 2:]
    if len(args) < 4 or not wlog_elfs or shot_elf is None:
        print("\n".join(__doc__.strip().splitlines()[-2:]), file=sys.stderr)
        return 2
    try:
        check(args[0], args[1], args[2], args[3], args[4:], wlog_elfs, shot_elf)
    except ValueError as e:
        print("check_pad_stack: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
