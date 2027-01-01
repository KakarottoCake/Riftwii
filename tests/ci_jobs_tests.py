#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""tools/ci_jobs.py: a slow job is only left out when nothing it uses changed."""

import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import ci_jobs  # noqa: E402

NEW_TEST = "-        foreach(suite app_list)\n+        foreach(suite app_list ci_jobs)\n"


class NeededJobsTests(unittest.TestCase):
    def check(self, paths, host, wii, cmake_diff=""):
        self.assertEqual(ci_jobs.needed_jobs(paths, cmake_diff), {"host": host, "wii": wii}, paths)

    def test_code_for_the_wii_runs_everything(self):
        for path in ("wii/main.cpp", "src/net/http.cpp", "include/riftwii/http.hpp", "runtime/rtfs.c",
                     "plugins/pads/pads.c", "channel/loader/main.c", "Makefile.wii", "vendor-zstd/zstd.c",
                     "wii/lang/fr.po", "tools/lang_source.py", "tools/pack_dol.py", "LICENSE", "hbc/meta.xml",
                     "wii/menu/credits.txt", ".github/workflows/ci.yml", "tools/ci_jobs.py",
                     "tools/size_report.py", "tools/check_mem1_line.py", "tools/check_sd_buffer.py",
                     "Makefile.sdbuffer"):
            self.check([path, "docs/MAP.md"], True, True)

    def test_unknown_files_run_everything(self):
        self.check(["brand-new-folder/file.xyz"], True, True)
        self.check([], True, True)

    def test_words_and_scripts_need_no_build(self):
        self.check(["docs/GUIDE.md", "README.md", "release/notes.md"], False, False)
        self.check([".github/workflows/triage.yml", "tools/issue_triage.py", "tests/issue_triage_tests.py"],
                   False, False)
        self.check(["tools/dolphin/waitfor.py"], False, False)

    def test_host_tests_only(self):
        self.check(["tests/patch_tests.cpp", "tests/fixtures/a.bin"], True, False)
        # The Wii job uses these.
        for path in ("tests/vsd_tests.cpp", "tests/vsd_legacy.c", "tests/vsdcard.hpp", "tests/fixtures/dolfar.bin"):
            self.check([path], True, True)

    def test_the_virtual_sd_test_uses_no_other_test_header(self):
        waiting, seen = ["vsd_tests.cpp", "vsd_legacy.c"], set()
        while waiting:
            name = waiting.pop()
            path = ROOT / "tests" / name
            if name in seen or not path.exists():
                continue
            seen.add(name)
            self.assertTrue(ci_jobs.needed_jobs([f"tests/{name}"])["wii"], name)
            waiting += re.findall(r'#include "([^"]+)"', path.read_text(encoding="utf-8"))

    def test_cmake_lists(self):
        self.check(["CMakeLists.txt", "tests/a_tests.py"], False, False, NEW_TEST)
        self.check(["CMakeLists.txt", "tests/a_tests.cpp"], True, False, NEW_TEST)
        self.check(["CMakeLists.txt"], True, True, NEW_TEST + "+    foreach(suite gclan meet)\n")
        self.check(["CMakeLists.txt"], True, True, '-set(RIFTWII_BASE_TAG "a")\n+set(RIFTWII_BASE_TAG "b")\n')
        self.check(["CMakeLists.txt"], True, True, "+project(Riftwii VERSION 2701 LANGUAGES C CXX)\n")
        self.check(["CMakeLists.txt"], True, True)  # its changes are unknown

    def test_the_list_of_script_tests_is_found(self):
        lines = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8").splitlines()
        found = [line for line in lines if ci_jobs.only_script_tests("+" + line)]
        self.assertEqual(len(found), 1)
        # The slow jobs don't run for a change to it, so a name without its
        # script has to fail here.
        for suite in found[0].strip().removeprefix("foreach(suite ").removesuffix(")").split():
            self.assertTrue((ROOT / f"tests/{suite}_tests.py").is_file(), suite)

    def test_the_slow_jobs_name_no_script_that_is_left_out(self):
        text = (ROOT / ".github/workflows/ci.yml").read_text(encoding="utf-8")
        jobs = {name: body for name, body in re.findall(r"(?ms)^  ([\w-]+):\n(.*?)(?=^  [\w-]+:\n|\Z)",
                                                        text.split("\njobs:\n")[1])}
        for job, needs in (("host-tests", "host"), ("host-sanitizers", "host"), ("wii-build", "wii")):
            for path in re.findall(r"\b(?:tools|tests)/[\w./-]+\.\w+", re.sub(r"(?m)^\s*#.*$", "", jobs[job])):
                self.assertTrue(ci_jobs.needed_jobs([path])[needs], f"{job} uses {path}")
        self.assertIn("tools/size_report.py", jobs["wii-build"])

    def test_scripts_only_ctest_runs(self):
        # CMakeLists.txt puts these names together, so no search finds them.
        scripts = [f"tools/{path.name}" for path in (ROOT / "tools").glob("*_test.py")]
        self.assertTrue(scripts)
        for path in scripts + ["tools/shrink_theme_pictures.py", "tests/fs_differential.cmake"]:
            self.assertTrue(ci_jobs.needed_jobs([path])["host"], path)

    def test_the_wii_build_names_nothing_that_is_left_out(self):
        for makefile in ROOT.glob("Makefile*"):
            text = re.sub(r"(?m)^\s*#.*$", "", makefile.read_text(encoding="utf-8"))
            for path in re.findall(r"\b(?:tools|tests|docs|release)/[\w./-]+\.\w+", text):
                self.assertTrue(ci_jobs.needed_jobs([path])["wii"], f"{makefile.name} uses {path}")

    def test_the_host_build_names_nothing_that_is_left_out(self):
        text = re.sub(r"(?m)#.*$", "", (ROOT / "CMakeLists.txt").read_text(encoding="utf-8"))
        for path in re.findall(r"\b(?:tools|tests|docs|release)/[\w./-]+\.(?:c|cpp|h|hpp|S)\b", text):
            self.assertTrue(ci_jobs.needed_jobs([path])["host"], path)


class GitTests(unittest.TestCase):
    def test_a_real_change(self):
        with tempfile.TemporaryDirectory() as folder:
            def git(*arguments):
                subprocess.run(["git", "-C", folder, "-c", "user.name=t", "-c", "user.email=t@localhost",
                                "-c", "commit.gpgsign=false", *arguments], check=True, capture_output=True)

            def picked():
                result = subprocess.run([sys.executable, str(ROOT / "tools/ci_jobs.py"), "--base", "base"],
                                        cwd=folder, check=True, capture_output=True, encoding="utf-8",
                                        env={"PATH": os.environ["PATH"]})
                return result.stdout.split()

            git("init", "-q")
            (Path(folder) / "wii").mkdir()
            (Path(folder) / "docs").mkdir()
            (Path(folder) / "wii/a.cpp").write_text("int a;\n" * 9)
            git("add", "."), git("commit", "-qm", "one"), git("branch", "base")
            (Path(folder) / "docs/über.md").write_text("words\n")
            git("add", "."), git("commit", "-qm", "two")
            self.assertEqual(picked(), ["host=false", "wii=false"])
            # Code moved to docs/ is code taken away.
            git("mv", "wii/a.cpp", "docs/a.md"), git("commit", "-qm", "three")
            self.assertEqual(picked(), ["host=true", "wii=true"])


if __name__ == "__main__":
    unittest.main()
