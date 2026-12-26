# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run with python3 tests/riifs_server_tests.py from any directory. Talks to
the RiiFS test server's connection code over a socket pair: no port is opened."""
import importlib.util
import socket
import struct
import tempfile
import threading
import types
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("riifs_server", REPO / "tools/dolphin/riifs_server.py")
riifs = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(riifs)

OPEN, READ = 0x10, 0x11


class LengthTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix="riftwii-riifs-")
        self.addCleanup(temporary.cleanup)
        (Path(temporary.name) / "a.bin").write_bytes(b"hello")
        server = types.SimpleNamespace(root=temporary.name, verbose=False)
        self.client, other_end = socket.socketpair()
        self.client.settimeout(20)

        def serve():
            with other_end:
                riifs.Connection(other_end, ("test", 0), server)
        self.thread = threading.Thread(target=serve, daemon=True)
        self.thread.start()
        self.addCleanup(self.thread.join, 20)
        self.addCleanup(self.client.close)

    def option(self, option, data):
        self.client.sendall(struct.pack(">III", 1, option, len(data)) + data)

    def command(self, command):
        self.client.sendall(struct.pack(">II", 2, command))

    def receive(self, count):
        data = b""
        while len(data) < count:
            chunk = self.client.recv(count - len(data))
            if not chunk:
                break
            data += chunk
        return data

    def open_file(self):
        self.option(riifs.OPT_PATH, b"/a.bin")
        self.option(riifs.OPT_MODE, struct.pack(">I", 0))
        self.command(OPEN)
        handle = self.receive(4)
        self.assertGreater(struct.unpack(">i", handle)[0], 0)
        self.option(riifs.OPT_FILE, handle)

    def test_a_read_is_padded_to_its_length(self):
        self.open_file()
        self.option(riifs.OPT_LENGTH, struct.pack(">I", 8))
        self.command(READ)
        self.assertEqual(self.receive(12), b"hello\0\0\0" + struct.pack(">i", 5))

    def test_a_read_over_the_limit_closes_the_connection(self):
        self.open_file()
        self.option(riifs.OPT_LENGTH, struct.pack(">I", riifs.MAX_READ + 1))
        self.command(READ)
        self.assertEqual(self.receive(1), b"")

    def test_an_option_over_the_limit_closes_the_connection(self):
        # Only the length is sent: the server doesn't wait for the bytes.
        self.client.sendall(struct.pack(">III", 1, riifs.OPT_PATH, riifs.MAX_OPTION + 1))
        self.assertEqual(self.receive(1), b"")

    def test_the_longest_option_is_taken(self):
        self.option(riifs.OPT_PATH, b"a" * riifs.MAX_OPTION)
        self.command(0x02)
        self.assertEqual(self.receive(4), struct.pack(">i", 1))


if __name__ == "__main__":
    unittest.main()
