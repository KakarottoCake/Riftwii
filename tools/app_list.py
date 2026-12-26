# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds the app store's list (apps.json, docs/APPSTORE.md) from one
manifest per app, and keeps each manifest pinned to an approved release.

  app_list.py update <manifests> [id ...]   pin each GitHub app to its newest
                                            release (writes the manifests;
                                            the pull request is the approval)
  app_list.py build <manifests> <out>       download every pinned file, check
                                            it against its pin and the Wii's
                                            rules, write <out>/apps.json and
                                            <out>/icons/<id>.png
  app_list.py check <manifests>             build without writing (for PRs)

Downloads are cached in --cache (default .app-cache). Set GITHUB_TOKEN to
lift GitHub's API limit. The rules below follow src/net/applist.cpp; the
built list is read back by build-host/app_list_check when --check-tool
names it, so the Wii's own parser has the last word.
"""
import argparse
import fnmatch
import hashlib
import http.client
import io
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile
import zlib

SCHEMA = 1
SITE = "https://riftwii.github.io/"
ICON_BASE = SITE + "apps/icons/"
CATEGORIES = ["games", "emulators", "media", "internet", "online", "gametools", "loaders", "system",
              "wiimenu", "controllers", "creative", "toys"]
FORMATS = {"zip", "dol", "7z", "rar", "tar", "tar.bz2", "tar.gz"}
PLATFORMS = {"wii", "vwii", "mini"}
CONTROLLERS = ["wiimote", "nunchuk", "classic", "gamecube", "keyboard"]
# The Wii's list: src/data/reservedfolders.cpp (tests/app_list_tests.py compares them).
RESERVED = {"riftwii", "apps", "private", "title", "ticket", "shared1", "shared2", "sys", "import", "meta",
            "tmp", "wfs", "nands", "wbfs", "games", "wad", "wads", "wiiware", "riivolution", "codes",
            "txtcodes", "gct", "roms", "saves", "bootmii", "wiiflow", "usbloader_gx", "usb-loader", "config",
            "nintendont", "controllers", "ctgpr", "music"}
RESERVED_IDS = {"riftwii", "riftwii_channel", "riftwii-channel"}
MAX_DOWNLOAD = 128 << 20
MAX_FILES = 8192
MAX_UNPACKED = 256 << 20
MAX_RULES = 6
MAX_DATA_FOLDERS = 4
MAX_ICON = 64 << 10
MAX_CARD_PATH = 255
# Field sizes of AppListing (bytes, without the final NUL).
LIMITS = {"id": 47, "name": 63, "author": 63, "version": 31, "description": 159, "license": 31,
          "page": 199, "icon": 199, "url": 299, "rule": 63, "data_folder": 31}


class AppError(Exception):
    pass


# ---------------------------------------------------------------- rules ---

# RiftWii's own entry: the one reserved id the list may use, spelled exactly
# so. The store shows it and never installs or removes it (its page runs
# RiftWii's own updater); kRiftWiiAppId in include/riftwii/applist.hpp.
RIFTWII_ID = "riftwii"


def id_ok(text):
    return (0 < len(text) <= LIMITS["id"] and text[0] not in ". " and text[-1] not in ". "
            and re.fullmatch(r"[A-Za-z0-9\-_ .+()!]+", text) is not None and text.lower() not in RESERVED_IDS)


def data_folder_ok(text):
    return id_ok(text) and len(text) <= LIMITS["data_folder"] and text.lower() not in RESERVED


def part_ok(part):
    return (part.strip(".") != "" and part[-1] not in ". " and len(part.encode()) <= 255
            and not any(ord(c) < 0x20 or ord(c) == 0x7F or c in '/\\:*?"<>|' for c in part))


def relative_path_ok(path, folder, wildcards=False):
    if not path or path.startswith("/"):
        return False
    if folder:
        if not path.endswith("/"):
            return False
        path = path[:-1]
    elif path.endswith("/"):
        return False
    return all((wildcards and p == "*") or part_ok(p) for p in path.split("/"))


def https_url_ok(url, limit, http_too=False):
    scheme = "https?" if http_too else "https"
    m = re.fullmatch(scheme + r"://([A-Za-z0-9.\-]+)(/[A-Za-z0-9\-_.~/%+!(),=&?]*)", url)
    if not m or len(url) > limit:
        return False
    host, path = m.group(1), m.group(2)
    labels = host.split(".")
    # A name, never an address in any spelling: no empty label, none that
    # starts or ends with '-', and the last one letters only.
    if len(labels) < 2 or any(not lb or lb[0] == "-" or lb[-1] == "-" for lb in labels):
        return False
    if not labels[-1].isalpha() or not labels[-1].isascii():
        return False
    return "/../" not in path and "/./" not in path and not path.endswith("/..")


def text_ok(text, limit):
    cleaned = "".join(" " if ord(c) < 0x20 or ord(c) == 0x7F else c for c in text).strip()
    return cleaned == text and 0 < len(text.encode()) <= limit


def rule_ok(app_id, data_folders, rule):
    src, dst = rule.get("from"), rule.get("to")
    if not isinstance(src, str) or not isinstance(dst, str):
        return False
    folder = src == "" or src.endswith("/")
    if (src and not relative_path_ok(src, folder, folder)) or not relative_path_ok(dst, folder):
        return False
    if len(src.encode()) > LIMITS["rule"] or len(dst.encode()) > LIMITS["rule"]:
        return False
    return dst.startswith(f"apps/{app_id}/") or any(dst.startswith(d + "/") for d in data_folders)


def install_path(rules, entry):
    """Where a zip entry goes on the card (src/net/applist.cpp's
    app_install_path): None when no rule covers it. Backslashes, which
    some Windows zip tools write, separate folders as '/' does."""
    entry = entry.replace("\\", "/")
    for rule in rules:
        src, dst = rule["from"], rule["to"]
        if src == "" or src.endswith("/"):
            want = src.split("/")[:-1]
            have = entry.split("/")
            # A part "*" takes must be a plain name too, as the Wii checks it.
            if len(have) <= len(want) or any((not part_ok(h)) if w == "*" else w != h for w, h in zip(want, have)):
                continue
            rest = "/".join(have[len(want):])
            if rest.endswith("/") or not relative_path_ok(rest, False):
                return None
            path = dst + rest
        else:
            if entry != src:
                continue
            path = dst
        return path if len(path.encode()) <= MAX_CARD_PATH else None
    return None


def check_manifest(m, path):
    """The manifest's own fields, before anything is downloaded."""
    where = os.path.basename(path)
    def need(cond, why):
        if not cond:
            raise AppError(f"{where}: {why}")
    # RiftWii's own entry is the one exception, and only as a manifest's id:
    # no app can name it as its `newer` (the Wii leaves such an entry out).
    need(m.get("id") == RIFTWII_ID or id_ok(m.get("id", "")), "id must be a plain folder name (letters, digits, -_ .+()!), at most 47 bytes")
    need(os.path.splitext(where)[0] == m["id"], "the file must be named <id>.json")
    for key in ("name", "author", "description"):
        need(isinstance(m.get(key), str) and text_ok(m[key], LIMITS[key]), f"{key} must be plain text, at most {LIMITS[key]} bytes")
    need(m.get("category") in CATEGORIES, f"category must be one of {', '.join(CATEGORIES)}")
    if "license" in m:
        need(isinstance(m["license"], str) and text_ok(m["license"], LIMITS["license"]), "license is too long")
    need(isinstance(m.get("page"), str) and https_url_ok(m["page"], LIMITS["page"]), "page must be an https:// address")
    need(isinstance(m.get("platforms"), list) and 0 < len(m["platforms"]) <= 3 and len(set(m["platforms"])) ==
         len(m["platforms"]) and set(m["platforms"]) <= PLATFORMS, "platforms must list some of wii, vwii, mini, once each")
    if "controllers" in m:
        c = m["controllers"]
        need(isinstance(c, list) and 0 < len(c) <= len(CONTROLLERS) and all(isinstance(x, str) for x in c) and
             len(set(c)) == len(c) and set(c) <= set(CONTROLLERS),
             "controllers must list some of " + ", ".join(CONTROLLERS) + ", once each")
    if "released" in m.get("source", {}):
        need(re.fullmatch(r"\d{4}-\d{2}-\d{2}", m["source"]["released"]) is not None, "source.released is YYYY-MM-DD")
    if "newer" in m:
        need(id_ok(m["newer"]) and m["newer"] != m["id"], "newer must be another app's id")
    folders = m.get("data_folders", [])
    need(isinstance(folders, list) and len(folders) <= MAX_DATA_FOLDERS and all(data_folder_ok(f) for f in folders),
         "data_folders: at most 4 plain names, none of the folders the Wii, RiftWii or loaders own")
    src = m.get("source", {})
    need(("github" in src) != ("url" in src), "source needs exactly one of github or url")
    if "github" in src:
        need(re.fullmatch(r"[A-Za-z0-9\-_.]+/[A-Za-z0-9\-_.]+", src["github"]) is not None, "source.github is owner/repo")
        need(isinstance(src.get("asset"), str) and src["asset"], "source.asset names the release file (a pattern)")
        need(isinstance(src.get("prerelease", False), bool), "source.prerelease is true or false")
    else:
        need(https_url_ok(src["url"], LIMITS["url"], True), "source.url must be an http:// or https:// address")
        need(isinstance(src.get("version"), str) and text_ok(src["version"], LIMITS["version"]), "a url source needs its version")
    fmt = m.get("format", "zip")
    need(fmt in FORMATS, f"format must be one of {', '.join(sorted(FORMATS))}")
    rules = m.get("install", [])
    if fmt == "zip":
        need(isinstance(rules, list) and 0 < len(rules) <= MAX_RULES, "a zip needs 1 to 6 install rules")
        for rule in rules:
            need(rule_ok(m["id"], folders, rule),
                 f"install rule {rule} must write under apps/{m['id']}/ or a data folder, with plain path parts")
    else:
        need(not rules, "only a zip has install rules")


