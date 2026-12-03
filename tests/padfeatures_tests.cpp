// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The pad code's parts that ride on hooks of their own, turned off after the
// codes' run where a code took one (include/riftwii/padfeatures.hpp). Each
// part's row is a past review finding on the Classic Controllers pull
// request (#670): the Classic route, then the HOME Menu by the controller.
#include <cstdint>
#include <iostream>
#include <map>

#include "riftwii/padfeatures.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))

using namespace riftwii;

namespace {

// Memory as words by address; anything never written reads 0.
class Memory final : public CodeMemory {
public:
    std::map<std::uint32_t, std::uint32_t> words;
    std::uint32_t read(std::uint32_t at) const override {
        const auto it = words.find(at);
        return it == words.end() ? 0 : it->second;
    }
    void write(std::uint32_t at, const std::uint32_t* in, unsigned count) override {
        for (unsigned i = 0; i < count; ++i) words[at + 4 * i] = in[i];
    }
};

// Made-up game functions, each with a stwu as its first word.
constexpr std::uint32_t kSetFormat = 0x80200000u;
constexpr std::uint32_t kWpadRead = 0x80200100u;
constexpr std::uint32_t kKpadRead = 0x80200200u;
constexpr std::uint32_t kProbe = 0x80200300u;
constexpr std::uint32_t kHbmCalc = 0x80200400u;
constexpr std::uint32_t kHbmSelect = 0x80200500u;
constexpr std::uint32_t kFirst = 0x9421FFE0u;
constexpr std::uint32_t kCodeWord = 0x60000000u;  // a code's own word (nop)

std::uint32_t branch_at(std::uint32_t function) { return 0x48000000u | ((0x81000000u - function) & 0x03FFFFFCu); }

// The pad's hooks on `functions`, each as install leaves it in memory.
void hook(CodeLedger& ledger, Memory& memory, std::initializer_list<std::uint32_t> functions) {
    for (const std::uint32_t f : functions) {
        ledger.add_hook(CodeOwner::Pad, f, kFirst, branch_at(f));
        memory.words[f] = branch_at(f);
    }
}

CodeSettled settle(const CodeLedger& ledger, Memory& memory) {
    const bool stays[kCodeOwners] = {true, true, true};
    return settle_after_codes(ledger, memory, stays);
}

// With no code touching them, both parts keep running.
void TestNothingTaken() {
    CodeLedger ledger;
    Memory memory;
    hook(ledger, memory, {kSetFormat, kWpadRead, kKpadRead, kProbe, kHbmCalc, kHbmSelect});
    PadFeatureHooks features;
    features.add(PadFeature::ClassicRoute, ledger, {kSetFormat, kWpadRead});
    features.add(PadFeature::HomeByController, ledger, {kKpadRead, kProbe, kHbmCalc, kHbmSelect});
    const CodeSettled settled = settle(ledger, memory);
    EXPECT_FALSE(features.lost(PadFeature::ClassicRoute, settled));
    EXPECT_FALSE(features.lost(PadFeature::HomeByController, settled));
}

// A code putting its own word over WPADRead's hook turns the Classic route
// off and leaves the HOME Menu by the controller on (CodeRabbit on #670: a
// code putting WPADRead's entry back had left the route on).
void TestClassicReadTaken() {
    CodeLedger ledger;
    Memory memory;
    hook(ledger, memory, {kSetFormat, kWpadRead, kKpadRead, kProbe, kHbmCalc, kHbmSelect});
    PadFeatureHooks features;
    features.add(PadFeature::ClassicRoute, ledger, {kSetFormat, kWpadRead});
    features.add(PadFeature::HomeByController, ledger, {kKpadRead, kProbe, kHbmCalc, kHbmSelect});
    memory.words[kWpadRead] = kCodeWord;
    const CodeSettled settled = settle(ledger, memory);
    EXPECT_TRUE(features.lost(PadFeature::ClassicRoute, settled));
    EXPECT_FALSE(features.lost(PadFeature::HomeByController, settled));
}

// The WPADRead route still rides on the KPAD read's hook, which hides the
// Classic Controller's statuses from the game: a code over it turns the
// route off, so the game doesn't get one Classic Controller twice
// (CodeRabbit on #670).
void TestClassicKpadTaken() {
    CodeLedger ledger;
    Memory memory;
    hook(ledger, memory, {kSetFormat, kWpadRead, kKpadRead, kProbe});
    PadFeatureHooks features;
    features.add(PadFeature::ClassicRoute, ledger, {kSetFormat, kWpadRead, kKpadRead, kProbe});
    EXPECT_FALSE(features.lost(PadFeature::ClassicRoute, settle(ledger, memory)));
    memory.words[kKpadRead] = kCodeWord;
    EXPECT_TRUE(features.lost(PadFeature::ClassicRoute, settle(ledger, memory)));
}

// A code over HBMCalc's hook turns the HOME Menu by the controller off; the
// 2007 HOME Menu (no HBMGetSelectBtnNum hooked) is judged on the hooks it
// has (CodeRabbit on #670: home_on had stayed set).
void TestHomeCalcTaken() {
    CodeLedger ledger;
    Memory memory;
    hook(ledger, memory, {kKpadRead, kProbe, kHbmCalc});
    PadFeatureHooks features;
    features.add(PadFeature::HomeByController, ledger, {kKpadRead, kProbe, kHbmCalc, 0});
    EXPECT_FALSE(features.lost(PadFeature::HomeByController, settle(ledger, memory)));
    memory.words[kHbmCalc] = kCodeWord;
    EXPECT_TRUE(features.lost(PadFeature::HomeByController, settle(ledger, memory)));
}

// A function the pad never hooked (found, but its hook stayed out) is no
// part of the judgement, and a part that isn't on is never lost.
void TestUnhookedAndOff() {
    CodeLedger ledger;
    Memory memory;
    hook(ledger, memory, {kSetFormat, kKpadRead});
    PadFeatureHooks features;
    features.add(PadFeature::ClassicRoute, ledger, {kSetFormat, kWpadRead, kKpadRead});
    memory.words[kWpadRead] = kCodeWord;  // not the pad's: no matter
    const CodeSettled settled = settle(ledger, memory);
    EXPECT_FALSE(features.lost(PadFeature::ClassicRoute, settled));
    EXPECT_FALSE(features.lost(PadFeature::HomeByController, settled));
}

// Only the pad's own hooks count: a screenshot hook on a function the pad
// doesn't hook isn't one of the route's.
void TestOtherOwners() {
    CodeLedger ledger;
    Memory memory;
    hook(ledger, memory, {kSetFormat});
    ledger.add_hook(CodeOwner::Screenshots, kWpadRead, kFirst, branch_at(kWpadRead));
    memory.words[kWpadRead] = kCodeWord;
    PadFeatureHooks features;
    features.add(PadFeature::ClassicRoute, ledger, {kSetFormat, kWpadRead});
    EXPECT_FALSE(features.lost(PadFeature::ClassicRoute, settle(ledger, memory)));
}

// More hooks than a row holds: the part counts as lost, which only turns it
// off.
void TestTooMany() {
    CodeLedger ledger;
    Memory memory;
    hook(ledger, memory, {kSetFormat, kWpadRead, kKpadRead, kProbe, kHbmCalc});
    PadFeatureHooks features;
    features.add(PadFeature::HomeByController, ledger, {kSetFormat, kWpadRead, kKpadRead, kProbe, kHbmCalc});
    EXPECT_TRUE(features.lost(PadFeature::HomeByController, settle(ledger, memory)));
}

}  // namespace

int main() {
    TestNothingTaken();
    TestClassicReadTaken();
    TestClassicKpadTaken();
    TestHomeCalcTaken();
    TestUnhookedAndOff();
    TestOtherOwners();
    TestTooMany();
    if (g_failures) {
        std::cerr << g_failures << " padfeatures check(s) failed" << std::endl;
        return 1;
    }
    std::cout << "padfeatures tests passed" << std::endl;
    return 0;
}
