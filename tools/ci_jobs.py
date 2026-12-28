#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Which of CI's slow jobs a pull request needs.

The first job in .github/workflows/ci.yml runs it. By hand:

    python3 tools/ci_jobs.py --base origin/main

A job is only left out when every changed file is listed below as one that
can't change its result. A file this script doesn't know runs everything, so
a new folder is never skipped by accident. Pushes to main always run
everything, so a wrong entry here shows there.
"""

import argparse
import os
import re
import subprocess
import sys

# No build and no C++ test reads these. The quick jobs check the scripts.
# This script isn't listed: a change to it must not decide what checks it.
NO_BUILD = re.compile(r"""
    ^docs/ | \.md$ | ^release/
  | ^\.github/(?!workflows/ci\.yml$)
  | ^\.(gitignore|coderabbit\.yaml)$
  | ^tests/\w+_tests\.py$
  | ^tools/dolphin/
  | ^tools/(app_list|attribution_audit|ci_rules|gc_trace|issue_triage|mod_list
            |release_notes|save_gamebanana|save_list|test_save_list)\.py$
""", re.VERBOSE)

# The host tests need these, the Wii build doesn't. Its job also builds
# tests/vsd_tests.cpp and what that needs, to check the virtual SD blob it has
# just made, and compares the channel's far copy with dolfar.bin.
HOST_ONLY = re.compile(r"^tests/(?!(vsd_tests\.cpp|vsd_legacy\.c|vsdcard\.hpp|fixtures/dolfar\.bin)$)")

# Both builds read CMakeLists.txt (the Wii build takes the version from it).
# Only its list of the scripts' own tests matters to neither: the "Script
# tests" job runs those.
CMAKE_LISTS = "CMakeLists.txt"
SCRIPT_TEST_LIST = re.compile(r"^[+-]\s*foreach\(suite app_list\b[\w ]*\)$")


def only_script_tests(cmake_diff):
    """Whether a diff of CMakeLists.txt changes nothing but that list."""
    changed = [line for line in cmake_diff.splitlines()
               if line.startswith(("+", "-")) and not line.startswith(("+++ ", "--- "))]
    return bool(changed) and all(SCRIPT_TEST_LIST.search(line) for line in changed)


def needed_jobs(paths, cmake_diff=""):
    """Whether the host tests and the Wii build have to run."""
    if not paths:  # nothing to go by
        return {"host": True, "wii": True}
    rest = [path for path in paths if not NO_BUILD.search(path)
            and not (path == CMAKE_LISTS and only_script_tests(cmake_diff))]
    wii = [path for path in rest if not HOST_ONLY.search(path)]
    return {"host": bool(rest), "wii": bool(wii)}


def git(*arguments):
    return subprocess.run(["git", *arguments], check=True, capture_output=True,
                          encoding="utf-8", errors="replace").stdout


def main():
    parser = argparse.ArgumentParser(description="Pick the CI jobs a change needs.")
    parser.add_argument("--base", help="the branch the change goes to; without it, everything runs")
    arguments = parser.parse_args()

    paths, cmake_diff = [], ""
    if arguments.base:
        change = f"{arguments.base}...HEAD"
        # A moved file counts at both places. -z keeps unusual names whole.
        paths = [path for path in git("diff", "--name-only", "--no-renames", "-z", change).split("\0") if path]
        cmake_diff = git("diff", "--unified=0", change, "--", CMAKE_LISTS)
    jobs = needed_jobs(paths, cmake_diff)

    lines = [f"{name}={'true' if needed else 'false'}" for name, needed in jobs.items()]
    print("\n".join(lines))
    if os.environ.get("GITHUB_OUTPUT"):
        with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as file:
            file.write("\n".join(lines) + "\n")
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as file:
            for name, label in (("host", "Host tests"), ("wii", "Wii build")):
                file.write(f"- {label}: {'runs' if jobs[name] else 'left out, nothing it uses changed'}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
