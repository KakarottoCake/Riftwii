// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/hbmsearch.hpp"
#include "riftwii/byteorder.hpp"

#include "codescan.hpp"
#include "riftwii/checkedalloc.hpp"

#include <algorithm>
#include <cstring>

namespace riftwii {
using namespace codescan;
namespace {

constexpr std::uint32_t kIndexChannel = 0x5460103Au;  // slwi r0,r3,2
constexpr std::int32_t kBlockFields = 0x400;  // the callbacks sit past the control block's buffers
constexpr std::uint32_t kCmpwiR3Busy = 0x2C03FFFEu;  // cmpwi r3,-2
constexpr std::uint32_t kStatusRequest = 0x15;  // the status request report
constexpr std::uint32_t kBctrl = 0x4E800421u;

// The function holding the word at `address`: its `stwu r1` going back, or
// the first word after the `blr` that ends the function before it (a leaf
// with no frame), past padding. 0 when neither comes within `limit` words.
std::uint32_t function_start(const std::vector<CodeRange>& text, std::uint32_t address, unsigned limit) {
    for (unsigned back = 0; back <= limit && back * 4 <= address; ++back) {
        std::uint32_t insn = 0;
        if (!word_at(text, address - back * 4, insn)) return 0;
        if (is_stwu_r1(insn)) return address - back * 4;
        if (back == 0 || insn != kBlr) continue;
        std::uint32_t first = address - back * 4 + 4;
        std::uint32_t next = 0;
        while (first < address && word_at(text, first, next) && (next == 0 || next == kNop)) first += 4;
        return first;
    }
    return 0;
}

// Calls `visit(address, insn)` for every word from `start` to its function's
// `blr` (at most `limit` words); stops early when `visit` returns false.
template <typename Visit>
void each_word(const std::vector<CodeRange>& text, std::uint32_t start, unsigned limit, Visit visit) {
    for (unsigned i = 0; i < limit; ++i) {
        std::uint32_t insn = 0;
        if (!word_at(text, start + i * 4, insn)) return;
        if (!visit(start + i * 4, insn)) return;
        if (insn == kBlr) return;
    }
}

// The KPAD status's fields the ring walker stores: the device type and the
// controller's error, as every SDK seen since 2007 lays them out.
constexpr std::int32_t kDevTypeOffset = 0x5C;
constexpr std::int32_t kWpadErrOffset = 0x5D;
// The 2006 KPAD (Excite Truck, Marvel Ultimate Alliance): a 136-byte
// status with the device type as a word at 0x5C, and a byte at 0x85 (the
// error, copied from the WPAD status's) its read stores.
constexpr std::int32_t kStatus2006Bytes = 136;
constexpr std::int32_t kWpadErr2006Offset = 0x85;
constexpr std::int32_t kMinStatusBytes = 0x80;
constexpr std::int32_t kMaxStatusBytes = 0x200;
constexpr unsigned kMinBackSteps = 3;
constexpr unsigned kErrorCopyWithin = 24;  // words from the read's start

// The function right after the one at `start` (up to `limit` words long,
// to its first `blr`), past any padding; 0 when there is none.
std::uint32_t next_function(const std::vector<CodeRange>& text, std::uint32_t start, unsigned limit) {
    std::uint32_t end = 0;
    each_word(text, start, limit, [&](std::uint32_t at, std::uint32_t w) {
        if (w == kBlr) end = at;
        return true;
    });
    if (end == 0) return 0;
    std::uint32_t next = end + 4, insn = 0;
    while (word_at(text, next, insn) && (insn == 0 || insn == kNop) && next < end + 64) next += 4;
    return word_at(text, next, insn) ? next : 0;
}

// Whether the wrapper at `at` keeps r3 (`mr rN,r3`) before its first call:
// it takes an argument, which HBMGetSelectBtnNum doesn't (Dr. Mario Online
// Rx has HBMSetAdjustFlag(BOOL) right after HBMDraw).
bool keeps_argument(const std::vector<CodeRange>& text, std::uint32_t at) {
    bool keeps = false;
    each_word(text, at, 16, [&](std::uint32_t, std::uint32_t w) {
        if (is_call(w)) return false;
        const bool mr_from_r3 = opcode(w) == 31 && ((w >> 1) & 0x3FFu) == 444u && reg_d(w) == 3 && ((w >> 11) & 31u) == 3u;
        keeps = keeps || mr_from_r3;
        return true;
    });
    return keeps;
}

// HBMGetSelectBtnNum, given where it should start: a short wrapper (a
// `stwu`, a call within 16 words, ended within 40, taking no argument;
// 2009 on), or a short leaf that answers -1 while the menu runs (`li
// r3,-1` within 12 words; the 2007 builds: Brawl, Mario Kart Wii, Cruis'n
// USA, and the C++ menu's inner one).
bool looks_like_select(const std::vector<CodeRange>& text, std::uint32_t at) {
    constexpr std::uint32_t kLiR3MinusOne = 0x3860FFFFu;
    std::uint32_t first = 0;
    if (at == 0 || !word_at(text, at, first)) return false;
    bool calls = false, ended = false, minus_one = false;
    unsigned words = 0;
    each_word(text, at, 40, [&](std::uint32_t where, std::uint32_t w) {
        ++words;
        calls = calls || (is_call(w) && where < at + 64);
        minus_one = minus_one || (w == kLiR3MinusOne && where < at + 48);
        if (w == kBlr) ended = true;
        return true;
    });
    if (!ended) return false;
    if (is_stwu_r1(first)) return calls && !keeps_argument(text, at);
    return minus_one && words <= 12;
}

// HBMCalc's answer, where it returns the button the menu ended on (the C++
// HOME Menu, 2008 on: Dr. Mario Online Rx): the leaf it calls last, right
// before its epilogue (`lwz` from the frame, `mtlr r0`, `addi r1`), whose
// r3 it passes back untouched. 0 when the last call isn't such a leaf.
std::uint32_t calc_answer(const std::vector<CodeRange>& text, std::uint32_t calc) {
    std::uint32_t last_call = 0, last_call_insn = 0;
    bool epilogue_only = false;
    each_word(text, calc, 64, [&](std::uint32_t at, std::uint32_t w) {
        if (is_call(w)) {
            last_call = at;
            last_call_insn = w;
            epilogue_only = true;
            return true;
        }
        const bool restores = opcode(w) == 32 && reg_a(w) == 1 && reg_d(w) != 3;  // lwz rN,d(r1)
        const bool frame_end = w == kMtlrR0 || (opcode(w) == 14 && reg_d(w) == 1 && reg_a(w) == 1);
        if (!(restores || frame_end || w == kBlr)) epilogue_only = false;
        return true;
    });
    if (last_call == 0 || !epilogue_only) return 0;
    const std::uint32_t leaf = branch_target(last_call_insn, last_call);
    std::uint32_t first = 0;
    if (!word_at(text, leaf, first) || is_stwu_r1(first)) return 0;
    return looks_like_select(text, leaf) ? leaf : 0;
}

// The 2006 KPAD's read, where no later one is found: the one function that
// walks a ring of 136-byte statuses backwards (`mulli rD,rA,136` and at
// least three `addi rD,rA,-136`), copies the status's device type as a word
// (`stw` at 0x5C) and stores its error (`stb` at 0x85). Excite Truck
// (0x80047c0c) and Marvel Ultimate Alliance (0x8039e3d4). Three arguments,
// no error's address.
KpadRead find_kpad_read_2006(const std::vector<CodeRange>& text) {
    KpadRead found;
    unsigned matches = 0;
    each_framed_function(text, SIZE_MAX, [&](const CodeRange& r, std::size_t start, std::size_t end) {
        bool multiplied = false, dev_type = false, error = false;
        unsigned back_steps = 0;
        for (std::size_t k = start; k < end; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            const std::int32_t value = simm(insn);
            if (opcode(insn) == 7 && value == kStatus2006Bytes) multiplied = true;     // mulli
            if (opcode(insn) == 14 && value == -kStatus2006Bytes) ++back_steps;        // addi
            if (opcode(insn) == 36 && value == kDevTypeOffset) dev_type = true;        // stw
            if (opcode(insn) == 38 && value == kWpadErr2006Offset) error = true;       // stb
        }
        if (!multiplied || back_steps < kMinBackSteps || !dev_type || !error) return;
        if (lr_saved_before_frame(r.bytes, start)) return;  // its entry is earlier: not hooked
        found.address = r.address + static_cast<std::uint32_t>(4 * start);
        found.status_bytes = static_cast<std::uint32_t>(kStatus2006Bytes);
        ++matches;
    });
    return matches == 1 ? found : KpadRead{};
}

}  // namespace

KpadRead find_kpad_read(const std::vector<CodeRange>& text) {
    KpadRead found;
    unsigned matches = 0;
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr) continue;
        const std::size_t words = r.size / 4;
        std::size_t i = 0;
        // One function at a time, from one `stwu r1` to the next.
        while (i < words) {
            while (i < words && !is_stwu_r1(be32(r.bytes + 4 * i))) ++i;
            if (i >= words) break;
            const std::size_t start = i++;
            while (i < words && !is_stwu_r1(be32(r.bytes + 4 * i))) ++i;
            // The sizes multiplied and stepped back by, and the two stores.
            std::int32_t sizes_multiplied[8] = {};
            unsigned multiplied = 0;
            unsigned back_steps[8] = {};
            bool dev_type = false, wpad_err = false;
            for (std::size_t k = start; k < i; ++k) {
                const std::uint32_t insn = be32(r.bytes + 4 * k);
                const std::int32_t value = simm(insn);
                if (opcode(insn) == 7 && value >= kMinStatusBytes && value <= kMaxStatusBytes && multiplied < 8) {
                    sizes_multiplied[multiplied++] = value;  // mulli
                } else if (opcode(insn) == 38) {           // stb
                    dev_type = dev_type || value == kDevTypeOffset;
                    wpad_err = wpad_err || value == kWpadErrOffset;
                }
            }
            if (!dev_type || !wpad_err || multiplied == 0) continue;
            for (std::size_t k = start; k < i; ++k) {
                const std::uint32_t insn = be32(r.bytes + 4 * k);
                if (opcode(insn) != 14) continue;  // addi rD,rA,-S
                for (unsigned m = 0; m < multiplied; ++m)
                    if (simm(insn) == -sizes_multiplied[m]) ++back_steps[m];
            }
            std::int32_t size = 0;
            for (unsigned m = 0; m < multiplied; ++m)
                if (back_steps[m] >= kMinBackSteps) size = sizes_multiplied[m];
            if (size == 0) continue;
            if (lr_saved_before_frame(r.bytes, start)) continue;  // its entry is earlier: not hooked
            found.address = r.address + static_cast<std::uint32_t>(4 * start);
            found.status_bytes = static_cast<std::uint32_t>(size);
            ++matches;
        }
    }
    if (matches == 0) return find_kpad_read_2006(text);
    if (matches != 1) return KpadRead{};
    // The newer read keeps its fourth argument, the error's address, for
    // later: `mr rN,r6` among its first words, next to its copies of r3 to
    // r5 (Naruto, Kamen Rider, Ranger Cross). The 2007 read takes three
    // (Brawl, Mario Kart Wii), and r6 is whatever its caller left there.
    each_word(text, found.address, kErrorCopyWithin, [&](std::uint32_t, std::uint32_t w) {
        const bool or_form = opcode(w) == 31 && ((w >> 1) & 0x3FFu) == 444 && (w & 1u) == 0;  // or rA,rS,rB
        if (or_form && reg_d(w) == 6 && ((w >> 11) & 31u) == 6 && reg_a(w) != 6) found.takes_error = true;
        return !found.takes_error;
    });
    return found;
}

