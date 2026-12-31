# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run with python3 tests/app_list_tests.py from any directory."""
import email.message
import importlib.util
import io
import re
import tempfile
import unittest
import urllib.error
import zlib
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("app_list", REPO / "tools/app_list.py")
app_list = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(app_list)


def _opaque(tag):
    return tag[2:] if tag.startswith("W/") else tag


class FakeServer:
    """Stands in for urlopen: serves `body` with `etag`, and answers an
    If-None-Match that matches weakly (RFC 9110 13.1.2: W/"x" matches "x")
    with a 304 that carries its current ETag, as a real server may."""

    def __init__(self, body, etag=""):
        self.body, self.etag, self.requests = body, etag, []

    def _headers(self):
        h = email.message.Message()
        if self.etag:
            h["ETag"] = self.etag
        return h

    def __call__(self, req, timeout=None):
        sent = req.get_header("If-none-match") or ""
        self.requests.append(sent)
        if sent and self.etag and _opaque(sent) == _opaque(self.etag):
            raise urllib.error.HTTPError(req.full_url, 304, "Not Modified", self._headers(), None)
        server = self

        class Response(io.BytesIO):
            headers = server._headers()

            def __enter__(self):
                return self

            def __exit__(self, *exc):
                return False

        return Response(self.body)


class CacheTests(unittest.TestCase):
    def setUp(self):
        self.cache = tempfile.TemporaryDirectory()
        self.real_urlopen = app_list.urllib.request.urlopen

    def tearDown(self):
        app_list.urllib.request.urlopen = self.real_urlopen
        self.cache.cleanup()

    def download(self, server, stamp=None):
        app_list.urllib.request.urlopen = server
        return app_list.cached_download("https://example.com/app.zip", self.cache.name, stamp)

    def test_strong_etag_confirmed_reuses_the_copy(self):
        server = FakeServer(b"one", '"abc"')
        self.assertEqual(self.download(server), b"one")
        server.body = b"never sent"
        self.assertEqual(self.download(server), b"one")
        self.assertEqual(server.requests[-1], '"abc"')

    def test_changed_file_is_downloaded_again(self):
        server = FakeServer(b"one", '"abc"')
        self.download(server)
        server.body, server.etag = b"two", '"def"'
        self.assertEqual(self.download(server), b"two")

    def test_weak_etag_is_never_trusted(self):
        # A weak ETag may stay the same when the bytes change.
        server = FakeServer(b"one", 'W/"abc"')
        self.download(server)
        server.body = b"two"
        self.assertEqual(self.download(server), b"two")
        self.assertEqual(server.requests[-1], "")

    def test_strong_to_weak_304_is_not_trusted(self):
        # The server's ETag turns weak with the same value: it answers the
        # old strong one with 304 (weak comparison), but the bytes changed.
        server = FakeServer(b"one", '"abc"')
        self.download(server)
        server.body, server.etag = b"two", 'W/"abc"'
        self.assertEqual(self.download(server), b"two")
        self.assertEqual(server.requests[-2:], ['"abc"', ""])

    def test_no_etag_means_a_fresh_download(self):
        # Last-Modified alone misses changes within its second.
        server = FakeServer(b"one")
        self.download(server)
        server.body = b"two"
        self.assertEqual(self.download(server), b"two")

    def test_unreachable_site_keeps_the_copy(self):
        server = FakeServer(b"one")
        self.download(server)

        def refused(request, timeout=None):
            raise app_list.urllib.error.URLError(ConnectionRefusedError(111, "Connection refused"))

        self.assertEqual(self.download(refused), b"one")

    def test_unreachable_site_without_a_copy_fails(self):
        def refused(request, timeout=None):
            raise app_list.urllib.error.URLError(ConnectionRefusedError(111, "Connection refused"))

        with self.assertRaises(app_list.urllib.error.URLError):
            self.download(refused)

    def test_a_timeout_names_the_address(self):
        # urlopen raises a bare TimeoutError when a read stalls, and its
        # message is only "timed out".
        def stalled(request, timeout=None):
            raise TimeoutError("timed out")

        with self.assertRaises(app_list.urllib.error.URLError) as caught:
            self.download(stalled)
        self.assertEqual(str(caught.exception), "https://example.com/app.zip could not be reached (timed out)")

        server = FakeServer(b"one")
        self.download(server)
        self.assertEqual(self.download(stalled), b"one")

    def test_a_reply_cut_short_names_the_address(self):
        # A chunked reply that stops mid-file raises IncompleteRead, an
        # HTTPException rather than an OSError.
        def cut_short(request, timeout=None):
            raise app_list.http.client.IncompleteRead(b"par", 10)

        with self.assertRaises(app_list.urllib.error.URLError) as caught:
            self.download(cut_short)
        self.assertIn("https://example.com/app.zip could not be reached", str(caught.exception))

        server = FakeServer(b"one")
        self.download(server)
        self.assertEqual(self.download(cut_short), b"one")

    def test_missing_file_is_not_hidden_by_the_copy(self):
        server = FakeServer(b"one")
        self.download(server)

        def gone(request, timeout=None):
            raise app_list.urllib.error.HTTPError(request.full_url, 404, "Not Found", {}, None)

        with self.assertRaises(app_list.urllib.error.HTTPError):
            self.download(gone)

    def test_github_stamp_keys_the_cache(self):
        server = FakeServer(b"one")
        self.assertEqual(self.download(server, "1-2026-11-01"), b"one")
        server.body = b"two"
        self.assertEqual(self.download(server, "1-2026-11-01"), b"one")
        self.assertEqual(self.download(server, "2-2026-11-23"), b"two")


