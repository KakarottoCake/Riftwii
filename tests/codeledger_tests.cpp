// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdint>
#include <iostream>
#include <map>

#include "riftwii/codeledger.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << std::hex << (a) << " != " << (b) << std::dec << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

namespace {

// Memory as words by address; anything never written reads 0.
class Memory final : public CodeMemory {
public:
    std::map<std::uint32_t, std::uint32_t> words;
    unsigned writes = 0;
    std::uint32_t read(std::uint32_t at) const override {
        const auto it = words.find(at);
        return it == words.end() ? 0 : it->second;
    }
    void write(std::uint32_t at, const std::uint32_t* in, unsigned count) override {
        for (unsigned i = 0; i < count; ++i) words[at + 4 * i] = in[i];
        ++writes;
    }
};

std::uint32_t branch(std::uint32_t from, std::uint32_t to) {
    return 0x48000000u | ((to - from) & 0x03FFFFFCu);
}

// Mario Kart Wii's PADRead and its first instruction (stwu r1,-80(r1)), the
// pad code's jump into MEM2, and the screenshot hook's entry and replay, as
// Dolphin showed them on 3 Dec 2026.
constexpr std::uint32_t kPadRead = 0x801AF3ACu;
constexpr std::uint32_t kPadReadFirst = 0x9421FFB0u;
constexpr std::uint32_t kPadJump = 0x817EE680u;
constexpr std::uint32_t kShotHook = 0x817ED578u;
constexpr std::uint32_t kShotReplay = 0x817ED620u;
constexpr std::uint32_t kWpadRead = 0x801E1000u, kWpadReadFirst = 0x7C0802A6u;
constexpr std::uint32_t kWpadFormat = 0x801E11A0u, kWpadFormatFirst = 0x9421FFE0u;
constexpr std::uint32_t kCodeHook = 0x80001800u;  // where a cheat code's own hook goes

constexpr bool kAll[kCodeOwners] = {true, true, true, true};
constexpr bool kPadOut[kCodeOwners] = {false, true, true, true};
constexpr bool kNone[kCodeOwners] = {false, false, false, false};

// The pad's hook on PADRead, then the screenshots' over it, as the launch
// installs them.
void install_chain(CodeLedger& ledger, Memory& memory) {
    const std::uint32_t pad_branch = branch(kPadRead, kPadJump);
    memory.words[kPadRead] = pad_branch;
    ledger.add_hook(CodeOwner::Pad, kPadRead, kPadReadFirst, pad_branch);
    const std::uint32_t replay = branch(kShotReplay, kPadJump);
    const std::uint32_t shot_branch = branch(kPadRead, kShotHook);
    memory.words[kShotReplay] = replay;
    memory.words[kPadRead] = shot_branch;
    ledger.add_hook(CodeOwner::Screenshots, kPadRead, pad_branch, shot_branch, kShotReplay, replay);
}

}  // namespace

// The pad taken out: its hook's first instruction back (as f4c0b935 did).
static void test_revert() {
    CodeLedger ledger;
    Memory memory;
    memory.words[kPadRead] = branch(kPadRead, kPadJump);
    const int added = ledger.add_hook(CodeOwner::Pad, kPadRead, kPadReadFirst, branch(kPadRead, kPadJump));
    EXPECT_EQ(added, 0);
    const CodeSettled settled = settle_after_codes(ledger, memory, kPadOut);
    EXPECT_EQ(memory.read(kPadRead), kPadReadFirst);
    EXPECT_EQ(settled.reverted, 1u);
    // Staying: nothing written.
    CodeLedger kept;
    Memory same;
    same.words[kPadRead] = branch(kPadRead, kPadJump);
    kept.add_hook(CodeOwner::Pad, kPadRead, kPadReadFirst, branch(kPadRead, kPadJump));
    settle_after_codes(kept, same, kAll);
    EXPECT_EQ(same.writes, 0u);
}