std::uint32_t find_wpad_get_info(const std::vector<CodeRange>& text) {
    constexpr std::int32_t kStatusReport = 0x15;
    constexpr std::int32_t kBusy = -2;
    constexpr std::int32_t kCommandBytes = 48;
    std::uint32_t found = 0;
    unsigned matches = 0;
    each_framed_function(text, SIZE_MAX, [&](const CodeRange& r, std::size_t start, std::size_t end) {
        bool index = false, report = false, busy = false, command = false;
        // The copies of r4 and r5 (the info and the callback) stored to
        // the stack (the request's own fields): a prologue saving the
        // same registers before the copies doesn't count (CodeRabbit on
        // #616), nor a copy written over first. The copies are followed
        // as the other finders follow them (RegTrack: a `mr rX,r4` after
        // r4 was written copies something else, and an early return's
        // restore a branch goes around doesn't end a copy; JackW6809 on
        // #651).
        bool info_kept = false, callback_kept = false;
        if (lr_saved_before_frame(r.bytes, start)) return;  // its entry is earlier: not hooked
        RegTrack regs(text, r, end, RegTrack::kArguments);
        regs.follow(4);
        regs.follow(5);
        for (std::size_t k = start; k < end; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            const std::int32_t value = simm(insn);
            index = index || insn == kIndexChannel;
            const bool li = opcode(insn) == 14 && reg_a(insn) == 0;
            report = report || (li && value == kStatusReport);
            busy = busy || (li && value == kBusy);
            command = command || (opcode(insn) == 7 && value == kCommandBytes);  // mulli
            if (opcode(insn) == 36 && reg_a(insn) == 1) {  // stw rS,d(r1): a copy, not r4 or r5 itself
                const std::uint32_t s = reg_d(insn);
                if (s != 4 && ((regs.copies(4) >> s) & 1u)) info_kept = true;
                if (s != 5 && ((regs.copies(5) >> s) & 1u)) callback_kept = true;
            }
            regs.step(k);
        }
        const bool keeps = info_kept && callback_kept;
        if (!(index && report && busy && command && keeps)) return;
        found = r.address + static_cast<std::uint32_t>(4 * start);
        ++matches;
    });
    return matches == 1 ? found : 0;
}

WpadConnect2006 find_wpad_connect_2006(const std::vector<CodeRange>& text) {
    constexpr std::int32_t kConnectCallback = 2020;  // in the Oct 3 2006 WPAD's control block
    constexpr std::size_t kMaxWords = 40;
    WpadConnect2006 found;
    unsigned matches = 0;
    // The setter ends at its return: leaf code after it, before the next
    // framed function, isn't counted (function_end).
    each_framed_function(text, kMaxWords, [&](const CodeRange& r, std::size_t start, std::size_t end) {
        RegTrack regs(text, r, end, RegTrack::kArguments | RegTrack::kAddresses);
        regs.follow(4);  // the new callback, the second argument
        std::uint32_t table = 0;
        std::uint32_t swapped = 0;  // the table whose block's callback was loaded and stored
        bool two = false;           // another table swapped too: not guessed
        int block = -1;
        bool loads = false, stores = false;
        for (std::size_t k = start; k < end; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            const std::uint32_t d = reg_d(insn), a = reg_a(insn);
            const std::uint32_t r4_here = regs.copies(4);  // as this instruction finds them
            const bool lwzx = opcode(insn) == 31 && ((insn >> 1) & 0x3FFu) == 23;
            const std::uint32_t base = lwzx ? regs.address(a) : 0;  // the table, as it finds it
            regs.step(k);
            if (lwzx && base != 0) {
                // A new lookup: a load and a store through the block it
                // gives count afresh, even from the same table
                // (CodeRabbit on #616).
                loads = stores = false;
                table = base;
                block = static_cast<int>(d);
                continue;
            }
            if (block >= 0 && static_cast<int>(a) == block && simm(insn) == kConnectCallback) {
                loads = loads || opcode(insn) == 32;  // lwz
                // stw of the new callback, not another value (a cleared
                // slot): CodeRabbit CLI, #616.
                stores = stores || (opcode(insn) == 36 && ((r4_here >> d) & 1u));
            }
            // The block's register written with anything else (`lwz
            // r4,8(r1)`), or clobbered by a call (CodeRabbit CLI): what
            // goes through it after isn't the block.
            if (block >= 0 && regs.clobbers(k, static_cast<unsigned>(block)) &&
                !epilogue_restore(r.bytes, k, end)) {
                block = -1;
                loads = stores = false;
            }
            // The first table with both keeps them: a later lookup in
            // another table doesn't take its place, but a second swap
            // through another table makes the function ambiguous
            // (CodeRabbit CLI, #616).
            if (loads && stores) {
                if (swapped == 0) swapped = table;
                else if (table != swapped) two = true;
            }
        }
        if (swapped == 0 || two) return;
        found.table = swapped;
        found.offset = static_cast<std::uint32_t>(kConnectCallback);
        ++matches;
    });
    return matches == 1 ? found : WpadConnect2006{};
}

namespace {

bool is_li(std::uint32_t insn, std::int32_t value) { return opcode(insn) == 14 && reg_a(insn) == 0 && simm(insn) == value; }

// `cmpwi rA,value` in cr0.
bool is_cmpwi(std::uint32_t insn, std::int32_t value) {
    return opcode(insn) == 11 && reg_d(insn) == 0 && simm(insn) == value;
}

// `slwi rX,rS,2` (`rlwinm rX,rS,2,0,29`) for an rS in `channel` (r3, the
// channel, and its copies, one bit each): the channel as an index into a
// table of words.
bool indexes_channel(std::uint32_t insn, std::uint32_t channel) {
    return (insn & ~(31u << 16) & ~(31u << 21)) == 0x5400103Au && ((channel >> reg_d(insn)) & 1u);
}

// WPAD's per-channel callback setters: the (table, offset) pair of each
// short framed function that takes a channel's control block from a table
// (`lwzx`) and swaps one word of it past its buffers, loading the old
// callback and storing its second argument (r4, or a copy) in its place.
std::vector<std::pair<std::uint32_t, std::int32_t>> wpad_setters(const std::vector<CodeRange>& text) {
    constexpr std::size_t kMaxSetterWords = 48;
    std::vector<std::pair<std::uint32_t, std::int32_t>> setters;
    bool out_of_room = false;
    each_framed_function(text, kMaxSetterWords, [&](const CodeRange& r, std::size_t start, std::size_t end) {
        if (out_of_room) return;
        RegTrack regs(text, r, end, RegTrack::kArguments | RegTrack::kAddresses);
        regs.follow(4);  // the new callback, the second argument
        std::uint32_t table = 0;
        const std::size_t first_of_function = setters.size();
        int block = -1;
        // The block's fields loaded so far (another field read between the
        // old callback's load and the store doesn't hide it: CodeRabbit
        // CLI, #616).
        std::vector<std::int32_t> loaded;
        for (std::size_t k = start; k < end; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            const std::uint32_t d = reg_d(insn), a = reg_a(insn);
            const std::uint32_t r4_here = regs.copies(4);  // as this instruction finds them
            const bool lwzx = opcode(insn) == 31 && ((insn >> 1) & 0x3FFu) == 23;
            const std::uint32_t base = lwzx ? regs.address(a) : 0;  // the table, as it finds it
            regs.step(k);
            if (lwzx && base != 0) {
                table = base;
                block = static_cast<int>(d);
                loaded.clear();  // a load from another block isn't this one's
                continue;
            }
            // The block register written with anything else (a reload from
            // the stack, another value): a load and a store through it after
            // this aren't the table's block (CodeRabbit CLI, #15). A load into
            // it from the block itself ends it too.
            if (block >= 0 && regs.clobbers(k, static_cast<unsigned>(block))) {
                // An epilogue's restore (epilogue_restore: off r1, then the
                // frame undone and a return or tail call) doesn't end it: an
                // early error return branched around leaves the block as it
                // was for the swap after it.
                if (!epilogue_restore(r.bytes, k, end)) {
                    block = -1;
                    loaded.clear();
                }
                continue;
            }
            if (block < 0 || static_cast<int>(a) != block || simm(insn) < kBlockFields) continue;
            if (opcode(insn) == 32) {  // lwz: the old callback
                if (std::find(loaded.begin(), loaded.end(), simm(insn)) == loaded.end()) loaded.push_back(simm(insn));
                continue;
            }
            if (opcode(insn) != 36 || std::find(loaded.begin(), loaded.end(), simm(insn)) == loaded.end() ||
                !((r4_here >> d) & 1u))
                continue;
            // stw: the new one, the second argument. Once per function, though
            // more than one of its paths swaps the same slot.
            const std::pair<std::uint32_t, std::int32_t> setter(table, simm(insn));
            // Its length comes from the game's code: grown through the
            // checked push (AGENTS.md). With no room, the list is dropped
            // and the finders that use it find nothing, as in a game without
            // these setters (CodeRabbit on #616).
            if (std::find(setters.begin() + static_cast<std::ptrdiff_t>(first_of_function), setters.end(), setter) ==
                    setters.end() &&
                !try_push_back(setters, setter))
                out_of_room = true;
        }
    });
    if (out_of_room) setters.clear();
    return setters;
}

}  // namespace