class PinTests(unittest.TestCase):
    """A download that fails its pin is asked for once more, past the cache."""

    GOOD = b"PK\x03\x04 the approved zip"
    PINNED = app_list.hashlib.sha256(GOOD).hexdigest()

    def setUp(self):
        self.cache = tempfile.TemporaryDirectory()
        self.real_urlopen = app_list.urllib.request.urlopen
        self.real_pause = app_list.PIN_RETRY_PAUSE
        app_list.PIN_RETRY_PAUSE = 0

    def tearDown(self):
        app_list.urllib.request.urlopen = self.real_urlopen
        app_list.PIN_RETRY_PAUSE = self.real_pause
        self.cache.cleanup()

    def download(self, bodies, stamp=None):
        """Serves `bodies` one per request, the last one from then on; an
        exception in `bodies` is raised instead."""
        served = []

        def urlopen(request, timeout=None):
            body = bodies[min(len(served), len(bodies) - 1)]
            served.append(body)
            if isinstance(body, Exception):
                raise body
            return FakeServer(body)(request, timeout)

        app_list.urllib.request.urlopen = urlopen
        data = app_list.pinned_download("https://example.com/app.zip", self.cache.name, stamp,
                                        self.PINNED, "app.json")
        return data, len(served)

    def test_a_hiccup_passes_on_the_second_try(self):
        self.assertEqual(self.download([b"<html>robot check</html>", self.GOOD]), (self.GOOD, 2))

    def test_the_approved_file_is_asked_for_once(self):
        self.assertEqual(self.download([self.GOOD]), (self.GOOD, 1))

    def test_a_changed_file_fails_and_says_what_came_back(self):
        with self.assertRaises(app_list.AppError) as caught:
            self.download([b"<!DOCTYPE html><p>Checking your browser\x00"])
        message = str(caught.exception)
        self.assertIn("twice", message)
        self.assertIn("a web page", message)
        self.assertIn("'<!DOCTYPE html><p>Checking your browser.'", message)
        # The failed file is not kept for the next run.
        self.assertEqual(list(Path(self.cache.name).iterdir()), [])

    def test_a_network_failure_on_the_retry_keeps_the_first_description(self):
        refused = urllib.error.URLError(ConnectionRefusedError(111, "Connection refused"))
        with self.assertRaises(app_list.AppError) as caught:
            self.download([b"<html>robot check</html>", refused])
        message = str(caught.exception)
        self.assertIn("a web page", message)
        self.assertIn("asking again failed", message)
        self.assertEqual(list(Path(self.cache.name).iterdir()), [])

    def test_a_bad_saved_github_copy_has_no_pause(self):
        stamp = "1-2026-12-06"
        app_list.urllib.request.urlopen = FakeServer(b"cut off")
        app_list.cached_download("https://example.com/app.zip", self.cache.name, stamp)
        app_list.PIN_RETRY_PAUSE = 3600  # a pause would hang the test
        self.assertEqual(self.download([self.GOOD], stamp), (self.GOOD, 1))

    def test_describe_download(self):
        self.assertEqual(app_list.describe_download(b""), "0 bytes, empty, starting ''")
        self.assertIn("a zip file", app_list.describe_download(self.GOOD))
        self.assertIn("not a zip file", app_list.describe_download(b"\x1f\x8b gzip"))


