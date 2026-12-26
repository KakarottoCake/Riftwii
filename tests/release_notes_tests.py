# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run with python3 tests/release_notes_tests.py from any directory."""
import importlib.util
import os
from pathlib import Path
import tempfile
import unittest
from unittest import mock


REPO = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("release_notes", REPO / "tools/release_notes.py")
notes = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(notes)


class CommentTests(unittest.TestCase):
    def test_closed_comments_are_dropped(self):
        self.assertEqual(notes.without_comments("<!--\nabout\n-->\nhello\n<!-- b -->bye"), "hello\nbye")

    def test_unclosed_comment_is_refused(self):
        # 2611-162's Discord message went out with its comment in it.
        with self.assertRaises(SystemExit):
            notes.without_comments("<!--\nabout\n\nhello")

    def test_comment_running_into_the_next_is_refused(self):
        with self.assertRaises(SystemExit):
            notes.without_comments("<!-- a\nhello\n<!-- b -->\nbye")

    def test_stray_end_is_refused(self):
        with self.assertRaises(SystemExit):
            notes.without_comments("hello -->")


class AttachmentTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="riftwii-release-notes-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name) / "tree"
        self.pictures = self.root / "docs/screenshots"
        self.pictures.mkdir(parents=True)
        (self.pictures / "a.png").write_bytes(b"picture")
        self.outside = Path(temporary.name) / "outside"
        self.outside.mkdir()
        (self.outside / "a.png").write_bytes(b"other")
        for patch in (mock.patch.object(notes, "ROOT", self.root),
                      mock.patch.object(notes, "tracked", lambda path: True)):
            patch.start()
            self.addCleanup(patch.stop)

    def link(self, path, target):
        try:
            os.symlink(target, path, target_is_directory=target.is_dir())
        except OSError as error:  # Windows without the right to make links
            self.skipTest(str(error))

    def test_a_picture_is_taken(self):
        notes.check_attachment("docs/screenshots/a.png")

    def test_a_linked_picture_is_refused(self):
        self.link(self.pictures / "b.png", self.outside / "a.png")
        with self.assertRaisesRegex(SystemExit, "is a link"):
            notes.check_attachment("docs/screenshots/b.png")

    def test_a_linked_folder_is_refused(self):
        (self.pictures / "a.png").unlink()
        self.pictures.rmdir()
        self.link(self.pictures, self.outside)
        with self.assertRaisesRegex(SystemExit, "is a link"):
            notes.check_attachment("docs/screenshots/a.png")

    def test_a_picture_that_is_not_committed_is_refused(self):
        with mock.patch.object(notes, "tracked", lambda path: False):
            with self.assertRaisesRegex(SystemExit, "not committed"):
                notes.check_attachment("docs/screenshots/a.png")


if __name__ == "__main__":
    unittest.main()
