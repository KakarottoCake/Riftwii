# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the build's memory totals without creating runtime blob files."""
import contextlib
import importlib.util
import io
import re
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("check_ingame_mem1", REPO / "tools/check_ingame_mem1.py")
check = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(check)


class IngameMemoryTests(unittest.TestCase):
    def setUp(self):
        self.sizes = dict.fromkeys(check.CAPS, 0)
        # The biggest pad build at its own cap (its family's budget keeps
        # every cap below what the console has run).
        self.sizes.update(rt_rvz=79872, vsd=10496, fault=2560, shot=4544,
                          wlog=11040, padsw=check.CAPS["padsw"])
        # Each Wii Remote form's gesture player, which only a gesture pack's
        # launch takes (the check counts it apart).
        self.gestures = {}
        self.args = ["check_ingame_mem1.py", str(REPO / "include/riftwii/padplace.hpp")]
        self.args.extend(f"{name}={name}" for name in self.sizes)

    def run_check(self, record=False):
        output = io.StringIO()
        # Each blob's size as the check reads it (a pad build's from its
        # header, less its gesture player), and its gesture player's.
        args = self.args[:1] + (["--record"] if record else []) + self.args[1:]
        with mock.patch.object(check, "check_wnet_header"), \
                mock.patch.object(check, "blob_bytes", side_effect=lambda n: (self.sizes[n], self.gestures.get(n, 0))):
            with contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
                result = check.main(args)
        return result, output.getvalue()

    def test_mem1_pad_replaces_veneers_in_total(self):
        result, output = self.run_check()
        ordinary = sum(check.align32(self.sizes[name]) for name in check.TOTAL_PARTS)
        ordinary += check.align32(self.sizes["wlog"]) + 256
        mem1_pad = ordinary - 256 + check.align32(self.sizes["padsw"])
        self.assertEqual(result, 0, output)
        self.assertIn(f"launch takes {ordinary} bytes", output)
        self.assertIn(f"(Twilight Princess): {mem1_pad} bytes", output)

    def test_combined_mem1_cap_can_fail_when_each_blob_and_ordinary_total_fit(self):
        # A cap just under this launch's total with the pad code in MEM1:
        # the sizes come from the caps, so a fixed number would drift.
        ordinary = sum(check.align32(self.sizes[name]) for name in check.TOTAL_PARTS)
        ordinary += check.align32(self.sizes["wlog"]) + 256
        mem1_pad = ordinary - 256 + check.align32(self.sizes["padsw"])
        with mock.patch.object(check, "MEM1_PAD_TOTAL_CAP", mem1_pad - 1):
            result, output = self.run_check()
        self.assertEqual(result, 1, output)
        self.assertIn("MEM1 with pad", output)
        self.assertNotIn("MEM1 together", output)

    def test_largest_log_build_and_pad_build_are_charged(self):
        self.sizes["wlog_trace"] = 12001
        self.sizes["padw"] = 56101
        # Raise only these per-blob caps (and padw's family budget, which a
        # cap may not pass) to isolate the totals' selection.
        with mock.patch.dict(check.CAPS, wlog_trace=13000, padw=57000), \
                mock.patch.dict(check.BUDGETS, padw=57000):
            result, output = self.run_check()
        expected = sum(check.align32(self.sizes[name]) for name in check.TOTAL_PARTS)
        expected += check.align32(12001) + check.align32(56101)
        self.assertEqual(result, 0, output)
        self.assertIn(f"(Twilight Princess): {expected} bytes", output)

    def test_gesture_player_counts_apart_and_in_twilight_princess(self):
        # A build at its cap still fits with its gesture player beside it:
        # only a gesture pack's launch takes that, and it has its own cap.
        self.gestures["padsw"] = 1504
        result, output = self.run_check()
        self.assertEqual(result, 0, output)
        self.assertIn("with gestures %d (gesture player 1504" % (self.sizes["padsw"] + 1504), output)
        # Twilight Princess (the pad code always in MEM1, a Wii Remote +
        # Nunchuk game) is charged the build with its gesture player.
        ordinary = sum(check.align32(self.sizes[name]) for name in check.TOTAL_PARTS)
        ordinary += check.align32(self.sizes["wlog"])
        self.assertIn(f"(Twilight Princess): {ordinary + check.align32(self.sizes['padsw'] + 1504)} bytes", output)

    def test_gesture_player_over_its_cap_fails(self):
        self.gestures["padaw"] = check.GESTURE_CAP + 32
        result, output = self.run_check()
        self.assertEqual(result, 1, output)
        self.assertIn("its gesture player", output)

    def test_netplay_blob_of_another_version_fails(self):
        # The loader refuses it at the launch: netplay was off in a build
        # whose assembly still wrote the version before (Dolphin, 22 Dec).
        layout = (REPO / "runtime/wiinet/wnet_layout.h").read_text(encoding="utf-8")
        version = int(re.search(r"#define RT_WNET_VERSION (\d+)", layout).group(1))
        with tempfile.TemporaryDirectory() as folder:
            blob = Path(folder) / "wnet.bin"
            for mark, built, fits in ((b"RWNT", version, True), (b"RWNT", version - 1, False), (b"RWNX", version, False)):
                blob.write_bytes(mark + built.to_bytes(4, "big") + bytes(24))
                if fits:
                    check.check_wnet_header(str(blob))
                else:
                    with self.assertRaises(SystemExit):
                        check.check_wnet_header(str(blob))

    def test_recording_build_has_its_allowance(self):
        # The heaviest launch just past TOTAL_CAP: the ordinary build fails,
        # the recording build (development only) passes within its allowance.
        # (The screenshot blob at its own cap, the rest on the RVZ runtime,
        # each blob still within its cap.)
        self.sizes["shot"] = check.CAPS["shot"]
        ordinary = sum(check.align32(self.sizes[name]) for name in check.TOTAL_PARTS)
        ordinary += check.align32(self.sizes["wlog"]) + 256
        self.sizes["rt_rvz"] += check.TOTAL_CAP - ordinary + 64
        self.assertLessEqual(self.sizes["rt_rvz"], check.CAPS["rt_rvz"])
        result, output = self.run_check()
        self.assertEqual(result, 1, output)
        self.assertIn("MEM1 together", output)
        result, output = self.run_check(record=True)
        self.assertEqual(result, 0, output)
        self.assertIn("the recording build's", output)