class RuleTests(unittest.TestCase):
    def test_reserved_ids(self):
        self.assertFalse(app_list.id_ok("RiftWii"))
        self.assertTrue(app_list.id_ok("snes9xgx"))

    def test_reserved_folders_are_the_wiis(self):
        # The list RiftWii itself goes by: a folder on one and not on the
        # other would publish an entry the Wii leaves out.
        source = (REPO / "src/data/reservedfolders.cpp").read_text(encoding="utf-8")
        table = source.split("kReservedFolders[] = {", 1)[1].split("};", 1)[0]
        self.assertEqual(set(re.findall(r'"([^"]+)"', table)), app_list.RESERVED)
        for folder in ("ctgpr", "controllers", "config", "usb-loader", "music", "Riftwii"):
            self.assertFalse(app_list.data_folder_ok(folder))
        self.assertTrue(app_list.data_folder_ok("snes9xgx"))

    def test_riftwii_only_as_its_own_manifest(self):
        # RiftWii's own entry may use the id; no app may name it as `newer`.
        self.assertFalse(app_list.id_ok("riftwii"))
        manifest = {"id": "riftwii", "name": "RiftWii", "author": "RiftWii contributors",
                    "description": "A loader.", "category": "loaders", "page": "https://riftwii.com/",
                    "platforms": ["wii"], "source": {"github": "a/b", "asset": "*.zip"},
                    "install": [{"from": "apps/riftwii/", "to": "apps/riftwii/"}]}
        app_list.check_manifest(manifest, "riftwii.json")
        other = dict(manifest, id="snes9xgx", newer="riftwii",
                     install=[{"from": "apps/snes9xgx/", "to": "apps/snes9xgx/"}])
        with self.assertRaises(app_list.AppError):
            app_list.check_manifest(other, "snes9xgx.json")

    def test_trailing_dots_and_spaces(self):
        self.assertFalse(app_list.part_ok("boot.dol."))
        self.assertFalse(app_list.part_ok("boot.dol "))
        self.assertFalse(app_list.part_ok("..."))
        self.assertTrue(app_list.part_ok("boot.dol"))

    def test_hosts(self):
        self.assertFalse(app_list.https_url_ok("https://0x7f.0x0.0x0.1/a.zip", 300))
        self.assertFalse(app_list.https_url_ok("https://2130706433/a.zip", 300))
        self.assertTrue(app_list.https_url_ok("https://github.com/a/b.zip", 300))

    def test_backslashes_separate_folders(self):
        rules = [{"from": "apps/x/", "to": "apps/x/"}]
        self.assertEqual(app_list.install_path(rules, "apps\\x\\boot.dol"), "apps/x/boot.dol")
        self.assertIsNone(app_list.install_path(rules, "apps/x/a\\..\\b"))

    def test_install_path_wildcard(self):
        rules = [{"from": "*/wii/gcmm/", "to": "apps/gcmm/"}]
        self.assertEqual(app_list.install_path(rules, "gcmm_1.5.2/wii/gcmm/boot.dol"), "apps/gcmm/boot.dol")
        self.assertIsNone(app_list.install_path(rules, "wii/gcmm/boot.dol"))
        # What "*" takes is checked as a written part is.
        self.assertIsNone(app_list.install_path(rules, "../wii/gcmm/boot.dol"))
        self.assertIsNone(app_list.install_path(rules, "./wii/gcmm/boot.dol"))
        self.assertIsNone(app_list.install_path(rules, "..\\wii\\gcmm\\boot.dol"))



def _chunk(kind, body):
    return len(body).to_bytes(4, "big") + kind + body + zlib.crc32(kind + body).to_bytes(4, "big")


