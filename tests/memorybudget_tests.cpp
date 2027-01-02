// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <iostream>

#include "fault_hook.h"
#include "gcadapter.hpp"
#include "loadersettings.hpp"
#include "memorybudget.hpp"
#include "memorybudget_blobs.hpp"
#include "riftwii/padplace.hpp"
#include "rtgcwii.h"
#include "stash.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) EXPECT_TRUE((a) == (b))

namespace riftwii::wii {
static LoaderSettings settings;
static bool adapter_plugged = false;
static unsigned usb_pads = 0;  // the menu's view: USB pads reporting
static bool wii_u = false;

bool is_wii_u() { return wii_u; }

LoaderSettings& Settings() { return settings; }
namespace stash {
LaunchBlob GetLaunchBlob(const char* name) {
    const std::string wanted = name;
    if (wanted == "rt.zst") return {budget_rt, sizeof(budget_rt)};
    if (wanted == "rt_rvz.zst") return {budget_rt_rvz, sizeof(budget_rt_rvz)};
    if (wanted == "shot.bin") return {reinterpret_cast<const std::uint8_t*>(&budget_shot), sizeof(budget_shot)};
    return {};
}
}  // namespace stash
const char* tr(const char* english) { return english; }
// frontend.cpp's, without the drive lookups this test does not need.
std::string EffectiveSaveMode(const FrontendState& state) {
    return effective_save_mode(state.model.save_mode, settings.saves_every_game);
}
// hidpads.cpp's, as the menu's view of the pads tells it here.
bool HidPadsConnected() { return usb_pads != 0; }
bool GcAdapterMenuLastView(GcAdapterView& view) {
    view.open = adapter_plugged;
    view.link = adapter_plugged ? GCAD_LINK_POLL : GCAD_LINK_NONE;
    view.hid_pads = usb_pads;
    return true;
}
}  // namespace riftwii::wii

using namespace riftwii;
using namespace riftwii::wii;

// GameCube controllers as Classic Controllers with the adapter off and no
// USB pads (the Wii's own GameCube ports): the hook is counted, with the
// stand-in's state (#609).
static void test_classic_without_adapter() {
    FrontendState state;
    state.game_id = "SKREG9";
    state.model.save_mode = "nand";
    state.use_sd = true;
    state.sd_catalog.games.push_back(ImageGame{});
    settings.gc_adapter = "off";
    adapter_plugged = false;
    const ExtrasBudget off = EstimateExtras(state);
    const auto state_bytes = ((sizeof(gcad_hub) + 31) & ~std::size_t(31)) + ((sizeof(rtgcwii) + 31) & ~std::size_t(31));
    // Each stand-in form, with the adapter off (#609, #610), at its own
    // build's size.
    const struct {
        const char* form;
        std::uint32_t bytes;
    } forms[] = {{"classic", kBudgetClassicFull},
                 {"nunchuk", kBudgetNunchukFull},
                 {"sideways", kBudgetSidewaysFull},
                 {"pointing", kBudgetPointingFull},
                 {"gamecube", kBudgetGameCubeFull}};
    // The stand-in's code and state are at the end of the IPC buffer, which is
    // neither of the game's arenas, only its jumps at the MEM1 arena's top, and the crash recorder stays (it stepped aside for
    // the stand-in while its code was in MEM1: JackW6809 on #651).
    EXPECT_TRUE(off.list().find("crash recorder") != std::string::npos);
    for (const auto& f : forms) {
        state.model.game.gc_controllers = f.form;
        const ExtrasBudget standin = EstimateExtras(state);
        EXPECT_EQ(standin.pieces.size(), off.pieces.size() + 1);
        EXPECT_EQ(standin.mem1() - off.mem1(), kPadVeneerRoom);
        EXPECT_EQ(standin.mem2(), off.mem2());
        EXPECT_TRUE(pad_fits_ipc_buffer(kIpcBufferUsualBytes, f.bytes + state_bytes));
        EXPECT_TRUE(standin.list().find("crash recorder") != std::string::npos);
    }
    // A Wii U has no GameCube ports of its own: with no adapter the Classic
    // Controller choice takes nothing and the crash recorder stays; the
    // choices that read real Classic Controllers (which need no adapter)
    // are counted as on a Wii (CodeRabbit on #670).
    wii_u = true;
    for (const auto& f : forms) {
        state.model.game.gc_controllers = f.form;
        const ExtrasBudget wii_u_off = EstimateExtras(state);
        if (std::string(f.form) != "classic")
            EXPECT_EQ(wii_u_off.mem1() - off.mem1(), kPadVeneerRoom);
        else
            EXPECT_EQ(wii_u_off.total(), off.total());
        EXPECT_TRUE(wii_u_off.list().find("crash recorder") != std::string::npos);
    }
    wii_u = false;
    state.model.game.gc_controllers.clear();
}

