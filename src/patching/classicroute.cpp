// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Whether a launch's pad code reads the real Classic Controllers, and how
// (classicroute.hpp).
#include "riftwii/classicroute.hpp"

namespace riftwii {

ClassicRouteChoice classic_route(const ClassicRouteFacts& facts) {
    ClassicRouteChoice choice;
    if (!facts.gamecube_form && !facts.remote_form) {
        choice.why = "this choice doesn't read Classic Controllers";
        return choice;
    }
    if (facts.wpad_read_unusable) {
        choice.why = "the game's WPADRead can't be hooked (found twice, or its entry is earlier)";
        return choice;
    }
    if (facts.wpad_set_format == 0) {
        choice.why = "the game's WPADSetDataFormat wasn't found";
        return choice;
    }
    if (facts.wpad_read != 0) {
        choice.route = ClassicRoute::WpadRead;
        return choice;
    }
    const bool kpad_knows_classic = facts.kpad_read != 0 && facts.kpad_status_bytes != kClassicKpad2006Bytes &&
                                    facts.kpad_status_bytes <= kClassicKpadStatusRoom;
    if (kpad_knows_classic) {
        choice.route = ClassicRoute::KpadRead;
        return choice;
    }
    choice.why = "no WPADRead was found, and this game's KPAD read can't read a Classic Controller";
    return choice;
}

ClassicRouteChoice classic_route_installed(const ClassicRouteChoice& planned, bool format_hook_in,
                                           bool read_hook_in) {
    ClassicRouteChoice choice = planned;
    if (planned.route == ClassicRoute::Off) return choice;
    if (!format_hook_in) {
        choice.route = ClassicRoute::Off;
        choice.why = "WPADSetDataFormat's hook didn't go in";
    } else if (planned.route == ClassicRoute::WpadRead && !read_hook_in) {
        choice.route = ClassicRoute::Off;
        choice.why = "the game's WPADRead isn't hooked";
    }
    return choice;
}

ClassicRouteChoice classic_route_after_codes(const ClassicRouteChoice& installed, bool format_ours, bool read_ours) {
    ClassicRouteChoice choice = installed;
    if (installed.route == ClassicRoute::Off) return choice;
    if (!format_ours) {
        choice.route = ClassicRoute::Off;
        choice.why = "a code took WPADSetDataFormat's hook";
    } else if (!read_ours) {
        choice.route = ClassicRoute::Off;
        choice.why = installed.route == ClassicRoute::WpadRead ? "a code took WPADRead's hook"
                                                                : "a code took the KPAD read's hook";
    }
    return choice;
}

}  // namespace riftwii