def _png(width, height):
    """A whole RGBA PNG of that size, every pixel clear."""
    header = width.to_bytes(4, "big") + height.to_bytes(4, "big") + b"\x08\x06\x00\x00\x00"
    rows = (b"\x00" + b"\x00" * width * 4) * height
    return (b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", header) + _chunk(b"IDAT", zlib.compress(rows)) +
            _chunk(b"IEND", b""))


class OwnIconTests(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.manifest = Path(self.folder.name) / "x.json"
        self.icon = Path(self.folder.name) / "x.png"

    def tearDown(self):
        self.folder.cleanup()

    def test_no_file_means_no_icon(self):
        self.assertIsNone(app_list.own_icon(str(self.manifest), "x.json"))

    def test_a_homebrew_channel_icon_is_taken(self):
        self.icon.write_bytes(_png(128, 48))
        self.assertEqual(app_list.own_icon(str(self.manifest), "x.json"), _png(128, 48))

    def test_other_sizes_and_non_pngs_are_refused(self):
        self.icon.write_bytes(_png(256, 96))
        with self.assertRaises(app_list.AppError):
            app_list.own_icon(str(self.manifest), "x.json")
        self.icon.write_bytes(b"GIF89a" + b"\x00" * 40)
        with self.assertRaises(app_list.AppError):
            app_list.own_icon(str(self.manifest), "x.json")

    def test_a_cut_or_damaged_png_is_refused(self):
        whole = _png(128, 48)
        cut = whole[:-12]  # no IEND
        damaged = bytearray(whole)
        damaged[40] ^= 0xFF  # inside IDAT: its CRC no longer matches
        header_only = whole[:33]
        short_data = (whole[:33] + _chunk(b"IDAT", zlib.compress(b"\x00" * 10)) + _chunk(b"IEND", b""))
        for data in (cut, bytes(damaged), header_only, short_data):
            self.icon.write_bytes(data)
            with self.assertRaises(app_list.AppError):
                app_list.own_icon(str(self.manifest), "x.json")

    def test_a_file_over_the_cap_is_refused(self):
        self.icon.write_bytes(_png(128, 48) + b"\x00" * app_list.MAX_ICON)
        with self.assertRaises(app_list.AppError):
            app_list.own_icon(str(self.manifest), "x.json")


def release(tag, published="2026-12-01T10:00:00Z", updated=None, draft=False, prerelease=False):
    return {"tag_name": tag, "draft": draft, "prerelease": prerelease, "published_at": published,
            "assets": [{"name": "app.zip", "updated_at": updated or published}]}


class PickRelease(unittest.TestCase):
    def test_newest_full_release(self):
        listing = [release("v2"), release("v1")]
        self.assertEqual(app_list.pick_release(listing, False)["tag_name"], "v2")

    def test_a_release_called_latest_is_skipped(self):
        # Mini vMac Wii (2026-12): "latest", marked Latest on GitHub and
        # rebuilt under the same tag, listed before v1.1.0.
        listing = [release("latest"), release("v1.1.0")]
        self.assertEqual(app_list.pick_release(listing, False)["tag_name"], "v1.1.0")
        for tag in ("Nightly", "continuous", "dev"):
            self.assertTrue(app_list.moving_release(release(tag)), tag)
        for tag in ("v1.0", "Update4", "alpha0.807", "20261217"):
            self.assertFalse(app_list.moving_release(release(tag)), tag)

    def test_drafts_and_prereleases(self):
        listing = [release("v4", draft=True), release("v3-nightly.5", prerelease=True), release("v2")]
        self.assertEqual(app_list.pick_release(listing, False)["tag_name"], "v2")
        self.assertEqual(app_list.pick_release(listing, True)["tag_name"], "v3-nightly.5")

    def test_an_app_never_goes_back(self):
        listing = [release("latest"), release("v2", prerelease=True), release("v1"), release("v0")]
        self.assertEqual(app_list.pick_release(listing, False, "v1")["tag_name"], "v1")
        self.assertEqual(app_list.pick_release(listing, False, "v0")["tag_name"], "v1")
        # Already on a moving release (pinned before this rule): stays there.
        self.assertEqual(app_list.pick_release(listing, False, "latest")["tag_name"], "latest")

    def test_nothing_to_pin(self):
        self.assertIsNone(app_list.pick_release([release("latest"), release("nightly")], True))

if __name__ == "__main__":
    unittest.main()
