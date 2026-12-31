#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests how tools/issue_triage.py sorts issues and pull requests. Most titles
are real ones."""

import contextlib
import io
import json
import os
import re
import sys
import tempfile
import time
import unittest
import urllib.error
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import issue_triage  # noqa: E402

FORM = """### Game

Some Game

### Controllers act as

Classic Controller

### Played on

Wii U (Wii mode)

### How it went

{}

### boot.log

_No response_
"""


# As GitHub writes the answers to .github/ISSUE_TEMPLATE/bug-report.yml.
BUG_FORM = """### What happens

The game freezes on the logo.

### Game

Super Mario Sunshine

### Kind of game

GameCube game

### Where the game is

USB drive

### Played on

Wii

### RiftWii version

2612-1570

### Problem report link

_No response_

### Mods and cheats that were on

_No response_

### Controller

_No response_"""


def make_issue(title, body="", association="NONE", labels=(), number=7):
    return {
        "number": number,
        "title": title,
        "body": body,
        "author_association": association,
        "user": {"login": "player", "type": "User"},
        "labels": [{"name": name} for name in labels],
    }


class FakeGitHub:
    def __init__(self, current=None):
        self.current = current
        self.calls = []

    def issue(self, number):
        return self.current

    def changed_files(self, number):
        return ["docs/GUIDE.md"]

    def add_labels(self, number, names):
        self.calls.append(("add", number, names))

    def remove_label(self, number, name):
        self.calls.append(("remove", number, name))

    def comment(self, number, text):
        self.calls.append(("comment", number, text))


class TriageTests(unittest.TestCase):
    def check(self, issue, labels, ask):
        self.assertEqual(issue_triage.triage(issue), (labels, ask))

    def test_bug_without_a_report_is_asked_for_one(self):
        self.check(make_issue("Burnout 2 [GC] doesn't detect controllers", "Only this game."),
                   ["bug", "gamecube", "controllers", "needs report"], True)
        self.check(make_issue("RiftWii fails to launch on Wii U (vWii)"),
                   ["bug", "wii u", "needs report"], True)
        self.check(make_issue("Does not work"), ["bug", "needs report"], True)

    def test_bug_with_a_report_is_only_labelled(self):
        for report in ("https://dpaste.com/2QPUR42TY", "https:/dpaste.com/5XN7BAYPT",
                       "https://paste.rs/iOP5E", "https://mclo.gs/abc123",
                       "[boot.log](https://github.com/user-attachments/files/123/boot.log)",
                       "RiftWii 2611-270 crashed: DSI\nPC 80061A8C  LR 80061A8C",
                       "GameCube game GM4E01 crashed: DSI",
                       "The game crashed: RSBE01 (disc 0, version 1), under RiftWii 2612-629",
                       "What: bad data address (DSI) (exception 2) at 80061A8C"):
            self.check(make_issue("Blue screen", "It crashes. " + report), ["bug"], False)

    def test_report_in_the_text_settles_a_vague_title(self):
        self.check(make_issue("Def Jam", "https://dpaste.com/2QPUR42TY"), ["bug"], False)

    def test_looks_need_no_report(self):
        self.check(make_issue('Some text isn"t translated'), ["bug"], False)
        self.check(make_issue("[Minor bug][UI] Start button will react to Favorite button"), ["bug"], False)

    def test_a_button_that_fails_needs_a_report(self):
        for title in ("Crash after pressing the Start button", "Home button doesn't work",
                      "Game freezes when I press the Z button"):
            self.check(make_issue(title), ["bug", "needs report"], True)

    def test_a_bug_that_mentions_feature_words(self):
        for title in ("Error: request timed out", "Black screen with the option for 16:9 on",
                      "Game crashes after adding a game"):
            self.check(make_issue(title), ["bug", "needs report"], True)

    def test_other_files_are_no_report(self):
        for name in ("MyMod.zip", "gameconfig.txt"):
            body = f"[{name}](https://github.com/user-attachments/files/123/{name})"
            self.check(make_issue("Black screen", body), ["bug", "needs report"], True)

    def test_an_answered_issue_is_not_asked(self):
        issue = make_issue("Black screen")
        issue["comments"] = 1
        self.check(issue, ["bug"], False)

    def test_capitals_are_not_a_game_id(self):
        self.assertNotIn("gamecube", issue_triage.triage(make_issue("CANNOT DELETE SAVES"))[0])
        self.assertIn("gamecube", issue_triage.triage(make_issue("GWYE41 crashes"))[0])

    def test_requests_and_questions(self):
        self.check(make_issue("Feature Request: GameCube Clock Speed Selector", "Games crash without it."),
                   ["enhancement", "gamecube"], False)
        self.check(make_issue("Add Russian language to the launcher"), ["enhancement"], False)
        self.check(make_issue("[Question] is there a recommended rvz compression level?"), ["question"], False)

    def test_bug_form(self):
        # The form itself adds "bug".
        self.check(make_issue("Sunshine freezes", BUG_FORM, labels=["bug"]), ["gamecube", "needs report"], True)
        self.check(make_issue("Sunshine freezes", BUG_FORM.replace("_No response_", "https://dpaste.com/2QPUR42TY", 1),
                              labels=["bug"]), ["gamecube"], False)
        other = BUG_FORM.replace("GameCube game", "Wii game").replace("Played on\n\nWii", "Played on\n\nWii U (Wii mode)")
        self.check(make_issue("It freezes", other, labels=["bug"]), ["wii u", "needs report"], True)
        pasted = ("It froze.\n\n### Kind of game\n\n### Kind of game\n\nGameCube game\n\n### Played on\n\nWii U (Wii mode)\n\n"
                  "### Controllers act as\n\nClassic Controller\n\n### How it went\n\nWorks")
        other = BUG_FORM.replace("GameCube game", "Wii game").replace("The game freezes on the logo.", pasted)
        self.check(make_issue("It freezes", other, labels=["bug"]), ["needs report"], True)

    def test_a_bug_form_pasted_into_the_controller_form(self):
        body = ("### Game\n\nWii Sports\n\n### RiftWii version\n\n2612-1\n\n"
                "### Controllers act as\n\nClassic Controller\n\n### Played on\n\nWii U (Wii mode)\n\n"
                "### How it went\n\nWorks\n\n### What you did and what happened\n\n" + BUG_FORM)
        self.check(make_issue("Controller override: Wii Sports", body), ["controllers", "wii u"], False)

    def test_the_forms_have_what_the_rules_read(self):
        folder = ROOT / ".github/ISSUE_TEMPLATE"
        bug = (folder / "bug-report.yml").read_text(encoding="utf-8")
        controllers = (folder / "controller-override-game.yml").read_text(encoding="utf-8")
        for text, words in ((bug, ("label: Kind of game", "- GameCube game", "label: Played on", "- Wii U (Wii mode)",
                                   "label: RiftWii version", 'labels: ["bug"]')),
                            (controllers, ("label: Controllers act as", "label: How it went", "- Works", "label: Played on",
                                           "- Wii U (Wii mode)"))):
            for line in words:
                self.assertIn(line + "\n", text)
        self.assertEqual(re.search(r"(?m)^      label: (.+)$", bug).group(1), "What happens")
        # GitHub leaves out a label that doesn't exist.
        for form in folder.glob("*.yml"):
            for name in re.findall(r'(?m)^labels: \["(.+)"\]$', form.read_text(encoding="utf-8")):
                self.assertIn(name, issue_triage.TYPE_LABELS)

    def test_a_failing_feature_is_a_bug(self):
        self.check(make_issue("Support for GameCube controllers does not work"),
                   ["bug", "controllers", "needs report"], True)

    def test_question_or_bug_is_left_to_a_person(self):
        for title in ("Does the game crash on boot?", "It is not a bug, does it crash?",
                      "Doesn't crash anymore, how to add games?"):
            self.check(make_issue(title), [], False)

    def test_unsure_adds_nothing(self):
        self.check(make_issue("Settings: sections on the left, options on the right"), [], False)
        self.check(make_issue("", ""), [], False)
        issue = make_issue("Hello")
        issue["body"] = None
        self.check(issue, [], False)

    def test_controller_form(self):
        title = "Controller override: <Some Game>"
        self.check(make_issue(title, FORM.format("Works")), ["controllers", "wii u"], False)
        self.check(make_issue(title, FORM.format("Doesn't work (can't get past the start)").replace("\n", "\r\n")),
                   ["bug", "controllers", "wii u"], False)

    def test_wii_u_controllers_are_not_a_wii_u(self):
        labels, _ = issue_triage.triage(make_issue("Wii U Pro Controller not working in Brawl"))
        self.assertNotIn("wii u", labels)

    def test_maintainers_are_not_asked(self):
        for association in issue_triage.MAINTAINER_ASSOCIATIONS:
            self.check(make_issue("Sunshine's Reset goes black", association=association), ["bug"], False)

    def test_labels_already_there_stay(self):
        self.check(make_issue("The game crashes", labels=["enhancement"]), [], False)

    def test_every_label_can_be_created(self):
        for name in issue_triage.TYPE_LABELS + (issue_triage.NEEDS_REPORT,):
            self.assertIn(name, issue_triage.LABELS)
        for name, (colour, description) in issue_triage.LABELS.items():
            self.assertRegex(colour, r"^[0-9a-f]{6}$", name)
            self.assertLessEqual(len(description), 100, name)  # GitHub's limit


    def test_a_huge_text_is_quick(self):
        # GitHub's longest text. A pattern that backtracks would take minutes.
        for filler in ("\n", "# ", "### How it went\n", "github.com/user-attachments/files/", "a/"):
            text = (filler * 65536)[:65535] + "x"
            started = time.monotonic()
            issue_triage.triage(make_issue("Hello", text))
            self.assertLess(time.monotonic() - started, 5, repr(filler))


class PullRequestTests(unittest.TestCase):
    def check(self, title, paths, labels, present=()):
        self.assertEqual(issue_triage.pull_request_labels(make_issue(title, labels=present), paths), labels)

    def test_kind_from_a_plain_title(self):
        self.check("The menu no longer runs out of memory", ["wii/core/memory.cpp"], ["bug"])
        self.check("Add a NoSSL online server choice", ["wii/online/online.cpp"], ["enhancement", "network"])
        self.check("Problem reports: three paste sites", ["wii/online/reportsend.cpp"], ["network"])
        self.check("SMB signing (part 2, fixes #715)", ["src/net/smb.cpp"], ["network"])
        self.check("Runs end when done, not after a fixed time", ["wii/main.cpp"], ["menu"])

    def test_area_from_the_files(self):
        self.check("Billy Hatcher can save", ["src/patching/gcexi.cpp", "tests/gcexi_tests.cpp"], ["gamecube"])
        self.check("Only the star reacts", ["wii/menu/rift_menu.cpp"], ["menu"])
        self.check("SD card games start quicker", ["wii/storage/a.cpp", "include/riftwii/b.hpp"], ["storage"])
        self.check("A stand-in's L and R", ["runtime/rtshape.c", "runtime/rtshape.h"], ["controllers"])
        self.check("Files on time", ["runtime/wiinet/a.c", "wii/hooks/wiinethook.cpp"], ["netplay"])
        self.check("A pack's memory search", ["src/patching/mempatch.cpp", "wii/launch/modplan.cpp"], ["mods"])
        self.check("The lobby fills", ["src/net/netlobby.cpp", "wii/launch/netwire.cpp"], ["netplay"])
        self.check("Pro Controller", ["wii/hooks/wpadhook.cpp", "wii/hooks/wpadsettings.cpp"], ["controllers"])
        self.check("Packets arrive", ["runtime/gc/gc_bbanet.c"], ["gamecube", "netplay"])
        # The adapter's code isn't a GameCube game's.
        self.check("Starts as Home opens", ["wii/controllers/gcadapter.cpp"], ["controllers"])

    def test_starting_games_network_and_channel(self):
        # What #929, #816 and #884 changed.
        self.check("RiftWii can tell which IOS versions it knows",
                   ["CMakeLists.txt", "docs/OWN_IOS.md", "include/riftwii/iosimage.hpp", "src/patching/iosimage.cpp",
                    "wii/launch/autorun.cpp", "wii/launch/iosimages.cpp", "wii/launch/iosimages.hpp"], ["launching"])
        self.check("A phone's USB tethering", ["runtime/phonenet/phonenet.c", "wii/online/online.cpp"], ["network"])
        self.check("The installer tries d2x v11 first", ["channel/installer/cios.cpp", "docs/CHANNEL.md"], ["channel"])
        self.check("The offer to update it", ["wii/launch/channel.cpp"], ["channel"])
        # RiftWii starts homebrew apps with this one.
        self.check("WiiSX starts", ["channel/common/dolboot.c"], ["launching"])
        # A pack's or a room's own files are not counted twice.
        self.check("A pack's folders", ["src/patching/redirect.cpp"], ["mods"])
        self.check("The room list", ["src/net/roomlist.cpp"], ["netplay"])

    def test_no_pull_request_stays_without_a_label(self):
        everywhere = ["runtime/gc/gc_rt.h", "wii/menu/a.cpp", "wii/menu/b.cpp", "wii/storage/b.cpp",
                      "wii/core/c.cpp", "src/net/d.cpp"]
        self.check("Cleanup", everywhere, ["menu"])
        # The title goes first.
        self.check("WAD files are found in Game folders too", everywhere, ["storage"])
        self.check("cIOS reminder: check all four slots", everywhere, ["launching"])
        self.check("Update check at start", everywhere, ["network"])
        self.check("A folder with files is not deleted", ["runtime/rtfat.c"], ["storage"])
        self.check("Room in every build", ["tools/size_report.py", "docs/MEMORY.md"], ["tests and tools"])
        self.check("Build", ["Makefile.wii", "docs/MAP.md"], ["tests and tools"])
        self.check("The tile", ["tools/make_channel_art.py"], ["channel"])
        self.check("Waves", ["tools/make_wave_theme.py"], ["menu"])
        self.check("The RiftWii channel, once more", everywhere, ["channel"])
        # Words that look like another area's.
        self.check("Translation update: French", ["wii/lang/fr.po"], ["menu"])
        self.check("Update pack: leave out unused files", ["tools/make_update_pack.py"], ["tests and tools"])
        # GitHub cut the list of files short.
        self.check("Cleanup", [], ["menu"])
        self.check("Cleanup of the SD card code", [], ["storage"])
        # Only for want of another one.
        self.check("Fix a slip", ["wii/core/c.cpp"], ["bug"])
        self.check("Cleanup", everywhere, [], ["experimental"])

    def test_only_documentation_or_tests(self):
        self.check("Words", ["docs/GUIDE.md", "README.md"], ["documentation"])
        self.check("Faster", ["docs/MAP.md", "tests/rvz_tests.cpp", ".github/workflows/ci.yml"], ["tests and tools"])
        # What #920 changed.
        self.check("CI skips the Wii build and the C++ tests when nothing they use changed",
                   [".github/workflows/ci.yml", "AGENTS.md", "CMakeLists.txt", "docs/MAP.md",
                    "tests/ci_jobs_tests.py", "tools/ci_jobs.py"], ["tests and tools"])
        # The translation table is what players read.
        self.check("Texts", ["tools/lang_source.py", "wii/lang/fr.po"], ["menu"])
        self.check("Nothing changed", [], ["menu"])

    def test_words_that_mean_something_else(self):
        self.check("A model of the Broadband Adapter", [], ["menu"])
        self.check("Finds HOME, for GameCube and USB controllers", [], ["controllers"])

        self.check("Don't show again for the RVZ note", [], ["storage"])

    def test_the_version_alone_is_not_a_test(self):
        self.check("Version", ["CMakeLists.txt", "wii/core/log.cpp"], ["menu"])
        self.check("A test", ["CMakeLists.txt", "tests/rvz_tests.cpp"], ["tests and tools"])

    def test_tools_that_make_what_ships_are_not_test_tools(self):
        build_files = list(ROOT.glob("Makefile*")) + [ROOT / ".github/workflows/release.yml"]
        named = set()
        for file in build_files:
            named.update(re.findall(r"tools/[\w./-]+\.\w+", file.read_text(encoding="utf-8")))
        self.assertIn("tools/pack_dol.py", named)
        for tool in sorted(named):
            self.assertIsNone(issue_triage.TEST_OR_TOOL_FILE.search(tool), tool)

    def test_labels_already_there_stay(self):
        self.check("Fix the menu", ["wii/menu/a.cpp"], [], ["enhancement", "menu"])

    def test_every_area_can_be_created(self):
        for areas in (issue_triage.AREA_FILES, issue_triage.WIDE_AREA_FILES,
                      issue_triage.LAST_RESORT_TITLE, issue_triage.LAST_RESORT_FILES):
            for name in areas:
                self.assertIn(name, issue_triage.LABELS)

    def run_ci_event(self, numbers=(7,), settled=False, unlabelled=(), **changes):
        # As GitHub sends it for a fork: no pull request number in it.
        run = {"event": "pull_request", "head_branch": "a-branch", "pull_requests": [],
               "head_repository": {"owner": {"login": "someone"}}}
        github = FakeGitHub(make_issue("Words"))
        github.open_pull_requests = lambda owner, branch: (
            list(numbers) if (owner, branch) == ("someone", "a-branch") else [])
        github.unlabelled_pull_requests = lambda: list(unlabelled)
        github.labels_were_settled = lambda number: settled
        issue_triage.handle_event("workflow_run", {"action": "requested", "workflow_run": {**run, **changes}}, github)
        return github.calls

    def test_ci_started(self):
        self.assertEqual(self.run_ci_event(), [("add", 7, ["documentation"])])

    def test_ci_started_for_something_else(self):
        self.assertEqual(self.run_ci_event(event="push"), [])
        self.assertEqual(self.run_ci_event(numbers=()), [])
        self.assertEqual(self.run_ci_event(head_repository=None), [])  # the fork is gone

    def test_a_later_push_brings_no_label_back(self):
        self.assertEqual(self.run_ci_event(settled=True), [])

    def test_any_ci_run_labels_what_has_no_label(self):
        # #942 went into another branch than main: its CI was started by hand.
        for event in ("workflow_dispatch", "push"):
            self.assertEqual(self.run_ci_event(event=event, unlabelled=(8, 9)),
                             [("add", 8, ["documentation"]), ("add", 9, ["documentation"])])
        # The run's own pull request is not labelled twice.
        self.assertEqual(self.run_ci_event(unlabelled=(7, 8)),
                         [("add", 7, ["documentation"]), ("add", 8, ["documentation"])])
        # Someone took its labels off.
        self.assertEqual(self.run_ci_event(event="push", settled=True, unlabelled=(8,)), [])

    def test_every_page_of_pull_requests_is_searched(self):
        github = issue_triage.GitHub("owner/repository", "token")
        pages = {"1": [{"number": number, "labels": [{"name": "bug"}]} for number in range(100)],
                 "2": [{"number": 100, "labels": []}, {"number": 101, "labels": [{"name": "menu"}]}]}
        asked = []
        github.request = lambda method, path: asked.append(path) or pages[path.rsplit("page=", 1)[1]]
        self.assertEqual(github.unlabelled_pull_requests(), [100])
        # Closed ones stay as they are.
        self.assertTrue(all("state=open&" in path for path in asked), asked)

    def test_settled_labels(self):
        def settled(*events):
            github = issue_triage.GitHub("owner/repository", "token")
            github.request = lambda method, path: list(events)
            return github.labels_were_settled(7)

        def event(name, login):
            return {"event": name, "actor": login and {"login": login}}

        self.assertFalse(settled())
        self.assertFalse(settled(event("labeled", "maintainer"), event("closed", None)))
        self.assertTrue(settled(event("labeled", "github-actions[bot]")))
        self.assertTrue(settled(event("labeled", "maintainer"), event("unlabeled", "maintainer")))

    def test_the_branch_name_stays_one_value(self):
        github = issue_triage.GitHub("owner/repository", "token")
        asked = []
        github.request = lambda method, path: asked.append(path) or [{"number": 7}]
        self.assertEqual(github.open_pull_requests("someone", "a/b&state=all#c"), [7])
        self.assertTrue(asked[0].endswith("&head=someone%3Aa%2Fb%26state%3Dall%23c"), asked)

    def test_the_workflow_waits_for_ci_by_its_name(self):
        folder = ROOT / ".github/workflows"
        name = re.search(r"(?m)^name: (.+)$", (folder / "ci.yml").read_text(encoding="utf-8")).group(1)
        triage = (folder / "triage.yml").read_text(encoding="utf-8")
        self.assertIn(f"workflows: [{name}]", triage)
        self.assertIn("github.event_name == 'workflow_run' ||", triage)
        # Not only for a pull request's own run: some never get one.
        self.assertNotIn("github.event.workflow_run.event", triage)
        # GitHub blocks this one in public repositories by default.
        self.assertNotRegex(triage, r"(?m)^  pull_request_target:")

    def test_the_workflow_only_takes_code_from_main(self):
        triage = (ROOT / ".github/workflows/triage.yml").read_text(encoding="utf-8")
        self.assertEqual(re.findall(r"(?m)^\s+ref: (.+)$", triage), ["${{ github.event.repository.default_branch }}"])
        self.assertEqual(triage.count("actions/checkout@"), 1)
        for theirs in ("head_sha", "head_branch", "head.sha", "head.ref", "head_ref", "download-artifact"):
            self.assertNotIn(theirs, triage)

    def test_every_page_of_files_is_read(self):
        github = issue_triage.GitHub("owner/repository", "token")
        pages = [[{"filename": "a"}] * 100, [{"filename": "b"}]]
        asked = []

        def request(method, path):
            asked.append(path)
            return pages.pop(0)

        github.request = request
        self.assertEqual(len(github.changed_files(7)), 101)
        self.assertEqual(asked, ["/pulls/7/files?per_page=100&page=1", "/pulls/7/files?per_page=100&page=2"])

    def test_a_list_github_cut_short_is_not_used(self):
        github = issue_triage.GitHub("owner/repository", "token")
        github.request = lambda method, path: [{"filename": "docs/a.md"}] * 100
        self.assertEqual(github.changed_files(7), [])


class CommandTests(unittest.TestCase):
    def run_main(self, arguments, github=None):
        environment = {"GITHUB_REPOSITORY": "owner/repository", "GITHUB_TOKEN": "token"}
        with mock.patch.object(sys, "argv", ["issue_triage.py"] + arguments), \
                mock.patch.object(issue_triage, "GitHub", lambda repository, token: github), \
                mock.patch.dict(os.environ, environment), \
                contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            return issue_triage.main()

    def test_an_older_issue_gets_labels_only(self):
        github = FakeGitHub(make_issue("Blue screen"))
        self.run_main(["--issue", "7"], github)
        self.assertEqual(github.calls, [("add", 7, ["bug"])])

    def test_an_older_pull_request(self):
        github = FakeGitHub(dict(make_issue("Blue screen"), pull_request={}))
        self.run_main(["--issue", "7"], github)
        self.assertEqual(github.calls, [("add", 7, ["documentation"])])

    def test_a_dry_run_refuses_a_pull_request(self):
        with tempfile.TemporaryDirectory() as folder:
            file = Path(folder) / "issue.json"
            file.write_text(json.dumps(dict(make_issue("Blue screen"), pull_request={})), encoding="utf-8")
            with self.assertRaises(SystemExit):
                self.run_main(["--issue-file", str(file)])


class LabelTests(unittest.TestCase):
    def ensure(self, answers):
        """Runs ensure_label against these answers: a status code each."""
        github = issue_triage.GitHub("owner/repository", "token")
        methods = []

        def request(method, path, data=None):
            methods.append(method)
            code = answers.pop(0)
            if code >= 400:
                raise urllib.error.HTTPError(path, code, "", None, None)

        github.request = request
        github.ensure_label("needs report")
        return methods

    def test_label_is_made_once(self):
        self.assertEqual(self.ensure([200]), ["GET"])
        self.assertEqual(self.ensure([404, 201]), ["GET", "POST"])

    def test_another_run_made_the_label_first(self):
        self.assertEqual(self.ensure([404, 422, 200]), ["GET", "POST", "GET"])

    def test_other_errors_are_not_hidden(self):
        for answers in ([403], [404, 403], [404, 422, 404]):
            with self.assertRaises(urllib.error.HTTPError):
                self.ensure(answers)


class EventTests(unittest.TestCase):
    def run_event(self, name, event, current=None):
        github = FakeGitHub(current or event["issue"])
        issue_triage.handle_event(name, event, github)
        return github.calls

    def test_opened(self):
        event = {"action": "opened", "issue": make_issue("Blue screen", "Secret words")}
        calls = self.run_event("issues", event)
        self.assertEqual(calls, [("add", 7, ["bug", "needs report"]),
                                 ("comment", 7, issue_triage.report_request(""))])
        self.assertEqual(self.run_event("issues", {"action": "opened", "issue": make_issue("Hello")}), [])

    def test_the_bug_form_is_not_asked_for_its_answers_again(self):
        issue = make_issue("Sunshine freezes", BUG_FORM, labels=["bug"])
        calls = self.run_event("issues", {"action": "opened", "issue": issue})
        self.assertEqual(calls[0], ("add", 7, ["gamecube", "needs report"]))
        self.assertIn("Send a problem report", calls[1][2])
        self.assertNotIn("- the RiftWii version", calls[1][2])
        self.assertIn("- the RiftWii version", issue_triage.report_request("It froze"))

    def test_a_failed_run_is_finished_by_running_it_again(self):
        labelled = make_issue("Blue screen", labels=["bug", "needs report"])
        # The labels were stored, the comment wasn't: it asks now.
        github = FakeGitHub(labelled)
        event = {"action": "opened", "issue": make_issue("Blue screen")}
        issue_triage.handle_event("issues", event, github)
        self.assertEqual(github.calls, [("comment", 7, issue_triage.report_request(""))])
        # The comment arrived too, only GitHub's answer was lost.
        github = FakeGitHub(dict(labelled, comments=1))
        issue_triage.handle_event("issues", event, github)
        self.assertEqual(github.calls, [])

    def test_a_report_added_right_after_opening_counts(self):
        event = {"action": "opened", "issue": make_issue("Blue screen")}
        current = make_issue("Blue screen", "https://dpaste.com/2QPUR42TY")
        self.assertEqual(self.run_event("issues", event, current), [("add", 7, ["bug"])])

    def test_players_comment_takes_the_label_off(self):
        issue = make_issue("Blue screen", labels=["bug", "needs report"])
        event = {"action": "created", "issue": issue, "comment": {"user": {"login": "player"}}}
        self.assertEqual(self.run_event("issue_comment", event), [("remove", 7, "needs report")])
        event["comment"]["user"]["login"] = "someone-else"
        self.assertEqual(self.run_event("issue_comment", event), [])

    def test_edit_that_adds_the_report_takes_the_label_off(self):
        issue = make_issue("Blue screen", "https://dpaste.com/2QPUR42TY", labels=["needs report"])
        event = {"action": "edited", "issue": issue, "sender": {"login": "player"}}
        self.assertEqual(self.run_event("issues", event), [("remove", 7, "needs report")])
        issue["body"] = "Fixed a typo"
        self.assertEqual(self.run_event("issues", event), [])


if __name__ == "__main__":
    unittest.main()
