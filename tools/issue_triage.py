#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Sorts new GitHub issues and pull requests: labels them, and asks for a
problem report when a bug came without one. .github/workflows/triage.yml runs it.

Plain word rules, no AI and no outside service. The text is written by
anyone, so it is only ever matched against the patterns below: nothing in it
is run, and none of it is repeated in the comment.

A rule that isn't sure adds nothing: a missing label costs a maintainer one
click, a wrong one misleads everyone who filters by it. Only a pull request
that would end up without any label gets the area closest to it.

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
    "netplay": ("5319e7", "RiftPlay, netplay and LAN play"),
    "menu": ("c5def5", "RiftWii's own screens, themes and pictures"),
    "storage": ("d4c5f9", "USB drives, SD cards, NAND and game files"),
    "launching": ("fbca04", "Starting games: patches, game fixes and the cIOS"),
    "network": ("bfdadc", "Downloads, network shares and other online features"),
    "channel": ("f9d0c4", "The RiftWii channel on the Wii Menu and its installer"),
    "documentation": ("0075ca", "Improvements or additions to documentation"),
    "tests and tools": ("bfd4f2", "Tests, test tools or CI, not RiftWii's own code"),
    "needs report": ("fef2c0", "Waiting for a problem report link from the player"),
}
TYPE_LABELS = ("bug", "enhancement", "question")
NEEDS_REPORT = "needs report"
# Who a workflow's token acts as.
BOT = "github-actions[bot]"

# People with write access write plans and to-do lists here. They get labels,
# but are never asked for a report.
MAINTAINER_ASSOCIATIONS = ("OWNER", "MEMBER", "COLLABORATOR")