std::uint32_t find_wpad_get_info_later(const std::vector<CodeRange>& text, std::uint32_t block_table) {
    constexpr std::size_t kMaxWords = 48;
    if (block_table == 0) return 0;
    std::uint32_t found = 0;
    bool two = false;
    each_framed_function(text, kMaxWords, [&](const CodeRange& r, std::size_t start, std::size_t end) {
        RegTrack regs(text, r, end, RegTrack::kAddresses);
        bool table = false, several = false;
        std::uint32_t target = 0;
        for (std::size_t k = start; k < end; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            const bool bl = is_call(insn);
            // The table's address built here: an `addi` from a `lis` half,
            // as the registers were before it (RegTrack).
            regs.step(k);
            if (opcode(insn) == 14 && regs.address(reg_d(insn)) == block_table) table = true;
            if (bl && k + 1 < end && be32(r.bytes + 4 * (k + 1)) == kCmpwiR3Busy) {
                const std::uint32_t here = branch_target(insn, r.address + static_cast<std::uint32_t>(4 * k));
                // Two different busy-checked calls in one function: not
                // guessed (CodeRabbit CLI, #616); the same one twice is fine.
                if (target != 0 && target != here) several = true;
                target = here;
            }
        }
        if (!table || target == 0) return;
        // Two different busy-checked calls in a function that makes the
        // table: not guessed, whether or not the last one's target is in
        // the game's code (recorded before that check, so the answer
        // doesn't depend on the order the functions come in; JackW6809 on
        // #651).
        if (several) {
            two = true;
            return;
        }
        // The target is in the game's code, or it isn't a function to hook
        // (CodeRabbit CLI, #616).
        bool in_code = false;
        for (const CodeRange& c : text)
            in_code = in_code || (c.bytes != nullptr && target >= c.address && target - c.address + 4 <= c.size);
        if (!in_code) return;
        if (found != 0 && found != target) two = true;
        found = target;
    });
    return two ? 0 : found;
}

std::uint32_t find_wpad_get_info_blocking(const std::vector<CodeRange>& text, std::uint32_t block_table) {
    constexpr std::size_t kMaxWords = 160;
    constexpr unsigned kHandlerWords = 8;           // where the handler wakes the queue
    if (block_table == 0) return 0;
    // Whether `handler` wakes the queue at offset `queue` in the same table's
    // block: read on from its first word, it makes `block_table`'s address
    // (`lis`, then `addi` from it) and then reaches `addi r3,r3,queue` and a
    // tail branch (`b`), within its first words and before it returns or
    // branches away (the code after a return is another function's;
    // CodeRabbit CLI, part 5).
    const auto wakes = [&](std::uint32_t handler, std::int32_t queue) {
        std::uint32_t high[32] = {};  // each register's `lis` half, 0: none
        bool table = false;
        for (unsigned k = 0; k + 1 < kHandlerWords; ++k) {
            std::uint32_t insn = 0, next = 0;
            if (!word_at(text, handler + 4 * k, insn) || !word_at(text, handler + 4 * (k + 1), next)) return false;
            if (insn == kBlr || is_stwu_r1(insn) || opcode(insn) == 16 || opcode(insn) == 18 || opcode(insn) == 19)
                return false;  // returned, another function, or a branch away before the wake
            if (opcode(insn) == 14 && reg_d(insn) == 3 && reg_a(insn) == 3 && simm(insn) == queue &&
                opcode(next) == 18 && (next & 3u) == 0)
                return table;
            if (opcode(insn) == 15 && reg_a(insn) == 0) {  // lis
                high[reg_d(insn)] = (insn & 0xFFFFu) << 16;
                continue;
            }
            if (opcode(insn) == 14 && reg_a(insn) != 0) {  // addi
                const std::uint32_t half = high[reg_a(insn)];
                high[reg_d(insn)] = 0;
                if (half != 0 && half + static_cast<std::uint32_t>(simm(insn)) == block_table) table = true;
                continue;
            }
            for (std::uint32_t reg = 0; reg < 32; ++reg)
                if (high[reg] != 0 && writes_register(insn, reg)) high[reg] = 0;
        }
        return false;
    };
    std::uint32_t found = 0;
    unsigned matches = 0;
    each_framed_function(text, kMaxWords, [&](const CodeRange& r, std::size_t start, std::size_t end) {
        RegTrack regs(text, r, end, RegTrack::kAddresses);
        bool table = false, busy = false, request = false;
        std::vector<std::uint32_t> built;  // addresses made here (the handler's among them)
        std::vector<std::int32_t> queues;  // `addi r3,rX,Q` just before a call
        for (std::size_t k = start; k < end; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            regs.step(k);
            if (opcode(insn) == 14 && reg_a(insn) != 0) {
                const std::uint32_t made = regs.address(reg_d(insn));
                if (made == block_table) table = true;
                else if (made != 0) built.push_back(made);
                if (reg_d(insn) == 3 && reg_a(insn) != 1 && simm(insn) > 0 && k + 1 < end &&
                    is_call(be32(r.bytes + 4 * (k + 1))))
                    queues.push_back(simm(insn));
            }
            if (opcode(insn) == 14 && reg_a(insn) == 0 && simm(insn) == kStatusRequest) request = true;
            if (opcode(insn) == 11 && simm(insn) == -2) busy = true;  // cmpwi rN,-2
        }
        if (!table || !busy || !request) return;
        for (std::int32_t queue : queues)
            for (std::uint32_t handler : built)
                if (wakes(handler, queue)) {
                    if (lr_saved_before_frame(r.bytes, start)) break;  // its entry is earlier: not hooked
                    const std::uint32_t here = r.address + static_cast<std::uint32_t>(4 * start);
                    if (here != found) ++matches;
                    found = here;
                    return;
                }
    });
    return matches == 1 ? found : 0;
}

namespace {

// A blocking WPADGetInfo waits on `async` (`bl async; cmpwi r3,-2`): an
// answer's callback would then have to wake a caller already asleep, and
// such a game takes busy instead (find_wpad_get_info_later).
bool has_blocking_caller(const std::vector<CodeRange>& text, std::uint32_t async) {
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr) continue;
        const std::size_t words = r.size / 4;
        for (std::size_t k = 0; k + 1 < words; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            if (!is_call(insn) || be32(r.bytes + 4 * (k + 1)) != kCmpwiR3Busy) continue;
            if (branch_target(insn, r.address + static_cast<std::uint32_t>(4 * k)) == async) return true;
        }
    }
    return false;
}

}  // namespace

std::uint32_t find_wpad_get_info_async_later(const std::vector<CodeRange>& text, std::uint32_t block_table) {
    constexpr std::size_t kMaxWords = 160;
    if (block_table == 0) return 0;
    std::uint32_t found = 0;
    unsigned matches = 0;
    each_framed_function(text, kMaxWords, [&](const CodeRange& r, std::size_t start, std::size_t end) {
        RegTrack regs(text, r, end, RegTrack::kAddresses);
        bool table = false, gone = false, request = false, stored = false;
        std::uint32_t kept = 0;  // registers holding the third argument (`mr rX,r5`), a bit each
        bool argument = true;    // r5 still the third argument (nothing wrote it yet; CodeRabbit CLI)
        for (std::size_t k = start; k < end; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            regs.step(k);
            if (opcode(insn) == 14 && reg_a(insn) != 0 && regs.address(reg_d(insn)) == block_table) table = true;
            if (opcode(insn) == 14 && reg_a(insn) == 0 && simm(insn) == kStatusRequest) request = true;
            if (opcode(insn) == 11 && simm(insn) == -1) gone = true;  // cmpwi rN,-1
            // mr rX,r5 (or rX,r5,r5), before anything else writes r5.
            if (argument && (insn & 0xFC0007FFu) == 0x7C000378u && reg_d(insn) == 5 && ((insn >> 11) & 31u) == 5) {
                kept |= 1u << reg_a(insn);
                continue;
            }
            if (writes_register(insn, 5)) argument = false;
            if (opcode(insn) == 36 && ((kept >> reg_d(insn)) & 1u) != 0 && reg_a(insn) != 1) stored = true;  // stw rX
            for (std::uint32_t reg = 0; reg < 32; ++reg)
                if (((kept >> reg) & 1u) != 0 && writes_register(insn, reg)) kept &= ~(1u << reg);
        }
        if (!table || !gone || !request || !stored) return;
        if (lr_saved_before_frame(r.bytes, start)) return;  // its entry is earlier: not hooked
        const std::uint32_t here = r.address + static_cast<std::uint32_t>(4 * start);
        if (here != found) ++matches;
        found = here;
    });
    return matches == 1 && !has_blocking_caller(text, found) ? found : 0;
}

std::uint32_t find_wpad_get_info_2006(const std::vector<CodeRange>& text) {
    if (find_wpad_connect_2006(text).table == 0) return 0;
    const std::uint32_t found = find_wpad_get_info(text);
    return found != 0 && !has_blocking_caller(text, found) ? found : 0;
}

