# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Prints the records of a GameCube trace (sd:/riftwii/gc/trace.bin).

The blob writes a 512-byte record now and then while a GameCube game runs
(runtime/gc/gc_rt.h, "The trace"). The word names come from the
gc_trace_word enum in gc_rt.h, so this reader follows the header.

    py -3.13 tools/gc_trace.py trace.bin [--all]

Without --all, words that are zero in every record are left out. In a run
with the test remote (sd:/riftwii/gc/test/fakeremote, or fakepro for a
Wii U Pro Controller) the projection_callers words hold its results instead
(gc_bt.h's fake_log). In a record with projections 0 (16:9 off) they hold
the VI's registers 0x00-0x3F, two to a word. A crash in the line of memory
IOS counts in (0x800031A0) takes the first three of them: a tag, the word that
was at the crash address before the game started, and where the blob's guard of
that line is (0: off).
"""
import argparse
import os
import re
import struct

HEADER = os.path.join(os.path.dirname(__file__), '..', 'runtime', 'gc', 'gc_rt.h')
MAGIC = 0x52575452  # "RWTR"
RECORD_BYTES = 512
WHERE = {1: 'read', 2: 'pad', 3: 'ai', 4: 'ar', 5: 'jump', 6: 'beat', 7: 'fatal', 8: 'command', 9: 'leave',
         10: 'restart', 11: 'exec', 12: 'pad_si', 13: 'disc', 14: 'usb_controller', 15: 'program', 16: 'stream',
         17: 'lan'}
FATAL_WHERE = 7
COUNTER_TAG = 0x47434C4D  # gc_rt.h's GC_COUNTER_TAG
COUNTER_NAMES = ['counter_tag', 'counter_word_at_start', 'counter_guard']
PAD_SI_WHERE = 12
DISC_WHERE = 13
DISC_NAMES = ['disc_state', 'disc_stops', 'disc_dicvr', 'disc_step']
# The Broadband Adapter's counts (gc_rt.h's GC_TR_BBA_ words).
LAN_NAMES = ['lan_sent', 'lan_send_drops', 'lan_received', 'lan_turned_away', 'lan_last_error', 'lan_state',
             'lan_down_drops']
PAD_SI_NAMES = ['si_type_1', 'si_type_2', 'si_type_3', 'si_type_4', 'sisr', 'pad_enabled_before',
                'pad_enabled_after', 'pad_raw_errs', 'pad_native', 'pad_probes']
# Counters read better in decimal; everything else (addresses, registers) in hex.
# gc_video.h's GC_VI_WIDTH_KEPT, set in the vi_mode word.
VI_WIDTH_KEPT = 0x10000
DECIMAL = {'seq', 'commands', 'reads', 'read_bytes', 'sd_requests', 'failures', 'pad_reads', 'stream_mixes',
           'stream_refills', 'ai_dmas', 'ar_dmas', 'alarms', 'beats', 'guard_hits', 'bt_events', 'bt_acl',
           'card_reads', 'card_flushes', 'card_dirty', 'vi_configures', 'projections', 'stream_starved',
           'stream_fetch_busy', 'stream_buffered', 'orthographics', 'ar_waits', 'ar_wait_longest',
           'ar_wait_timeouts', 'restarts', 'lan_sent', 'lan_send_drops', 'lan_received', 'lan_turned_away',
           'lan_down_drops'}


def word_names():
    """The enum's names in order, with the gaps its '= X + n' entries leave."""
    text = open(HEADER).read()
    body = re.search(r'enum gc_trace_word \{(.*?)\};', text, re.S).group(1)
    body = re.sub(r'/\*.*?\*/', '', body, flags=re.S)
    names = []
    for entry in (e.strip() for e in body.split(',')):
        if not entry:
            continue
        name, _, value = entry.partition('=')
        name = name.strip()
        if value:
            # An array of words: its first name stands for all of them,
            # numbered here (crash_chain, crash_chain_1, ...).
            base, _, extra = value.partition('+')
            first = names.index(base.strip())
            index = first + int(extra or 0, 0)
            while len(names) < index:
                names.append('%s_%d' % (base.strip(), len(names) - first))
        names.append(name)
    names.remove('GC_TR_WORDS')
    return [n.replace('GC_TR_', '').lower() for n in names]


def record_names(names, record):
    """Only records with a distinct diagnostic type reuse crash-only words."""
    where = record[names.index('where')]
    callers = names.index('projection_callers')
    if where == FATAL_WHERE and record[callers] == COUNTER_TAG:
        return names[:callers] + COUNTER_NAMES + names[callers + len(COUNTER_NAMES):]
    overlay = {PAD_SI_WHERE: PAD_SI_NAMES, DISC_WHERE: DISC_NAMES,
               14: ['usb_vid_pid', 'usb_diagnostic', 'usb_result', 'usb_slot'],
               16: ['stream_start', 'stream_length', 'stream_fetched', 'stream_consumed', 'ai_vr', 'ai_sc'],
               17: LAN_NAMES}.get(where)
    if overlay is None:
        return names
    overlaid = list(names)
    first = names.index('crash_r1')
    overlaid[first:first + len(overlay)] = overlay
    return overlaid


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('trace')
    parser.add_argument('--all', action='store_true', help='show words that are zero everywhere too')
    args = parser.parse_args()

    names = word_names()
    data = open(args.trace, 'rb').read()
    records = []
    for at in range(0, len(data) - RECORD_BYTES + 1, RECORD_BYTES):
        words = struct.unpack_from('>%dI' % len(names), data, at)
        if words[0] == MAGIC:
            records.append(words)
    records.sort(key=lambda words: words[1])
    print('%d record(s)' % len(records))

    named_records = []
    nonzero_names = set()
    for record in records:
        labels = record_names(names, record)
        named_records.append((record, labels))
        for name, value in zip(labels, record):
            if value:
                nonzero_names.add(name)
    for record, labels in named_records:
        fields = []
        for name, value in zip(labels, record):
            if name in ('magic', 'tbu') or (not args.all and name not in nonzero_names):
                continue
            if name == 'where':
                fields.append('where=%s' % WHERE.get(value, value))
            elif name == 'sisr':
                no_response = sum(((value >> (27 - 8 * port)) & 1) << port for port in range(4))
                fields.append('sisr=0x%08x si_norep=0x%x' % (value, no_response))
            elif name == 'pad_native':
                fields.append('pad_native=0x%x pad_played=0x%x si_types_known=%d si_probe_hooked=%d' %
                              (value & 0xF, (value >> 4) & 0xF, bool(value & 0x100), bool(value & 0x200)))
            elif name == 'pad_probes':
                # Only with SIProbe hooked (pad_native's bit 9); older
                # records have the crash word here.
                native = record[labels.index('pad_native')]
                if native & 0x200:
                    fields.append('si_probes=%d si_probes_answered=%d' % (value & 0xFFFF, value >> 16))
                else:
                    fields.append('pad_probes=0x%x (SIProbe not hooked)' % value)
            elif name in ('pad_enabled_before', 'pad_enabled_after') and value == 0xFFFFFFFF:
                fields.append('%s=unknown' % name)
            elif name == 'lan_last_error':
                # An IOS error, negative.
                fields.append('lan_last_error=%d' % (value - (1 << 32) if value >> 31 else value))
            elif name in DECIMAL:
                fields.append('%s=%d' % (name, value))
            elif name == 'vi_mode' and value & VI_WIDTH_KEPT:
                # The picture width setting did nothing in this mode.
                fields.append('vi_mode=0x%x (width kept: the frame buffer is wider)' % value)
            else:
                fields.append('%s=0x%x' % (name, value))
        print(' '.join(fields))


if __name__ == '__main__':
    main()
