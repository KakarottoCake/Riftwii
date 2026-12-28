#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests how tools/issue_triage.py sorts issues. The titles are real ones."""

import sys
import time
import unittest
import urllib.error
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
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
                                 ("comment", 7, issue_triage.REPORT_REQUEST)])
        self.assertEqual(self.run_event("issues", {"action": "opened", "issue": make_issue("Hello")}), [])

    def test_a_comment_that_fails_takes_the_label_off(self):
        github = FakeGitHub(make_issue("Blue screen"))
        github.comment = lambda number, text: (_ for _ in ()).throw(OSError("no answer"))
        with self.assertRaises(OSError):
            issue_triage.handle_event("issues", {"action": "opened", "issue": github.current}, github)
        self.assertEqual(github.calls, [("add", 7, ["bug", "needs report"]), ("remove", 7, "needs report")])

    def test_a_comment_that_arrived_without_an_answer_keeps_the_label(self):
        github = FakeGitHub(make_issue("Blue screen"))

        def comment(number, text):
            github.current = dict(github.current, comments=1)
            raise OSError("the answer was lost")

        github.comment = comment
        with self.assertRaises(OSError):
            issue_triage.handle_event("issues", {"action": "opened", "issue": github.current}, github)
        self.assertEqual(github.calls, [("add", 7, ["bug", "needs report"])])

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