WpadConnect2006 find_wpad_connect_later(const std::vector<CodeRange>& text) {
    constexpr unsigned kCallWindow = 8;  // words from the slot's load to its call
    const std::vector<std::pair<std::uint32_t, std::int32_t>> setters = wpad_setters(text);
    // The slot offsets WPAD calls with "no controller" (the call's load
    // doesn't say which table's block it is: that is the setters').
    std::vector<std::int32_t> told_gone;
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr) continue;
        const std::size_t words = r.size / 4;
        for (std::size_t i = 0; i < words; ++i) {
            const std::uint32_t insn = be32(r.bytes + 4 * i);
            if (opcode(insn) != 32 || reg_d(insn) != 12) continue;  // lwz r12,O(rB)
            const auto setter = std::find_if(setters.begin(), setters.end(),
                                             [&](const auto& s) { return s.second == simm(insn); });
            if (setter == setters.end()) continue;
            // What each word on the way does to r4 (the callback's argument:
            // `li r4,-1` is "no controller", any other write isn't), to the
            // registers holding the slot (r12, loaded here, and its `mr`
            // copies) and to CTR (`mtctr`), and where a conditional branch
            // goes; then every path from the load to the call is followed,
            // and the call is the slot's "no controller" only if on each path
            // r4 is -1 and CTR came from a register holding the slot then
            // (CodeRabbit on #616, CodeRabbit CLI: a branch around any of
            // those writes).
            struct Word {
                std::int8_t r4 = 0;           // 0: untouched, 1: -1, 2: anything else
                std::int8_t ctr = -1;         // mtctr's source register, -1: none
                bool ctr_other = false;       // CTR changed another way (bdnz)
                std::uint32_t writes = 0;     // the registers it writes
                std::int8_t copy_from = -1;   // `mr rA,rS`: rS (rA holds what rS held)
                std::int64_t to = -1;         // a conditional branch's target word, -1: none
            };
            std::vector<Word> way;
            for (std::size_t k = i + 1; k < words && k <= i + kCallWindow; ++k) {
                const std::uint32_t next = be32(r.bytes + 4 * k);
                if (next == kBctrl) {
                    struct Path {
                        std::size_t at;
                        bool gone, ctr;
                        std::uint32_t slot;  // the registers holding the slot
                    };
                    bool every = true;
                    std::vector<Path> paths{{0, false, false, 1u << 12}};
                    while (!paths.empty() && every) {
                        Path q = paths.back();
                        paths.pop_back();
                        for (; q.at < way.size(); ++q.at) {
                            const Word& w = way[q.at];
                            if (w.r4 != 0) q.gone = w.r4 == 1;
                            if (w.ctr >= 0) q.ctr = ((q.slot >> w.ctr) & 1u) != 0;
                            if (w.ctr_other) q.ctr = false;
                            const bool copies_slot = w.copy_from >= 0 && ((q.slot >> w.copy_from) & 1u);
                            q.slot &= ~w.writes;
                            if (copies_slot) q.slot |= w.writes;
                            if (w.to < 0) continue;
                            const std::int64_t to = w.to - static_cast<std::int64_t>(i + 1);
                            // Back, or onto the words before: not followed.
                            if (to <= static_cast<std::int64_t>(q.at)) every = false;
                            // To the call or before it; past it, that path
                            // doesn't call (the `beq` past it when the slot
                            // is empty).
                            else if (to <= static_cast<std::int64_t>(way.size()))
                                paths.push_back({static_cast<std::size_t>(to), q.gone, q.ctr, q.slot});
                        }
                        every = every && q.gone && q.ctr;
                    }
                    // The call goes through CTR: only a call whose CTR came
                    // from the loaded slot is the slot's (CodeRabbit CLI, #15).
                    if (every && std::find(told_gone.begin(), told_gone.end(), setter->second) == told_gone.end())
                        told_gone.push_back(setter->second);
                    break;
                }
                // A jump or return, or r12 loaded again: not this slot's call
                // (the `beq` past it when the slot is empty is fine).
                if (opcode(next) == 18 || next == kBlr ||
                    ((opcode(next) == 32 || opcode(next) == 14) && reg_d(next) == 12))
                    break;
                Word w;
                if ((next & 0xFC1FFFFFu) == 0x7C0903A6u) w.ctr = static_cast<std::int8_t>(reg_d(next));  // mtctr rS
                for (std::uint32_t g = 0; g < 32; ++g)
                    if (writes_register(next, g)) w.writes |= 1u << g;
                // `mr rA,rS` (`or rA,rS,rS`).
                if (opcode(next) == 31 && ((next >> 1) & 0x3FFu) == 444 && (next & 1u) == 0 &&
                    ((next >> 21) & 31u) == ((next >> 11) & 31u))
                    w.copy_from = static_cast<std::int8_t>((next >> 21) & 31u);
                if ((w.writes >> 4) & 1u) w.r4 = is_li(next, -1) ? 1 : 2;
                if (opcode(next) == 16) {  // bc
                    if ((((next >> 21) & 31u) & 4u) == 0) w.ctr_other = true;  // bdnz and kin count CTR down
                    if ((next & 3u) == 0) {  // relative, no link
                        std::int32_t offset = static_cast<std::int32_t>(next & 0xFFFCu);
                        if (offset & 0x8000) offset -= 0x10000;
                        w.to = static_cast<std::int64_t>(k) + offset / 4;
                    }
                }
                way.push_back(w);
            }
        }
    }
    if (told_gone.size() != 1) return WpadConnect2006{};
    // One table with a setter for that offset; two: not guessed.
    std::uint32_t table = 0;
    for (const auto& setter : setters) {
        if (setter.second != told_gone[0]) continue;
        if (table != 0 && table != setter.first) return WpadConnect2006{};
        table = setter.first;
    }
    WpadConnect2006 found;
    found.table = table;
    found.offset = static_cast<std::uint32_t>(told_gone[0]);
    return found;
}

WpadConnect2006 find_wpad_extension(const std::vector<CodeRange>& text, const WpadConnect2006& connect) {
    if (connect.table == 0 || connect.offset < 4) return WpadConnect2006{};
    const std::pair<std::uint32_t, std::int32_t> slot(connect.table, static_cast<std::int32_t>(connect.offset) - 4);
    const std::vector<std::pair<std::uint32_t, std::int32_t>> setters = wpad_setters(text);
    if (std::count(setters.begin(), setters.end(), slot) != 1) return WpadConnect2006{};
    WpadConnect2006 found;
    found.table = slot.first;
    found.offset = static_cast<std::uint32_t>(slot.second);
    return found;
}

std::uint32_t find_wpad_read(const std::vector<CodeRange>& text, bool* unusable) {
    constexpr std::size_t kMaxWords = 192;
    constexpr std::int32_t kCoreStatusBytes = 42;  // sizeof(WPADStatus)
    constexpr std::int32_t kErrorAt = 41;          // WPADStatus.err
    std::uint32_t found = 0;
    unsigned matches = 0;
    bool unhookable = false;
    each_framed_function(text, kMaxWords, [&](const CodeRange& r, std::size_t start, std::size_t end) {
        bool index = false, copy = false, corrupt = false, busy = false, error = false;
        RegTrack regs(text, r, end, RegTrack::kArguments);
        regs.follow(3);  // the channel
        regs.follow(4);  // the status
        for (std::size_t k = start; k < end; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            // The checks see the registers as this instruction finds them.
            const std::uint32_t from_r3 = regs.copies(3), from_r4 = regs.copies(4);
            index = index || indexes_channel(insn, from_r3);
            copy = copy || (is_li(insn, kCoreStatusBytes) && reg_d(insn) == 5);
            corrupt = corrupt || is_cmpwi(insn, -7);
            busy = busy || is_cmpwi(insn, -2);
            error = error || (opcode(insn) == 38 && simm(insn) == kErrorAt && ((from_r4 >> reg_a(insn)) & 1u));
            regs.step(k);
        }
        if (!(index && copy && corrupt && busy && error)) return;
        if (lr_saved_before_frame(r.bytes, start)) {  // its entry is earlier: not hooked
            unhookable = true;
            return;
        }
        found = r.address + static_cast<std::uint32_t>(4 * start);
        ++matches;
    });
    if (unusable) *unusable = unhookable || matches > 1;
    return matches == 1 ? found : 0;
}

std::uint32_t find_wpad_set_format(const std::vector<CodeRange>& text) {
    constexpr std::size_t kMaxWords = 96;
    std::uint32_t found = 0;
    unsigned matches = 0;
    each_framed_function(text, kMaxWords, [&](const CodeRange& r, std::size_t start, std::size_t end) {
        bool none = false, busy = false, compares = false, stores = false;
        // r4 (the format) and its copies, one bit each; the checks count
        // its copies only, as this setter keeps the format in a copy.
        RegTrack regs(text, r, end, RegTrack::kArguments);
        regs.follow(4);
        for (std::size_t k = start; k < end; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            const std::uint32_t copies = regs.copies(4) & ~(1u << 4);  // as this instruction finds them
            regs.step(k);
            // "No controller": returned as such, or the probe's result kept
            // and compared with it (The Complete Saga's 2007 WPAD).
            none = none || is_li(insn, -1) || is_cmpwi(insn, -1);
            busy = busy || is_li(insn, -2);
            const bool cmplw = opcode(insn) == 31 && ((insn >> 1) & 0x3FFu) == 32 && ((insn >> 21) & 1u) == 0;
            compares = compares || (cmplw && (((copies >> reg_a(insn)) & 1u) || ((copies >> ((insn >> 11) & 31u)) & 1u)));
            stores = stores || (opcode(insn) == 36 && simm(insn) >= kBlockFields && ((copies >> reg_d(insn)) & 1u));
        }
        if (!(none && busy && compares && stores)) return;
        if (lr_saved_before_frame(r.bytes, start)) return;  // its entry is earlier: not hooked
        found = r.address + static_cast<std::uint32_t>(4 * start);
        ++matches;
    });
    return matches == 1 ? found : 0;
}

namespace {

// The channel's entry in a table of words, as WPAD's functions take it: the
// channel times 4 in a register (indexes_channel), then an `lwzx` by it.
// loads_entry() before the word's regs.step(), step() after it.
class ChannelIndex {
public:
    // Whether `insn` loads the channel's entry (CodeRabbit CLI: a load by
    // another register isn't the channel's). `table` gets the table's
    // address, 0 when not known. As its base, rA = 0 means zero, not r0
    // (CodeRabbit, #29).
    bool loads_entry(const RegTrack& regs, std::uint32_t insn, std::uint32_t& table) {
        made_here_ = indexes_channel(insn, regs.copies(3));
        const bool lwzx = opcode(insn) == 31 && ((insn >> 1) & 0x3FFu) == 23;
        const int a = static_cast<int>(reg_a(insn)), b = static_cast<int>((insn >> 11) & 31u);
        if (!lwzx || a == 0 || reg_ < 0 || (a != reg_ && b != reg_)) return false;
        table = regs.address(static_cast<unsigned>(b == reg_ ? a : b));
        return true;
    }
    void step(const RegTrack& regs, std::size_t k, std::uint32_t insn) {
        if (made_here_) reg_ = static_cast<int>(reg_a(insn));
        else if (reg_ >= 0 && regs.clobbers(k, static_cast<unsigned>(reg_))) reg_ = -1;
    }
    bool made_here() const { return made_here_; }

private:
    int reg_ = -1;
    bool made_here_ = false;
};

}  // namespace

