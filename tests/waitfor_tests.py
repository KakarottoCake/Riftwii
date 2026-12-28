# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""tools/dolphin/waitfor.py: it stops at the line, at the program's end and at the limit."""
import contextlib
import importlib.util
import io
import os
import re
import socket
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("waitfor", REPO / "tools/dolphin/waitfor.py")
waitfor = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(waitfor)


class FakeTime:
    def __init__(self):
        self.now = 0.0

    def clock(self):
        return self.now

    def sleep(self, seconds):
        self.now += seconds


class WaitForTests(unittest.TestCase):
    def wait(self, happened, running, limit=60):
        time = FakeTime()
        return waitfor.wait_for(lambda: happened(time.now), 1, limit, time.clock, time.sleep,
                                lambda pid: running(time.now))

    def test_stops_soon_after_it_happened(self):
        code, seconds = self.wait(lambda now: now >= 7, lambda now: True)
        self.assertEqual(code, waitfor.HAPPENED)
        self.assertLess(seconds, 7.5)

    def test_stops_when_the_program_ends(self):
        code, seconds = self.wait(lambda now: False, lambda now: now < 5)
        self.assertEqual(code, waitfor.ENDED)
        self.assertLess(seconds, 5.5)

    def test_a_last_line_before_the_end_counts(self):
        code, _ = self.wait(lambda now: now >= 5, lambda now: now < 5)
        self.assertEqual(code, waitfor.HAPPENED)

    def test_stops_at_the_limit(self):
        code, seconds = self.wait(lambda now: False, lambda now: True, limit=30)
        self.assertEqual(code, waitfor.TIME_LIMIT)
        self.assertGreaterEqual(seconds, 30)
        self.assertLess(seconds, 31)

    def test_finds_a_line_in_a_log(self):
        pattern = re.compile(rb"guiscript: done")
        with tempfile.TemporaryDirectory() as folder:
            missing, empty, log = (os.path.join(folder, name) for name in ("missing.log", "empty.log", "session.log"))
            Path(empty).write_bytes(b"")
            Path(log).write_bytes(b"[ 12.3] guiscript: do")
            self.assertIsNone(waitfor.find_line(pattern, [missing, empty, log]))
            with open(log, "ab") as file:
                file.write(b"ne\n")
            self.assertEqual(waitfor.find_line(pattern, [missing, empty, log]), "guiscript: done")

    def test_knows_whether_a_program_runs(self):
        program = subprocess.Popen([sys.executable, "-c", "input()"], stdin=subprocess.PIPE)
        pid = program.pid
        if waitfor.WINDOWS_PIDS and os.name != "nt":  # MSYS's Python
            pid = int(Path(f"/proc/{pid}/winpid").read_text())
        self.assertTrue(waitfor.is_running(pid))
        program.communicate(b"\n")
        # The system may take a moment to clear it away.
        code, _ = waitfor.wait_for(lambda: not waitfor.is_running(pid), pid, 10, running=lambda _: True)
        self.assertEqual(code, waitfor.HAPPENED)

    def test_asks_the_bridge(self):
        with socket.create_server(("127.0.0.1", 0)) as server:
            port = server.getsockname()[1]

            def answer():
                connection, _ = server.accept()
                with connection:
                    connection.recv(4096)
                    connection.sendall(b'{"id": 1, "result": "pong"}\n')

            thread = threading.Thread(target=answer)
            thread.start()
            self.assertTrue(waitfor.bridge_answers(port))
            thread.join()
        self.assertFalse(waitfor.bridge_answers(port))

    def test_refuses_a_log_without_files(self):
        for arguments in (["--pid", "1", "--log", "x"], ["--pid", "1", "--exit", "a.log"], ["--log", "x", "a.log"]):
            with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
                waitfor.main(arguments)


if __name__ == "__main__":
    unittest.main()
