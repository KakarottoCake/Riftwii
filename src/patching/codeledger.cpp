// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/codeledger.hpp"

namespace riftwii {

namespace {

constexpr unsigned kWindowWords = Mem2CodeSite::kWindowWords;
constexpr std::uint32_t kNop = 0x60000000u;

std::int32_t sign_extend(std::uint32_t value, unsigned bits) {
    const std::uint32_t sign = 1u << (bits - 1);
    return static_cast<std::int32_t>((value ^ sign) - sign);
}

}  // namespace

bool relocate_word(std::uint32_t word, std::uint32_t from, std::uint32_t to, std::uint32_t& out) {
    const std::uint32_t op = word >> 26;
    const bool absolute = (word & 2u) != 0;
    if (op == 18 && !absolute) {
        // b / bl: a 26-bit offset, +-32 MB.
        const std::uint32_t target = from + static_cast<std::uint32_t>(sign_extend(word & 0x03FFFFFCu, 26));
        const std::int64_t offset = static_cast<std::int64_t>(target) - static_cast<std::int64_t>(to);
        if (offset < -0x2000000 || offset >= 0x2000000) return false;
        out = (word & 0xFC000003u) | (static_cast<std::uint32_t>(offset) & 0x03FFFFFCu);
        return true;
    }
    if (op == 16 && !absolute) {
        // bc: a 16-bit offset, +-32 KB.
        const std::uint32_t target = from + static_cast<std::uint32_t>(sign_extend(word & 0xFFFCu, 16));
        const std::int64_t offset = static_cast<std::int64_t>(target) - static_cast<std::int64_t>(to);
        if (offset < -0x8000 || offset >= 0x8000) return false;
        out = (word & 0xFFFF0003u) | (static_cast<std::uint32_t>(offset) & 0xFFFCu);
        return true;
    }
    out = word;
    return true;
}

int CodeLedger::add_hook(CodeOwner owner, std::uint32_t function, std::uint32_t original, std::uint32_t installed,
                         std::uint32_t replay_at, std::uint32_t replay_word, std::uint8_t replay_words) {
    if (hook_count >= kMaxHooks) return -1;
    const int index = static_cast<int>(hook_count);
    LedgerHook& hook = hooks[hook_count++];
    hook = LedgerHook{};
    hook.function = function;
    hook.original = original;
    hook.installed = installed;
    hook.owner = owner;
    hook.live_at = function;
    hook.live_word = installed;
    hook.live_words = 1;
    if (replay_at == 0) return index;
    // Another owner's hook already on this function, now run from this
    // hook's replay: the one that was live at the function's first word.
    for (int n = index - 1; n >= 0; --n) {
        LedgerHook& under = hooks[n];
        if (under.function != function || under.covered_by >= 0 || under.live_at != function) continue;
        under.covered_by = index;
        under.live_at = replay_at;
        under.live_word = replay_word;
        under.live_words = replay_words == 4 ? 4 : 1;
        hook.covers = n;
        break;
    }
    return index;
}

void CodeLedger::require(int index, int needed) {
    if (index < 0 || needed < 0 || index == needed) return;
    if (static_cast<unsigned>(index) >= hook_count || static_cast<unsigned>(needed) >= hook_count) return;
    if (hooks[index].owner != hooks[needed].owner) return;
    hooks[index].needs |= std::uint64_t{1} << needed;
}

void CodeLedger::guard(int index, std::uint32_t at, std::uint32_t word) {
    if (index < 0 || static_cast<unsigned>(index) >= hook_count || at == 0) return;
    hooks[index].guard_at = at;
    hooks[index].guard_word = word;
}

bool CodeLedger::add_mapping(const Mem2CodeSite& site) {
    for (unsigned n = 0; n < mapping_count; ++n)
        if (mappings[n].window_at == site.window_at) return true;
    if (mapping_count >= kMaxMappings) return false;
    mappings[mapping_count++] = site;
    return true;
}

bool mem2_extra_code_known(const Mem2CodeScan& scan, std::string& why) {
    if ((scan.verdict != Mem2Code::Runs && scan.verdict != Mem2Code::DataOnly) || scan.sites.empty()) {
        why = "the game's MEM2 set-up is not known to run code";
        return false;
    }
    if (scan.sites.size() > CodeLedger::kMaxMappings) {
        why = "the game has more MEM2 mappings than RiftWii can keep track of";
        return false;
    }
    return true;
}

bool install_mem2_extra_code(const Mem2CodeScan& scan, CodeMemory& memory, CodeLedger& ledger, std::string& why) {
    if (!mem2_extra_code_known(scan, why)) return false;
    unsigned new_mappings = 0;
    for (const Mem2CodeSite& site : scan.sites) {
        bool original = true;
        bool installed = true;
        const unsigned first = (site.at - site.window_at) / 4;
        for (unsigned i = 0; i < Mem2CodeSite::kWindowWords; ++i) {
            const std::uint32_t now = memory.read(site.window_at + 4 * i);
            std::uint32_t expected = site.window[i];
            if (i >= first && i - first < site.words) expected = site.patched[i - first];
            original = original && now == site.window[i];
            installed = installed && now == expected;
        }
        if (!original && !installed) {
            why = "the game's MEM2 set-up changed after the patches went in";
            return false;
        }
        bool recorded = false;
        for (unsigned n = 0; n < ledger.mapping_count; ++n)
            if (ledger.mappings[n].window_at == site.window_at) recorded = true;
        if (!recorded) ++new_mappings;
    }
    if (new_mappings > CodeLedger::kMaxMappings - ledger.mapping_count) {
        why = "there is no room to keep track of the extras' MEM2 mappings";
        return false;
    }
    // All checks precede writes: a later changed window leaves every
    // mapping alone and all of these extras can safely stay unhooked.
    for (const Mem2CodeSite& site : scan.sites) {
        ledger.add_mapping(site);
        if (site.rewrites()) memory.write(site.at, site.patched, site.words);
    }
    ledger.mappings_needed_by_extras = true;
    return true;
}

int CodeLedger::find(CodeOwner owner, std::uint32_t function) const {
    for (unsigned n = 0; n < hook_count; ++n)
        if (hooks[n].owner == owner && hooks[n].function == function) return static_cast<int>(n);
    return -1;
}

CodeSettled settle_after_codes(const CodeLedger& ledger, CodeMemory& memory, const bool (&stays)[kCodeOwners]) {
    CodeSettled result;
    const unsigned count = ledger.hook_count;
    // Where each hook's branch is as the walk goes: taking one out that sat
    // over another moves the one under it back to the function's first word.
    std::uint32_t live_at[CodeLedger::kMaxHooks];
    std::uint32_t live_word[CodeLedger::kMaxHooks];
    std::uint8_t live_words[CodeLedger::kMaxHooks];
    bool out[CodeLedger::kMaxHooks] = {};
    std::uint64_t gone = 0;  // taken out, or a code put its own hook over it
    for (unsigned n = 0; n < count; ++n) {
        const LedgerHook& hook = ledger.hooks[n];
        live_at[n] = hook.live_at;
        live_word[n] = hook.live_word;
        live_words[n] = hook.live_words;
        const std::uint64_t bit = std::uint64_t{1} << n;
        // Its owner going, or a word it relies on changed by a code.
        out[n] = !stays[static_cast<unsigned>(hook.owner)] ||
                 (hook.guard_at != 0 && memory.read(hook.guard_at) != hook.guard_word);
        if (memory.read(hook.live_at) != hook.live_word) result.rewritten |= bit;
        if (out[n] || (result.rewritten & bit) != 0) gone |= bit;
    }
    // A hook another owner's hook sits over is reached only through that
    // one: where a code wrote over the newer hook, the one under it is gone
    // from the game's path as well (newest first, so a chain carries down).
    for (unsigned k = count; k-- > 0;) {
        const int over = ledger.hooks[k].covered_by;
        if (over < 0 || (result.rewritten & (std::uint64_t{1} << over)) == 0) continue;
        result.rewritten |= std::uint64_t{1} << k;
        gone |= std::uint64_t{1} << k;
    }
    // A staying hook that needs one that's gone comes out too, and so on.
    for (bool changed = true; changed;) {
        changed = false;
        for (unsigned n = 0; n < count; ++n) {
            if (out[n] || (ledger.hooks[n].needs & gone) == 0) continue;
            out[n] = true;
            gone |= std::uint64_t{1} << n;
            changed = true;
        }
    }
    for (unsigned n = 0; n < count; ++n)
        if (out[n]) result.out |= std::uint64_t{1} << n;
    // The newest first, so a hook put over another is undone before it.
    for (unsigned k = count; k-- > 0;) {
        if (!out[k]) continue;
        const LedgerHook& hook = ledger.hooks[k];
        // Only where its branch still is: a code's own hook stays.
        if (memory.read(live_at[k]) != live_word[k]) continue;
        // At the function's first word, its first instruction as it was; in
        // a newer hook's replay, the same instruction re-encoded there.
        std::uint32_t word = 0;
        if (!relocate_word(hook.original, hook.function, live_at[k], word)) continue;
        if (live_words[k] == 4) {
            const std::uint32_t restored[4] = {word, kNop, kNop, kNop};
            memory.write(live_at[k], restored, 4);
        } else {
            memory.write(live_at[k], &word, 1);
        }
        ++result.reverted;
        // What was written is the branch of the hook it sat over, re-encoded
        // where it now lives: that hook is live there now, at the function's
        // first word or in a third owner's replay (CodeRabbit CLI).
        if (hook.covers >= 0) {
            const unsigned under = static_cast<unsigned>(hook.covers);
            live_at[under] = live_at[k];
            live_word[under] = word;
            live_words[under] = 1;
        }
    }
    // Any remaining MEM2 code needs its mappings, including extras that
    // were installed without a controller hook.
    if (stays[static_cast<unsigned>(CodeOwner::Pad)] || ledger.mappings_needed_by_extras) {
        for (unsigned n = 0; n < ledger.mapping_count; ++n) {
            const Mem2CodeSite& site = ledger.mappings[n];
            std::uint32_t want[kWindowWords];
            for (unsigned i = 0; i < kWindowWords; ++i) want[i] = site.window[i];
            const unsigned first = (site.at - site.window_at) / 4;
            for (unsigned i = 0; i < site.words && first + i < kWindowWords; ++i) want[first + i] = site.patched[i];
            bool same = true;
            for (unsigned i = 0; i < kWindowWords; ++i) same = same && memory.read(site.window_at + 4 * i) == want[i];
            if (same) continue;
            memory.write(site.window_at, want, kWindowWords);
            ++result.restored;
        }
    }
    return result;
}

}  // namespace riftwii
