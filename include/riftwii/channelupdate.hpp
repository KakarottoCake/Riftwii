// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace riftwii {

enum class ChannelInstallerAttempt { None, Opened, Returned };

struct ChannelUpdateState {
    bool required = false;
    bool installer_interrupted = false;
    bool installer_returned = false;
    bool offer_not_now = false;
    bool clear_marker = false;
};

// The installer records Returned when leaving without reaching its package version.
// A refused hand-off or a channel that needs no update retires a stale marker.
ChannelUpdateState channel_update_state(bool installed, unsigned version, unsigned needed,
                                        ChannelInstallerAttempt attempt, bool installer_refused);

// The oldest channel that works as it should, below which RiftWii waits for
// the update: on a Wii 11 (it empties the L2 cache: black screens before), on
// a Wii U 14 (11 and 12 never started on a vWii, and 13 could freeze there
// without a word). Raise a number only when older channels fail on that
// console: docs/CHANNEL.md, "Raising the version".
constexpr unsigned channel_version_needed(bool wii_u) { return wii_u ? 14 : 11; }

// An installed channel that works, with a newer one in this release's
// installer: the player may update it, or leave it.
bool channel_update_available(bool installed, unsigned version, unsigned needed, unsigned newest);

// Whether a start asks about that: until the player says Not now, and again
// for the next version. `declined` is the newest one they said it to (0: none).
bool channel_update_asks(bool available, unsigned newest, unsigned declined);

}  // namespace riftwii