# ------------------------------------------------------------ downloads ---

def strong_etag(value):
    """The ETag when it is a strong one, else "": a weak ETag (W/...) may
    stay the same when the bytes change, and Last-Modified misses changes
    within its second (RFC 9110, 8.8), so neither proves a copy current."""
    value = (value or "").strip()
    return value if value.startswith('"') and value.endswith('"') and len(value) >= 2 else ""


class Unreachable(urllib.error.URLError):
    """A download that got no answer from its site. urllib's own message
    ("timed out", "Connection refused") names no address, so a store run
    with many apps could not tell which download failed; this one says.
    It stays a URLError, so callers that keep a saved copy still catch it."""

    def __init__(self, url, reason):
        super().__init__(reason)
        self.url = url

    def __str__(self):
        return f"{self.url} could not be reached ({self.reason})"


def fetch(url, token=None, accept=None, validators=None, answer=None):
    """GET `url`. With `validators` (a cached copy's strong ETag), a 304
    returns None: the copy is still the file. `answer` receives the
    response's strong ETag, if it has one."""
    req = urllib.request.Request(url, headers={"User-Agent": "riftwii-app-list"})
    if token and url.startswith("https://api.github.com/"):
        req.add_header("Authorization", f"Bearer {token}")
    if accept:
        req.add_header("Accept", accept)
    for header, value in (validators or {}).items():
        req.add_header(header, value)
    try:
        with urllib.request.urlopen(req, timeout=120) as r:
            data = r.read(MAX_DOWNLOAD + 1)
            if answer is not None:
                answer["If-None-Match"] = strong_etag(r.headers.get("ETag"))
    except urllib.error.HTTPError as e:
        if e.code == 304 and validators:
            # If-None-Match compares weakly: a 304 proves the copy current
            # only when it carries the same strong ETag. Anything else is
            # asked again with no condition.
            sent = validators.get("If-None-Match", "")
            if sent and strong_etag(e.headers.get("ETag")) == sent:
                return None
            return fetch(url, token, accept, None, answer)
        raise
    except (urllib.error.URLError, OSError, http.client.HTTPException) as e:
        # A refused or timed-out connection, or one cut off mid-file: a
        # chunked reply cut short raises http.client.IncompleteRead, which
        # is no OSError, and would otherwise end the whole run.
        raise Unreachable(url, getattr(e, "reason", e)) from e
    if len(data) > MAX_DOWNLOAD:
        raise AppError(f"{url}: bigger than {MAX_DOWNLOAD >> 20} MB")
    return data