static void test_adapter_budget() {
    for (bool usb : {false, true}) {
        for (UsbImageFormat format : {UsbImageFormat::Iso, UsbImageFormat::Wbfs, UsbImageFormat::Rvz}) {
            FrontendState state;
            state.game_id = "RMCE01";
            state.model.save_mode = "nand";
            state.use_usb = usb;
            state.use_sd = !usb;
            ImageGame game;
            game.format = format;
            if (usb) state.usb_catalog.games.push_back(game);
            else state.sd_catalog.games.push_back(game);

            settings.gc_adapter = "off";
            const ExtrasBudget without_adapter = EstimateExtras(state);
            settings.gc_adapter = "on";
            const ExtrasBudget with_adapter = EstimateExtras(state);
            // The code and its state in the IPC buffer, outside the game's
            // arenas; its jumps alone in MEM1.
            EXPECT_EQ(with_adapter.mem1() - without_adapter.mem1(), kPadVeneerRoom);
            EXPECT_EQ(with_adapter.mem2(), without_adapter.mem2());
            EXPECT_EQ(with_adapter.pieces.size(), without_adapter.pieces.size() + 1);

            settings.gc_adapter = "auto";
            adapter_plugged = false;
            EXPECT_EQ(EstimateExtras(state).total(), without_adapter.total());
            adapter_plugged = true;
            EXPECT_EQ(EstimateExtras(state).total(), with_adapter.total());
            if (format == UsbImageFormat::Rvz) {
                EXPECT_TRUE(with_adapter.list().find("RVZ and mods") != std::string::npos);
                EXPECT_TRUE(with_adapter.list().find("crash recorder") != std::string::npos);
                EXPECT_TRUE(with_adapter.list().find("GameCube adapter") != std::string::npos);
                EXPECT_TRUE(with_adapter.mem1() >= 160 * 1024 + kPadVeneerRoom + budget_fault.size);
            }
        }
    }
}

// A channel's pad code stays in the MEM2 arena, beside its state: its launch
// doesn't use the IPC buffer (ExtrasContext::pad_in_ipc_buffer).
static void test_channel_adapter_budget() {
    FrontendState state;
    state.game_id = "WTRE01";
    state.model.save_mode = "nand";
    state.use_channel = true;
    settings.gc_adapter = "off";
    const ExtrasBudget without_adapter = EstimateExtras(state);
    settings.gc_adapter = "on";
    const ExtrasBudget with_adapter = EstimateExtras(state);
    const auto state_bytes = (sizeof(gcad_hub) + 31) & ~std::size_t(31);
    EXPECT_EQ(with_adapter.mem1() - without_adapter.mem1(), kPadVeneerRoom);
    EXPECT_EQ(with_adapter.mem2() - without_adapter.mem2(), budget_pad.size + state_bytes);
    settings.gc_adapter = "off";
}

// A code build keeps all of MEM1, so the adapter's code and state both go
// to MEM2 (wii/hooks/padhook.cpp's veneers): the estimate must say so.
static void test_code_build_adapter_budget() {
    for (UsbImageFormat format : {UsbImageFormat::Wbfs, UsbImageFormat::Rvz}) {
        FrontendState state;
        state.game_id = "RSBE01";
        state.model.save_mode = "nand";
        state.use_sd = true;
        ImageGame game;
        game.format = format;
        state.sd_catalog.games.push_back(game);
        LaunchPackage build;
        build.enabled = true;
        build.gct_path = "sd:/codes/RSBE01.gct";
        state.model.packages.push_back(build);

        adapter_plugged = false;
        settings.gc_adapter = "off";
        const ExtrasBudget without_adapter = EstimateExtras(state);
        settings.gc_adapter = "on";
        const ExtrasBudget with_adapter = EstimateExtras(state);
        const auto state_bytes = (sizeof(gcad_hub) + 31) & ~std::size_t(31);
        EXPECT_EQ(with_adapter.mem1(), without_adapter.mem1());
        EXPECT_EQ(with_adapter.mem2() - without_adapter.mem2(), budget_pad.size + state_bytes);
        EXPECT_TRUE(with_adapter.list().find("GameCube adapter") != std::string::npos);
    }
}