// A code that put its own hook over the pad's keeps it (CodeRabbit on #670).
static void test_code_hook_kept() {
    CodeLedger ledger;
    Memory memory;
    ledger.add_hook(CodeOwner::Pad, kPadRead, kPadReadFirst, branch(kPadRead, kPadJump));
    memory.words[kPadRead] = branch(kPadRead, kCodeHook);
    const CodeSettled settled = settle_after_codes(ledger, memory, kPadOut);
    EXPECT_EQ(memory.read(kPadRead), branch(kPadRead, kCodeHook));
    EXPECT_EQ(settled.reverted, 0u);
}

// The screenshots' hook over the pad's: the pad out, the screenshots stay.
// The first word keeps the screenshots' branch; their replay gets PADRead's
// first instruction instead of the jump into the pad code (CodeRabbit on
// #669, 0bdb3618; Dolphin m2l-rollback2).
static void test_chain_pad_out() {
    CodeLedger ledger;
    Memory memory;
    install_chain(ledger, memory);
    EXPECT_EQ(ledger.hooks[0].live_at, kShotReplay);
    EXPECT_EQ(ledger.hooks[0].covered_by, 1);
    EXPECT_EQ(ledger.hooks[1].covers, 0);
    settle_after_codes(ledger, memory, kPadOut);
    EXPECT_EQ(memory.read(kPadRead), branch(kPadRead, kShotHook));
    EXPECT_EQ(memory.read(kShotReplay), kPadReadFirst);
    // Both staying: the chain as installed.
    CodeLedger kept;
    Memory same;
    install_chain(kept, same);
    settle_after_codes(kept, same, kAll);
    EXPECT_EQ(same.writes, 0u);
    EXPECT_EQ(same.read(kShotReplay), branch(kShotReplay, kPadJump));
}

// Both out: the newer comes out first, putting the pad's branch back at the
// first word, and then the pad's, putting PADRead's own instruction there.
static void test_chain_both_out() {
    CodeLedger ledger;
    Memory memory;
    install_chain(ledger, memory);
    const CodeSettled settled = settle_after_codes(ledger, memory, kNone);
    EXPECT_EQ(memory.read(kPadRead), kPadReadFirst);
    EXPECT_EQ(settled.reverted, 2u);
}

// Three owners on one function: the crash recorder's hook over the
// screenshots' over the pad's. The crash recorder stays, the other two go:
// its replay ends with the function's own first instruction, as the
// screenshots' branch is undone there and then the pad's (CodeRabbit CLI).
static void test_chain_three() {
    constexpr std::uint32_t kCrashHook = 0x817F0000u, kCrashReplay = 0x817F0040u;
    CodeLedger ledger;
    Memory memory;
    install_chain(ledger, memory);
    const std::uint32_t shot_branch = branch(kPadRead, kShotHook);
    const std::uint32_t crash_replay = branch(kCrashReplay, kShotHook);
    const std::uint32_t crash_branch = branch(kPadRead, kCrashHook);
    memory.words[kCrashReplay] = crash_replay;
    memory.words[kPadRead] = crash_branch;
    ledger.add_hook(CodeOwner::Crashes, kPadRead, shot_branch, crash_branch, kCrashReplay, crash_replay);
    constexpr bool kCrashesOnly[kCodeOwners] = {false, false, true, false};
    const CodeSettled settled = settle_after_codes(ledger, memory, kCrashesOnly);
    EXPECT_EQ(memory.read(kPadRead), crash_branch);
    EXPECT_EQ(memory.read(kCrashReplay), kPadReadFirst);
    EXPECT_EQ(settled.reverted, 2u);
}