def github_release(repo, tag, token):
    path = f"releases/tags/{tag}" if tag else "releases/latest"
    return json.loads(fetch(f"https://api.github.com/repos/{repo}/{path}", token))


# Tags that name a place rather than a version: the release under them is
# rebuilt whenever its author likes, so `update` never moves an app to one.
MOVING_TAGS = {"latest", "nightly", "continuous", "current", "dev", "development", "edge", "main", "master"}


def moving_release(release):
    return release["tag_name"].strip().lower() in MOVING_TAGS


def pick_release(listing, prerelease_ok, pinned_tag=None):
    """The release to pin from a GitHub release listing, in GitHub's order
    (newest first): the first that is no draft, no moving release and no
    pre-release unless the manifest asks for them. Reaching the app's
    pinned release first keeps it there: an app never goes back."""
    for release in listing:
        if pinned_tag is not None and release["tag_name"] == pinned_tag:
            return release
        if release.get("draft") or moving_release(release):
            continue
        if release.get("prerelease") and not prerelease_ok:
            continue
        return release
    return None


def newest_release(src, token, pinned_tag=None):
    """The release `update` pins: GitHub's latest full release, or with
    "prerelease": true the newest one of any kind (a nightly fork's, each
    under its own tag so earlier pins stay downloadable). When an author
    marks a moving release as the latest (Mini vMac Wii's "latest", 2026-12),
    the newest release with a version tag is used instead. Publish dates
    can't order releases: WiiMC's were all published again on one day."""
    repo = src["github"]
    if not src.get("prerelease"):
        try:
            latest = github_release(repo, None, token)
        except urllib.error.HTTPError as e:
            if e.code != 404:  # 404: the repository has no full release
                raise
            latest = None
        if latest is not None and not moving_release(latest):
            return latest
    listing = json.loads(fetch(f"https://api.github.com/repos/{repo}/releases?per_page=30", token))
    release = pick_release(listing, bool(src.get("prerelease")), pinned_tag)
    if release is None:
        raise AppError(f"{repo}: no release with a version tag")
    return release


