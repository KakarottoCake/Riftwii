// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

#include "riftwii/padplace.hpp"

namespace riftwii {

// Every word RiftWii writes into the game's code before the codes' run
// (run_codes_before_game), so the clean-up after that run works from one
// list instead of each hook keeping its own record (CodeRabbit on #669 and
// #670 kept finding gaps between those records). Platform-free, so host
// tests drive it with a pretend memory.

// Who wrote a word.
enum class CodeOwner : std::uint8_t {
    Pad,          // the GameCube adapter's and the stand-in's hooks, and the MEM2 set-up rewrites they need
    Screenshots,  // the screenshot hook
    Crashes,      // the crash recorder
    Translator,   // a code build's Wii U Pro Controller translator alone, on IOS_IoctlvAsync (#710)
};
constexpr unsigned kCodeOwners = 4;

// The memory the ledger reads and writes: the Wii's own, or a test's.
class CodeMemory {
public:
    virtual std::uint32_t read(std::uint32_t at) const = 0;
    // Writes `count` words and makes them code (cache flushed, instruction
    // cache invalidated, on a Wii).
    virtual void write(std::uint32_t at, const std::uint32_t* words, unsigned count) = 0;

protected:
    ~CodeMemory() = default;
};

// One hook: the branch written over a game function's first instruction.
struct LedgerHook {
    std::uint32_t function = 0;   // the game function
    std::uint32_t original = 0;   // its first instruction before this hook
    std::uint32_t installed = 0;  // the branch written there
    CodeOwner owner = CodeOwner::Pad;
    // Other hooks (bit n: hooks[n], the same owner's) this one is no use
    // without, as install decided which go in together: WPADRead's needs
    // WPADSetDataFormat's, the HOME Menu's four need each other.
    std::uint64_t needs = 0;
    // Where this hook's branch is now. Another owner's hook put over the same
    // function moves it: the first word then holds the newer branch, and this
    // one runs from that hook's replay (`live_at`, re-encoded there as
    // `live_word`).
    std::uint32_t live_at = 0;
    std::uint32_t live_word = 0;
    // How many words the hook occupies at `live_at`: 1 for a single relative
    // branch, or 4 for a 16-byte absolute jump written in a MEM2 blob's
    // replay slot (reverted to the original instruction plus 3 nops).
    std::uint8_t live_words = 1;
    int covered_by = -1;  // the hook put over this one, -1: none
    int covers = -1;      // the hook this one was put over, -1: none
    // A word elsewhere in the game this hook relies on (0: none): a code
    // that changed it takes this hook out on its own (rumble's: the setting
    // read inside WPADControlMotor that its hook mirrors).
    std::uint32_t guard_at = 0;
    std::uint32_t guard_word = 0;
};

struct CodeLedger {
    // The pad's sites, the screenshots' two, the crash recorder's two, the
    // translator's one, room for more (static_assert below); a bit each in
    // `needs`.
    static constexpr unsigned kMaxHooks = 32;
    // Each MEM2 mapping of the game's set-ups (scan_mem2_code; every scanned
    // game has 5 set-ups, 11 mappings).
    static constexpr unsigned kMaxMappings = 16;

    LedgerHook hooks[kMaxHooks];
    unsigned hook_count = 0;
    riftwii::Mem2CodeSite mappings[kMaxMappings];
    unsigned mapping_count = 0;
    // MEM2-top screenshots, crashes or Wii Remote hooks still need these
    // mappings even if the controller hook comes out after the codes run.
    bool mappings_needed_by_extras = false;

    // A hook just written at `function` by `owner`; returns its index, or -1
    // with no room (the caller then takes its branch back out). When another
    // owner's hook is already on `function`, `replay_at` is where the new
    // hook's replay re-branches to it, with `replay_word` (0 otherwise) and
    // `replay_words` (1 for a relative branch, 4 for an absolute jump in MEM2).
    int add_hook(CodeOwner owner, std::uint32_t function, std::uint32_t original, std::uint32_t installed,
                 std::uint32_t replay_at = 0, std::uint32_t replay_word = 0, std::uint8_t replay_words = 1);
    // Hooks[index] goes in only with hooks[needed] (both the same owner's).
    void require(int index, int needed);
    // Hooks[index] comes out if the word at `at` no longer reads `word`.
    void guard(int index, std::uint32_t at, std::uint32_t word);
    // MEM2 set-up mappings, shared by the pad and MEM2-top extras.
    bool add_mapping(const riftwii::Mem2CodeSite& site);
    // The index of `owner`'s hook on `function`, -1: none.
    int find(CodeOwner owner, std::uint32_t function) const;
};
static_assert(CodeLedger::kMaxHooks <= 64, "a bit each in LedgerHook::needs");
static_assert(CodeLedger::kMaxHooks >= kPadHookSites + 4 + 4 + 1,
              "the pad's sites, the screenshots' and crashes', the translator's, spare");

// MEM2-top extras have no MEM1 fallback. Require a complete known scan,
// then check every window after patches before rewriting any mapping.
// Already-installed pad mappings are accepted and shared in the ledger.
bool mem2_extra_code_known(const Mem2CodeScan& scan, std::string& why);
bool install_mem2_extra_code(const Mem2CodeScan& scan, CodeMemory& memory, CodeLedger& ledger, std::string& why);

struct CodeSettled {
    unsigned reverted = 0;      // hooks taken back out
    unsigned restored = 0;      // mappings put back as installed
    std::uint64_t rewritten = 0;  // bit n: a code put its own word where hooks[n]'s branch was
    std::uint64_t out = 0;        // bit n: hooks[n] taken out (where a code's word sat there, it stays)
    // Whether hooks[index] is still RiftWii's and in after the codes: a
    // part that depends on it (#670's Classic route) turns itself off if not.
    bool ours(int index) const {
        if (index < 0 || index >= 64) return false;
        return ((rewritten | out) & (std::uint64_t{1} << index)) == 0;
    }
};

// After the codes' run: each owner whose `stays` is false has its hooks
// taken out, the newest first (a hook over another is undone before the one
// under it). A hook comes out only where its branch is still where it was
// left: a code that put its own hook over it keeps it. Where another owner's
// hook sits over it, that hook's replay gets the function's first
// instruction back instead, so the other hook carries on into the game's own
// function. A staying owner's hook comes out too when a code changed its
// guard word, or when one it `needs` was rewritten or came out. MEM2
// mappings are put back as installed while the pad or MEM2-top extras
// need them; otherwise they are left as the codes left them.
CodeSettled settle_after_codes(const CodeLedger& ledger, CodeMemory& memory, const bool (&stays)[kCodeOwners]);

// `word` as it was at `from`, re-encoded to mean the same at `to`: a relative
// branch gets a new offset, anything else is position-independent as it is
// (install only moves instructions `displaceable` lets through). False when a
// relative branch can't reach from `to`.
bool relocate_word(std::uint32_t word, std::uint32_t from, std::uint32_t to, std::uint32_t& out);

}  // namespace riftwii