REPORT_REQUEST_START = """\
Thanks for reporting this! To find out what went wrong, we need a **problem report** from RiftWii:

1. Make the problem happen again, then go back to RiftWii (turn the Wii off and on if it froze).
2. If RiftWii offers to send a report, choose **Send**. Otherwise go to **Settings > Help > Send a problem report**.
3. RiftWii shows a link and a QR code. Post that link here. If sending fails, attach the file `sd:/riftwii/report.txt` from your SD card instead.

Did you lose a save or other files? Then don't make it happen again: skip step 1 and send the report right away.
"""
# The bug form has asked for these already.
REPORT_REQUEST_DETAILS = """
If you can't send one, for example because RiftWii doesn't start, tell us instead:

- the RiftWii version
- whether you play on a Wii or a Wii U
- the game, and whether it's on a disc, the SD card or a USB drive
- any mods you had on
"""
REPORT_REQUEST_END = """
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
                      r"(?<!broadband )\badapter\b", r"\bnunchuk\b", r"\brumble\b")
MODS = pattern(r"\bmods?\b", r"\bmod ?packs?\b", r"\briivolution\b", r"\bproject ?(\+|plus\b)",
               r"\bctgp", r"\bretro ?rewind\b", r"\brex\b", r"\bnewer smbw?\b")
WII_U = pattern(r"\bv ?wii\b", r"\bwii ?u\b(?! (pro\b|game ?cube|controller|adapter))")

NETPLAY = pattern(r"\briftplay\b", r"\bnetplay\b", r"\blan play\b", r"\broom codes?\b")

# A pull request's title says what changed for players, so it is read
# differently: "no longer freezes" is a fix, "Add ..." is something new.
PR_FIXES = pattern(r"\bfix(es)?\b(?! #)", r"\bno longer\b", r"\bcan['’]?t\b.{0,60}\bagain\b",
                   r"(?<!don't )(?<!don’t )\b(works?|shows?|saves?|starts?|loads?)\b.{0,60}\bagain\b")
PR_ADDS = pattern(r"^\W*add\b", r"\bcan (now|be turned (on|off))\b", r": a (new )?setting\b")

# Which of RiftWii's own files belong to an area. docs/MAP.md has the map.
AREA_FILES = {
    "gamecube": pattern(r"^runtime/gc/(?!gc_gcad)", r"^plugins/gamecube/",
                        r"^(src|include|wii)/(.+/)?gc(?!adapter)\w+\.\w+$"),
    "controllers": pattern(r"^runtime/pad/", r"^runtime/gc/gc_gcad\.", r"^plugins/pads/", r"^wii/controllers/",
                           r"^runtime/wlog/",
                           r"^runtime/rt(gcad|gcwii|hid|home|padcal|pro|shape|siprobe|wlog)\.",
                           r"^(src|include|wii)/(.+/)?(pad|wpad|hid|builtinpads|classicroute|motionplus)\w*\.\w+$"),
    "mods": pattern(r"^plugins/ctgp", r"^src/ctgpr/",
                    r"^(src|include|wii)/(.+/)?(ctgp|riifs|codemods|modplan|modtiles|modpicture|modcover|modart|packcatalog"
                    r"|riiconfig|apply|expand|redirect|mempatch)\w*\.\w+$"),
    "netplay": pattern(r"^runtime/wiinet/", r"^runtime/(rtwnet|netcrypt)\.", r"^runtime/gc/gc_(netplay|bba)",
                       r"^plugins/(netplay|wiinet)/",
                       r"^(src|include|wii)/(.+/)?(wiinet|netplay|gclan|meet|netlobby|netkeys|netwire|netlaunch|netsave"
                       r"|netmiis|roomlist|roomfetch|portmap)\w*\.\w+$"),
    "menu": pattern(r"^wii/menu/", r"^themes/", r"^src/art/", r"^vendor-libgui/"),
    "storage": pattern(r"^wii/storage/", r"^src/fs/"),
    "channel": pattern(r"^channel/(?!common/dol)", r"^tools/make_channel\.py$", r"^wii/launch/channel\.", r"^(src|include|wii)/(.+/)?channelupdate\.\w+$"),
}
# These hold files of the areas above too (a controller's patch, a room's
# connection), so they only get the files no area above has.
WIDE_AREA_FILES = {
    "launching": pattern(r"^wii/launch/(?!autorun|headless)", r"^channel/common/dol", r"^src/patching/", r"^runtime/(resident|stub)/",
                         r"^runtime/rt(able|deliver|fs|leave|native|restart|slot|src)\."),
    "network": pattern(r"^wii/online/", r"^src/net/", r"^plugins/(appstore|ftp)/", r"^runtime/(rtnet\.|phonenet/)",
                       r"^include/riftwii/(appcatalog|applist|dnsquery|ftp|http|netshare\w*|riitag|savelist|update)\."),
}
# For a pull request that would get no label at all: its title first, then
# where the files no area has belong. The first match counts, and a file
# nothing here has is the menu's: that is the program itself.
LAST_RESORT_TITLE = {
    "network": pattern(r"\bnetwork\b", r"\bdownloads?\b", r"\bhttps?\b", r"\bonline\b", r"\bproblem reports?\b",
                       r"^\W*update(s|r)?( check\b|:)", r"\bcheck for updates\b"),
    "channel": pattern(r"\bchannel installer\b", r"\briftwii channel\b"),
    "storage": pattern(r"\bsd (cards?|games?)\b", r"\busb (drives?|games?)\b", r"\bpartitions?\b", r"\bnand\b",
                       r"\b(wbfs|rvz|fat32|ntfs|ciso)\b", r"\bwads?\b"),
    "launching": pattern(r"\bcheats?\b", r"\bd2x\b", r"\bcios\b", r"\bapploader\b", r"^\W*packs?:"),
}
LAST_RESORT_FILES = {
    # Building and measuring RiftWii. The other tools make its art and texts.
    "tests and tools": pattern(r"^tools/(check_|make_(plugin|release_zip|update_pack)|pack_dol|size_report|dol_stash"
                               r"|release_notes|pad_segments|rtreloc)", r"^\.github/", r"^wii/launch/autorun\."),
    "channel": pattern(r"^tools/(make_channel_art|preview_channel)\."),
    "storage": pattern(r"^runtime/(rt(fat|vsd|vsdra|rvz|zstd)\.|vsd/)", r"^wii/hooks/vsd",
                       r"^(src|include)/(.+/)?(emunand|sharednand|nand\w+|sd\w+|fat32|ntfs|rvz|usbgame|usbscan|wbfspart"
                       r"|wfs\w*|vsd\w+|wadfile|dlcfiles|cardvolume)\.\w+$"),
    "launching": pattern(r"^runtime/", r"^wii/(launch|hooks)/", r"^src/disc/(disc|dol|fst|wiicrypt)\.",
                         r"^include/riftwii/(launch\w*|gxpatches|patch|hook|codehook|disc|dol|fst|source|overlay|cheats"
                         r"|returnto|returnstub|videopatch|gameconfig|gamelang|gamefault|d2xversion)\.", r"^src/data/(cheats|gamefault|d2xversion)\.",
                         r"^wii/core/iosread\."),
}
DOCUMENTATION_FILE = pattern(r"\.md$", r"^docs/", r"^release/")
# Only the tools that test, measure or look. Most others make something that
# ships: the packed DOL, the plugins, the channel, the art, the translations.
TEST_OR_TOOL_FILE = pattern(
    r"^tests/", r"^\.github/(?!workflows/release\.yml$)", r"^\.(gitignore|coderabbit\.yaml)$",
    r"^tools/(dolphin|rvz)/", r"^tools/\w+_(test|emutest|scan|trace|bench|corpus)\.\w+$",
    r"^tools/(attribution_audit|bannerdump|ci_jobs|ci_rules|finderscan|gcnet_peer|ipcscan|issue_triage"
    r"|menusound_list|menusound_render|programfile|rvzstub|streamsource|wiinet_sim)\.\w+$",
    # The lists the store and the Mods page download, made apart from RiftWii.
    r"^tools/(app_list|mod_list|save_list|test_save_list)\w*\.\w+$",
)
# A new test is added here too, but so is the version: says nothing alone.
TEST_LIST_FILE = "CMakeLists.txt"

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


def form_answer(body, question, last=False):
    """What was chosen for one question of an issue form, or an empty text.

    A player can paste text that looks like a question into a form's big text
    box. The controller form has that box at its end, so the first match is the
    real one; the bug form starts with it, so there the last one is."""
    answers = []
    for section in ("\n" + body).split("\n### ")[1:]:
        heading, _, answer = section.partition("\n")
        if heading.strip() == question:
            answers.append(answer.strip())
    if not answers:
        return ""
    return answers[-1] if last else answers[0]


def is_controller_form(body):
    """The "Controller override" form (.github/ISSUE_TEMPLATE) was filled in."""
    return bool(not is_bug_form(body)
                and form_answer(body, "Controllers act as") and form_answer(body, "How it went"))


def is_bug_form(body):
    """The bug form (.github/ISSUE_TEMPLATE/bug-report.yml) was filled in.

    Its first question tells: one form can be pasted into another's text box,
    but nothing can stand before the first question."""
    return body.lstrip().startswith("### What happens\n") and "\n### Kind of game\n" in body


def report_request(body):
    """The comment that asks for a problem report."""
    details = "" if is_bug_form(body.replace("\r\n", "\n")) else REPORT_REQUEST_DETAILS
    return REPORT_REQUEST_START + details + REPORT_REQUEST_END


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
    if (GAMECUBE.search(title) or GAMECUBE_ID.search(title)
            or (is_bug_form(body) and form_answer(body, "Kind of game", last=True).startswith("GameCube"))):
        labels.append("gamecube")
    if CONTROLLERS.search(title) or is_controller_form(body):
        labels.append("controllers")
    if MODS.search(title):
        labels.append("mods")
    if NETPLAY.search(title):
        labels.append("netplay")
    if WII_U.search(title) or form_answer(body, "Played on", last=is_bug_form(body)).startswith("Wii U"):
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


def own_code(paths):
    return [path for path in paths
            if not DOCUMENTATION_FILE.search(path) and not TEST_OR_TOOL_FILE.search(path)
            and not path.startswith(("Makefile", "wii/lang/"))
            and path not in ("tools/lang_source.py", TEST_LIST_FILE)]


def closest_area(title, paths):
    """One area for a pull request no rule fits: what its title is about, or
    where most of its files belong. It can be a loose fit."""
    for name, words in LAST_RESORT_TITLE.items():
        if words.search(title):
            return name
    code = own_code(paths)
    if paths and not code:
        # The texts players read, or only how RiftWii is built.
        return "menu" if any(path.startswith(("tools/lang_source", "wii/lang/")) for path in paths) else "tests and tools"
    counts = {}
    for path in code:
        name = next((name for areas in (AREA_FILES, WIDE_AREA_FILES, LAST_RESORT_FILES)
                     for name, files in areas.items() if files.search(path)), "menu")
        counts[name] = counts.get(name, 0) + 1
    # No files: GitHub cut a very long list short, or nothing changed.
    return max(counts, key=counts.get, default="menu")


def pull_request_labels(pull_request, paths):
    """The labels to add to a pull request that changes these files."""
    title = pull_request.get("title") or ""
    present = {label["name"].lower() for label in pull_request.get("labels") or []}

    wanted = []
    if not any(name in present for name in TYPE_LABELS):
        if PR_FIXES.search(title):
            wanted.append("bug")
        elif PR_ADDS.search(title):
            wanted.append("enhancement")

    # RiftWii's own code: without the files that go along with most changes.
    code = own_code(paths)
    areas = area_labels(title, "")
    unclaimed = [path for path in code if not any(files.search(path) for files in AREA_FILES.values())]
    for names, candidates in ((AREA_FILES, code), (WIDE_AREA_FILES, unclaimed)):
        for name, files in names.items():
            # At least half of it, so a clean-up across everything isn't "gamecube".
            if name not in areas and code and 2 * sum(bool(files.search(path)) for path in candidates) >= len(code):
                areas.append(name)
    wanted += areas

    others = [path for path in paths if not DOCUMENTATION_FILE.search(path)]
    if paths and not others:
        wanted.append("documentation")
    elif (any(TEST_OR_TOOL_FILE.search(path) for path in others)
          and all(TEST_OR_TOOL_FILE.search(path) or path == TEST_LIST_FILE for path in others)):
        wanted.append("tests and tools")
    if not wanted and not present:
        wanted.append(closest_area(title, paths))
    return [name for name in wanted if name not in present]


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

    def changed_files(self, number):
        paths = []
        for page in range(1, 31):
            files = self.request("GET", f"/pulls/{number}/files?per_page=100&page={page}")
            paths += [file["filename"] for file in files]
            if len(files) < 100:
                return paths
        # GitHub lists 3,000 files at most. Part of a list could call a change
        # to the runtime "documentation", so only the title counts then.
        return []

    def open_pull_requests(self, owner, branch):
        """The numbers of the open pull requests from someone's branch."""
        head = urllib.parse.quote(f"{owner}:{branch}", safe="")
        return [pull["number"] for pull in self.request("GET", f"/pulls?state=open&per_page=100&head={head}")]

    def unlabelled_pull_requests(self):
        """The numbers of all open pull requests without any label."""
        numbers = []
        for page in range(1, 31):
            pulls = self.request("GET", f"/pulls?state=open&per_page=100&page={page}")
            numbers += [pull["number"] for pull in pulls if not pull["labels"]]
            if len(pulls) < 100:
                break
        return numbers

    def labels_were_settled(self, number):
        """This script labelled it before, or someone took a label off."""
        for page in range(1, 31):
            events = self.request("GET", f"/issues/{number}/events?per_page=100&page={page}")
            for event in events:
                actor = (event.get("actor") or {}).get("login")
                if event["event"] == "unlabeled" or (event["event"] == "labeled" and actor == BOT):
                    return True
            if len(events) < 100:
                return False
        return True  # too long a history to be new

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