WpadMotor find_wpad_control_motor(const std::vector<CodeRange>& text) {
    constexpr std::size_t kMaxWords = 64;
    constexpr unsigned kSmallData = 13;  // r13, the small-data base
    WpadMotor found;
    unsigned matches = 0;
    bool unhookable = false;
    each_framed_function(text, kMaxWords, [&](const CodeRange& r, std::size_t start, std::size_t end) {
        // r3 (the channel) and r4 (the command), with their copies; the
        // command's checks count its copies only, as the function keeps it
        // in a saved register across its OSDisableInterrupts call.
        RegTrack regs(text, r, end, RegTrack::kArguments);
        regs.follow(3);
        regs.follow(4);
        bool index = false, one = false, stores_block = false;
        ChannelIndex channel_index;
        int block = -1;          // the register the channel's control block was loaded into, by that index
        int normalized = -1;     // the register holding the command as 0 or 1 (`neg`, then `srwi` by 31)
        int negated = -1;        // a register holding the command's negation, waiting for its `srwi`
        int setting_reg = -1;    // the register the small-data word was loaded into, waiting for `cmpwi 0`
        std::int32_t setting_at = 0, setting = 0;
        std::size_t setting_k = 0;  // the setting's `lwz`, as a word index
        bool two_settings = false;
        for (std::size_t k = start; k < end; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            // The registers as this instruction finds them.
            const std::uint32_t command = regs.copies(4) & ~(1u << 4);
            const std::uint32_t d = reg_d(insn), a = reg_a(insn);
            const int rb = static_cast<int>((insn >> 11) & 31u);
            std::uint32_t table = 0;
            const bool block_load = channel_index.loads_entry(regs, insn, table);
            if (block_load) block = static_cast<int>(d);
            index = index || channel_index.made_here();
            // `cmplwi rC,1` on the command's copy.
            if (opcode(insn) == 10 && ((insn >> 23) & 7u) == 0 && (insn & 0xFFFFu) == 1u && ((command >> a) & 1u))
                one = true;
            // `lwz rX,d(r13)`, then `cmpwi rX,0` right after it: the setting.
            if (setting_reg >= 0) {
                if (is_cmpwi(insn, 0) && static_cast<int>(a) == setting_reg) {
                    if (setting != 0 && setting != setting_at) two_settings = true;
                    setting = setting_at;
                    setting_k = k - 1;
                }
                setting_reg = -1;
            }
            if (opcode(insn) == 32 && a == kSmallData && simm(insn) != 0) {
                setting_reg = static_cast<int>(d);
                setting_at = simm(insn);
            }
            // `neg rA,rC` (rC the command's copy), `srwi rA,rA,31`: 0 or 1.
            const bool neg = opcode(insn) == 31 && ((insn >> 1) & 0x1FFu) == 104 && ((command >> a) & 1u);
            const bool srwi31 = (insn & 0xFC00FFFFu) == 0x54000FFEu && reg_d(insn) == reg_a(insn);
            const bool normalizes = srwi31 && static_cast<int>(a) == negated;
            if (normalizes) normalized = static_cast<int>(a);
            // That stored into the channel's block, past its buffers.
            if (opcode(insn) == 36 && normalized >= 0 && static_cast<int>(d) == normalized && block >= 0 &&
                static_cast<int>(a) == block && simm(insn) >= kBlockFields)
                stores_block = true;
            // `or rA,rS,rB` folding the command back into its negation: rA
            // is the negation's register, and its sources are that register
            // and a copy of the command (CodeRabbit CLI: an `or` from an
            // unrelated register, `mr` included, overwrites the negation).
            const bool is_or = opcode(insn) == 31 && ((insn >> 1) & 0x3FFu) == 444;
            const int rs = static_cast<int>(d);
            const bool folds = is_or && negated >= 0 && static_cast<int>(a) == negated &&
                               ((rs == negated && ((command >> rb) & 1u)) ||
                                (rb == negated && ((command >> rs) & 1u)));
            regs.step(k);
            // A register written by anything else no longer holds what it
            // did. The fold above keeps `negated` (it rewrites it from it);
            // the `srwi` that normalizes it uses it up, so a second `srwi`
            // (or a `neg` over it) leaves no 0 or 1 behind (CodeRabbit CLI).
            if (negated >= 0 && !folds && regs.clobbers(k, static_cast<unsigned>(negated))) negated = -1;
            if (normalized >= 0 && !normalizes && regs.clobbers(k, static_cast<unsigned>(normalized))) normalized = -1;
            channel_index.step(regs, k, insn);
            if (block >= 0 && !block_load && regs.clobbers(k, static_cast<unsigned>(block)) &&
                !epilogue_restore(r.bytes, k, end))
                block = -1;
            if (neg) negated = static_cast<int>(d);
        }
        if (!(index && one && stores_block && setting != 0) || two_settings) return;
        if (lr_saved_before_frame(r.bytes, start)) {  // its entry is earlier: not hooked
            unhookable = true;
            return;
        }
        found.address = r.address + static_cast<std::uint32_t>(4 * start);
        found.rumble_setting = setting;
        found.setting_load = r.address + static_cast<std::uint32_t>(4 * setting_k);
        found.setting_load_word = be32(r.bytes + 4 * setting_k);
        ++matches;
    });
    if (matches != 1 || unhookable) return WpadMotor{};
    return found;
}

WpadControlSpeaker find_wpad_control_speaker(const std::vector<CodeRange>& text) {
    constexpr std::size_t kMaxWords = 2048;
    constexpr std::uint32_t kSpeakerRegHi = 0x04A2u;  // 0x04A20000: Wii Remote speaker register bank
    constexpr std::int32_t kReportEnable = 0x14;      // HID report 0x14: speaker enable
    constexpr std::int32_t kReportMute = 0x19;        // HID report 0x19: speaker mute
    WpadControlSpeaker found;
    unsigned matches = 0;
    bool unhookable = false;
    each_framed_function(text, kMaxWords, [&](const CodeRange& r, std::size_t start, std::size_t end) {
        RegTrack regs(text, r, end, RegTrack::kArguments | RegTrack::kAddresses);
        regs.follow(3);  // channel
        regs.follow(4);  // command
        regs.follow(5);  // callback
        bool has_block = false, has_speaker_reg = false, has_enable = false, has_mute = false;
        bool has_no_ctrl = false, has_busy = false, has_cmd_zero = false, calls_cb = false;
        ChannelIndex channel_index;
        int block = -1;
        std::uint32_t table = 0;
        std::int32_t field_offset[32] = {};
        std::int32_t enabled_offset = 0;
        std::size_t cmd_zero_at = end;
        bool ctr_from_cb = false;
        for (std::size_t k = start; k < end; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            const std::uint32_t command = regs.copies(4);
            const std::uint32_t callback = regs.copies(5);
            const std::uint32_t d = reg_d(insn), a = reg_a(insn);
            std::uint32_t loaded_table = 0;
            const bool block_load = channel_index.loads_entry(regs, insn, loaded_table);
            if (block_load) {
                block = static_cast<int>(d);
                has_block = true;
                if (table == 0) table = loaded_table;
            }
            // Record word fields loaded from the control block before the command switch.
            const bool loads_field = opcode(insn) == 32 && block >= 0 && static_cast<int>(a) == block &&
                                     simm(insn) >= kBlockFields;
            if (loads_field) field_offset[d] = simm(insn);
            if (opcode(insn) == 15 && a == 0 && (insn & 0xFFFFu) == kSpeakerRegHi) has_speaker_reg = true;
            if (is_li(insn, kReportEnable)) has_enable = true;
            if (is_li(insn, kReportMute)) has_mute = true;
            if (is_cmpwi(insn, -1)) has_no_ctrl = true;
            if (is_li(insn, -2)) has_busy = true;
            // Command 0 (WPAD_SPEAKER_OFF) is checked against the channel's speakerEnabled word.
            const bool cmp_zero = is_cmpwi(insn, 0) || (opcode(insn) == 10 && d == 0 && (insn & 0xFFFFu) == 0u);
            if (cmp_zero && ((command >> a) & 1u) && !has_cmd_zero) {
                has_cmd_zero = true;
                cmd_zero_at = k;
            } else if (cmp_zero && has_cmd_zero && enabled_offset == 0 && k - cmd_zero_at <= 8 &&
                       field_offset[a] >= kBlockFields) {
                enabled_offset = field_offset[a];
            }
            // Callback invoked through CTR on early/synchronous exit.
            if ((insn & 0xFC1FFFFFu) == 0x7C0903A6u) {  // mtctr rS
                ctr_from_cb = ((callback >> d) & 1u) != 0u;
            }
            if (insn == kBctrl && ctr_from_cb) calls_cb = true;

            regs.step(k);
            channel_index.step(regs, k, insn);
            if (block >= 0 && !block_load && regs.clobbers(k, static_cast<unsigned>(block)) &&
                !epilogue_restore(r.bytes, k, end))
                block = -1;
            for (unsigned g = 0; g < 32; ++g) {
                if (field_offset[g] != 0 && !(loads_field && g == d) && regs.clobbers(k, g) &&
                    !epilogue_restore(r.bytes, k, end))
                    field_offset[g] = 0;
            }
        }
        if (!(has_block && has_speaker_reg && has_enable && has_mute && has_no_ctrl && has_busy && has_cmd_zero &&
              calls_cb))
            return;
        if (lr_saved_before_frame(r.bytes, start)) {
            unhookable = true;
            return;
        }
        found.address = r.address + static_cast<std::uint32_t>(4 * start);
        found.block_table = table;
        found.enabled_offset = enabled_offset;
        ++matches;
    });
    if (matches != 1 || unhookable) return WpadControlSpeaker{};
    return found;
}

WpadSendStream find_wpad_send_stream_data(const std::vector<CodeRange>& text) {
    constexpr std::size_t kMaxWords = 256;
    constexpr std::int32_t kReportStream = 0x18;      // HID report 0x18: speaker stream data
    constexpr std::int32_t kStreamPayloadBytes = 21;  // 1-byte length header + 20-byte ADPCM frame
    WpadSendStream found;
    unsigned matches = 0;
    bool unhookable = false;
    each_framed_function(text, kMaxWords, [&](const CodeRange& r, std::size_t start, std::size_t end) {
        RegTrack regs(text, r, end, RegTrack::kArguments | RegTrack::kAddresses);
        regs.follow(3);  // channel
        regs.follow(4);  // data buffer
        regs.follow(5);  // length
        bool has_block = false, has_len_shift = false, has_report = false, has_payload = false;
        bool has_cmp_neg1 = false, returns_neg1 = false, returns_neg2 = false;
        ChannelIndex channel_index;
        std::uint32_t table = 0;
        std::uint32_t helper = 0;
        bool two_helpers = false;
        for (std::size_t k = start; k < end; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            const std::uint32_t channel = regs.copies(3);
            const std::uint32_t length = regs.copies(5);
            const std::uint32_t d = reg_d(insn);
            std::uint32_t loaded_table = 0;
            if (channel_index.loads_entry(regs, insn, loaded_table)) {
                has_block = true;
                if (table == 0) table = loaded_table;
            }
            // `rlwinm rA,rLen,3,24,28`: packs stream length into report 0x18's upper 5 bits.
            if ((insn & 0xFC00FFFFu) == 0x54001E38u && ((length >> d) & 1u)) has_len_shift = true;
            if (is_li(insn, kReportStream)) has_report = true;
            if (is_li(insn, kStreamPayloadBytes)) has_payload = true;
            if (is_cmpwi(insn, -1)) has_cmp_neg1 = true;
            if (is_li(insn, -1) && d == 3) returns_neg1 = true;
            if (is_li(insn, -2) && d == 3) returns_neg2 = true;
            // Busy check helper called with the channel in r3, followed by `cmpwi r3,0`.
            if (is_call(insn) && ((channel >> 3) & 1u) && k + 1 < end) {
                const std::uint32_t next = be32(r.bytes + 4 * (k + 1));
                if (is_cmpwi(next, 0) && reg_a(next) == 3) {
                    const std::uint32_t target =
                        branch_target(insn, r.address + static_cast<std::uint32_t>(4 * k));
                    if (helper != 0 && helper != target) two_helpers = true;
                    helper = target;
                }
            }
            regs.step(k);
            channel_index.step(regs, k, insn);
        }
        if (!(has_block && has_len_shift && has_report && has_payload && has_cmp_neg1 && returns_neg1 && returns_neg2))
            return;
        if (lr_saved_before_frame(r.bytes, start)) {
            unhookable = true;
            return;
        }
        found.address = r.address + static_cast<std::uint32_t>(4 * start);
        found.block_table = table;
        found.busy_helper = two_helpers ? 0u : helper;
        ++matches;
    });
    if (matches != 1 || unhookable) return WpadSendStream{};
    return found;
}