def release_asset(release, pattern, where):
    hits = [a for a in release.get("assets", []) if fnmatch.fnmatchcase(a["name"], pattern)]
    if len(hits) != 1:
        names = ", ".join(a["name"] for a in release.get("assets", []))
        raise AppError(f"{where}: {len(hits)} release files match {pattern!r} (files: {names})")
    return hits[0]


def cache_paths(url, cache, stamp=None):
    """Where `url`'s saved copy and its validators are kept."""
    name = hashlib.sha256(f"{url} {stamp or ''}".encode()).hexdigest()[:24]
    path = os.path.join(cache, name)
    return path, path + ".validators.json"


def cached_download(url, cache, stamp=None, fresh=False):
    """The file at `url`, from the cache when it is still the same file:
    for a GitHub release file, `stamp` (its asset id and update time, from
    the API) is part of the cache key; anything else is reused only when
    the server confirms its strong ETag, and downloaded again otherwise, so
    a file replaced at the same address fails its pin instead of passing on
    old bytes. A site that cannot be reached at all (refused, timed out)
    keeps its cached copy: some sites turn away GitHub's build machines,
    and the caller still checks the copy against the app's pin. With
    `fresh`, the copy is not used: the file is downloaded again."""
    os.makedirs(cache, exist_ok=True)
    path, meta_path = cache_paths(url, cache, stamp)
    if os.path.exists(path) and not fresh:
        if stamp:
            return open(path, "rb").read()
        validators = {}
        if os.path.exists(meta_path):
            etag = strong_etag(json.load(open(meta_path, encoding="utf-8")).get("If-None-Match"))
            if etag:
                validators = {"If-None-Match": etag}
        answer = {}
        try:
            data = fetch(url, validators=validators or None, answer=answer)
        except urllib.error.HTTPError:
            raise  # the site answered: a missing or refused file fails
        except (urllib.error.URLError, OSError) as e:
            print(f"  {url} could not be reached ({getattr(e, 'reason', e)}): using the copy downloaded before",
                  file=sys.stderr)
            return open(path, "rb").read()
        if data is None:
            return open(path, "rb").read()
    else:
        answer = {}
        data = fetch(url, answer=answer)
    with open(path, "wb") as f:
        f.write(data)
    with open(meta_path, "w", encoding="utf-8") as f:
        json.dump(answer, f)
    return data


