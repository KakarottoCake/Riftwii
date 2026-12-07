// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <initializer_list>

#include "riftwii/codeledger.hpp"

namespace riftwii {

// The parts of the pad code that each ride on game hooks of their own. Codes
// run before the game (run_codes_before_game) may put their own word over
// one of those hooks, or take one out with another it needs
// (riftwii/codeledger.hpp); the part is then turned off after the codes, as
// install leaves it off without its hooks (keep_pad_after_codes). One list
// for all of them, so a new part adds a row here and its own turn-off there
// rather than another check of its own (the Classic route and the HOME Menu
// by the controller each had one; CodeRabbit on #670; the stand-in itself
// was a third, on #680).
enum class PadFeature : std::uint8_t {
    // The Classic Controllers read for RiftWii (riftwii/classicroute.hpp):
    // WPADSetDataFormat's hook, WPADRead's on that route, the stand-in's
    // reads (the KPAD read's and WPADProbe's), KPADGetUnifiedWpadStatus's
    // where the game has it (it hides them there), and in the GameCube
    // controller choice PADRead's, which hands them to the game (CodeRabbit
    // on #670).
    ClassicRoute,
    // The HOME Menu by the controller: the KPAD read's, WPADProbe's,
    // HBMCalc's and HBMGetSelectBtnNum's hooks.
    HomeByController,
    // The stand-in's state as a whole (ctx->gcwii), with its connect
    // notices: the KPAD read's and WPADProbe's hooks, without which install
    // leaves it off, so PADRead and the game's sleeps never announce a Wii
    // controller the game's reads can't get (CodeRabbit on #680).
    StandIn,
    // The way back to RiftWii by the controller (ctx->return_to_menu): the
    // IPC submit routine's hook, which tells it a save is under way. Without
    // that hook it would leave with no save guard, so it goes off, as
    // install leaves it off without the hook (CodeRabbit on #670).
    WayBack,
};
constexpr unsigned kPadFeatures = 4;

class PadFeatureHooks {
public:
    static constexpr unsigned kMaxHooks = 6;  // per part

    // `feature` is on, riding on the pad's hooks on `functions`, each
    // recorded as its index in `ledger` before the codes' run. A 0, or a
    // function the pad has no hook on, is skipped: that hook never went in
    // (the 2007 HOME Menu has no HBMGetSelectBtnNum; its HBMCalc gives the
    // button). More than kMaxHooks functions is a mistake in the caller: the
    // part then counts as lost after the codes, which only turns it off.
    void add(PadFeature feature, const CodeLedger& ledger, std::initializer_list<std::uint32_t> functions);

    // Whether `feature` was on and, after the codes, one of its hooks isn't
    // RiftWii's any more (`settled`, from settle_after_codes).
    bool lost(PadFeature feature, const CodeSettled& settled) const;

private:
    struct Row {
        bool on = false;
        bool too_many = false;
        std::uint8_t count = 0;
        std::int8_t hooks[kMaxHooks] = {};
    };
    Row rows_[kPadFeatures];
};

}  // namespace riftwii