std::uint32_t find_wpad_can_send_stream_data(const std::vector<CodeRange>& text, const WpadSendStream& send) {
    if (send.address == 0) return 0;
    const std::size_t max_words = send.busy_helper != 0 ? 96u : 192u;
    std::uint32_t found = 0;
    unsigned matches = 0;
    bool unhookable = false;
    each_framed_function(text, max_words, [&](const CodeRange& r, std::size_t start, std::size_t end) {
        const std::uint32_t addr = r.address + static_cast<std::uint32_t>(4 * start);
        if (addr == send.address) return;
        RegTrack regs(text, r, end, RegTrack::kArguments | RegTrack::kAddresses);
        regs.follow(3);  // channel
        bool has_block = false, has_cmp_neg1 = false, calls_helper = false;
        bool returns_zero = false, returns_one = false, returns_error = false;
        bool has_no_dev = false, has_queue_limit = false, has_buf_limit = false;
        ChannelIndex channel_index;
        for (std::size_t k = start; k < end; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            const std::uint32_t channel = regs.copies(3);
            const std::uint32_t d = reg_d(insn);
            std::uint32_t loaded_table = 0;
            if (channel_index.loads_entry(regs, insn, loaded_table) &&
                (send.block_table == 0 || loaded_table == send.block_table))
                has_block = true;
            if (is_cmpwi(insn, -1)) has_cmp_neg1 = true;
            if (is_li(insn, 0) && d == 3) returns_zero = true;
            if (is_li(insn, 1) && d == 3) returns_one = true;
            if ((is_li(insn, -1) || is_li(insn, -2)) && d == 3) returns_error = true;
            if (send.busy_helper != 0) {
                if (is_call(insn) && ((channel >> 3) & 1u) && k + 1 < end) {
                    const std::uint32_t next = be32(r.bytes + 4 * (k + 1));
                    if (is_cmpwi(next, 0) && reg_a(next) == 3) {
                        const std::uint32_t target =
                            branch_target(insn, r.address + static_cast<std::uint32_t>(4 * k));
                        if (target == send.busy_helper) calls_helper = true;
                    }
                }
            } else {
                // Inlined busy check: devType == 255, queue >= 21, WUD buffers == 10.
                const bool cmplwi = opcode(insn) == 10 && d == 0;
                if (cmplwi && (insn & 0xFFFFu) == 255u) has_no_dev = true;
                if (is_cmpwi(insn, 21)) has_queue_limit = true;
                if (cmplwi && (insn & 0xFFFFu) == 10u) has_buf_limit = true;
            }
            regs.step(k);
            channel_index.step(regs, k, insn);
        }
        const bool busy_ok = send.busy_helper != 0 ? calls_helper : (has_no_dev && has_queue_limit && has_buf_limit);
        if (!(has_block && has_cmp_neg1 && busy_ok && returns_zero && returns_one && !returns_error)) return;
        if (lr_saved_before_frame(r.bytes, start)) {
            unhookable = true;
            return;
        }
        found = addr;
        ++matches;
    });
    if (matches != 1 || unhookable) return 0;
    return found;
}

std::uint32_t find_wpad_is_speaker_enabled(const std::vector<CodeRange>& text, const WpadControlSpeaker& control) {
    constexpr std::size_t kMaxWords = 32;
    if (control.block_table == 0 || control.enabled_offset < kBlockFields) return 0;
    std::uint32_t found = 0;
    unsigned matches = 0;
    bool unhookable = false;
    each_framed_function(text, kMaxWords, [&](const CodeRange& r, std::size_t start, std::size_t end) {
        const std::uint32_t addr = r.address + static_cast<std::uint32_t>(4 * start);
        if (addr == control.address) return;
        RegTrack regs(text, r, end, RegTrack::kArguments | RegTrack::kAddresses);
        regs.follow(3);  // channel
        bool has_block = false, loaded_enabled = false, returned_enabled = false;
        bool has_compare = false, has_non_stack_store = false, has_other_block_load = false;
        ChannelIndex channel_index;
        int block = -1;
        int result_reg = -1;
        for (std::size_t k = start; k < end; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            const std::uint32_t op = opcode(insn), d = reg_d(insn), a = reg_a(insn);
            const int rb = static_cast<int>((insn >> 11) & 31u);
            std::uint32_t loaded_table = 0;
            const bool block_load =
                channel_index.loads_entry(regs, insn, loaded_table) && loaded_table == control.block_table;
            if (block_load) {
                has_block = true;
                block = static_cast<int>(d);
            }
            if (op == 10 || op == 11 || (op == 31 && (((insn >> 1) & 0x3FFu) == 0 || ((insn >> 1) & 0x3FFu) == 32)))
                has_compare = true;
            // Pure getter: no stores outside the stack frame (r1).
            if ((op == 36 || op == 37 || op == 38 || op == 39 || op == 44 || op == 45) && a != 1)
                has_non_stack_store = true;
            bool load_hit = false;
            bool r3_set_here = false;
            if ((op == 32 || op == 34 || op == 40) && block >= 0 && static_cast<int>(a) == block) {
                if (op == 32 && simm(insn) == control.enabled_offset) {
                    loaded_enabled = true;
                    result_reg = static_cast<int>(d);
                    if (d == 3) r3_set_here = true;
                    load_hit = true;
                } else {
                    has_other_block_load = true;
                }
            }
            // `mr r3, rResult` returns the loaded speaker-enabled word.
            const bool is_mr = op == 31 && ((insn >> 1) & 0x3FFu) == 444 && (insn & 1u) == 0 &&
                               static_cast<int>(d) == rb;
            if (is_mr && a == 3 && result_reg >= 0 && static_cast<int>(d) == result_reg) r3_set_here = true;

            regs.step(k);
            channel_index.step(regs, k, insn);
            if (block >= 0 && !block_load && regs.clobbers(k, static_cast<unsigned>(block)) &&
                !epilogue_restore(r.bytes, k, end))
                block = -1;
            if (result_reg >= 0 && !load_hit && regs.clobbers(k, static_cast<unsigned>(result_reg)) &&
                !epilogue_restore(r.bytes, k, end))
                result_reg = -1;
            // The getter returns the word only if r3 still holds it when the
            // function leaves: anything that writes r3 afterwards (`li r3,0`)
            // means it returns something else.
            if (r3_set_here)
                returned_enabled = true;
            else if (regs.clobbers(k, 3u))
                returned_enabled = false;
        }
        if (!(has_block && loaded_enabled && returned_enabled && !has_compare && !has_non_stack_store &&
              !has_other_block_load))
            return;
        if (lr_saved_before_frame(r.bytes, start)) {
            unhookable = true;
            return;
        }
        found = addr;
        ++matches;
    });
    if (matches != 1 || unhookable) return 0;
    return found;
}

std::uint32_t find_wpad_probe(const std::vector<CodeRange>& text) {
    constexpr std::uint32_t kNoDevice = 253;     // WPAD's "not known yet"
    std::uint32_t found = 0;
    unsigned matches = 0;
    std::vector<std::uint32_t> checked;  // a function with several compares is looked at once
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr) continue;
        for (std::size_t k = 0; k * 4 + 4 <= r.size; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            if (opcode(insn) != 10 || (insn & 0xFFFFu) != kNoDevice) continue;  // cmplwi rX,253
            const std::uint32_t start = function_start(text, r.address + static_cast<std::uint32_t>(4 * k), 64);
            if (start == 0 || std::find(checked.begin(), checked.end(), start) != checked.end()) continue;
            checked.push_back(start);
            bool index = false, lwzx = false, store_type = false, minus_one = false, minus_two = false;
            std::int32_t type_offsets[8] = {};
            unsigned type_loads = 0;
            bool repeated_type = false;
            each_word(text, start, 80, [&](std::uint32_t, std::uint32_t w) {
                index = index || w == kIndexChannel;
                lwzx = lwzx || (opcode(w) == 31 && ((w >> 1) & 0x3FFu) == 23);
                if (opcode(w) == 34 && reg_d(w) == 0) {  // lbz r0,D(rA): the device type
                    for (unsigned t = 0; t < type_loads; ++t) repeated_type = repeated_type || type_offsets[t] == simm(w);
                    if (type_loads < 8) type_offsets[type_loads++] = simm(w);
                }
                store_type = store_type || (opcode(w) == 36 && reg_d(w) == 0 && (w & 0xFFFFu) == 0);  // stw r0,0(rA)
                minus_one = minus_one || (opcode(w) == 14 && reg_a(w) == 0 && (w & 0xFFFFu) == 0xFFFFu);
                minus_two = minus_two || (opcode(w) == 14 && reg_a(w) == 0 && (w & 0xFFFFu) == 0xFFFEu);
                return true;
            });
            if (!index || !lwzx || !store_type || !minus_one || !minus_two || !repeated_type) continue;
            found = start;
            ++matches;
        }
    }
    return matches == 1 ? found : 0;
}