// A code that replaced the screenshots' branch: neither the screenshots'
// nor (in their replay) the pad's is touched where the code's hook now sits.
static void test_chain_code_over_top() {
    CodeLedger ledger;
    Memory memory;
    install_chain(ledger, memory);
    memory.words[kPadRead] = branch(kPadRead, kCodeHook);
    settle_after_codes(ledger, memory, kPadOut);
    EXPECT_EQ(memory.read(kPadRead), branch(kPadRead, kCodeHook));
    // The replay, still the pad's, gets the first instruction (unreached now).
    EXPECT_EQ(memory.read(kShotReplay), kPadReadFirst);
    // Staying, both are reported gone from the game's path: the pad's is
    // reached only through the screenshots' replay.
    CodeLedger kept;
    Memory same;
    install_chain(kept, same);
    same.words[kPadRead] = branch(kPadRead, kCodeHook);
    const CodeSettled settled = settle_after_codes(kept, same, kAll);
    EXPECT_FALSE(settled.ours(0));
    EXPECT_FALSE(settled.ours(1));
    EXPECT_EQ(same.read(kShotReplay), branch(kShotReplay, kPadJump));
}

// WPADRead's hook needs WPADSetDataFormat's (install's rule, CodeRabbit on
// #650): a code that put its own hook over WPADSetDataFormat's takes
// WPADRead's out, while the pad stays (CodeRabbit on #669).
static void test_requires() {
    CodeLedger ledger;
    Memory memory;
    const std::uint32_t read_branch = branch(kWpadRead, kPadJump);
    const std::uint32_t format_branch = branch(kWpadFormat, kPadJump + 16);
    memory.words[kWpadRead] = read_branch;
    memory.words[kWpadFormat] = format_branch;
    const int read = ledger.add_hook(CodeOwner::Pad, kWpadRead, kWpadReadFirst, read_branch);
    const int format = ledger.add_hook(CodeOwner::Pad, kWpadFormat, kWpadFormatFirst, format_branch);
    ledger.require(read, format);
    // Unchanged: nothing.
    settle_after_codes(ledger, memory, kAll);
    EXPECT_EQ(memory.writes, 0u);
    memory.words[kWpadFormat] = branch(kWpadFormat, kCodeHook);
    const CodeSettled settled = settle_after_codes(ledger, memory, kAll);
    EXPECT_EQ(memory.read(kWpadRead), kWpadReadFirst);
    EXPECT_EQ(memory.read(kWpadFormat), branch(kWpadFormat, kCodeHook));
    EXPECT_EQ(settled.reverted, 1u);
    // Another owner's hook can't be required.
    CodeLedger mixed;
    const int pad = mixed.add_hook(CodeOwner::Pad, kWpadRead, kWpadReadFirst, read_branch);
    const int shot = mixed.add_hook(CodeOwner::Screenshots, kWpadFormat, kWpadFormatFirst, format_branch);
    mixed.require(pad, shot);
    EXPECT_EQ(mixed.hooks[pad].needs, 0u);
}

// The MEM2 mappings: put back as installed while the pad stays; left as a
// code made them when it goes (CodeRabbit on #670, ded672f0).
static void test_mappings() {
    Mem2CodeSite site;
    site.window_at = 0x80381910u;
    for (unsigned i = 0; i < Mem2CodeSite::kWindowWords; ++i) site.window[i] = 0x60000000u + i;
    site.at = site.window_at + 16;
    site.words = 2;
    site.original[0] = site.window[4];
    site.original[1] = site.window[5];
    site.patched[0] = 0x7C958BA6u;
    site.patched[1] = 0x7C748BA6u;
    const auto load = [&](Memory& memory) {
        for (unsigned i = 0; i < Mem2CodeSite::kWindowWords; ++i) memory.words[site.window_at + 4 * i] = site.window[i];
        memory.words[site.at] = site.patched[0];
        memory.words[site.at + 4] = site.patched[1];
        memory.words[site.window_at + 4] = 0xDEADBEEFu;  // a code's change
    };
    CodeLedger ledger;
    EXPECT_TRUE(ledger.add_mapping(site));
    Memory kept;
    load(kept);
    const CodeSettled settled = settle_after_codes(ledger, kept, kAll);
    EXPECT_EQ(settled.restored, 1u);
    EXPECT_EQ(kept.read(site.window_at + 4), site.window[1]);
    EXPECT_EQ(kept.read(site.at), site.patched[0]);
    Memory gone;
    load(gone);
    settle_after_codes(ledger, gone, kPadOut);
    EXPECT_EQ(gone.read(site.window_at + 4), 0xDEADBEEFu);
    EXPECT_EQ(gone.writes, 0u);
}

