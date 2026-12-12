#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fails the plugins' build when the pads plugin takes more of the plugin arena at a launch than its budget.

At a Wii game's launch the pads plugin (docs/PLUGINS.md, "The pads plugin")
is loaded into the plugin arena, and its launch then unpacks the dictionary
the pad builds are packed against into the same arena (plugins/pads/pads.c,
unpack_dict). tools/make_plugin.py checks the plugin alone against the
arena; this checks the two together against a budget, which leaves room for
what the pad code's next features add there, so the growth shows in every
build log and stops at the budget, not at the arena's end. The build the
game takes is copied into RiftWii's own heap, not the arena, so it isn't
counted.

A budget is a line drawn on purpose: when a change needs more, raise it here
in the same change and say why in its commit.

Usage: check_pads_arena.py pads.rwp riftwii_pads.dict
"""
import os
import sys

from make_plugin import align32, api_numbers, parse_header

KIB = 1024

# The plugin and its unpacked dictionary at a launch: 146,368 bytes on
# 8 Dec 2026 (the plugin 71,680, the dictionary 74,688), of the arena's
# 393,216; 150,816 once the pad builds were built with LTO the same day
# (the plugin 84,608, the dictionary 66,208: smaller builds, but less alike,
# so each packs less well against the dictionary). The rest of the budget
# is for the pad code's next features.
BUDGET = 256 * KIB


def main(argv):
    if len(argv) != 3:
        print(__doc__.strip().splitlines()[-1], file=sys.stderr)
        return 2
    plugin_path, dict_path = argv[1], argv[2]
    _api_version, arena_bytes = api_numbers()
    with open(plugin_path, "rb") as handle:
        fields = parse_header(handle.read(), plugin_path)
    # What the loader takes of the arena for the plugin (as make_plugin.py
    # counts it), then the dictionary, which unpack_dict asks the arena for.
    plugin_bytes = align32(fields["image_bytes"]) + align32(fields["bss_bytes"]) + align32(fields["state_bytes"])
    dict_bytes = align32(os.path.getsize(dict_path))
    at_launch = plugin_bytes + dict_bytes
    if at_launch > BUDGET:
        print("check_pads_arena: the pads plugin takes %d bytes of the plugin arena at a launch (the plugin %d, the "
              "dictionary unpacked %d), more than its budget of %d (%d over). Make the pad builds or the plugin "
              "smaller, or raise the budget in tools/check_pads_arena.py on purpose and say why in the commit."
              % (at_launch, plugin_bytes, dict_bytes, BUDGET, at_launch - BUDGET), file=sys.stderr)
        return 1
    print("Pads plugin at a launch: %d bytes of the plugin arena's %d (the plugin %d, the dictionary unpacked %d); "
          "budget %d" % (at_launch, arena_bytes, plugin_bytes, dict_bytes, BUDGET))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