KpadUnified find_kpad_unified(const std::vector<CodeRange>& text) {
    constexpr std::uint32_t kCmplwiR5By16 = 0x28050010u;
    // The later KPAD's (Donkey Kong Country Returns'): its ring can be longer
    // than 16, so the count is checked against the ring's length plus 16
    // (`addi r0,r3,16; cmplw r5,r0`).
    constexpr std::uint32_t kAddiR0R3By16 = 0x38030010u;
    constexpr std::uint32_t kCmplwR5R0 = 0x7C050040u;
    KpadUnified found;
    unsigned matches = 0;
    std::vector<std::uint32_t> checked;
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr) continue;
        for (std::size_t k = 0; k * 4 + 4 <= r.size; ++k) {
            const bool later = k * 4 + 8 <= r.size && be32(r.bytes + 4 * k) == kAddiR0R3By16 &&
                               be32(r.bytes + 4 * (k + 1)) == kCmplwR5R0;
            if (be32(r.bytes + 4 * k) != kCmplwiR5By16 && !later) continue;
            const std::uint32_t start = function_start(text, r.address + static_cast<std::uint32_t>(4 * k), 24);
            if (start == 0 || std::find(checked.begin(), checked.end(), start) != checked.end()) continue;
            checked.push_back(start);
            bool channel_block = false, limit = false;
            std::int32_t multiples[8] = {}, copies[8] = {};
            unsigned n_multiples = 0, n_copies = 0;
            std::uint32_t before = 0;  // the word before this one
            each_word(text, start, 80, [&](std::uint32_t, std::uint32_t w) {
                if (opcode(w) == 7) {  // mulli
                    if (reg_a(w) == 3 && simm(w) >= 256) channel_block = true;
                    else if (n_multiples < 8) multiples[n_multiples++] = simm(w);
                }
                // 64-byte statuses are indexed with a shift instead (slwi, a
                // rlwinm that keeps every bit): Wii Sports Resort.
                const std::uint32_t shift = (w >> 11) & 31u;
                if (opcode(w) == 21 && ((w >> 6) & 31u) == 0 && ((w >> 1) & 31u) == 31u - shift && shift == 6 &&
                    n_multiples < 8)
                    multiples[n_multiples++] = 64;
                if (opcode(w) == 14 && reg_a(w) == 0) {  // li
                    if (simm(w) == 16) limit = true;
                    if (reg_d(w) == 5 && n_copies < 8) copies[n_copies++] = simm(w);
                }
                // The later KPAD's limit: the pair, not an `addi r0,r3,16`
                // alone (CodeRabbit CLI, #616).
                if (w == kCmplwR5R0 && before == kAddiR0R3By16) limit = true;
                before = w;
                return true;
            });
            std::uint32_t size = 0;
            for (unsigned m = 0; m < n_multiples; ++m)
                for (unsigned c = 0; c < n_copies; ++c)
                    if (multiples[m] == copies[c] && multiples[m] >= 40 && multiples[m] <= 96)
                        size = static_cast<std::uint32_t>(multiples[m]);
            if (!channel_block || !limit || size == 0) continue;
            found.address = start;
            found.status_bytes = size;
            ++matches;
        }
    }
    return matches == 1 ? found : KpadUnified{};
}

namespace {

// KPADSetBtnRepeat starting at `start`, or address 0. Read straight through,
// both of its paths: they store to the same places.
KpadRepeat btn_repeat_setter(const std::vector<CodeRange>& text, std::uint32_t start) {
    constexpr unsigned kMaxWords = 64;
    constexpr std::uint32_t kNoRepeatDelay = 40000;
    std::uint32_t high[32] = {}, value[32] = {}, step[32] = {}, block[32] = {};
    std::uint32_t base = 0, stride = 0, delay = 0;
    std::vector<std::uint32_t> stored;
    unsigned conversions = 0;
    bool ended = false, bad = false;
    each_word(text, start, kMaxWords, [&](std::uint32_t, std::uint32_t w) {
        const std::uint32_t op = opcode(w), d = reg_d(w), a = reg_a(w), b = (w >> 11) & 31u;
        std::uint32_t new_high = 0, new_value = 0, new_step = 0, new_block = 0;
        if (w == kBlr) {
            ended = true;
        } else if (is_call(w)) {
            bad = true;
        } else if (op == 15 && a == 0) {
            new_high = (w & 0xFFFFu) << 16;
        } else if (op == 14 && a != 0 && high[a] != 0) {
            new_value = high[a] + static_cast<std::uint32_t>(simm(w));
        } else if (op == 7 && a == 3 && simm(w) > 0) {  // mulli rD,r3,stride
            new_step = static_cast<std::uint32_t>(simm(w));
        } else if (op == 21 && d == 3 && (w & 1u) == 0 && b != 0 && ((w >> 6) & 31u) == 0 &&
                   ((w >> 1) & 31u) == 31u - b) {
            new_step = 1u << b;  // slwi rA,r3,b
        } else if (op == 31 && ((w >> 1) & 0x3FFu) == 266u) {  // add rD,rA,rB
            if (value[a] != 0 && step[b] != 0) {
                new_block = value[a];
                new_step = step[b];
            } else if (value[b] != 0 && step[a] != 0) {
                new_block = value[b];
                new_step = step[a];
            }
            if (new_block != 0) {
                bad = bad || (base != 0 && (base != new_block || stride != new_step));
                base = new_block;
                stride = new_step;
                new_step = 0;
            }
        } else if (op == 63 && ((w >> 1) & 0x3FFu) == 15u) {  // fctiwz
            ++conversions;
        } else if (op == 44) {  // sth rS,d(rA)
            const std::uint32_t at = w & 0xFFFFu;
            if (block[a] == 0 || at >= 0x8000u) {
                bad = true;
            } else {
                if (stored.empty()) delay = at;
                if (value[d] == kNoRepeatDelay) bad = bad || (at != delay && at != delay + 8);
                if (!try_push_back(stored, at)) bad = true;
            }
        }
        const std::uint32_t written = written_registers(w);
        for (unsigned r = 0; r < 32; ++r) {
            if (((written >> r) & 1u) == 0) continue;
            high[r] = new_high;
            value[r] = new_value;
            step[r] = new_step;
            block[r] = new_block;
        }
        return !bad;
    });
    if (!ended || bad || conversions != 2 || base == 0 || delay < 4 || delay + 8 > stride) return {};
    if (((base + delay) & 3u) != 0 || (stride & 3u) != 0) return {};  // the pad code reads both as one word
    const auto stores = [&](std::uint32_t at) { return std::find(stored.begin(), stored.end(), at) != stored.end(); };
    // The counts and next repeats around them: the Wii Remote's, the Classic Controller's.
    for (const int at : {2, -4, -2, 4, 6})
        if (!stores(delay + at)) return {};
    return {start, base + delay, stride};
}

}  // namespace

KpadRepeat find_kpad_set_btn_repeat(const std::vector<CodeRange>& text) {
    KpadRepeat found;
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr) continue;
        for (std::size_t i = 0; i < r.size / 4; ++i) {
            // Its `addi rD,rA,-25536`, the low half of 40000: few functions
            // have one, so the rest is read only around it.
            if ((be32(r.bytes + 4 * i) & 0xFC00FFFFu) != 0x38009C40u) continue;
            // Back to the word after the function before's return (its own
            // `stwu` isn't its first word), past padding.
            std::uint32_t start = r.address + static_cast<std::uint32_t>(4 * i), before = 0;
            for (unsigned back = 0; back < 48 && word_at(text, start - 4, before) && before != kBlr; ++back) start -= 4;
            if (before != kBlr) continue;
            while (word_at(text, start, before) && (before == 0 || before == kNop)) start += 4;
            const KpadRepeat one = btn_repeat_setter(text, start);
            if (one.address == 0) continue;
            if (found.address != 0) return {};  // two: not guessed
            found = one;
        }
    }
    return found;
}

KpadConnect find_kpad_connect(const std::vector<CodeRange>& text, std::uint32_t kpad_read) {
    // The KPAD read's channel stride: its first `mulli rD,r3,K` with K at
    // least 256 (the per-channel block, not a status).
    std::uint32_t stride = 0;
    for (unsigned i = 0; i < 40 && stride == 0 && kpad_read != 0; ++i) {
        std::uint32_t w = 0;
        if (!word_at(text, kpad_read + 4 * i, w)) break;
        if (opcode(w) == 7 && reg_a(w) == 3 && simm(w) >= 256) stride = static_cast<std::uint32_t>(simm(w));
    }
    if (stride == 0) return {};
    KpadConnect found;
    unsigned matches = 0;
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr) continue;
        for (std::size_t k = 0; k * 4 + 24 <= r.size; ++k) {
            const auto at = [&](std::size_t n) { return be32(r.bytes + 4 * (k + n)); };
            const std::uint32_t m = at(0), hi = at(1), lo = at(2), add = at(3), load = at(4), store = at(5);
            if (opcode(m) != 7 || reg_d(m) != 0 || simm(m) != static_cast<std::int32_t>(stride)) continue;
            const std::uint32_t base = reg_d(hi);
            const bool lis = opcode(hi) == 15 && reg_a(hi) == 0;
            const bool addi = opcode(lo) == 14 && reg_d(lo) == base && reg_a(lo) == base;
            // add rB,rB,r0
            const bool sum = opcode(add) == 31 && ((add >> 1) & 0x1FFu) == 266 && reg_d(add) == base &&
                             reg_a(add) == base && ((add >> 11) & 31u) == 0;
            const bool swap = opcode(load) == 32 && opcode(store) == 36 && reg_a(load) == base &&
                              reg_a(store) == base && (load & 0xFFFFu) == (store & 0xFFFFu) && simm(load) > 0;
            if (!lis || !addi || !sum || !swap) continue;
            found.address = function_start(text, r.address + static_cast<std::uint32_t>(4 * k), 24);
            found.block = (static_cast<std::uint32_t>(hi & 0xFFFFu) << 16) + static_cast<std::uint32_t>(simm(lo));
            found.stride = stride;
            found.offset = static_cast<std::uint32_t>(simm(load));
            ++matches;
        }
    }
    return matches == 1 && found.address != 0 ? found : KpadConnect{};
}

// The base set within `words` words from `start` (`lis r13,hi`, then `ori`
// or `addi r13,r13,lo`), or 0.
static std::uint32_t small_data_base_set_at(const std::vector<CodeRange>& sections, std::uint32_t start,
                                            unsigned words) {
    std::uint32_t high = 0;
    bool have_high = false;
    for (unsigned i = 0; i < words; ++i) {
        std::uint32_t insn = 0;
        if (!word_at(sections, start + i * 4, insn)) return 0;
        if (opcode(insn) == 15 && reg_d(insn) == 13 && reg_a(insn) == 0) {  // lis r13,hi
            high = (insn & 0xFFFFu) << 16;
            have_high = true;
        } else if (have_high && opcode(insn) == 24 && reg_d(insn) == 13 && reg_a(insn) == 13) {  // ori r13,r13,lo
            return high | (insn & 0xFFFFu);
        } else if (have_high && opcode(insn) == 14 && reg_d(insn) == 13 && reg_a(insn) == 13) {  // addi r13,r13,lo
            return high + static_cast<std::uint32_t>(simm(insn));
        } else if (writes_register(insn, 13)) {
            have_high = false;  // r13 holds something else by now
        }
    }
    return 0;
}