// A code build's Pro Controller translator alone (#710): its one branch on
// IOS_IoctlvAsync, over the virtual SD card's own hook there. With its owner
// out (a code changed its memory) the virtual SD card's branch comes back
// and the adapter's hook stays; with every owner staying nothing moves; a
// code's own word over it is left where it is.
static void test_translator_out() {
    constexpr std::uint32_t kIoctlv = 0x801DA2C0u;
    constexpr std::uint32_t kVeneer = 0x80002460u;  // its jump in low memory
    const std::uint32_t vsd_branch = 0x48000000u | 0x7C;  // a plain branch, as the SD card's hook (any target)
    const std::uint32_t translator_branch = branch(kIoctlv, kVeneer);
    const std::uint32_t pad_branch = branch(kPadRead, kPadJump);
    const auto load = [&](CodeLedger& ledger, Memory& memory) {
        memory.words[kPadRead] = pad_branch;
        ledger.add_hook(CodeOwner::Pad, kPadRead, kPadReadFirst, pad_branch);
        memory.words[kIoctlv] = translator_branch;
        ledger.add_hook(CodeOwner::Translator, kIoctlv, vsd_branch, translator_branch);
    };
    constexpr bool kTranslatorOut[kCodeOwners] = {true, true, true, false};
    {
        CodeLedger ledger;
        Memory memory;
        load(ledger, memory);
        const CodeSettled settled = settle_after_codes(ledger, memory, kTranslatorOut);
        EXPECT_EQ(memory.read(kIoctlv), vsd_branch);
        EXPECT_EQ(memory.read(kPadRead), pad_branch);
        EXPECT_EQ(settled.reverted, 1u);
        EXPECT_FALSE(settled.ours(ledger.find(CodeOwner::Translator, kIoctlv)));
        EXPECT_TRUE(settled.ours(ledger.find(CodeOwner::Pad, kPadRead)));
    }
    {
        CodeLedger ledger;
        Memory memory;
        load(ledger, memory);
        const CodeSettled settled = settle_after_codes(ledger, memory, kAll);
        EXPECT_EQ(memory.read(kIoctlv), translator_branch);
        EXPECT_EQ(settled.reverted, 0u);
    }
    {
        CodeLedger ledger;
        Memory memory;
        load(ledger, memory);
        const std::uint32_t code_branch = branch(kIoctlv, kCodeHook);
        memory.words[kIoctlv] = code_branch;
        settle_after_codes(ledger, memory, kTranslatorOut);
        EXPECT_EQ(memory.read(kIoctlv), code_branch);
    }
}