class PadTableTests(unittest.TestCase):
    """blob_bytes on a made-up pad build: its segments' table read and checked."""

    SIZE = 4096

    def blob_bytes(self, spans, version=1, entries=()):
        build = bytearray(self.SIZE)
        build[0:4] = check.PAD_MAGIC.to_bytes(4, "big")
        build[8:12] = self.SIZE.to_bytes(4, "big")
        table = bytearray()
        for word in (check.SEG_MAGIC, version, len(spans), len(entries)):
            table += word.to_bytes(4, "big")
        for start, end in spans:
            table += start.to_bytes(4, "big") + end.to_bytes(4, "big")
        for entry in entries:
            table += entry.to_bytes(4, "big")
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "pad.bin"
            path.write_bytes(bytes(build + table))
            return check.blob_bytes(str(path))

    def test_gesture_player_counted_apart(self):
        spans = [(2976, 3104), (3104, 3200), (3200, 3296), (3296, 3488), (3488, self.SIZE)]
        self.assertEqual(self.blob_bytes(spans), (3488, self.SIZE - 3488))
        self.assertEqual(self.blob_bytes(spans, entries=(0x40000100,)), (3488, self.SIZE - 3488))
        # A build without segments: every span empty at its end (the size a
        # whole number of 32-byte blocks).
        self.assertEqual(self.blob_bytes([(self.SIZE, self.SIZE)] * 5), (self.SIZE, 0))

    def test_damaged_table_refused(self):
        # A gesture span past the build, which would take bytes off it
        # (CodeRabbit CLI); spans out of order; a last span short of the end.
        for spans in ([(2976, 3104), (3104, 3200), (3200, 3296), (3296, 3488), (self.SIZE, self.SIZE + 2048)],
                      [(2976, 3104), (2880, 3200), (3200, 3296), (3296, 3488), (3488, self.SIZE)],
                      [(2976, 3104), (3104, 3200), (3200, 3296), (3296, 3488), (3488, 4000)]):
            with self.assertRaises(SystemExit):
                self.blob_bytes(spans)
        # What the loader refuses too (GitHub CodeRabbit on fork #30): a span
        # not 32-byte aligned, another version, a sixth segment, an entry
        # past the build or with no segment.
        good = [(2976, 3104), (3104, 3200), (3200, 3296), (3296, 3488), (3488, self.SIZE)]
        for spans, kw in (([(2976, 3104), (3104, 3200), (3200, 3296), (3296, 3500), (3500, self.SIZE)], {}),
                          (good, {"version": 2}),
                          (good + [(self.SIZE, self.SIZE)], {}),
                          (good, {"entries": (0x40000000 | self.SIZE,)}),
                          (good, {"entries": (0x50000100,)})):
            with self.assertRaises(SystemExit):
                self.blob_bytes(spans, **kw)


if __name__ == "__main__":
    unittest.main()
