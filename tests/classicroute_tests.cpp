// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Whether a launch reads the real Classic Controllers, and how
// (include/riftwii/classicroute.hpp). Each test is a past review finding on
// the Classic Controllers pull request (#670, and its fork review copies).
#include "riftwii/classicroute.hpp"

#include <cstring>
#include <iostream>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using riftwii::ClassicRoute;
using riftwii::ClassicRouteChoice;
using riftwii::ClassicRouteFacts;
using riftwii::classic_route;
using riftwii::classic_route_installed;
using riftwii::classic_route_after_codes;

namespace {

// A 2009 game: WPADRead, WPADSetDataFormat and a KPAD read with a 240-byte
// status, all found.
ClassicRouteFacts found_all(bool gamecube) {
    ClassicRouteFacts f;
    f.gamecube_form = gamecube;
    f.remote_form = !gamecube;
    f.wpad_read = 0x80200000u;
    f.wpad_set_format = 0x80201000u;
    f.kpad_read = 0x80202000u;
    f.kpad_status_bytes = 240;
    return f;
}

bool off(const ClassicRouteChoice& c) { return c.route == ClassicRoute::Off && std::strlen(c.why) > 0; }

// Through WPADRead where it's found, in either kind of choice; through the
// KPAD read where it isn't (RiftWii finds WPADRead in 28 of the 67 dumped
// games with a KPAD read).
void TestRoutes() {
    for (int gamecube = 0; gamecube < 2; ++gamecube) {
        ClassicRouteFacts f = found_all(gamecube != 0);
        EXPECT_TRUE(classic_route(f).route == ClassicRoute::WpadRead);
        f.wpad_read = 0;
        EXPECT_TRUE(classic_route(f).route == ClassicRoute::KpadRead);
        f.kpad_status_bytes = 132;
        EXPECT_TRUE(classic_route(f).route == ClassicRoute::KpadRead);
    }
}

// The Classic Controller choice and none at all read no Classic Controllers.
void TestNotAChoiceThatReadsThem() {
    ClassicRouteFacts f = found_all(true);
    f.gamecube_form = false;
    EXPECT_TRUE(off(classic_route(f)));
}

// WPADRead found twice, or with its entry earlier: off in both kinds of
// choice, even with a KPAD read (a game that reads WPAD itself would get the
// larger report unguarded: CodeRabbit on #670).
void TestUnusableWpadRead() {
    for (int gamecube = 0; gamecube < 2; ++gamecube) {
        ClassicRouteFacts f = found_all(gamecube != 0);
        f.wpad_read = 0;
        f.wpad_read_unusable = true;
        EXPECT_TRUE(off(classic_route(f)));
    }
}

// No WPADSetDataFormat: off, in either choice (no format to switch the
// Classic Controller to: CodeRabbit CLI, and fork #27).
void TestNoSetFormat() {
    for (int gamecube = 0; gamecube < 2; ++gamecube) {
        ClassicRouteFacts f = found_all(gamecube != 0);
        f.wpad_set_format = 0;
        EXPECT_TRUE(off(classic_route(f)));
    }
}

// No WPADRead and a KPAD read that can't be used: the 2006 KPAD (no Classic
// Controller), none found, or a status larger than the pad code's room.
void TestNoWayToRead() {
    ClassicRouteFacts f = found_all(false);
    f.wpad_read = 0;
    f.kpad_status_bytes = riftwii::kClassicKpad2006Bytes;
    EXPECT_TRUE(off(classic_route(f)));
    f.kpad_status_bytes = 240;
    f.kpad_read = 0;
    EXPECT_TRUE(off(classic_route(f)));
    f.kpad_read = 0x80202000u;
    f.kpad_status_bytes = riftwii::kClassicKpadStatusRoom + 4;
    EXPECT_TRUE(off(classic_route(f)));
}

// As installed: WPADSetDataFormat's hook out turns it off whatever the
// route; WPADRead's hook out turns off the WPADRead route (fork #27), not the
// KPAD one, which doesn't use it.
void TestInstalled() {
    const ClassicRouteChoice wpad = classic_route(found_all(true));
    EXPECT_TRUE(classic_route_installed(wpad, true, true).route == ClassicRoute::WpadRead);
    EXPECT_TRUE(off(classic_route_installed(wpad, false, true)));
    EXPECT_TRUE(off(classic_route_installed(wpad, true, false)));
    ClassicRouteFacts f = found_all(false);
    f.wpad_read = 0;
    const ClassicRouteChoice kpad = classic_route(f);
    EXPECT_TRUE(classic_route_installed(kpad, true, false).route == ClassicRoute::KpadRead);
    EXPECT_TRUE(off(classic_route_installed(kpad, false, false)));
    // Off stays off, with its own reason.
    f.wpad_set_format = 0;
    const ClassicRouteChoice none = classic_route(f);
    EXPECT_TRUE(std::strcmp(classic_route_installed(none, true, true).why, none.why) == 0);
}

// After the codes' run: a code that puts its own word over
// WPADSetDataFormat's hook, or over the read's the route uses (WPADRead's or
// the KPAD read's), or takes one out, turns the route off; one it doesn't
// use is no matter (CodeRabbit on #670: a code putting WPADRead's entry back
// had left the route on).
void TestAfterCodes() {
    ClassicRouteFacts f = found_all(true);
    const ClassicRouteChoice wpad = classic_route_installed(classic_route(f), true, true);
    EXPECT_TRUE(classic_route_after_codes(wpad, true, true).route == ClassicRoute::WpadRead);
    EXPECT_TRUE(off(classic_route_after_codes(wpad, false, true)));
    EXPECT_TRUE(off(classic_route_after_codes(wpad, true, false)));
    f.wpad_read = 0;
    const ClassicRouteChoice kpad = classic_route_installed(classic_route(f), true, false);
    EXPECT_TRUE(classic_route_after_codes(kpad, true, true).route == ClassicRoute::KpadRead);
    EXPECT_TRUE(off(classic_route_after_codes(kpad, true, false)));
    EXPECT_TRUE(off(classic_route_after_codes(kpad, false, true)));
    // Off stays off, with its own reason.
    f.wpad_set_format = 0;
    const ClassicRouteChoice none = classic_route(f);
    EXPECT_TRUE(std::strcmp(classic_route_after_codes(none, false, false).why, none.why) == 0);
}

}  // namespace

int main() {
    TestRoutes();
    TestNotAChoiceThatReadsThem();
    TestUnusableWpadRead();
    TestNoSetFormat();
    TestNoWayToRead();
    TestInstalled();
    TestAfterCodes();
    if (g_failures) {
        std::cerr << g_failures << " classicroute check(s) failed" << std::endl;
        return 1;
    }
    std::cout << "classicroute tests passed" << std::endl;
    return 0;
}
