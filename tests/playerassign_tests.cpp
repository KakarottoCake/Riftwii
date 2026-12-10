// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the production settings adapter with a cached and a saved copy,
// including every failure boundary before a settings write.
#include "playerassign.hpp"

#include <ogc/conf.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>

namespace {

using namespace riftwii;
int g_failures = 0;
#define EXPECT_TRUE(condition) do { if (!(condition)) { \
    std::cerr << "FAILED: " #condition " at line " << __LINE__ << '\n'; ++g_failures; } } while (0)

conf_pads g_cache{}, g_saved{};
bool g_released = false, g_dolphin = false, g_whole_nand = false;
s32 g_type = CONF_BIGARRAY, g_length = sizeof(conf_pads);
s32 g_read_error = 0, g_set_error = 0, g_save_error = 0;
unsigned g_reads = 0, g_sets = 0, g_saves = 0;
std::string g_log;

void Reset() {
    g_cache = {};
    g_cache.num_registered = 2;
    for (unsigned i = 0; i < 2; ++i) {
        g_cache.registered[i].bdaddr[0] = static_cast<std::uint8_t>(i + 1);
        std::memset(g_cache.registered[i].name, 'a' + i, 64);
        g_cache.active[i] = g_cache.registered[i];
    }
    std::memset(g_cache.unknown.name, 'U', 64);
    std::memset(g_cache.balance_board.name, 'B', 64);
    g_saved = g_cache;
    g_released = true;
    g_dolphin = false;
    g_whole_nand = false;
    g_type = CONF_BIGARRAY;
    g_length = sizeof(conf_pads);
    g_read_error = 0;
    g_set_error = 0;
    g_save_error = 0;
    g_reads = 0;
    g_sets = 0;
    g_saves = 0;
    g_log.clear();
}

void ChooseReversed() {
    PlayerOrder order{};
    order[0][0] = 2;
    order[1][0] = 1;
    riftwii::wii::ChoosePlayerOrder(order);
}

void TestRefusals() {
    Reset();
    riftwii::wii::SavePlayerOrderAfterShutdown();
    EXPECT_TRUE(g_reads == 0 && g_sets == 0 && g_saves == 0);
    ChooseReversed();
    g_released = false;
    riftwii::wii::SavePlayerOrderAfterShutdown();
    EXPECT_TRUE(g_reads == 0 && g_sets == 0 && g_saves == 0);
    g_released = true;
    g_dolphin = true;
    riftwii::wii::SavePlayerOrderAfterShutdown();
    EXPECT_TRUE(g_reads == 0 && g_sets == 0 && g_saves == 0);
    // A whole emulated NAND would receive the real Wii's settings cache.
    g_dolphin = false;
    g_whole_nand = true;
    riftwii::wii::SavePlayerOrderAfterShutdown();
    EXPECT_TRUE(g_reads == 0 && g_sets == 0 && g_saves == 0);
    EXPECT_TRUE(g_log.find("emulated NAND") != std::string::npos);

    Reset();
    g_type = 2;
    riftwii::wii::SavePlayerOrderAfterShutdown();
    EXPECT_TRUE(g_sets == 0 && g_saves == 0);
    g_type = CONF_BIGARRAY;
    --g_length;
    riftwii::wii::SavePlayerOrderAfterShutdown();
    EXPECT_TRUE(g_sets == 0 && g_saves == 0);
    g_length = sizeof(conf_pads);
    g_read_error = -1;
    riftwii::wii::SavePlayerOrderAfterShutdown();
    EXPECT_TRUE(g_sets == 0 && g_saves == 0);
    g_read_error = 0;
    g_cache.num_registered = 11;
    riftwii::wii::SavePlayerOrderAfterShutdown();
    EXPECT_TRUE(g_sets == 0 && g_saves == 0);
}

// A controller unpaired after it was given a number (its player slot names
// an address no longer in the paired list): the save goes ahead, that slot
// is emptied and the paired controller keeps the number it was given.
void TestUnpairedSinceChosen() {
    Reset();
    ChooseReversed();
    g_cache.registered[1].bdaddr[0] = 99;
    g_saved = g_cache;
    riftwii::wii::SavePlayerOrderAfterShutdown();
    EXPECT_TRUE(g_sets == 1 && g_saves == 1);
    EXPECT_TRUE(g_saved.active[0].bdaddr[0] == 0);
    EXPECT_TRUE(g_saved.active[1].bdaddr[0] == 1);
}

void TestSuccessAndNoRepeat() {
    Reset();
    const auto original = g_saved;
    ChooseReversed();
    riftwii::wii::SavePlayerOrderAfterShutdown();
    EXPECT_TRUE(g_sets == 1 && g_saves == 1);
    EXPECT_TRUE(g_saved.active[0].bdaddr[0] == 2);
    EXPECT_TRUE(g_saved.active[1].bdaddr[0] == 1);
    auto restored = g_saved;
    std::memcpy(restored.active, original.active, sizeof(restored.active));
    EXPECT_TRUE(std::memcmp(&restored, &original, sizeof(original)) == 0);
    EXPECT_TRUE(g_log.find("Player 1 was saved") != std::string::npos);
    riftwii::wii::SavePlayerOrderAfterShutdown();
    EXPECT_TRUE(g_sets == 1 && g_saves == 1);
}

void TestWriteFailures() {
    Reset();
    ChooseReversed();
    g_set_error = -2;
    riftwii::wii::SavePlayerOrderAfterShutdown();
    EXPECT_TRUE(g_saves == 0);
    EXPECT_TRUE(std::memcmp(&g_cache, &g_saved, sizeof(g_cache)) == 0);
    Reset();
    const auto original = g_saved;
    g_save_error = -3;
    riftwii::wii::SavePlayerOrderAfterShutdown();
    EXPECT_TRUE(g_saves == 1);
    EXPECT_TRUE(std::memcmp(&g_cache, &original, sizeof(original)) == 0);
    EXPECT_TRUE(std::memcmp(&g_saved, &original, sizeof(original)) == 0);
    EXPECT_TRUE(g_log.find("could not be saved") != std::string::npos);
}

}  // namespace

s32 CONF_GetType(const char*) { return g_type; }
s32 CONF_GetLength(const char*) { return g_length; }
s32 CONF_GetPadDevices(conf_pads* pads) {
    ++g_reads;
    if (g_read_error < 0) return g_read_error;
    *pads = g_cache;
    return 0;
}
s32 CONF_SetPadDevices(const conf_pads* pads) {
    ++g_sets;
    if (g_set_error < 0) return g_set_error;
    g_cache = *pads;
    return 0;
}
s32 CONF_SaveChanges() {
    ++g_saves;
    if (g_save_error < 0) return g_save_error;
    g_saved = g_cache;
    return 0;
}
std::uint32_t IRQ_Disable() { return 0; }
void IRQ_Restore(std::uint32_t) {}

namespace riftwii::wii {

bool running_in_dolphin() { return g_dolphin; }
bool wii_remotes_released() { return g_released; }
bool d2x_whole_nand_emulated() { return g_whole_nand; }
bool WpadReadAddress(int, PlayerAddress& address) {
    address = {};
    return false;
}
void logf(const char* format, ...) {
    char line[256];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    g_log += line;
}

}  // namespace riftwii::wii

int main() {
    TestRefusals();
    TestUnpairedSinceChosen();
    TestSuccessAndNoRepeat();
    TestWriteFailures();
    if (g_failures == 0) std::cout << "Player assignment settings tests passed.\n";
    return g_failures == 0 ? 0 : 1;
}
