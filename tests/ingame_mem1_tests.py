# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the build's memory totals without creating runtime blob files."""
import contextlib
import importlib.util
import io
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
        self.args = ["check_ingame_mem1.py", str(REPO / "include/riftwii/padplace.hpp")]
        self.args.extend(f"{name}={name}" for name in self.sizes)

    def run_check(self):
        output = io.StringIO()
        # Each blob's size as the check reads it (a pad build's from its header).
        with mock.patch.object(check, "blob_bytes", side_effect=self.sizes.__getitem__):
            with contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
                result = check.main(self.args)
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


if __name__ == "__main__":
    unittest.main()
