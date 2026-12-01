// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <iostream>

#include "fault_hook.h"
#include "gcadapter.hpp"
#include "loadersettings.hpp"
#include "memorybudget.hpp"
#include "memorybudget_blobs.hpp"
#include "rtgcwii.h"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) EXPECT_TRUE((a) == (b))

namespace riftwii::wii {
static LoaderSettings settings;
static bool adapter_plugged = false;
static bool wii_u = false;

bool is_wii_u() { return wii_u; }

LoaderSettings& Settings() { return settings; }
const char* tr(const char* english) { return english; }
// frontend.cpp's, without the drive lookups this test does not need.
std::string EffectiveSaveMode(const FrontendState& state) {
    return effective_save_mode(state.model.save_mode, settings.saves_every_game);
}
bool GcAdapterMenuLastView(GcAdapterView& view) {
    view.open = adapter_plugged;
    view.link = adapter_plugged ? GCAD_LINK_POLL : GCAD_LINK_NONE;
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
                 {"pointing", kBudgetPointingFull}};
    // The stand-in's hook takes the crash recorder's place (boot.cpp), so
    // the recorder isn't counted with a form (JackW6809 on #651).
    const auto fault_mem2 = (sizeof(rt_fault_state) + 31) & ~std::size_t(31);
    EXPECT_TRUE(off.list().find("crash recorder") != std::string::npos);
    for (const auto& f : forms) {
        state.model.game.gc_controllers = f.form;
        const ExtrasBudget standin = EstimateExtras(state);
        EXPECT_EQ(standin.pieces.size(), off.pieces.size());
        EXPECT_EQ(standin.mem1() + budget_fault.size - off.mem1(), f.bytes);
        EXPECT_EQ(standin.mem2() + fault_mem2 - off.mem2(), state_bytes);
        EXPECT_TRUE(standin.list().find("crash recorder") == std::string::npos);
    }
    // A Wii U has no GameCube ports of its own: with no adapter a form takes
    // nothing and the crash recorder stays.
    wii_u = true;
    for (const auto& f : forms) {
        state.model.game.gc_controllers = f.form;
        const ExtrasBudget wii_u_off = EstimateExtras(state);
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
            const auto state_bytes = (sizeof(gcad_hub) + 31) & ~std::size_t(31);
            EXPECT_EQ(with_adapter.mem1() - without_adapter.mem1(), budget_pad.size);
            EXPECT_EQ(with_adapter.mem2() - without_adapter.mem2(), state_bytes);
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
                EXPECT_TRUE(with_adapter.mem1() >= 160 * 1024 + budget_pad.size + budget_fault.size);
            }
        }
    }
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

int main() {
    test_adapter_budget();
    test_code_build_adapter_budget();
    test_classic_without_adapter();
    if (g_failures != 0) return 1;
    std::cout << "ALL MEMORYBUDGET TESTS PASSED" << std::endl;
    return 0;
}