static void test_extra_mem2_mappings() {
    Mem2CodeScan scan;
    std::string why;
    Memory memory;
    CodeLedger ledger;
    EXPECT_FALSE(install_mem2_extra_code(scan, memory, ledger, why));
    EXPECT_EQ(memory.writes, 0u);
    Mem2CodeSite site;
    site.window_at = 0x80380000;
    site.at = site.window_at + 16;
    site.words = 2;
    for (unsigned i = 0; i < Mem2CodeSite::kWindowWords; ++i) site.window[i] = 0x60000000 + i;
    site.original[0] = site.window[4];
    site.original[1] = site.window[5];
    site.patched[0] = 0x7C958BA6;
    site.patched[1] = 0x7C748BA6;
    scan.verdict = Mem2Code::DataOnly;
    scan.sites.push_back(site);
    Mem2CodeSite second = site;
    second.window_at += 0x100;
    second.at += 0x100;
    scan.sites.push_back(second);
    for (const Mem2CodeSite& entry : scan.sites)
        for (unsigned i = 0; i < Mem2CodeSite::kWindowWords; ++i)
            memory.words[entry.window_at + 4 * i] = entry.window[i];
    // A changed later window must leave the earlier mapping untouched too.
    memory.words[second.window_at] = 0xDEADBEEF;
    EXPECT_FALSE(install_mem2_extra_code(scan, memory, ledger, why));
    EXPECT_EQ(memory.writes, 0u);
    EXPECT_EQ(ledger.mapping_count, 0u);
    memory.words[second.window_at] = second.window[0];
    // No controller hook: both data-only mappings must still be enabled.
    EXPECT_TRUE(install_mem2_extra_code(scan, memory, ledger, why));
    EXPECT_EQ(memory.read(site.at), site.patched[0]);
    EXPECT_EQ(memory.read(second.at + 4), second.patched[1]);
    EXPECT_EQ(ledger.mapping_count, 2u);
    EXPECT_TRUE(ledger.mappings_needed_by_extras);
    // A controller already installed the same mappings: share each once.
    EXPECT_TRUE(install_mem2_extra_code(scan, memory, ledger, why));
    EXPECT_EQ(ledger.mapping_count, 2u);
    memory.words[site.at] = 0;
    const CodeSettled settled = settle_after_codes(ledger, memory, kPadOut);
    EXPECT_EQ(settled.restored, 1u);
    EXPECT_EQ(memory.read(site.at), site.patched[0]);
    // Unknown, mixed or incomplete scans never authorize MEM2 extras.
    scan.verdict = Mem2Code::Unknown;
    EXPECT_FALSE(mem2_extra_code_known(scan, why));
    scan.mixed = true;
    EXPECT_FALSE(mem2_extra_code_known(scan, why));
    scan.verdict = Mem2Code::Runs;
    scan.sites.resize(CodeLedger::kMaxMappings + 1, site);
    EXPECT_FALSE(mem2_extra_code_known(scan, why));
    // A mapping that already runs code needs no rewrite, but is guarded.
    scan.sites.resize(1);
    scan.sites[0].patched[0] = site.original[0];
    scan.sites[0].patched[1] = site.original[1];
    Memory runs;
    CodeLedger runs_ledger;
    for (unsigned i = 0; i < Mem2CodeSite::kWindowWords; ++i)
        runs.words[site.window_at + 4 * i] = site.window[i];
    EXPECT_TRUE(install_mem2_extra_code(scan, runs, runs_ledger, why));
    EXPECT_EQ(runs.writes, 0u);
    EXPECT_EQ(runs_ledger.mapping_count, 1u);
}

static void test_relocate() {
    std::uint32_t out = 0;
    // b from 0x80001000 to 0x80002000, moved to 0x80001800: still to 0x80002000.
    EXPECT_TRUE(relocate_word(branch(0x80001000u, 0x80002000u), 0x80001000u, 0x80001800u, out));
    EXPECT_EQ(out, branch(0x80001800u, 0x80002000u));
    // bl keeps its link bit.
    EXPECT_TRUE(relocate_word(branch(0x80001000u, 0x80002000u) | 1u, 0x80001000u, 0x80001800u, out));
    EXPECT_EQ(out, branch(0x80001800u, 0x80002000u) | 1u);
    // Out of reach from MEM2.
    EXPECT_FALSE(relocate_word(branch(0x80001000u, 0x80002000u), 0x80001000u, 0x93000000u, out));
    // bc, a 16-bit offset.
    EXPECT_TRUE(relocate_word(0x41820010u, 0x80001000u, 0x80001008u, out));
    EXPECT_EQ(out, 0x41820008u);
    // Absolute and plain instructions as they are.
    EXPECT_TRUE(relocate_word(kPadReadFirst, kPadRead, kShotReplay, out));
    EXPECT_EQ(out, kPadReadFirst);
    EXPECT_TRUE(relocate_word(0x48000002u | 0x100u, 0x80001000u, 0x80009000u, out));
    EXPECT_EQ(out, 0x48000102u);
}