# Seconds before a download that failed its pin is asked for again. Small
# shared hosts can answer a burst of downloads from GitHub's build machines
# with a robot check or a cut-off file (on 2026-12-06 fifteen files from two
# unrelated sites failed at once and passed on the next run), so one more
# try tells a hiccup from a file that really changed.
PIN_RETRY_PAUSE = 20


def describe_download(data):
    """What a download that failed its pin was, for the error: its size,
    whether it looks like a zip file or a web page, and its first bytes
    (printable ASCII only, as the site's bytes are untrusted)."""
    start = data[:40]
    if not data:
        kind = "empty"
    elif start.startswith(b"PK\x03\x04"):
        kind = "a zip file"
    elif re.match(rb"\s*<(!doctype|html|head|\?xml)", start, re.IGNORECASE):
        kind = "a web page"
    else:
        kind = "not a zip file"
    shown = "".join(chr(b) if 32 <= b < 127 else "." for b in start)
    return f"{len(data)} bytes, {kind}, starting {shown!r}"


def pinned_download(url, cache, stamp, pinned, where):
    """The file at `url`, which must have the sha256 `pinned`. A mismatch is
    downloaded once more, past the cache; a second mismatch fails, says what
    came back and drops the saved copy, so only a file that matched its pin
    is kept for the next run."""
    path, meta_path = cache_paths(url, cache, stamp)
    # A GitHub file's saved copy is used without asking the site, so a bad
    # one is no site hiccup: it is downloaded again with no pause.
    from_saved_copy = bool(stamp) and os.path.exists(path)
    data = cached_download(url, cache, stamp)
    if hashlib.sha256(data).hexdigest() == pinned:
        return data
    first = describe_download(data)
    if from_saved_copy:
        print(f"  {where}: the saved copy is not the approved file ({first}); downloading it again",
              file=sys.stderr)
    else:
        print(f"  {where}: the download is not the approved file ({first}); "
              f"trying again in {PIN_RETRY_PAUSE} seconds", file=sys.stderr)
        time.sleep(PIN_RETRY_PAUSE)
    try:
        data = cached_download(url, cache, stamp, fresh=True)
    except (urllib.error.URLError, OSError) as e:
        drop_saved_copy(path, meta_path)
        raise AppError(f"{where}: the download is not the approved file (it is {first}), "
                       f"and asking again failed: {e}")
    digest = hashlib.sha256(data).hexdigest()
    if digest != pinned:
        drop_saved_copy(path, meta_path)
        raise AppError(f"{where}: the download is not the approved file, twice (sha256 {digest}, "
                       f"pinned {pinned}; it is {describe_download(data)})")
    return data


