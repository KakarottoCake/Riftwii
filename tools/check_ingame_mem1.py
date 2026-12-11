#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fails the runtime build when RiftWii's in-game code takes more of a game's memory than its cap.

What RiftWii puts in a running game comes out of the game's own memory:
its heaps get that much less. The top of MEM1 is the tightest: on 29 Nov
2026 the GameCube controllers' stand-in grew 2.8 KB in one week, nobody
noticed until a console test, and New Super Mario Bros. Wii had no room left
to open its HOME Menu. So each in-game blob has a cap here, and so has the
MEM1 they take together in the heaviest ordinary launch (the RVZ runtime,
the SD card passed through, the crash recorder, screenshots, the Wii Remote
log and the pad code's jumps), and in Twilight Princess with the largest
pad build in MEM1 alongside those extras. The pad builds ordinarily live
in MEM2 (riftwii/padplace.hpp), but each still has a cap: it is their size
in MEM1 (Twilight Princess, or a game that runs no code from MEM2), and MEM2 isn't endless
either (an early screenshots build's 0.8 MB of it stopped New Super Mario
Bros. Wii and the Kirby games).

A cap is a line drawn on purpose. When a change needs more, raise the cap
in this file in the same change and say why in its commit, after checking
the games that are tight on memory (New Super Mario Bros. Wii's HOME Menu
from the controller first).

Usage: check_ingame_mem1.py padplace.hpp name=blob.bin ...
"""
import os
import re
import sys

KIB = 1024

# Each blob's cap in bytes: its size on 30 Nov 2026 rounded up to a whole
# KiB, plus 1 KiB.
CAPS = {
    # Below the MEM1 arena's top in an ordinary launch.
    # rt and rt_rvz raised on 5 Dec for main's DLC work (#679): the
    # runtime grew there, not in this change. rt_rvz again on 7 Dec for
    # main's network shares (#699: the RVZ runtime reads a game's groups
    # from a share), and once more for their speed-up (keeping recently
    # fetched clusters).
    "rt": 52 * KIB,             # the mods' runtime (46,816; 51,520 after #679)
    "rt_rvz": 79 * KIB,         # the runtime with the RVZ reader (64,032; 69,152 after #679; 74,688 after #699; 79,872 after the share speed-up)
    "vsd": 12 * KIB,            # the SD card passed through (10,496)
    "fault": 4 * KIB,           # the crash recorder (2,560)
    "shot": 6 * KIB,            # screenshots (4,544)
    "wlog": 12 * KIB,           # the Wii Remote log, recording and translating (11,040)
    "wlog_trace": 6 * KIB,      # recording only (4,352)
    "wlog_translate": 9 * KIB,  # translating only (7,936)
    # The pad builds (MEM2, or MEM1 on the fallback), in padhook.cpp's order.
    "pad": 32 * KIB,     # 30,880
    "pada": 20 * KIB,    # 18,848
    "padp": 25 * KIB,    # 24,032
    "padn": 27 * KIB,    # 26,080
    "padan": 15 * KIB,   # 14,016
    "padpn": 20 * KIB,   # 19,200
    # padc and padac raised 1 KiB on 4 Dec: rumble (below) left them under
    # 256 bytes spare (padc 40,736 of 40,960, padac 28,672 of 28,672), and
    # the tight pad builds keep at least 256 bytes spare.
    "padc": 41 * KIB,    # 39,648; 40,736 with rumble
    "padac": 29 * KIB,   # 27,584; 28,672 with rumble
    # The Wii Remote choices, raised 30 Nov: they read Classic Controllers as
    # Wii Remotes too (#658, Grant: grow these builds), from WPAD or, where
    # WPADRead isn't found, through KPAD's read: about 4.9 KB each, after
    # four CodeRabbit CLI rounds (data formats, the KPAD read's 240-byte
    # status) and the review copy's (formats asked per call, the HOME
    # Menu's buttons, whose data formats are RiftWii's, a Classic Controller
    # taken off by WPADProbe).
    # padaw and padpt raised 1 KiB more on 4 Dec (Grant): a game's WPADRead
    # on a channel the stand-in doesn't hold goes through RiftWii's buffer,
    # within the game's format's size, and a Classic Controller's HOME
    # stand-in no longer hands its hold to another player's combo
    # (CodeRabbit on #670), which left them 160 and 128 bytes under.
    # All six raised on 5 Dec (Grant: raise a cap when a change calls for
    # it, 256 bytes kept spare): a Classic Controller's HOME opens the HOME
    # Menu through its stand-in, as the combo and the GameCube controller
    # choice do, so the menu's pointer is on its left stick (the console
    # showed it on the right stick only, the sideways form's own pointer):
    # about 1.35 KB each.
    # All six raised 1 KiB more for the stand-in's rumble (#658 step 3:
    # WPADControlMotor hooked, the rumble passed to the GameCube controller
    # playing the slot, turned off when that controller leaves it), which
    # took them past their caps: about 1 KB in every Wii controller build.
    # Sizes with it (5 Dec): padc 40,736, padac 28,672 (above, under their
    # caps).
    # padw raised 256 bytes on 6 Dec (Grant's 256 bytes spare): a Wii Remote
    # whose Classic Controller turned up after WPADProbe found it is no real
    # Wii Remote any more, and a hidden channel's report is zeroed to the
    # game's format's size (KakarottoCake on #670), which left it 128 spare.
    # padw, padgc and padagc raised 256 bytes on 7 Dec (Grant's 256 bytes
    # spare): RiftWii's own KPAD read also looks, every 250 ms, at the
    # channels the game doesn't KPAD-read itself for a Classic Controller not
    # yet known (CodeRabbit on #680), which left them 192, 96 and 160 spare.
    # padw and padsw raised 256 bytes on 8 Dec (Grant's 256 bytes spare): a
    # GameCube controller playing as a Wii controller is hidden from the
    # game's own PADRead and SIProbe (Mario Kart Wii counted it as two
    # players), and every stand-in's HOME Menu hand follows the control
    # stick, which left them 160 and 224 bytes spare.
    "padw": 54 * KIB + 768,    # 50,912; 53,408 on 5 Dec; 54,528 with rumble; 55,168 on 6 Dec; 55,360 on 7 Dec; 55,648 on 8 Dec
    # padaw, padsw, padasw and padpt raised 1 KiB more on 5 Dec: a game's
    # WPADRead report is the length its buffer was sized for, taken as the
    # call starts (#658 step 4), which left them 224, 64, 96 and 128 bytes
    # spare (padaw 42,784 of 43,008, padsw 55,232 of 55,296, padasw 43,168
    # of 43,264, padpt 55,168 of 55,296), under the 256 the tight pad
    # builds keep.
    "padaw": 43 * KIB,   # 38,880; 39,776 on 4 Dec; 41,376 on 5 Dec; 42,464 with rumble; 42,784 with step 4
    "padsw": 55 * KIB + 256,   # 51,296; 53,792 on 5 Dec; 54,880 with rumble; 55,232 with step 4; 56,096 on 8 Dec
    "padasw": 43 * KIB + 256,  # 39,232; 41,728 on 5 Dec; 41,792 later on 5 Dec; 42,848 with rumble; 43,168 with step 4
    "padpt": 55 * KIB,   # 51,200; 52,096 on 4 Dec; 53,696 on 5 Dec; 54,816 with rumble; 55,168 with step 4
    # padapt raised 1 KiB more on 5 Dec: the adapter driver's rumble for a
    # controller that changes port left it 160 bytes spare (42,848 of
    # 43,008), under the 256 the tight pad builds keep.
    "padapt": 43 * KIB,  # 39,168; 41,664 on 5 Dec; 42,752 with rumble; 42,848 with the driver fix
    # Classic Controllers as GameCube controllers (#658), their size on 30 Nov
    # reading the Classic Controllers from WPAD (or through KPAD), their Wii Remotes hidden,
    # after five CodeRabbit CLI rounds (HOME, ports, data formats) and the
    # Wii Remote choices' four, and with their own WPADRead hook (no report
    # larger than the game's format: CodeRabbit on fork #27). padagc raised
    # 1 KiB on 4 Dec (Grant): the same CodeRabbit fixes on #670 (the game's
    # WPADRead bounded on a channel with no Classic Controller, the HOME
    # stand-in's hold) left it 96 bytes under.
    # padgc and padasw raised 256 bytes later on 5 Dec (Grant's 256 bytes
    # spare): the pad code's own KPAD read no longer overwrites a newer
    # sample from the game's (CodeRabbit on #670) left padasw 192 bytes
    # spare, and padgc was at its cap to the byte. padgc 256 more again:
    # its check that the game has stopped reading a channel clears an old
    # stamp so the time base's wrap can't make it look new (CodeRabbit CLI
    # on #670), which left it 224 bytes spare.
    # padgc 256 more on 6 Dec: the same two changes (KakarottoCake on #670)
    # left it 64 bytes spare.
    "padgc": 48 * KIB,   # 46,624; 48,128 on 5 Dec; 48,160 later on 5 Dec; 48,576 on 6 Dec; 48,800 on 7 Dec
    "padagc": 36 * KIB + 256,  # 34,560; 35,744 on 4 Dec; 36,704 on 7 Dec
}

# The heaviest ordinary launch's MEM1, all of it together: the RVZ runtime,
# the SD card passed through, the crash recorder, screenshots, the Wii
# Remote log (its biggest build) and the pad code's jumps (92,928 on 30 Nov;
# 98,048 on 5 Dec, after main's DLC work, #679, grew the RVZ runtime;
# 103,584 on 7 Dec, after main's network shares, #699, grew it again;
# 108,768 later that day, after the shares' speed-up grew it once more).
TOTAL_CAP = 108 * KIB
TOTAL_PARTS = ("rt_rvz", "vsd", "fault", "shot")
# Twilight Princess keeps the pad blob in MEM1 alongside every other
# extra (memorybudget.cpp). Its 11 Dec baseline is about 161 KiB: give
# this case its own 164 KiB cap without relaxing the ordinary launch cap.
MEM1_PAD_TOTAL_CAP = 164 * KIB
# A launch takes one Wii Remote log build: the biggest of them is charged.
WLOG_BUILDS = ("wlog", "wlog_trace", "wlog_translate")


def align32(n):
    return (n + 31) & ~31


def veneer_room(header):
    """kPadVeneerRoom from riftwii/padplace.hpp: the MEM1 the pad code takes in MEM2."""
    text = open(header, encoding="utf-8").read()
    m = re.search(r"kPadHookSites\s*=\s*(\d+)", text)
    if not m:
        raise SystemExit("check_ingame_mem1: no kPadHookSites in %s" % header)
    return align32(int(m.group(1)) * 16)


def main(argv):
    if len(argv) < 3:
        print(__doc__.strip().splitlines()[-1], file=sys.stderr)
        return 2
    jumps = veneer_room(argv[1])
    sizes = {}
    for arg in argv[2:]:
        name, _, path = arg.partition("=")
        if name not in CAPS:
            print("check_ingame_mem1: %s has no cap: give it one in tools/check_ingame_mem1.py" % name,
                  file=sys.stderr)
            return 1
        sizes[name] = os.path.getsize(path)
    missing = sorted(set(CAPS) - set(sizes))
    if missing:
        print("check_ingame_mem1: not given: %s" % ", ".join(missing), file=sys.stderr)
        return 1
    over = []
    for name in sorted(sizes):
        if sizes[name] > CAPS[name]:
            over.append("  %-15s %6d bytes, cap %6d (%d over)" % (name, sizes[name], CAPS[name],
                                                                    sizes[name] - CAPS[name]))
    wlog = max(WLOG_BUILDS, key=lambda n: align32(sizes[n]))
    total = sum(align32(sizes[n]) for n in TOTAL_PARTS) + align32(sizes[wlog]) + jumps
    pads = [name for name in sizes if name.startswith("pad")]
    biggest_pad = max(pads, key=lambda name: align32(sizes[name]))
    mem1_pad_total = total - jumps + align32(sizes[biggest_pad])
    if total > TOTAL_CAP:
        over.append("  %-15s %6d bytes, cap %6d (%d over): %s, %s and the pad code's jumps (%d)"
                    % ("MEM1 together", total, TOTAL_CAP, total - TOTAL_CAP, ", ".join(TOTAL_PARTS), wlog, jumps))
    if mem1_pad_total > MEM1_PAD_TOTAL_CAP:
        over.append("  MEM1 with pad   %6d bytes, cap %6d (%d over): %s, %s and %s"
                    % (mem1_pad_total, MEM1_PAD_TOTAL_CAP, mem1_pad_total - MEM1_PAD_TOTAL_CAP,
                       ", ".join(TOTAL_PARTS), wlog, biggest_pad))
    if over:
        print("check_ingame_mem1: RiftWii's in-game code takes more of a game's memory than its cap:",
              file=sys.stderr)
        for line in over:
            print(line, file=sys.stderr)
        print("Games that size their heaps to the last byte fail when this grows (New Super Mario Bros. Wii's "
              "HOME Menu, 29 Nov 2026). Make it smaller, or raise the cap in tools/check_ingame_mem1.py on "
              "purpose and say why in the commit.", file=sys.stderr)
        return 1
    # The pad builds in the command line's order (padhook.cpp's).
    print("In-game memory: the heaviest ordinary launch takes %d bytes of MEM1 (cap %d); the biggest pad build, "
          "%s, %d bytes (cap %d)" % (total, TOTAL_CAP, biggest_pad, sizes[biggest_pad], CAPS[biggest_pad]))
    print("  With the pad code in MEM1 (Twilight Princess): %d bytes, cap %d, %d spare"
          % (mem1_pad_total, MEM1_PAD_TOTAL_CAP, MEM1_PAD_TOTAL_CAP - mem1_pad_total))
    # Every pad build against its cap, so a change that grows them shows
    # what it spent before a cap stops it.
    for name in pads:
        print("  %-7s %6d bytes, cap %6d, %5d spare" % (name, sizes[name], CAPS[name], CAPS[name] - sizes[name]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
