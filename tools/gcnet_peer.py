#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Host UDP peer for testing RiftWii's GameCube Broadband Adapter LAN framing."""

from __future__ import annotations

import argparse
import ipaddress
import socket
import struct
import sys

RWBA_MAGIC = b"RWBA"
RWBA_VERSION = 1
RWBA_HEADER_BYTES = 8
MIN_ETH_FRAME = 14
MAX_ETH_FRAME = 1518
DEFAULT_PORT = 53780
DEFAULT_MAC = "02:52:57:50:45:01"


def format_mac(raw: bytes) -> str:
    return ":".join(f"{b:02x}" for b in raw)


def parse_mac(text: str) -> bytes:
    parts = text.split(":")
    if len(parts) != 6:
        raise ValueError(f"invalid MAC address: {text!r}")
    out = bytes(int(p, 16) for p in parts)
    if len(out) != 6:
        raise ValueError(f"invalid MAC address: {text!r}")
    return out


def decode_rwba(dgram: bytes) -> tuple[bytes | None, str | None]:
    """Decode one RWBA datagram, enforcing the same checks as gc_bbanet_decode."""
    if len(dgram) < RWBA_HEADER_BYTES + MIN_ETH_FRAME or len(dgram) > RWBA_HEADER_BYTES + MAX_ETH_FRAME:
        return None, f"datagram length {len(dgram)} out of range"
    if dgram[:4] != RWBA_MAGIC:
        return None, f"bad magic {dgram[:4]!r}"
    if dgram[4] != RWBA_VERSION:
        return None, f"unsupported version {dgram[4]}"
    frame_len = struct.unpack(">H", dgram[6:8])[0]
    if frame_len < MIN_ETH_FRAME or frame_len > MAX_ETH_FRAME:
        return None, f"frame length {frame_len} out of range"
    if RWBA_HEADER_BYTES + frame_len != len(dgram):
        return None, f"length mismatch: header {frame_len}, actual {len(dgram) - RWBA_HEADER_BYTES}"
    return dgram[RWBA_HEADER_BYTES:], None


def encode_rwba(frame: bytes) -> bytes:
    if len(frame) < MIN_ETH_FRAME or len(frame) > MAX_ETH_FRAME:
        raise ValueError(f"frame length {len(frame)} out of range")
    return RWBA_MAGIC + bytes((RWBA_VERSION, 0)) + struct.pack(">H", len(frame)) + frame


def describe_frame(frame: bytes) -> str:
    dst_mac = format_mac(frame[0:6])
    src_mac = format_mac(frame[6:12])
    ethertype = struct.unpack(">H", frame[12:14])[0]
    summary = f"{src_mac} -> {dst_mac} type=0x{ethertype:04x} ({len(frame)}B)"

    payload = frame[14:]
    if ethertype == 0x0800 and len(payload) >= 20:
        ver_ihl = payload[0]
        version = ver_ihl >> 4
        ihl = (ver_ihl & 0x0F) * 4
        if version == 4 and ihl >= 20 and len(payload) >= ihl:
            proto = payload[9]
            src_ip = str(ipaddress.IPv4Address(payload[12:16]))
            dst_ip = str(ipaddress.IPv4Address(payload[16:20]))
            if proto == 17 and len(payload) >= ihl + 8:
                sport, dport, ulen = struct.unpack(">HHH", payload[ihl : ihl + 6])
                summary += f" IPv4/UDP {src_ip}:{sport} -> {dst_ip}:{dport} (udp_len={ulen})"
            else:
                summary += f" IPv4 proto={proto} {src_ip} -> {dst_ip}"
    elif ethertype == 0x0806 and len(payload) >= 28:
        htype, ptype, hlen, plen, oper = struct.unpack(">HHBBH", payload[:8])
        if htype == 1 and ptype == 0x0800 and hlen == 6 and plen == 4:
            sha = format_mac(payload[8:14])
            spa = str(ipaddress.IPv4Address(payload[14:18]))
            tha = format_mac(payload[18:24])
            tpa = str(ipaddress.IPv4Address(payload[24:28]))
            op_name = {1: "request", 2: "reply"}.get(oper, f"op={oper}")
            summary += f" ARP {op_name}: {sha} ({spa}) -> {tha} ({tpa})"
    return summary


def build_arp_reply(frame: bytes, reply_mac: bytes) -> bytes | None:
    """Return a padded Ethernet ARP reply if frame is an Ethernet/IPv4 ARP request."""
    if len(frame) < 42:
        return None
    ethertype = struct.unpack(">H", frame[12:14])[0]
    if ethertype != 0x0806:
        return None
    arp = frame[14:]
    htype, ptype, hlen, plen, oper = struct.unpack(">HHBBH", arp[:8])
    if htype != 1 or ptype != 0x0800 or hlen != 6 or plen != 4 or oper != 1:
        return None

    req_sha = arp[8:14]
    req_spa = arp[14:18]
    req_tpa = arp[24:28]

    reply_eth = req_sha + reply_mac + struct.pack(">H", 0x0806)
    reply_arp = struct.pack(">HHBBH", 1, 0x0800, 6, 4, 2) + reply_mac + req_tpa + req_sha + req_spa
    reply_frame = reply_eth + reply_arp
    if len(reply_frame) < 60:
        reply_frame += b"\x00" * (60 - len(reply_frame))
    return reply_frame


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Listen for RiftWii GameCube BBA RWBA UDP datagrams and decode Ethernet frames."
    )
    parser.add_argument("--bind", default="0.0.0.0", help="Local IPv4 address to bind (default: 0.0.0.0)")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help=f"UDP port to bind (default: {DEFAULT_PORT})")
    parser.add_argument(
        "--echo-arp",
        action="store_true",
        help="Reply to incoming Ethernet/IPv4 ARP requests with a wrapped ARP reply",
    )
    parser.add_argument(
        "--mac",
        default=DEFAULT_MAC,
        help=f"Source MAC used when sending --echo-arp replies (default: {DEFAULT_MAC})",
    )
    args = parser.parse_args(argv)

    try:
        reply_mac = parse_mac(args.mac)
    except ValueError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    sock.bind((args.bind, args.port))
    print(f"listening on {args.bind}:{args.port} (echo-arp={'on' if args.echo_arp else 'off'}, mac={format_mac(reply_mac)})", flush=True)

    try:
        while True:
            dgram, addr = sock.recvfrom(4096)
            frame, err = decode_rwba(dgram)
            if err is not None or frame is None:
                print(f"[{addr[0]}:{addr[1]}] REFUSED: {err}", flush=True)
                continue
            print(f"[{addr[0]}:{addr[1]}] {describe_frame(frame)}", flush=True)
            if args.echo_arp:
                reply = build_arp_reply(frame, reply_mac)
                if reply is not None:
                    sock.sendto(encode_rwba(reply), addr)
                    print(f"[{addr[0]}:{addr[1]}] -> ARP reply sent ({describe_frame(reply)})", flush=True)
    except KeyboardInterrupt:
        return 0
    finally:
        sock.close()


if __name__ == "__main__":
    raise SystemExit(main())
