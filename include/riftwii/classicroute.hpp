// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Whether a launch's pad code reads the real Classic Controllers (#658), and
// how: the one place the loader decides it. The search (find_pad_functions)
// and the install (install_pad_hook) both ask here, so the no-adapter
// checks, the hook's state and the launch log never disagree (CodeRabbit on
// #670, where three findings came from them disagreeing).
#ifndef RIFTWII_CLASSICROUTE_HPP
#define RIFTWII_CLASSICROUTE_HPP

#include <cstdint>

namespace riftwii {

// How the pad code reads a Classic Controller the game is shown nothing on.
// Off: it doesn't, and Classic Controllers stay the game's own.
// WpadRead: through the game's WPADRead (its hook's replay slot).
// KpadRead: through the game's own KPAD read, called by the pad code (where
// WPADRead isn't found).
enum class ClassicRoute : std::uint8_t { Off, WpadRead, KpadRead };

// What the search found, and the "Controllers act as" choice.
struct ClassicRouteFacts {
    bool gamecube_form = false;  // GameCube controller: they play as GameCube controllers
    bool remote_form = false;    // Wii Remote + Nunchuk, Sideways or Pointing: they play as Wii Remotes
    std::uint32_t wpad_read = 0;
    std::uint32_t wpad_set_format = 0;
    std::uint32_t kpad_read = 0;
    std::uint32_t kpad_status_bytes = 0;
    // WPADRead is there but can't be hooked: found twice, or its entry is
    // earlier (find_wpad_read).
    bool wpad_read_unusable = false;
};

struct ClassicRouteChoice {
    ClassicRoute route = ClassicRoute::Off;
    const char* why = "";  // for the launch log, where it's Off
};

// The 2006 KPAD's status size (Excite Truck, Wii Sports): it knows a
// Classic Controller, but only the Wii Remote choices' pad code reads its
// status, which has the device, the error and the pointer's flag apart from
// the later ones' (pad_hook.c's pad_put_device). The smallest KPAD status that holds a Classic Controller's last axis (the pad
// code's PAD_KPAD_END, as its HOME Menu stand-in requires: KakarottoCake on
// #670). And the largest KPAD status the pad code has room for (rtgcwii's
// classic_kpad_status).
constexpr std::uint32_t kClassicKpad2006Bytes = 136;
constexpr std::uint32_t kClassicKpadMinBytes = 0x84;
constexpr std::uint32_t kClassicKpadStatusRoom = 240;

// Planned from what the search found. Off where the choice doesn't read
// them; where WPADRead is there but can't be hooked (a game reading WPAD
// itself would get the Classic Controller's larger report unguarded); where
// WPADSetDataFormat isn't found (a Classic Controller reporting in a bare
// Wii Remote's format carries none of its buttons, and nothing would switch
// it); and where neither WPADRead nor a KPAD read the choice's pad code can
// take a Classic Controller from is there.
ClassicRouteChoice classic_route(const ClassicRouteFacts& facts);

// As installed: the plan stands only if WPADSetDataFormat's hook went in,
// and, reading through WPADRead, WPADRead's too (CodeRabbit CLI and on fork
// #27).
ClassicRouteChoice classic_route_installed(const ClassicRouteChoice& planned, bool format_hook_in,
                                           bool read_hook_in);

}  // namespace riftwii

#endif
