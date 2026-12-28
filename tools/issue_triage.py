#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Sorts a new GitHub issue: labels it, and asks for a problem report when a
bug came without one. .github/workflows/triage.yml runs it.

Plain word rules, no AI and no outside service. An issue's text is written by
anyone, so it is only ever matched against the patterns below: nothing in it
is run, and none of it is repeated in the comment.

A rule that isn't sure adds nothing. A missing label costs a maintainer one
click, a wrong one misleads everyone who filters by it.

By hand, to see what it would do (changes nothing):
    gh api repos/KakarottoCake/Riftwii/issues/909 > issue.json
    python3 tools/issue_triage.py --issue-file issue.json
"""

import argparse
import json
import os
import re
import sys
import urllib.error
import urllib.parse
import urllib.request

# The labels this script may add: colour and description, used only when the
# repository doesn't have the label yet.
LABELS = {
    "bug": ("d73a4a", "Something isn't working"),
    "enhancement": ("a2eeef", "New feature or request"),
    "question": ("d876e3", "Further information is requested"),
    "gamecube": ("6a5acd", "GameCube games"),
    "controllers": ("1d76db", "Controllers and adapters"),
    "mods": ("0e8a16", "Mod packs"),
    "wii u": ("009ac7", "Seen on a Wii U (Wii mode)"),
    "needs report": ("fef2c0", "Waiting for a problem report link from the player"),
}
TYPE_LABELS = ("bug", "enhancement", "question")
NEEDS_REPORT = "needs report"

# People with write access write plans and to-do lists here. They get labels,
# but are never asked for a report.
MAINTAINER_ASSOCIATIONS = ("OWNER", "MEMBER", "COLLABORATOR")

REPORT_REQUEST = """\
Thanks for reporting this! To find out what went wrong, we need a **problem report** from RiftWii:

1. Make the problem happen again, then go back to RiftWii (turn the Wii off and on if it froze).
2. If RiftWii offers to send a report, choose **Send**. Otherwise go to **Settings > Help > Send a problem report**.
3. RiftWii shows a link and a QR code. Post that link here. If sending fails, attach the file `sd:/riftwii/report.txt` from your SD card instead.

Did you lose a save or other files? Then don't make it happen again: skip step 1 and send the report right away.

If you can't send one, for example because RiftWii doesn't start, tell us instead:

- the RiftWii version
- whether you play on a Wii or a Wii U
- the game, and whether it's on a disc, the SD card or a USB drive
- any mods you had on