// A game that clears MEM1's top: Resident Evil 4 and 007 Quantum of Solace run
// code from MEM2, and Ghostbusters' MEM2 set-ups are rewritten to, so the crash
// recorder, screenshots, GameCube adapter and stand-in all go to MEM2's top (0 MEM1).
static void test_clears_mem1_top_adapter_budget() {
    for (const char* id : {"RB4E08", "RJ2E52", "RGQE70"}) {
        const int before = g_failures;
        FrontendState state;
        state.game_id = id;
        state.model.save_mode = "nand";
        state.use_sd = true;
        state.sd_catalog.games.push_back(ImageGame{});
        adapter_plugged = false;
        settings.gc_adapter = "off";
        settings.screenshots = "on";
        const ExtrasBudget without_adapter = EstimateExtras(state);
        EXPECT_EQ(without_adapter.mem1(), 0u);
        EXPECT_TRUE(without_adapter.list().find("crash recorder") != std::string::npos);
        EXPECT_TRUE(without_adapter.list().find("screenshots") != std::string::npos);
        settings.gc_adapter = "on";
        const ExtrasBudget with_adapter = EstimateExtras(state);
        const auto state_bytes = (sizeof(gcad_hub) + 31) & ~std::size_t(31);
        const auto standin_state_bytes = (sizeof(rtgcwii) + 31) & ~std::size_t(31);
        EXPECT_EQ(with_adapter.mem1(), 0u);
        EXPECT_EQ(with_adapter.mem2() - without_adapter.mem2(), budget_pad.size + state_bytes);
        EXPECT_TRUE(with_adapter.list().find("GameCube adapter") != std::string::npos);
        // Stand-in ("Controllers act as") at MEM2's top too.
        state.model.game.gc_controllers = "sideways";
        const ExtrasBudget with_standin = EstimateExtras(state);
        EXPECT_EQ(with_standin.mem1(), 0u);
        EXPECT_EQ(with_standin.mem2() - without_adapter.mem2(),
                  kBudgetSidewaysFull + state_bytes + standin_state_bytes);
        if (g_failures != before) std::cerr << id << '\n';
    }
    settings.gc_adapter = "off";
}

static void test_private_mem2_bottom_budget() {
    for (const char* id : {"RZDE01", "RZDP01", "RZDJ01"}) {
        FrontendState state;
        state.game_id = id;
        state.model.save_mode = "nand";
        state.use_sd = true;
        state.sd_catalog.games.push_back(ImageGame{});
        settings.gc_adapter = "off";
        settings.screenshots = "on";
        const ExtrasBudget without = EstimateExtras(state);
        EXPECT_TRUE(without.list().find("crash recorder") != std::string::npos);
        EXPECT_TRUE(without.list().find("screenshots") != std::string::npos);
        state.model.game.gc_controllers = "nunchuk";
        const ExtrasBudget with = EstimateExtras(state);
        EXPECT_TRUE(with.list().find("crash recorder") != std::string::npos);
        EXPECT_EQ(with.mem1() - without.mem1(), kBudgetNunchukFull);
        EXPECT_EQ(with.mem2() - without.mem2(), ((sizeof(gcad_hub) + 31) & ~std::size_t(31)) +
                                               ((sizeof(rtgcwii) + 31) & ~std::size_t(31)));
    }
    settings.screenshots = "off";
}

// "Controllers act as" on Default with a USB pad seen: USB controllers play
// as Classic Controllers, so the Classic Controller stand-in is counted (its
// build and state) where the plain build was; not with USB input off, nor
// in New Super Mario Bros. Wii (game_needs_most_of_mem2), nor where a form
// is chosen.
static void test_usb_classic_on_default() {
    FrontendState state;
    state.game_id = "RMCE01";
    state.model.save_mode = "nand";
    state.use_sd = true;
    state.sd_catalog.games.push_back(ImageGame{});
    settings.gc_adapter = "auto";
    adapter_plugged = true;
    settings.usb_input = "on";
    usb_pads = 0;
    const ExtrasBudget plain = EstimateExtras(state);
    usb_pads = 1;
    const ExtrasBudget usb = EstimateExtras(state);
    // Both are in the IPC buffer, so which build it is only shows in a channel.
    EXPECT_EQ(usb.mem1(), plain.mem1());
    EXPECT_EQ(usb.mem2(), plain.mem2());
    EXPECT_TRUE(usb.list().find("crash recorder") != std::string::npos);
    // A chosen form is counted as before, whatever USB pads are seen.
    state.model.game.gc_controllers = "gamecube";
    const ExtrasBudget gamecube = EstimateExtras(state);
    usb_pads = 0;
    EXPECT_EQ(EstimateExtras(state).total(), gamecube.total());
    state.model.game.gc_controllers.clear();
    // USB input off: the plain build, USB pads or not.
    usb_pads = 1;
    settings.usb_input = "off";
    EXPECT_EQ(EstimateExtras(state).total(), plain.total());
    settings.usb_input = "on";
    // New Super Mario Bros. Wii takes no Classic Controller and needs most
    // of MEM2: the plain build.
    state.game_id = "SMNE01";
    const ExtrasBudget nsmbw = EstimateExtras(state);
    usb_pads = 0;
    EXPECT_EQ(EstimateExtras(state).total(), nsmbw.total());
    settings.gc_adapter = "off";
    adapter_plugged = false;
}

int main() {
    test_adapter_budget();
    test_channel_adapter_budget();
    test_private_mem2_bottom_budget();
    test_usb_classic_on_default();
    test_clears_mem1_top_adapter_budget();
    test_code_build_adapter_budget();
    test_classic_without_adapter();
    if (g_failures != 0) return 1;
    std::cout << "ALL MEMORYBUDGET TESTS PASSED" << std::endl;
    return 0;
}
