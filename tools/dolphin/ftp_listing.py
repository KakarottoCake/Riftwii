# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check a passive root listing on a Wii or in Dolphin without writing any files."""

import argparse
import ftplib
import getpass
import socket
import time


def root_listing(ftp, delayed=False):
    # Match FileZilla's binary-mode sequence. Read the data socket to EOF
    # independently of the 226 reply, which can arrive even after a reset.
    if ftp.pwd() != "/":
        raise RuntimeError("Expected to start at the FTP root")
    ftp.voidcmd("TYPE I")
    address, port = ftplib.parse227(ftp.sendcmd("PASV"))
    if address != ftp.sock.getpeername()[0]:
        raise RuntimeError("PASV advertised a different device")

    def request_listing():
        if not ftp.sendcmd("MLSD").startswith("150 "):
            raise RuntimeError("Expected a 150 reply to MLSD")

    if delayed:
        request_listing()
        time.sleep(4)
    print(f"Connecting to passive port {port}", flush=True)
    with socket.create_connection((address, port), timeout=12) as data:
        if not delayed:
            request_listing()
        # At most three volume names and their MLSD facts.
        listing = bytearray()
        while True:
            chunk = data.recv(512)
            if not chunk:
                break
            listing.extend(chunk)
            if len(listing) > 1024:
                raise RuntimeError("Unexpectedly large root listing")
    if not ftp.voidresp().startswith("226 "):
        raise RuntimeError("The server did not finish the listing")
    return bytes(listing)


def check_listing(ftp, drives, delayed=False):
    expected = b"".join(b"type=dir; " + name.encode("ascii") + b"\r\n" for name in drives)
    actual = root_listing(ftp, delayed)
    if actual != expected:
        raise RuntimeError(f"Expected {expected!r}, received {actual!r}")
    print(f"MLSD returned {len(actual)} bytes, clean EOF and 226 for {' '.join(drives)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host", help="Wii IPv4 address shown when pointing at FTP on Home")
    parser.add_argument("--port", type=int, default=21)
    parser.add_argument("--user", help="Prompt for the password instead of using anonymous login")
    parser.add_argument("--expect", nargs="+", choices=("sd", "usb", "nand"), default=["sd"])
    parser.add_argument("--retry", action="store_true", help="Also test a delayed data connection and the next listing")
    args = parser.parse_args()
    password = getpass.getpass() if args.user else ""
    with ftplib.FTP(timeout=15) as ftp:
        ftp.connect(args.host, args.port)
        ftp.login(args.user or "anonymous", password)
        check_listing(ftp, args.expect)
        if args.retry:
            check_listing(ftp, args.expect, delayed=True)
            check_listing(ftp, args.expect)


if __name__ == "__main__":
    main()