// A first instruction that is itself a relative branch, moved into a
// replay, still goes where it went.
static void test_chain_relative_original() {
    CodeLedger ledger;
    Memory memory;
    const std::uint32_t first = branch(kPadRead, 0x801B0000u);
    const std::uint32_t pad_branch = branch(kPadRead, kPadJump);
    ledger.add_hook(CodeOwner::Pad, kPadRead, first, pad_branch);
    const std::uint32_t replay = branch(kShotReplay, kPadJump);
    memory.words[kShotReplay] = replay;
    memory.words[kPadRead] = branch(kPadRead, kShotHook);
    ledger.add_hook(CodeOwner::Screenshots, kPadRead, pad_branch, branch(kPadRead, kShotHook), kShotReplay, replay);
    settle_after_codes(ledger, memory, kPadOut);
    EXPECT_EQ(memory.read(kShotReplay), branch(kShotReplay, 0x801B0000u));
}

static void test_full() {
    CodeLedger ledger;
    for (unsigned n = 0; n < CodeLedger::kMaxHooks; ++n) {
        const int added = ledger.add_hook(CodeOwner::Pad, 0x80100000u + 4 * n, 0, 1);  // once: EXPECT_EQ repeats its operands
        EXPECT_EQ(added, static_cast<int>(n));
    }
    const int refused = ledger.add_hook(CodeOwner::Pad, 0x80200000u, 0, 1);
    EXPECT_EQ(refused, -1);
    EXPECT_EQ(ledger.find(CodeOwner::Pad, 0x80100008u), 2);
    EXPECT_EQ(ledger.find(CodeOwner::Crashes, 0x80100008u), -1);
}

// A guard word (rumble's: the setting read inside WPADControlMotor its hook
// mirrors): a code that changed it takes that one hook out, only where its
// branch still is; the pad's other hooks stay.
static void test_guard() {
    constexpr std::uint32_t kMotor = 0x801B0400u, kMotorFirst = 0x9421FFF0u;
    constexpr std::uint32_t kSettingRead = 0x801B0420u, kSettingWord = 0x880D9F2Cu;
    CodeLedger ledger;
    Memory memory;
    const std::uint32_t read_branch = branch(kPadRead, kPadJump);
    const std::uint32_t motor_branch = branch(kMotor, kPadJump + 16);
    memory.words[kPadRead] = read_branch;
    memory.words[kMotor] = motor_branch;
    memory.words[kSettingRead] = kSettingWord;
    const int read = ledger.add_hook(CodeOwner::Pad, kPadRead, kPadReadFirst, read_branch);
    const int motor = ledger.add_hook(CodeOwner::Pad, kMotor, kMotorFirst, motor_branch);
    ledger.guard(motor, kSettingRead, kSettingWord);
    CodeSettled settled = settle_after_codes(ledger, memory, kAll);
    EXPECT_EQ(memory.writes, 0u);
    EXPECT_TRUE(settled.ours(motor));
    memory.words[kSettingRead] = 0x38600001u;  // a code changed the setting read
    settled = settle_after_codes(ledger, memory, kAll);
    EXPECT_EQ(memory.read(kMotor), kMotorFirst);
    EXPECT_EQ(memory.read(kPadRead), read_branch);
    EXPECT_FALSE(settled.ours(motor));
    EXPECT_TRUE(settled.ours(read));
    EXPECT_EQ(settled.reverted, 1u);
    // No guard set at address 0.
    ledger.guard(read, 0, 0);
    EXPECT_EQ(ledger.hooks[read].guard_at, 0u);
}