def drop_saved_copy(path, meta_path):
    for name in (path, meta_path):
        if os.path.exists(name):
            os.remove(name)


def asset_stamp(asset):
    return f"{asset.get('id')}-{asset.get('updated_at')}"


# ------------------------------------------------------------- commands ---

def load_manifests(folder, only=None):
    out = []
    for name in sorted(os.listdir(folder)):
        if not name.endswith(".json"):
            continue
        path = os.path.join(folder, name)
        m = json.load(open(path, encoding="utf-8"))
        if only and m.get("id") not in only:
            continue
        out.append((path, m))
    return out


def cmd_update(args):
    token = os.environ.get("GITHUB_TOKEN")
    changed = 0
    skipped = 0
    for path, m in load_manifests(args.manifests, set(args.ids) or None):
        src = m.get("source", {})
        if "github" not in src:
            continue
        pin = m.get("pin", {})
        # One app's problem (a deleted repository, a release without its
        # file, a garbled reply) leaves that app on its pin and the others
        # still move.
        try:
            release = newest_release(src, token, pin.get("tag"))
            asset = release_asset(release, src["asset"], os.path.basename(path))
            data = cached_download(asset["browser_download_url"], args.cache, asset_stamp(asset))
        except (AppError, OSError, ValueError) as e:
            skipped += 1
            print(f"{m['id']}: left on {pin.get('tag', 'no pin')}: {e}", file=sys.stderr)
            continue
        sha = hashlib.sha256(data).hexdigest()
        if pin.get("tag") == release["tag_name"] and pin.get("sha256") == sha:
            continue
        # The same tag with another file: its author replaced the file in
        # place, and the old pin would fail every download from now on.
        how = "file replaced in" if pin.get("tag") == release["tag_name"] else "pinned"
        m["pin"] = {"tag": release["tag_name"], "sha256": sha}
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            json.dump(m, f, indent=2, ensure_ascii=False)
            f.write("\n")
        changed += 1
        print(f"{m['id']}: {how} {release['tag_name']} ({asset['name']}, {len(data)} bytes)")
    print(f"{changed} app(s) moved to a new file, {skipped} left as they were after a problem")


def own_icon(path, where):
    """The icon kept beside the manifest (apps/<id>.png), or None.

    For an app whose download has no icon RiftWii can take (a 7z, rar or
    tar file, or a zip without one), or whose own icon needs replacing. It
    must be a Homebrew Channel icon: a PNG of 128 x 48, at most MAX_ICON.
    """
    icon_path = os.path.splitext(path)[0] + ".png"
    if not os.path.isfile(icon_path):
        return None
    if os.path.getsize(icon_path) > MAX_ICON:
        raise AppError(f"{where}: {os.path.basename(icon_path)} is over {MAX_ICON} bytes")
    with open(icon_path, "rb") as f:
        icon = f.read()
    # The PNG signature, then IHDR's width and height (big-endian).
    name = os.path.basename(icon_path)
    problem = png_problem(icon)
    if problem:
        raise AppError(f"{where}: {name} is not a whole PNG ({problem})")
    width = int.from_bytes(icon[16:20], "big")
    height = int.from_bytes(icon[20:24], "big")
    if (width, height) != (128, 48):
        raise AppError(f"{where}: {name} is {width} x {height}; a Homebrew Channel icon is 128 x 48")
    return icon