*This is an automatic message. If a report doesn't fit your problem, just say so here.*
"""


def pattern(*alternatives):
    return re.compile("|".join(alternatives), re.IGNORECASE)


# The title is checked for these first: people who ask for something usually
# say so there, even when the text then describes what bothers them.
ASKS_FOR_FEATURE = pattern(
    r"\bfeature (request|suggestion|idea)\b", r"\[feature\]", r"\bsuggestion\b", r"\bproposal\b",
    r"\[idea\]", r"^\W*ideas?\b", r"\beasy wins\b", r"\bplan:", r"\bplease add\b",
)
# Words that also turn up in bugs ("crashes after adding a mod", "request
# timed out"): they only count when the title describes no bug.
MAY_ASK_FOR_FEATURE = pattern(
    r"^\W*(please )?(add|allow|bring over|make|move|support|use)\b",
    r"\bfeature\b", r"\bideas?\b", r"\brequest\b", r"\boption (to|for)\b",
    r"\badding\b", r"\bsupport for\b",
)
ASKS_QUESTION = pattern(
    r"\[question\]", r"^\W*question\b", r"^\W*(is it possible|is there|how (do|can|to)|can i|does (?!not))\b", r"\bdiscussion\b",
)
MAY_ASK_QUESTION = pattern(r"\bdoes (it|this|that)\b.*\?\s*$")
# Taken out of a title before it is read: these are no problem.
NO_PROBLEM = pattern(r"\b(not|isn['’]?t) a bug\b",
                     r"\b(no longer|never|(does|do|did)( not|n['’]?t)) (crash|freez|hang)\w*")
DESCRIBES_BUG = pattern(
    r"\bbugs?\b", r"\bcrash(es|ed|ing)?\b(?! (recorder|record|log|screen))", r"\bfreez", r"\bfroze", r"\bhangs?\b", r"\bstuck\b",
    r"\b(black|blue|green|white) ?screen", r"\bscreen goes black\b",
    r"\b(goes|go|stays?) black\b", r"\berrors?\b", r"\bcorrupt", r"\bglitch",
    r"\bfail(s|ed|ing)?\b", r"\bbroken\b", r"\bbreaks\b", r"\bdisappears?\b",
    r"\b((does|do|is|are|did|was|will|can)( ?not|n['’\"]?t)|(ca|wo)n['’\"]?t)\b.{0,40}\b(work|start|load|launch|open|boot|detect|see|show|respond|updat|get past|be opened|recogni|translat|quite right)",
    r"\bnot (being )?(working|starting|loading|launching|detected|updating|recogni[sz]ed|showing)\b",
    r"\bnot get recogni[sz]ed\b", r"\b(issues?|issuse|problems?) with\b", r"\bout of (ram|memory)\b",
    r"\b(loses|lost) (the|its)\b", r"\bno sound\b", r"\bstops? (on|after|the)\b",
)

# Phrases in the text that settle it when the title doesn't.
TEXT_ASKS_FOR_FEATURE = pattern(r"\bfeature request\b", r"\bfeature idea\b", r"\ban idea from\b")
TEXT_DESCRIBES_BUG = re.compile(
    r"^[^\w\n]*(what happens|steps to reproduce|how to reproduce)\b",
    re.IGNORECASE | re.MULTILINE)

# How the menu looks or reads. A bug, but RiftWii's logs say nothing about it.
ABOUT_LOOKS = pattern(r"\btranslat", r"\btypo\b", r"[\[(]ui[\])]",
                      r"\b(text|buttons?|icons?|labels?)\b.{0,20}\b(overlap|cut off|wrap|too (small|big|long))",
                      r"\boverlapping\b")

# ...unless it also stops the player: "Crash after pressing the Start button".
STOPS_PLAYING = pattern(r"\bcrash", r"\bfreez", r"\bfroze", r"\bhangs?\b", r"\bstuck\b",
                        r"\b(black|blue|green|white) ?screen", r"\bgoes black\b")

GAMECUBE = pattern(r"\bgame ?cube (games?|audio|clock|virtual memory card|blob|lan)\b",
                   r"^\W*gamecube:", r"[\[(](gc|gcn|gamecube)[\])]", r"\bfor (the )?gamecube\b(?! (and|controller))")
# A GameCube game's ID: G or D, two more characters, the region, the company.
# Without a digit it is more likely a word in capitals ("DELETE").
GAMECUBE_ID = re.compile(r"\b(?=[A-Z]*[0-9])[GD][A-Z0-9]{2}[EPJ][A-Z0-9]{2}\b")
CONTROLLERS = pattern(r"\bcontrollers?\b", r"\bwii ?motes?\b", r"\bwii[ -]remotes?\b",
                      r"\badapter\b", r"\bnunchuk\b", r"\brumble\b")
MODS = pattern(r"\bmods?\b", r"\bmod ?packs?\b", r"\briivolution\b", r"\bproject ?(\+|plus\b)",
               r"\bctgp", r"\bretro ?rewind\b", r"\brex\b", r"\bnewer smbw?\b")
WII_U = pattern(r"\bv ?wii\b", r"\bwii ?u\b(?! (pro\b|game ?cube|controller|adapter))")

# The dpaste.com, mclo.gs, paste.c-net.org and older paste.rs links RiftWii
# makes, one of its log files attached, or a crash record pasted into the
# text (the first lines wii/core/crash.cpp, src/data/gccrash.cpp and
# src/data/gamefault.cpp write). Other attached files, such as a mod's zip, are
# no report.
HAS_REPORT = pattern(
    r"\bdpaste\.com/\w", r"\bmclo\.gs/\w", r"\bpaste\.c-net\.org/\w", r"\bpaste\.rs/\w",
    r"github\.com/(user-attachments/files|[\w.-]+/[\w.-]+/files)/\d+/"
    r"[\w.-]{0,80}(boot|session|report|crash|cardlog|wpadlog)[\w.-]{0,80}\.(txt|log)",
    r"\bexception \d+\) at [0-9a-f]{8}",
    r"\bRiftWii \d{4}-\S{1,40} crashed: ", r"\bGameCube game \S{1,20} crashed: ",
    r"\bThe game (crashed|stood still in RiftPlay): .{1,80}\bunder RiftWii\b",
)


def form_answer(body, question):
    """What was chosen for one question of an issue form, or an empty text."""
    for section in ("\n" + body).split("\n### ")[1:]:
        heading, _, answer = section.partition("\n")
        if heading.strip() == question:
            return answer.strip()
    return ""


def is_controller_form(body):
    """The "Controller override" form (.github/ISSUE_TEMPLATE) was filled in."""
    return bool(form_answer(body, "Controllers act as") and form_answer(body, "How it went"))


def issue_type(title, body):
    if is_controller_form(body):
        # "Works" is a result for the games list, not a bug.
        return None if form_answer(body, "How it went").startswith("Works") else "bug"
    title = NO_PROBLEM.sub(" ", title)
    if re.search(r"\[question\]", title, re.IGNORECASE):
        return "question"
    if ASKS_QUESTION.search(title) or MAY_ASK_QUESTION.search(title):
        # "Does the game crash on boot?" can be either: left to a person.
        return None if DESCRIBES_BUG.search(title) else "question"
    if re.search(r"\bbug\b", title, re.IGNORECASE):
        return "bug"
    if ASKS_FOR_FEATURE.search(title):
        return "enhancement"
    if DESCRIBES_BUG.search(title):
        return "bug"
    if MAY_ASK_FOR_FEATURE.search(title):
        return "enhancement"
    # A title that says nothing ("Burnout 2"): the text may still settle it.
    if TEXT_ASKS_FOR_FEATURE.search(body):
        return "enhancement"
    if HAS_REPORT.search(body) or TEXT_DESCRIBES_BUG.search(body):
        return "bug"
    return None


def area_labels(title, body):
    labels = []
    if GAMECUBE.search(title) or GAMECUBE_ID.search(title):
        labels.append("gamecube")
    if CONTROLLERS.search(title) or is_controller_form(body):
        labels.append("controllers")
    if MODS.search(title):
        labels.append("mods")
    if WII_U.search(title) or form_answer(body, "Played on").startswith("Wii U"):
        labels.append("wii u")
    return labels


def triage(issue):
    """The labels to add to a new issue, and whether to ask for a report."""
    title = issue.get("title") or ""
    body = (issue.get("body") or "").replace("\r\n", "\n")
    present = {label["name"].lower() for label in issue.get("labels") or []}

    # A type someone already picked stays.
    chosen_type = next((name for name in TYPE_LABELS if name in present), None)
    kind = chosen_type or issue_type(title, body)

    wanted = ([kind] if kind else []) + area_labels(title, body)
    ask = (
        kind == "bug"
        and issue.get("author_association") not in MAINTAINER_ASSOCIATIONS
        and (issue.get("user") or {}).get("type") != "Bot"
        # The form already asks for everything a controller report needs.
        and not is_controller_form(body)
        and not HAS_REPORT.search(body)
        # Someone answered already, or this run is a repeat of one that asked.
        and not issue.get("comments")
        and (STOPS_PLAYING.search(title) is not None or not ABOUT_LOOKS.search(title))
    )
    if ask:
        wanted.append(NEEDS_REPORT)
    return [name for name in wanted if name not in present], ask


class GitHub:
    def __init__(self, repository, token):
        self.base = f"https://api.github.com/repos/{repository}"
        self.token = token

    def request(self, method, path, data=None):
        request = urllib.request.Request(
            self.base + path,
            method=method,
            data=None if data is None else json.dumps(data).encode(),
            headers={
                "Accept": "application/vnd.github+json",
                "Authorization": f"Bearer {self.token}",
                "X-GitHub-Api-Version": "2022-11-28",
            },
        )
        with urllib.request.urlopen(request, timeout=30) as response:
            text = response.read()
        return json.loads(text) if text else None

    def issue(self, number):
        return self.request("GET", f"/issues/{number}")

    def has_label(self, name):
        try:
            self.request("GET", f"/labels/{urllib.parse.quote(name)}")
        except urllib.error.HTTPError as error:
            if error.code != 404:
                raise
            return False
        return True

    def ensure_label(self, name):
        if self.has_label(name):
            return
        colour, description = LABELS[name]
        try:
            self.request("POST", "/labels",
                         {"name": name, "color": colour, "description": description})
        except urllib.error.HTTPError as error:
            # 422: another issue's run made the label in between.
            if error.code != 422 or not self.has_label(name):
                raise

    def add_labels(self, number, names):
        for name in names:
            self.ensure_label(name)
        self.request("POST", f"/issues/{number}/labels", {"labels": names})

    def remove_label(self, number, name):
        try:
            self.request("DELETE", f"/issues/{number}/labels/{urllib.parse.quote(name)}")
        except urllib.error.HTTPError as error:
            if error.code != 404:  # someone took it off already
                raise

    def comment(self, number, text):
        self.request("POST", f"/issues/{number}/comments", {"body": text})


def handle_event(event_name, event, github):
    """One GitHub event. Returns a line that says what was done."""
    issue = event["issue"]
    number = issue["number"]

    if event_name == "issues" and event["action"] == "opened":
        # The issue as it is now: the player may have added the report, or a
        # maintainer a label, since GitHub sent the event.
        labels, ask = triage(github.issue(number))
        # The labels first, so that an answer to the comment finds "needs
        # report" there to take off.
        if labels:
            github.add_labels(number, labels)
        if ask:
            try:
                github.comment(number, REPORT_REQUEST)
            except Exception:
                # The comment may be there even so, when only GitHub's answer
                # was lost: the label stays then. Otherwise nobody was asked,
                # and a repeated run asks again.
                if not github.issue(number).get("comments"):
                    github.remove_label(number, NEEDS_REPORT)
                raise
        return f"#{number}: added {labels or 'no labels'}" + (", asked for a problem report" if ask else "")

    # The player answered, by a comment or by editing the issue. Whatever
    # they wrote, it's a person's turn to read it.
    if event_name == "issue_comment" and event["action"] == "created":
        answered = event["comment"]["user"]["login"] == issue["user"]["login"]
    elif event_name == "issues" and event["action"] == "edited":
        answered = (event["sender"]["login"] == issue["user"]["login"]
                    and bool(HAS_REPORT.search(issue.get("body") or "")))
    else:
        answered = False
    present = {label["name"].lower() for label in issue.get("labels") or []}
    if answered and NEEDS_REPORT in present:
        github.remove_label(number, NEEDS_REPORT)
        return f"#{number}: the player answered, took off '{NEEDS_REPORT}'"
    return f"#{number}: nothing to do"


def main():
    parser = argparse.ArgumentParser(description="Label a new issue and ask for a missing problem report.")
    parser.add_argument("--issue-file", help="an issue's JSON: only print what would be done")
    parser.add_argument("--issue", type=int,
                        help="label this older issue (never comments, never adds 'needs report')")
    arguments = parser.parse_args()

    if arguments.issue_file:
        with open(arguments.issue_file, encoding="utf-8") as file:
            labels, ask = triage(json.load(file))
        print(json.dumps({"labels": labels, "ask_for_report": ask}))
        return 0

    github = GitHub(os.environ["GITHUB_REPOSITORY"], os.environ["GITHUB_TOKEN"])
    if arguments.issue is not None:
        issue = github.issue(arguments.issue)
        if "pull_request" in issue:
            parser.error(f"#{arguments.issue} is a pull request")
        # An older issue has had its conversation already.
        labels = [name for name in triage(issue)[0] if name != NEEDS_REPORT]
        if labels:
            github.add_labels(arguments.issue, labels)
        print(f"#{arguments.issue}: added {labels or 'no labels'}")
        return 0

    with open(os.environ["GITHUB_EVENT_PATH"], encoding="utf-8") as file:
        event = json.load(file)
    print(handle_event(os.environ["GITHUB_EVENT_NAME"], event, github))
    return 0


if __name__ == "__main__":
    sys.exit(main())
