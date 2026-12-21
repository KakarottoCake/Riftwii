#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Cut a recorded motion into a gesture file (#658 step 5, part 4).

The recording build (make -f Makefile.wii TEST=1 RECORD=1; never shipped)
saves the Wii Remotes' last few seconds of accelerometer samples when the
screenshot combo is pressed in a game (Wii Remote: hold 1, press HOME;
GameCube controller: hold L and R, press Down). RiftWii's menu turns that
file into text at its next start, in sd:/riftwii/motion/<game ID>-NNNN.txt.
This tool reads that text (or the raw file, /shared2/riftwii/shotNNNN.raw
on the NAND), finds the motion in it, shows its peaks, and writes a gesture
file for a controls pack (docs/CONTROLLER_OVERRIDE.md, "Gestures"):

    python tools/gesture_trim.py RSPE01-0001.txt --name forehand -o forehand.txt

The motion is where the acceleration strays from a still Wii Remote's 1 g
(by --threshold g); --start and --end (seconds from the first sample) pick
the window by hand instead. The samples are turned into g with the Wii
Remote's own calibration (from the file) and resampled at --rate moments a
second.
"""

import argparse
import math
import struct
import sys

MOTION_MAGIC = 0x52574D4F  # "RWMO"
HEADER_BYTES = 96
SAMPLE_BYTES = 12
REMOTES = 4
# A Wii Remote's usual calibration, for a recording without one (each Wii
# Remote's own differs a little: say so).
DEFAULT_CAL = ((512, 512, 512), (616, 616, 616))
MAX_MOMENTS = 400  # riftwii/padlayout.hpp kGcGestureMoments
RATE_MIN, RATE_MAX = 20, 1000  # kGcGestureRateMin, kGcGestureRateMax
MAX_MILLISECONDS = 4000  # kGcGestureMilliseconds


def calibration_from_bytes(c):
    """Zero and 1 g (x, y, z), 10-bit, from the 10 bytes at 0x0016."""
    zero = ((c[0] << 2) | ((c[3] >> 4) & 3), (c[1] << 2) | ((c[3] >> 2) & 3), (c[2] << 2) | (c[3] & 3))
    one = ((c[4] << 2) | ((c[7] >> 4) & 3), (c[5] << 2) | ((c[7] >> 2) & 3), (c[6] << 2) | (c[7] & 3))
    return zero, one


def read_raw(data):
    if len(data) < HEADER_BYTES or struct.unpack(">I", data[:4])[0] != MOTION_MAGIC:
        raise ValueError("not a RiftWii motion file")
    version, count, ticks = struct.unpack(">III", data[4:16])
    if version != 1:
        raise ValueError("motion file version %d" % version)
    if ticks == 0:
        raise ValueError("a motion file with no ticks a second")
    if len(data) < HEADER_BYTES + count * SAMPLE_BYTES:
        raise ValueError("a motion file cut short")
    game = data[16:22].split(b"\0")[0].decode("ascii", "replace")
    calibrated = struct.unpack(">I", data[24:28])[0]
    cal = {}
    for r in range(REMOTES):
        if (calibrated >> r) & 1:
            cal[r] = calibration_from_bytes(data[28 + r * 10:38 + r * 10])
    samples = []
    first = None
    for i in range(count):
        at = HEADER_BYTES + i * SAMPLE_BYTES
        t, x, y, z, remote, _report = struct.unpack(">IHHHBB", data[at:at + SAMPLE_BYTES])
        if first is None:
            first = t
        samples.append((remote, (t - first) & 0xFFFFFFFF, x, y, z))
    return game, ticks, cal, samples


def read_text(text):
    game, ticks, cal, samples = "", 0, {}, []
    lines = text.splitlines()
    if not lines or lines[0].split("#")[0].strip() != "riftwii-motion 1":
        raise ValueError("no `riftwii-motion 1` first line")
    for number, line in enumerate(lines[1:], start=2):
        line = line.split("#")[0].strip()
        if not line:
            continue
        parts = line.split()
        # Each record's fields, all there: a cut-short line is the recording's
        # fault, said with its line (CodeRabbit CLI).
        wanted = {"game": 1, "ticks": 2, "calibration": 8}.get(parts[0], 5)
        if len(parts) < wanted:
            raise ValueError("line %d: %d values, %d wanted" % (number, len(parts), wanted))
        if parts[0] == "game":
            game = parts[1] if len(parts) > 1 else ""
        elif parts[0] == "ticks":
            ticks = int(parts[1])
        elif parts[0] == "calibration":
            v = [int(p) for p in parts[1:8]]
            cal[v[0]] = (tuple(v[1:4]), tuple(v[4:7]))
        else:
            v = [int(p) for p in parts[:5]]
            samples.append(tuple(v))
    if ticks <= 0:
        raise ValueError("no `ticks` line")
    return game, ticks, cal, samples


def to_g(sample, cal):
    """A raw sample in g, in KPAD's axes as gesture files have them.

    The Wii Remote's report gives x, y, z; KPAD's acceleration (and the
    stand-in's, runtime/rtdeliver.c's rtdeliver_put_acc) is (-x, -z, y): a
    Wii Remote lying flat, buttons up, reads 0 -1 0.
    """
    zero, one = cal
    x, y, z = ((sample[k] - zero[k]) / float(one[k] - zero[k]) for k in range(3))
    return (-x, -z, y)


def resample(times, values, rate, start, end):
    """Linear resampling of (time, (x, y, z)) at `rate` a second from start to end."""
    out = []
    n = int(math.floor((end - start) * rate)) + 1
    j = 0
    for m in range(n):
        t = start + m / float(rate)
        while j + 1 < len(times) and times[j + 1] < t:
            j += 1
        if j + 1 >= len(times) or t <= times[j]:
            out.append(values[min(j, len(values) - 1)])
            continue
        f = (t - times[j]) / (times[j + 1] - times[j]) if times[j + 1] > times[j] else 0.0
        a, b = values[j], values[j + 1]
        out.append(tuple(a[k] + (b[k] - a[k]) * f for k in range(3)))
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("recording", help="sd:/riftwii/motion/<ID>-NNNN.txt, or a raw shotNNNN.raw from the NAND")
    ap.add_argument("-o", "--output", help="the gesture file to write (default: print it)")
    ap.add_argument("--name", default="", help="a name for the file's comment line")
    ap.add_argument("--remote", type=int, default=None, help="which Wii Remote (0-3; default: the first recorded)")
    ap.add_argument("--rate", type=int, default=200, help="moments a second in the gesture (default 200)")
    ap.add_argument("--threshold", type=float, default=0.5, help="g away from 1 g that counts as motion (default 0.5)")
    ap.add_argument("--margin", type=float, default=0.05, help="seconds kept before and after the motion (default 0.05)")
    ap.add_argument("--start", type=float, default=None, help="the window's start, seconds from the first sample")
    ap.add_argument("--end", type=float, default=None, help="the window's end, seconds from the first sample")
    ap.add_argument("--loop", action="store_true", help="the gesture plays again while its button is held")
    args = ap.parse_args(argv)
    if not RATE_MIN <= args.rate <= RATE_MAX:
        ap.error("--rate %d: a gesture's rate is %d-%d moments a second (riftwii/padlayout.hpp)" %
                 (args.rate, RATE_MIN, RATE_MAX))

    data = open(args.recording, "rb").read()
    try:
        if data[:4] == struct.pack(">I", MOTION_MAGIC):
            game, ticks, cal, samples = read_raw(data)
        else:
            game, ticks, cal, samples = read_text(data.decode("utf-8-sig"))
    except ValueError as e:
        sys.exit("%s: %s" % (args.recording, e))
    remotes = sorted(set(s[0] for s in samples))
    if not remotes:
        sys.exit("%s: no samples (did the game turn the accelerometer on?)" % args.recording)
    remote = args.remote if args.remote is not None else samples[0][0]  # the first recorded
    mine = [s for s in samples if s[0] == remote]
    if not mine:
        sys.exit("%s: no samples from Wii Remote %d (it has %s)" % (args.recording, remote, remotes))
    if remote in cal and all(cal[remote][1][k] > cal[remote][0][k] for k in range(3)):
        calibration = cal[remote]
    elif remote in cal:
        # An all-zero answer (or one with 1 g not above zero) can't scale the
        # samples: dividing by it would fail.
        calibration = DEFAULT_CAL
        print("note: Wii Remote %d's calibration in the recording can't be used (1 g isn't above zero); using a "
              "usual one" % remote, file=sys.stderr)
    else:
        calibration = DEFAULT_CAL
        print("note: no calibration for Wii Remote %d in the recording; using a usual one" % remote, file=sys.stderr)
    times = [s[1] / float(ticks) for s in mine]
    g = [to_g(s[2:5], calibration) for s in mine]
    strays = [i for i, v in enumerate(g) if abs(math.sqrt(sum(c * c for c in v)) - 1.0) > args.threshold]
    if args.start is not None or args.end is not None:
        start = args.start if args.start is not None else times[0]
        end = args.end if args.end is not None else times[-1]
        # A window outside the samples would write one sample held still
        # (CodeRabbit CLI).
        if not (math.isfinite(start) and math.isfinite(end) and times[0] <= start < end <= times[-1]):
            sys.exit("%s: --start and --end must lie within the samples, %.2f to %.2f s, start before end" %
                     (args.recording, times[0], times[-1]))
    elif strays:
        start = max(times[0], times[strays[0]] - args.margin)
        end = min(times[-1], times[strays[-1]] + args.margin)
    else:
        sys.exit("%s: no motion past %.2f g in %.2f s of samples (try --threshold, or --start and --end)" %
                 (args.recording, args.threshold, times[-1]))
    rate_seen = (len(times) - 1) / (times[-1] - times[0]) if times[-1] > times[0] else 0
    count = int(math.floor((end - start) * args.rate)) + 1 if end >= start else 0
    if count > MAX_MOMENTS or count * 1000 > MAX_MILLISECONDS * args.rate:
        sys.exit("the window is %.2f s, %d moments at %d a second: a gesture holds %d moments and %d s (shorten it with "
                 "--start/--end, or lower --rate)" % (end - start, count, args.rate, MAX_MOMENTS, MAX_MILLISECONDS // 1000))
    moments = resample(times, g, args.rate, start, end)
    if len(moments) > MAX_MOMENTS:
        sys.exit("the window is %.2f s, %d moments at %d a second: a gesture holds %d (shorten it with --start/--end, "
                 "or lower --rate)" % (end - start, len(moments), args.rate, MAX_MOMENTS))
    if len(moments) < 2:
        sys.exit("the window is too short for two moments")
    if len(moments) * 1000 > MAX_MILLISECONDS * args.rate:
        sys.exit("the window is %.2f s: a gesture is at most %d s long (shorten it with --start/--end)" %
                 (end - start, MAX_MILLISECONDS // 1000))
    peak = max(moments, key=lambda v: math.sqrt(sum(c * c for c in v)))
    print("%s: Wii Remote %d, %d samples over %.2f s (about %.0f a second); the motion from %.3f s to %.3f s, "
          "%d moments at %d a second; peak %.2f g (%.2f, %.2f, %.2f)" %
          (args.recording, remote, len(mine), times[-1], rate_seen, start, end, len(moments), args.rate,
           math.sqrt(sum(c * c for c in peak)), peak[0], peak[1], peak[2]), file=sys.stderr)
    # Every 10 ms, the acceleration's length: where the motion is.
    step = max(1, args.rate // 100)
    bars = []
    for m in range(0, len(moments), step):
        length = math.sqrt(sum(c * c for c in moments[m]))
        bars.append("  %6.3f s %5.2f g %s" % (start + m / float(args.rate), length, "#" * int(round(length * 8))))
    print("\n".join(bars), file=sys.stderr)

    out = ["riftwii-gesture 1"]
    out.append("# %s recorded in %s with RiftWii's recording build: Wii Remote %d, %.3f-%.3f s of %s" %
               (args.name or "a gesture", game or "a game", remote, start, end, args.recording.replace("\\", "/").split("/")[-1]))
    out.append("device remote")
    out.append("rate %d" % args.rate)
    if args.loop:
        out.append("loop")
    out.append("#   x     y     z  (g x 1000)")
    for v in moments:
        out.append(" ".join("%5d" % max(-5000, min(5000, int(round(c * 1000)))) for c in v))
    text = "\n".join(out) + "\n"
    if args.output:
        with open(args.output, "w", newline="\n") as f:
            f.write(text)
        print("wrote %s" % args.output, file=sys.stderr)
    else:
        sys.stdout.write(text)


if __name__ == "__main__":
    main()
