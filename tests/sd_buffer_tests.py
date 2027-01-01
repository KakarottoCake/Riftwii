# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""tools/check_sd_buffer.py: it refuses a build whose SD start-up buffer could cross a 4 KiB line."""
import contextlib
import io
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
import check_sd_buffer as check  # noqa: E402

STT_OBJECT = 1


def small_elf(symbols):
    """A 32-bit big-endian ELF with only a symbol table: (name, address, size) each."""
    strings, table = b"\0", bytes(16)
    for name, address, size in symbols:
        table += struct.pack(">IIIBBH", len(strings), address, size, STT_OBJECT, 0, 1)
        strings += name.encode() + b"\0"
    header_size = 52
    strings_at = header_size + len(table)
    sections_at = strings_at + len(strings)
    header = b"\x7fELF\x01\x02\x01".ljust(16, b"\0")
    header += struct.pack(">HHIIIIIHHHHHH", 2, 20, 1, 0, 0, sections_at, 0, header_size, 0, 0, 40, 3, 0)
    sections = bytes(40)
    sections += struct.pack(">IIIIIIIIII", 0, 2, 0, 0, header_size, len(table), 2, 1, 4, 16)
    sections += struct.pack(">IIIIIIIIII", 0, 3, 0, 0, strings_at, len(strings), 0, 0, 1, 0)
    return header + table + strings + sections


class SdBufferTests(unittest.TestCase):
    def run_check(self, *programs):
        output = io.StringIO()
        with tempfile.TemporaryDirectory() as folder:
            paths = []
            for number, symbols in enumerate(programs):
                path = Path(folder) / ("program%d.elf" % number)
                path.write_bytes(small_elf(symbols))
                paths.append(str(path))
            with mock.patch.object(sys, "argv", ["check_sd_buffer.py"] + paths), \
                    contextlib.redirect_stdout(output), contextlib.redirect_stderr(output):
                result = check.main()
        return result, output.getvalue()

    def test_aligned_buffer_passes(self):
        # The last place before a line and the first after it, too.
        for address in (0x80F9D900, 0x80F9EFC0, 0x80F9F000):
            result, output = self.run_check([("other", 0x80F00000, 4), ("__sd0_functions", address, 64)])
            self.assertEqual(result, 0, output)
            self.assertIn("0x%08x" % address, output)

    def test_buffer_across_a_line_fails(self):
        # Where build 2612-1772 had it: black on a real Wii at the SD card's start.
        result, output = self.run_check([("__sd0_functions", 0x80F9EFE0, 64)])
        self.assertEqual(result, 1)
        self.assertIn("across the 4 KiB line at 0x80f9f000", output)

    def test_unaligned_buffer_fails_even_when_it_is_clear(self):
        result, output = self.run_check([("__sd0_functions", 0x80F9D920, 64)])
        self.assertEqual(result, 1)
        self.assertIn("only by luck", output)

    def test_missing_doubled_or_resized_buffer_fails(self):
        for symbols, words in (([("other", 0x80F00000, 64)], "has no __sd0_functions"),
                               ([("__sd0_functions", 0x80F00000, 64), ("__sd0_functions", 0x80F01000, 64)],
                                "2 copies"),
                               ([("__sd0_functions", 0x80F00000, 128)], "of 128 bytes")):
            result, output = self.run_check(symbols)
            self.assertEqual(result, 1)
            self.assertIn(words, output)

    def test_one_bad_program_among_good_ones_fails(self):
        good, bad = [("__sd0_functions", 0x80F00000, 64)], [("__sd0_functions", 0x80F00FE0, 64)]
        result, output = self.run_check(good, bad, good)
        self.assertEqual(result, 1)
        self.assertIn("program1.elf has", output)
        self.assertEqual(output.count("clear of every"), 2)


if __name__ == "__main__":
    unittest.main()