def label_pull_request(number, github):
    # A pull request is an issue too, and its labels are the issue's.
    labels = pull_request_labels(github.issue(number), github.changed_files(number))
    if labels:
        github.add_labels(number, labels)
    return f"#{number}: added {labels or 'no labels'}"


def label_new_pull_request(number, github):
    """Labels a pull request, unless that was done or undone before."""
    if github.labels_were_settled(number):
        return f"#{number}: labelled before"
    return label_pull_request(number, github)


def handle_event(event_name, event, github):
    """One GitHub event. Returns a line that says what was done."""
    if event_name == "workflow_run":
        # CI ran. For a pull request from a fork the event doesn't say which
        # one, so it is looked up by its branch. CI also runs for every push:
        # only the first labels count, so that one a person took off doesn't
        # come back.
        run = event["workflow_run"]
        done = []
        if run["event"] == "pull_request" and run.get("head_repository"):
            done = github.open_pull_requests(run["head_repository"]["owner"]["login"], run["head_branch"])
        lines = [label_new_pull_request(number, github) for number in done]
        # A pull request into another branch than main, or one with a merge
        # conflict, gets no CI run of its own. Any CI run picks those up. The
        # run's own come first, so that a failure here can't cost them a label.
        lines += [label_new_pull_request(number, github)
                  for number in github.unlabelled_pull_requests() if number not in done]
        return "\n".join(lines) or "no pull request to label"

    issue = event["issue"]
    number = issue["number"]

    if event_name == "issues" and event["action"] == "opened":
        # The issue as it is now: the player may have added the report, or a
        # maintainer a label, since GitHub sent the event.
        current = github.issue(number)
        labels, ask = triage(current)
        # The labels first, so that an answer to the comment finds "needs
        # report" there to take off. If GitHub fails at either step, the run
        # fails as it stands, and running it again does what is missing: a
        # label can be added twice, and it only asks while nobody commented.
        if labels:
            github.add_labels(number, labels)
        if ask:
            github.comment(number, report_request(current.get("body") or ""))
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
                        help="label this older issue or pull request (never comments, never adds 'needs report')")
    arguments = parser.parse_args()

    if arguments.issue_file:
        with open(arguments.issue_file, encoding="utf-8") as file:
            issue = json.load(file)
        if "pull_request" in issue:
            parser.error("this is a pull request; --issue-file is for issues")
        labels, ask = triage(issue)
        print(json.dumps({"labels": labels, "ask_for_report": ask}))
        return 0

    github = GitHub(os.environ["GITHUB_REPOSITORY"], os.environ["GITHUB_TOKEN"])
    if arguments.issue is not None:
        issue = github.issue(arguments.issue)
        if "pull_request" in issue:
            print(label_pull_request(arguments.issue, github))
            return 0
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
