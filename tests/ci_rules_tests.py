# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run with python3 tests/ci_rules_tests.py from any directory. Checks that
workflow steps are pinned, and which added lines tools/ci_rules.py looks at, in
a small repository made here."""
import contextlib
import importlib.util
import io
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("ci_rules", REPO / "tools/ci_rules.py")
rules = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(rules)

# Made up, and put together here so that this file passes the check itself.
TOKEN = "gh" + "p_" + "A" * 36


@unittest.skipUnless(shutil.which("git"), "needs git")
class AddedLineTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="riftwii-ci-rules-")
        self.addCleanup(temporary.cleanup)
        self.addCleanup(os.chdir, os.getcwd())
        os.chdir(temporary.name)
        # The developer's own git settings stay out of it, and so does a
        # repository this test might be run from inside of.
        env = {key: value for key, value in os.environ.items() if not key.startswith("GIT_")}
        env.update(GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1")
        patch = mock.patch.dict(os.environ, env, clear=True)
        patch.start()
        self.addCleanup(patch.stop)
        rules.failed = False
        self.git("init", "-q")
        self.write("old.txt", "".join(f"line {number}\n" for number in range(40)))
        self.commit()

    def git(self, *args):
        subprocess.run(["git", "-c", "user.name=test", "-c", "user.email=test@localhost",
                        "-c", "core.autocrlf=false", *args], check=True, capture_output=True)

    def write(self, name, text):
        Path(name).write_bytes(text.encode("utf-8"))

    def commit(self):
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "test")

    def check(self):
        """What the check prints for the last commit."""
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            rules.check_secrets("HEAD~1...HEAD")
        self.assertNotIn(TOKEN, output.getvalue())
        return output.getvalue()

    def test_a_plain_file(self):
        self.write("new.txt", f"one\n{TOKEN}\n")
        self.commit()
        self.assertIn("file=new.txt,line=2::", self.check())

    def test_a_clean_change(self):
        self.write("new.txt", "one\n++ two\n")
        self.commit()
        self.assertEqual(self.check(), "")
        self.assertFalse(rules.failed)

    def test_a_renamed_file(self):
        text = Path("old.txt").read_text(encoding="utf-8")
        Path("old.txt").unlink()
        self.write("new.txt", text + TOKEN + "\n")
        self.commit()
        self.assertIn("file=new.txt,line=41::", self.check())

    def test_names_with_other_letters_and_spaces(self):
        self.write("caf\u00e9.txt", TOKEN + "\n")
        self.write("two words.txt", TOKEN + "\n")
        self.commit()
        output = self.check()
        self.assertIn("file=caf\u00e9.txt,line=1::", output)
        self.assertIn("file=two words.txt,line=1::", output)

    def test_lines_after_one_that_looks_like_a_header(self):
        self.write("new.txt", f"++ b/other.txt\n{TOKEN}\n")
        self.commit()
        self.assertIn("file=new.txt,line=2::", self.check())

    def test_text_after_a_carriage_return(self):
        self.write("new.txt", f"one\r{TOKEN}\n")
        self.commit()
        self.assertIn("file=new.txt,line=1::", self.check())

    @unittest.skipIf(os.name == "nt", "Windows has no such file names")
    def test_a_name_git_can_only_quote_is_reported(self):
        self.write("a\tb.txt", "one\n")
        self.commit()
        self.assertIn("Rename the file", self.check())
        self.assertTrue(rules.failed)


class PatternTests(unittest.TestCase):
    def found(self, text):
        return any(pattern.search(text) for _, pattern in rules.SECRET_PATTERNS)

    def test_webhook_addresses(self):
        for version in ("", "v10/"):
            self.assertTrue(self.found("https://discord.com/api/" + version + "webhooks/1/a"))
        self.assertFalse(self.found("https://discord.com/api/v10/channels/1"))


COMMIT = "0123456789abcdef0123456789abcdef01234567"


class WorkflowPinTests(unittest.TestCase):
    def lines(self, text):
        return [number for number, _ in rules.unpinned_workflow_steps(text)]

    def test_exact_versions_pass(self):
        self.assertEqual(self.lines(
            f"steps:\n  - uses: actions/checkout@{COMMIT}  # v5.1.0\n"
            "  - uses: ./.github/actions/local\n"
            f"  - uses: docker://image@sha256:{'a' * 64}\n"
            "  # - uses: actions/checkout@v5\n"
            "  - run: python3 -m pip install --user --require-hashes -r list.txt\n"), [])

    def test_names_that_can_move_are_found(self):
        self.assertEqual(self.lines(
            "steps:\n  - uses: actions/checkout@v5\n"
            f"  - name: Step\n    uses: actions/checkout@{COMMIT[:12]}\n"
            "  - uses: actions/checkout@main  # " + COMMIT + "\n"
            "  - run: pip install ninja\n"), [2, 4, 5, 6])

    def test_the_repository_passes(self):
        for path in sorted((REPO / ".github/workflows").glob("*.y*ml")):
            with self.subTest(path.name):
                self.assertEqual(rules.unpinned_workflow_steps(path.read_text(encoding="utf-8")), [])


if __name__ == "__main__":
    unittest.main()
