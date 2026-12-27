# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Waits for what a test run is really waiting for, instead of a fixed sleep.

    waitfor.py --pid 1234 --limit 90 --log "autorun finished" gecko.log
    waitfor.py --pid 1234 --limit 60 --bridge 55355
    waitfor.py --pid 1234 --limit 240 --exit

--log takes a regular expression and the files to look for it in. Delete the
old logs before starting the emulator, or a line of the last run counts.
RiftWii's own log is on the SD card, which Dolphin locks while it runs: read
its lines from the USB Gecko (gecko_log.py), or let the test turn the Wii off
at its end and use --exit.
--bridge waits until the mcp-dolphin bridge on that port answers.

--pid is the emulator's Windows process id (in an MSYS shell:
`cat /proc/$!/winpid`). When it ends first, so does the wait.

The exit code is 0 when it happened, 1 when the program ended without it and
124 at the time limit (as `timeout` has it)."""
import argparse
import json
import os
import re
import socket
import sys
import time

HAPPENED, ENDED, TIME_LIMIT = 0, 1, 124


# MSYS's own Python counts processes its own way, but Dolphin is a Windows
# program there too, known by its Windows process id.
WINDOWS_PIDS = os.name == "nt" or sys.platform in ("cygwin", "msys")


def is_running(pid):
    if WINDOWS_PIDS:
        import ctypes
        from ctypes import wintypes
        kernel32 = ctypes.CDLL("kernel32.dll")
        kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        kernel32.OpenProcess.restype = wintypes.HANDLE
        kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
        kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
        synchronize, wait_timeout = 0x00100000, 0x102
        process = kernel32.OpenProcess(synchronize, False, pid)
        if not process:
            return False
        # A process handle is signalled once the process has ended.
        running = kernel32.WaitForSingleObject(process, 0) == wait_timeout
        kernel32.CloseHandle(process)
        return running
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    return True


def find_line(pattern, paths):
    """The first match of `pattern` in the files, or None. A file that isn't
    there yet, or that the emulator has locked, has no match."""
    for path in paths:
        try:
            with open(path, "rb") as file:
                match = pattern.search(file.read())
        except OSError:
            continue
        if match:
            return match.group(0).decode("utf-8", "replace")
    return None


def bridge_answers(port):
    try:
        with socket.create_connection(("127.0.0.1", port), timeout=2) as connection:
            connection.sendall(json.dumps({"id": 1, "method": "bridge.ping", "params": []}).encode() + b"\n")
            return b'"id"' in connection.recv(4096)
    except OSError:
        return False


def wait_for(happened, pid, limit, clock=time.monotonic, sleep=time.sleep, running=is_running):
    """Asks happened() until it says something, the program ends or the time
    is up. Returns the exit code and the seconds it took."""
    start = clock()
    while True:
        # Asked before happened(): a line written just before the program
        # ended is still found.
        still_running = running(pid)
        asked = clock()
        if happened():
            return HAPPENED, clock() - start
        if not still_running:
            return ENDED, clock() - start
        if clock() - start >= limit:
            return TIME_LIMIT, clock() - start
        # Reading a big log takes a while: spend at most a fifth of
        # the time on it, or the emulator would slow down.
        sleep(max(0.25, 4 * (clock() - asked)))


def main(arguments=None):
    parser = argparse.ArgumentParser(description="Waits for a log line, the bridge or the end of a test run.")
    parser.add_argument("--pid", type=int, required=True)
    parser.add_argument("--limit", type=float, default=120, help="seconds (default 120)")
    what = parser.add_mutually_exclusive_group(required=True)
    what.add_argument("--log", metavar="REGEX")
    what.add_argument("--bridge", type=int, metavar="PORT")
    what.add_argument("--exit", action="store_true")
    parser.add_argument("files", nargs="*")
    options = parser.parse_args(arguments)
    if (options.log is not None) != bool(options.files):
        parser.error("--log needs the files to look in, and only --log takes files")

    if options.log is not None:
        pattern = re.compile(options.log.encode())
        name = f"'{options.log}'"
        happened = lambda: find_line(pattern, options.files)
    elif options.bridge is not None:
        name = "the bridge"
        happened = lambda: bridge_answers(options.bridge)
    else:
        name = "the end of the program"
        happened = lambda: not is_running(options.pid)

    code, seconds = wait_for(happened, options.pid, options.limit)
    result = {HAPPENED: "came", ENDED: "did not come: the program ended", TIME_LIMIT: "did not come in time"}[code]
    print(f"waitfor: {name} {result} ({seconds:.1f} s)", flush=True)
    return code


if __name__ == "__main__":
    sys.exit(main())
