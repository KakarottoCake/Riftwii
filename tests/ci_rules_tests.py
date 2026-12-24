# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run with python3 tests/ci_rules_tests.py from any directory."""
import importlib.util
from pathlib import Path
import unittest


REPO = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("ci_rules", REPO / "tools/ci_rules.py")
rules = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(rules)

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