// What the walk reports: which hooks a code wrote over and which came out,
// for a part that depends on them (#670's Classic route) to check.
static void test_report() {
    CodeLedger ledger;
    Memory memory;
    const std::uint32_t read_branch = branch(kWpadRead, kPadJump);
    const std::uint32_t format_branch = branch(kWpadFormat, kPadJump + 16);
    memory.words[kWpadRead] = read_branch;
    memory.words[kWpadFormat] = format_branch;
    const int read = ledger.add_hook(CodeOwner::Pad, kWpadRead, kWpadReadFirst, read_branch);
    const int format = ledger.add_hook(CodeOwner::Pad, kWpadFormat, kWpadFormatFirst, format_branch);
    // A code put WPADRead's own first instruction back: rewritten, and the
    // code's word stays.
    memory.words[kWpadRead] = kWpadReadFirst;
    const CodeSettled settled = settle_after_codes(ledger, memory, kAll);
    EXPECT_EQ(settled.rewritten, std::uint64_t{1} << read);
    EXPECT_EQ(settled.out, 0u);
    EXPECT_FALSE(settled.ours(read));
    EXPECT_TRUE(settled.ours(format));
    EXPECT_EQ(memory.writes, 0u);
    EXPECT_FALSE(settled.ours(-1));
    // The pad out: every pad hook reported out.
    Memory fresh;
    fresh.words[kWpadRead] = read_branch;
    fresh.words[kWpadFormat] = format_branch;
    const CodeSettled gone = settle_after_codes(ledger, fresh, kPadOut);
    EXPECT_EQ(gone.out, (std::uint64_t{1} << read) | (std::uint64_t{1} << format));
    EXPECT_FALSE(gone.ours(format));
}

// A MEM2 blob (screenshots at MEM2's top) chaining over a MEM1-veneered pad
// hook writes a 4-word absolute jump into its replay slot. Taking the pad out
// must overwrite all four words (the original instruction + three nops), not
// leave the trailing ori/mtctr/bctr behind.
static void test_chain_four_word_replay() {
    constexpr std::uint32_t kMem2ShotReplay = 0x93501200u;
    constexpr std::uint32_t kNop = 0x60000000u;
    CodeLedger ledger;
    Memory memory;
    const std::uint32_t pad_branch = branch(kPadRead, kPadJump);
    const std::uint32_t shot_branch = branch(kPadRead, 0x80002420u);
    ledger.add_hook(CodeOwner::Pad, kPadRead, kPadReadFirst, pad_branch);
    // 4-word absolute jump in MEM2 replay: lis r12; ori r12; mtctr r12; bctr.
    memory.words[kMem2ShotReplay + 0] = 0x3D808000u;
    memory.words[kMem2ShotReplay + 4] = 0x618C2EE0u;
    memory.words[kMem2ShotReplay + 8] = 0x7D8903A6u;
    memory.words[kMem2ShotReplay + 12] = 0x4E800420u;
    memory.words[kPadRead] = shot_branch;
    ledger.add_hook(CodeOwner::Screenshots, kPadRead, pad_branch, shot_branch, kMem2ShotReplay,
                    memory.words[kMem2ShotReplay + 0], 4);
    const CodeSettled settled = settle_after_codes(ledger, memory, kPadOut);
    EXPECT_EQ(settled.reverted, 1u);
    EXPECT_EQ(memory.read(kPadRead), shot_branch);
    EXPECT_EQ(memory.read(kMem2ShotReplay + 0), kPadReadFirst);
    EXPECT_EQ(memory.read(kMem2ShotReplay + 4), kNop);
    EXPECT_EQ(memory.read(kMem2ShotReplay + 8), kNop);
    EXPECT_EQ(memory.read(kMem2ShotReplay + 12), kNop);
}

int main() {
    test_guard();
    test_report();
    test_chain_four_word_replay();
    test_revert();
    test_code_hook_kept();
    test_chain_pad_out();
    test_chain_both_out();
    test_chain_code_over_top();
    test_chain_three();
    test_requires();
    test_mappings();
    test_translator_out();
    test_extra_mem2_mappings();
    test_relocate();
    test_chain_relative_original();
    test_full();
    if (g_failures != 0) return 1;
    std::cout << "ALL CODELEDGER TESTS PASSED" << std::endl;
    return 0;
}