def png_problem(data):
    """What keeps `data` from being a whole PNG, or None.

    Every chunk's length and CRC, IHDR first, a palette for a palette
    image, the image data present and unpacking to the size IHDR gives,
    and IEND last: the Wii's decoder refuses a file that stops early.
    """
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        return "no PNG signature"
    at, header, idat, palette, ended = 8, None, b"", False, False
    while at < len(data):
        if ended:
            return "data after IEND"
        if len(data) - at < 12:
            return "it ends inside a chunk"
        length = int.from_bytes(data[at:at + 4], "big")
        kind = data[at + 4:at + 8]
        if length > len(data) - at - 12:
            return "it ends inside a chunk"
        body = data[at + 8:at + 8 + length]
        crc = int.from_bytes(data[at + 8 + length:at + 12 + length], "big")
        if zlib.crc32(kind + body) != crc:
            return f"the {kind.decode('latin-1')} chunk is damaged"
        if header is None and kind != b"IHDR":
            return "it does not start with IHDR"
        if kind == b"IHDR":
            if header is not None or length != 13:
                return "a bad IHDR"
            header = body
        elif kind == b"PLTE":
            palette = True
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            ended = True
        at += 12 + length
    if not ended:
        return "no IEND"
    if not idat:
        return "no image data"
    width = int.from_bytes(header[0:4], "big")
    height = int.from_bytes(header[4:8], "big")
    depth, colour, interlace = header[8], header[9], header[12]
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(colour)
    if channels is None or depth not in (1, 2, 4, 8, 16) or interlace > 1:
        return "an unsupported kind of PNG"
    if colour == 3 and not palette:
        return "a palette image without a palette"
    try:
        pixels = zlib.decompress(idat)
    except zlib.error:
        return "its image data does not unpack"
    # Each row: a filter byte, then its samples. An interlaced image's
    # seven passes are smaller and not counted here.
    expected = height * (1 + (width * channels * depth + 7) // 8)
    if interlace == 0 and len(pixels) != expected:
        return f"its image data unpacks to {len(pixels)} bytes, not {expected}"
    return None


def build_one(path, m, token, cache, icons):
    """The app's apps.json record, after checking its download."""
    check_manifest(m, path)
    where = os.path.basename(path)
    src = m["source"]
    pin = m.get("pin", {})
    if not re.fullmatch(r"[0-9a-f]{64}", pin.get("sha256", "")):
        raise AppError(f"{where}: no approved pin (run update, or add pin.sha256 for a url source)")
    if "github" in src:
        release = github_release(src["github"], pin.get("tag"), token)
        asset = release_asset(release, src["asset"], where)
        url = asset["browser_download_url"]
        stamp = asset_stamp(asset)
        version = m.get("version") or release["tag_name"].lstrip("vV")
        released = (release.get("published_at") or "")[:10]
    else:
        url, version, released = src["url"], src["version"], src.get("released", "")
        stamp = None
    if not https_url_ok(url, LIMITS["url"], True):
        raise AppError(f"{where}: the download address {url} breaks the address rule")
    data = pinned_download(url, cache, stamp, pin["sha256"], where)
    digest = pin["sha256"]
    fmt = m.get("format", "zip")
    download = {"url": url, "format": fmt, "size": len(data), "sha256": digest}
    if fmt == "zip":
        files, unpacked, targets = 0, 0, set()
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            for info in z.infolist():
                if info.is_dir():
                    continue
                target = install_path(m["install"], info.filename)
                if target is None:
                    continue
                if target.lower() in targets:
                    raise AppError(f"{where}: two entries install to {target}")
                targets.add(target.lower())
                files += 1
                unpacked += info.file_size
            if not any(t in (f"apps/{m['id']}/boot.dol".lower(), f"apps/{m['id']}/boot.elf".lower()) for t in targets):
                raise AppError(f"{where}: the install puts no boot.dol or boot.elf in apps/{m['id']}/")
            if files > MAX_FILES or unpacked > MAX_UNPACKED:
                raise AppError(f"{where}: {files} files, {unpacked} bytes: over the Wii's limits")
            download.update({"files": files, "unpacked_size": unpacked})
            icon_entry = m.get("icon_in_zip")
            if not icon_entry:
                own = [n for n in z.namelist() if install_path(m["install"], n) == f"apps/{m['id']}/icon.png"]
                icon_entry = own[0] if own else None
            # Sized before it is read: a zip can claim a small file that
            # unpacks to gigabytes.
            icon = None
            if icon_entry and z.getinfo(icon_entry).file_size <= MAX_ICON:
                with z.open(icon_entry) as entry:
                    icon = entry.read(MAX_ICON + 1)
    else:
        icon = None
    # An icon beside the manifest wins over the download's.
    icon = own_icon(path, where) or icon
    record = {
        "id": m["id"], "name": m["name"], "author": m["author"], "version": version, "released": released,
        "category": m["category"], "description": m["description"], "page": m["page"],
        "platforms": m["platforms"], "download": download,
    }
    if not text_ok(version, LIMITS["version"]):
        raise AppError(f"{where}: version {version!r} is too long; set version in the manifest")
    for key in ("license", "newer", "data_folders", "controllers"):
        if key in m:
            record[key] = m[key]
    if fmt == "zip":
        record["install"] = m["install"]
    if icon and len(icon) <= MAX_ICON and icon[:8] == b"\x89PNG\r\n\x1a\n":
        # Percent-encoded: an id may hold a space, which the Wii refuses
        # in an address.
        record["icon"] = ICON_BASE + urllib.parse.quote(m["id"], safe="") + ".png"
        if icons:
            with open(os.path.join(icons, m["id"] + ".png"), "wb") as f:
                f.write(icon)
    return record


def cmd_build(args, write=True):
    token = os.environ.get("GITHUB_TOKEN")
    out = getattr(args, "out", None)
    icons = os.path.join(out, "icons") if write else None
    if icons:
        os.makedirs(icons, exist_ok=True)
    apps, failures = [], []
    seen = set()
    for path, m in load_manifests(args.manifests):
        try:
            record = build_one(path, m, token, args.cache, icons)
        except (AppError, OSError, zipfile.BadZipFile, KeyError, ValueError) as e:
            # A network error says nothing about which app it was for.
            where = os.path.basename(path)
            message = str(e)
            if not message.startswith(where):
                message = f"{where}: {message}"
            failures.append(message)
            continue
        if record["id"].lower() in seen:
            failures.append(f"{record['id']}: a second app with this id")
            continue
        seen.add(record["id"].lower())
        apps.append(record)
    known = {a["id"] for a in apps}
    for a in apps:
        if "newer" in a and a["newer"] not in known:
            failures.append(f"{a['id']}: newer names {a['newer']}, which is not on the list")
    apps.sort(key=lambda a: (CATEGORIES.index(a["category"]), a["name"].lower()))
    listing = {"schema": SCHEMA, "apps": apps}
    text = json.dumps(listing, ensure_ascii=False, separators=(",", ":"))
    if write:
        with open(os.path.join(out, "apps.json"), "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    if args.check_tool:
        # The Wii's own parser reads the list back: every app must stay.
        result = subprocess.run([args.check_tool], input=text.encode(), capture_output=True)
        print(result.stdout.decode(errors="replace").strip())
        if result.returncode != 0:
            failures.append("the Wii's parser left apps out: " + result.stderr.decode(errors="replace").strip())
    print(f"{len(apps)} app(s) listed, {len(failures)} problem(s)")
    for f in failures:
        print("  " + f, file=sys.stderr)
    return 1 if failures else 0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--cache", default=".app-cache")
    p.add_argument("--check-tool", help="build-host/app_list_check, to read the list back as the Wii does")
    sub = p.add_subparsers(dest="cmd", required=True)
    u = sub.add_parser("update")
    u.add_argument("manifests")
    u.add_argument("ids", nargs="*")
    b = sub.add_parser("build")
    b.add_argument("manifests")
    b.add_argument("out")
    c = sub.add_parser("check")
    c.add_argument("manifests")
    args = p.parse_args()
    if args.cmd == "update":
        cmd_update(args)
        return 0
    return cmd_build(args, write=args.cmd == "build")


if __name__ == "__main__":
    sys.exit(main())