// Whether the two words before `offset` load r2, the other small-data base
// (`lis r2,hi`, then `ori` or `addi r2,r2,lo`).
static bool loads_r2_before(const CodeRange& range, std::size_t offset) {
    if (offset < 8) return false;
    const std::uint32_t high = be32(range.bytes + offset - 8) >> 16;
    const std::uint32_t low = be32(range.bytes + offset - 4) >> 16;
    return high == 0x3C40u && (low == 0x6042u || low == 0x3842u);
}

std::uint32_t find_small_data_base(const std::vector<CodeRange>& sections, std::uint32_t entry) {
    return small_data_base_set_at(sections, entry, 256);
}

std::uint32_t find_small_data_base_anywhere(const std::vector<CodeRange>& text) {
    std::uint32_t only = 0;
    bool start_up_code = false;
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr) continue;
        for (std::size_t offset = 0; offset + 8 <= r.size; offset += 4) {
            if ((be32(r.bytes + offset) & 0xFFFF0000u) != 0x3DA00000u) continue;  // lis r13,hi
            const std::uint32_t base =
                small_data_base_set_at(text, r.address + static_cast<std::uint32_t>(offset), 2);
            // Small data is part of the program, in MEM1, up to 32 KiB to
            // either side of its base (a word at the last offset, 0x7FFF,
            // ends there too): anything else isn't this code.
            if (base < 0x80008000u || base > 0x81800000u - 0x7FFFu - 4u) continue;
            if (only != 0 && only != base) return 0;
            only = base;
            start_up_code = start_up_code || loads_r2_before(r, offset);
        }
    }
    return start_up_code ? only : 0;
}

constexpr std::uint32_t kButtonAt176 = 0x806300B0u;  // lwz r3,176(r3)
constexpr std::uint32_t kButtonAt172 = 0x806300ACu;  // lwz r3,172(r3)

// Whether HBMCalc itself returns the button the menu ended on: after its
// one call (into the menu), `li r3,-1` for a menu still running and a
// load into r3 from the menu object (`lwz r3,d(r3)`: the button, once its
// state says it ended), before its `blr` (the 2007 C++ HOME Menu: Wii
// Sports, Wii Play, Wario Land: Shake It!, Mario Super Sluggers, Donkey
// Kong Barrel Blast, all the same ten instructions), matched exactly. Only
// the epilogue may follow, and nothing there may write r3 (writes_r3).
static bool calc_returns_select(const std::vector<CodeRange>& text, std::uint32_t calc,
                                std::uint32_t button_load = kButtonAt176) {
    // After its one call, exactly the five games' tail: the menu's pointer
    // back into r3 (`lwz r3,d(rX)`), then its state tested and either -1 or
    // the button returned, then only the epilogue to the `blr` (nothing
    // more writes r3). Nothing looser is taken (CodeRabbit CLI).
    const std::uint32_t tail[] = {
        0x80030010u,  // lwz r0,16(r3): the menu's state
        0x2C000012u,  // cmpwi r0,18: ended?
        0x4182000Cu,  // beq: to the button
        0x3860FFFFu,  // li r3,-1: still running
        0x48000008u,  // b: to the epilogue
        button_load,  // the button
    };
    std::uint32_t call = 0;
    unsigned calls = 0;
    each_word(text, calc, 40, [&](std::uint32_t at, std::uint32_t w) {
        if (is_call(w)) {
            call = at;
            ++calls;
        }
        return true;
    });
    if (calls != 1) return false;
    std::uint32_t at = call + 4, w = 0;
    if (!word_at(text, at, w) || opcode(w) != 32 || reg_d(w) != 3) return false;  // the pointer reloaded
    for (const std::uint32_t expected : tail) {
        at += 4;
        if (!word_at(text, at, w) || w != expected) return false;
    }
    for (unsigned k = 0; k < 8; ++k) {
        at += 4;
        if (!word_at(text, at, w)) return false;
        if (w == kBlr) return true;
        if (writes_register(w, 3)) return false;
    }
    return false;
}

// The 2006 HOME Menu (Excite Truck, Wii Sports, Twilight Princess, Wii
// Play, WarioWare: Smooth Moves): the same C++ menu before it registered a
// banner. Its HBMCalc is known by its own code alone: one call into the
// menu with the menu's pointer loaded the same way before and after it,
// then calc_returns_select's tail, the button at 172 (at 176 in the last of
// them, Mario Party 8). Exactly one such function, or none is taken. That
// tail is the proof that HBMCalc gives the button itself, so an
// HBMGetSelectBtnNum the game may also have (Excite Truck) isn't looked for.
static HbmFunctions find_hbm_without_banner(const std::vector<CodeRange>& text) {
    HbmFunctions found;
    unsigned matches = 0;
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr) continue;
        const std::size_t words = r.size / 4;
        for (std::size_t k = 1; k + 2 < words; ++k) {
            const auto word = [&](std::size_t n) { return be32(r.bytes + 4 * n); };
            // The tail's test, right after the pointer's reload and the call.
            if (word(k + 2) != 0x80030010u || !is_call(word(k)) || word(k + 1) != word(k - 1)) continue;
            const std::uint32_t call = r.address + static_cast<std::uint32_t>(4 * k);
            const std::uint32_t calc = function_start(text, call, 8);
            std::uint32_t first = 0;
            if (calc == 0 || !word_at(text, calc, first) || !is_stwu_r1(first)) continue;
            if (!calc_returns_select(text, calc, kButtonAt172) && !calc_returns_select(text, calc, kButtonAt176))
                continue;
            found.calc = calc;
            ++matches;
        }
    }
    if (matches != 1) return HbmFunctions{};
    found.calc_selects = true;
    return found;
}

HbmFunctions find_hbm_functions(const std::vector<CodeRange>& text, const std::vector<CodeRange>& sections,
                                std::uint32_t small_data_base) {
    static const char kBanner[] = "<< RVL_SDK - HBM";
    const std::size_t banner_length = sizeof(kBanner) - 1;
    // 1. The banner, in any section.
    std::uint32_t banner = 0;
    unsigned banners = 0;
    for (const CodeRange& r : sections) {
        if (r.bytes == nullptr || r.size < banner_length) continue;
        for (std::size_t k = 0; k + banner_length <= r.size; ++k) {
            if (std::memcmp(r.bytes + k, kBanner, banner_length) != 0) continue;
            banner = r.address + static_cast<std::uint32_t>(k);
            ++banners;
        }
    }
    if (banners == 0) return find_hbm_without_banner(text);
    if (banners != 1) return HbmFunctions{};
    // 2. The word pointing at it (__HBMVersion), outside the code.
    std::uint32_t pointer = 0;
    unsigned pointers = 0;
    for (const CodeRange& r : sections) {
        if (r.bytes == nullptr) continue;
        bool is_text = false;
        for (const CodeRange& t : text) is_text = is_text || t.address == r.address;
        if (is_text) continue;
        for (std::size_t k = 0; k * 4 + 4 <= r.size; ++k) {
            if (be32(r.bytes + 4 * k) != banner) continue;
            pointer = r.address + static_cast<std::uint32_t>(4 * k);
            ++pointers;
        }
    }
    if (pointers != 1) return HbmFunctions{};
    // 3. The function that loads that word: `lwz rD,d(r13)` with the
    // small-data base, or `lis rX,ha` and `lwz rD,lo(rX)` a few words on.
    const std::uint32_t high_adjusted = ((pointer + 0x8000u) >> 16) & 0xFFFFu;
    const std::uint32_t low = pointer & 0xFFFFu;
    std::uint32_t init = 0;
    unsigned loaders = 0;
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr) continue;
        const std::size_t words = r.size / 4;
        for (std::size_t k = 0; k < words; ++k) {
            const std::uint32_t insn = be32(r.bytes + 4 * k);
            if (opcode(insn) != 32) continue;  // lwz
            bool loads_pointer = false;
            if (reg_a(insn) == 13 && small_data_base != 0) {
                loads_pointer = small_data_base + static_cast<std::uint32_t>(simm(insn)) == pointer;
            } else if (reg_a(insn) != 0 && (insn & 0xFFFFu) == low) {
                for (std::size_t back = 1; back <= 6 && back <= k && !loads_pointer; ++back) {
                    const std::uint32_t prior = be32(r.bytes + 4 * (k - back));
                    loads_pointer = opcode(prior) == 15 && reg_a(prior) == 0 && reg_d(prior) == reg_a(insn) &&
                                    (prior & 0xFFFFu) == high_adjusted;
                }
            }
            if (!loads_pointer) continue;
            const std::uint32_t start = function_start(text, r.address + static_cast<std::uint32_t>(4 * k), 32);
            if (start == 0) continue;
            bool calls = false;
            each_word(text, start, 48, [&](std::uint32_t, std::uint32_t w) {
                calls = calls || is_call(w);
                return true;
            });
            if (!calls || start == init) continue;
            init = start;
            ++loaders;
        }
    }
    if (loaders != 1) return HbmFunctions{};
    // 4. HBMCalc: the next function, past HBMInit's `blr` and any padding.
    const std::uint32_t calc = next_function(text, init, 64);
    std::uint32_t insn = 0;
    if (calc == 0 || !word_at(text, calc, insn) || !is_stwu_r1(insn)) return HbmFunctions{};
    bool calls = false;
    each_word(text, calc, 32, [&](std::uint32_t, std::uint32_t w) {
        calls = calls || is_call(w);
        return true;
    });
    if (!calls) return HbmFunctions{};
    // The button the menu ends on: what HBMCalc returns (2008 on), else
    // HBMGetSelectBtnNum, the function after HBMDraw (the one after HBMCalc).
    std::uint32_t select = calc_answer(text, calc);
    const std::uint32_t draw = next_function(text, calc, 64);
    std::uint32_t draw_first = 0;
    if (select == 0 && draw != 0 && word_at(text, draw, draw_first) && is_stwu_r1(draw_first)) {
        const std::uint32_t candidate = next_function(text, draw, 256);
        if (looks_like_select(text, candidate)) select = candidate;
    }
    HbmFunctions found{init, calc, select};
    if (select == 0) found.calc_selects = calc_returns_select(text, calc);
    return found;
}

}  // namespace riftwii
