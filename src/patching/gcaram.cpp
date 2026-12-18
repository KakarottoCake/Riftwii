// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/gcaram.hpp"

namespace riftwii {
namespace {

// The game's code as words by address.
class Words {
public:
    explicit Words(const std::vector<CodeRange>& text) : text_(text) {}
    bool has(std::uint32_t a) const { return find(a) != nullptr; }
    std::uint32_t at(std::uint32_t a) const {
        const std::uint8_t* p = find(a);
        if (p == nullptr) return 0;
        return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
    }
    template <class F>
    void each(F f) const {
        for (const CodeRange& r : text_)
            for (std::uint32_t i = 0; i + 4 <= r.size; i += 4) f(r.address + i, at(r.address + i));
    }

private:
    const std::uint8_t* find(std::uint32_t a) const {
        for (const CodeRange& r : text_)
            if (a >= r.address && a + 4 <= r.address + r.size) return r.bytes + (a - r.address);
        return nullptr;
    }
    const std::vector<CodeRange>& text_;
};

constexpr std::uint32_t kBlr = 0x4E800020;
constexpr std::uint32_t kBleSkipOne = 0x4081000C;  // ble +12: over the second call and its store

// Where a `bl` at `a` goes, 0 if the word is not one.
std::uint32_t bl_target(std::uint32_t a, std::uint32_t w) {
    if ((w & 0xFC000003) != 0x48000001) return 0;
    std::uint32_t offset = w & 0x03FFFFFC;
    if (offset & 0x02000000) offset |= 0xFC000000;
    return a + offset;
}

// ARGetSize: `lwz r3,d(r13)`, `blr`.
bool is_r13_word_getter(const Words& code, std::uint32_t f) {
    return code.has(f + 4) && (code.at(f) & 0xFFFF0000) == 0x806D0000 && code.at(f + 4) == kBlr;
}

}  // namespace

namespace {

// nlFree sends pointers with bit 31 clear to the virtual paged heap and the
// rest to the main heap (the 0x7e000000 mapping against MEM1's 0x80xxxxxx).
// With the heap in MEM2 at 0x9xxxxxxx both have bit 31 set, so find every
// copy of that test and the branch that follows it (nlFree and its inlined
// uses in operator delete / delete[]): the shape is
//   rlwinm./clrrwi. rD,r3,31 ; bne +0x14 ; mr r4,r3 ; addi r3,r13,virt ; bl free
//   b +0x10 ; mr r4,r3 ; addi r3,r13,main ; bl free (+ free's body after).
bool find_aram_free_tests(const Words& code, std::uint32_t heap_load, GcAramHeap& match) {
    // The two constructors just before heap_load take their allocator's
    // small-data word; the main heap's addi is first and the virtual one
    // is four bytes later.
    const std::uint32_t main_word = code.at(heap_load - 12);
    const std::uint32_t virtual_word = code.at(heap_load - 4);
    if (main_word >> 16 != 0x386D || virtual_word != main_word + 4) return false;

    match.free_test_count = 0;
    unsigned matches = 0;
    code.each([&](std::uint32_t at, std::uint32_t word) {
        if (matches > GcAramHeap::kMaxFreeTests) return;
        // rlwinm. rD,r3,0,0,0: test bit 31 of the pointer, set CR0.
        if (word >> 26 != 21) return;
        const unsigned rs = (word >> 21) & 31;
        const unsigned sh = (word >> 11) & 31, mb = (word >> 6) & 31, me = (word >> 1) & 31;
        if (rs != 3 || sh != 0 || mb != 0 || me != 0 || !(word & 1)) return;
        if (!code.has(at + 32)) return;
        // bne cr0[eq], +0x14: bit 31 set means the main heap.
        const std::uint32_t br = code.at(at + 4);
        if (br >> 26 != 16 || ((br >> 21) & 31) != 4 || ((br >> 16) & 31) != 2 || (br & 3) != 0) return;
        if (at + 4 + static_cast<std::int16_t>(br & 0xFFFC) != at + 24) return;
        if (code.at(at + 8) != 0x7C641B78u) return;   // mr r4,r3
        if (code.at(at + 12) != virtual_word) return; // addi r3,r13,virtual
        const std::uint32_t free_fn = bl_target(at + 16, code.at(at + 16));
        if (free_fn == 0) return;
        // b +0x10: skip the main heap's call.
        const std::uint32_t skip = code.at(at + 20);
        if (skip >> 26 != 18 || (skip & 3) != 0) return;
        std::int32_t offset = static_cast<std::int32_t>(skip & 0x03FFFFFC);
        if (offset & 0x02000000) offset -= 0x04000000;
        if (at + 20 + offset != at + 36) return;
        if (code.at(at + 24) != 0x7C641B78u) return;  // mr r4,r3
        if (code.at(at + 28) != main_word) return;    // addi r3,r13,main
        if (bl_target(at + 32, code.at(at + 32)) != free_fn) return;
        if (matches < GcAramHeap::kMaxFreeTests) match.free_tests[matches] = {at, at + 4};
        ++matches;
    });
    if (matches == 0 || matches > GcAramHeap::kMaxFreeTests) return false;
    match.free_test_count = matches;
    return true;
}

}  // namespace

GcAramHeap find_gc_aram_heap(const std::vector<CodeRange>& text) {
    const Words code(text);
    GcAramHeap match;
    bool ambiguous = false;
    code.each([&](std::uint32_t site, std::uint32_t word) {
        // Super Mario Strikers sets up a page cache, maps the whole ARAM
        // allocation at 0x7e000000, then builds a second heap there.
        if (word != 0x3C607E00 || !code.has(site - 20)) return;
        // The one-time initialization flag is stored between argument loads.
        if (code.at(site - 16) >> 16 != 0x980D) return;
        const auto cache = code.at(site - 20);
        const auto backing = code.at(site - 12);
        const auto size = code.at(site - 8);
        if (cache >> 16 != 0x3C60 || backing >> 16 != 0x3C80 || size >> 16 != 0x3CA0) return;
        const auto offset = backing & 0xFFFF;
        const auto units = size & 0xFFFF;
        const auto cache_units = cache & 0xFFFF;
        if (!offset || !units || offset + units > 0x100) return;
        if (!cache_units || cache_units > units) return;
        if (code.at(site + 4) != (0x3C800000 | units)) return;
        const auto init = bl_target(site - 4, code.at(site - 4));
        const auto map = bl_target(site + 8, code.at(site + 8));
        if (!code.has(init) || !code.has(map) || init == map) return;

        // Both heaps use the same constructor on adjacent small-data words.
        for (auto load = site + 24; load <= site + 0x180 && code.has(load + 8); load += 4) {
            if (code.at(load) == kBlr) break;
            if (code.at(load) != 0x3C807E00 || code.at(load + 4) != size) continue;
            const auto first = code.at(load - 12);
            if (first >> 16 != 0x386D || code.at(load - 4) != first + 4) continue;
            const auto constructor = bl_target(load + 8, code.at(load + 8));
            if (!code.has(constructor) || bl_target(load - 8, code.at(load - 8)) != constructor) continue;
            if (match.init_call) ambiguous = true;
            match = GcAramHeap{};
            match.init_call = site - 4;
            match.map_call = site + 8;
            match.heap_load = load;
            match.backing_offset = offset << 16;
        }
    });
    if (ambiguous || !match.init_call) return {};
    if (!find_aram_free_tests(code, match.heap_load, match)) return {};
    return match;
}

std::vector<GcAramClamp> find_gc_aram_size_clamps(const std::vector<CodeRange>& text) {
    const Words code(text);
    std::vector<GcAramClamp> found;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        const std::uint32_t getter = bl_target(a, w);
        if (getter == 0 || !is_r13_word_getter(code, getter) || !code.has(a + 20)) return;

        // lwz rA,top(r13): the pool's top, which the clamp then stores.
        const std::uint32_t load = code.at(a + 4);
        if ((load & 0xFC1F0000) != 0x800D0000) return;
        const std::uint32_t top_reg = (load >> 21) & 31;
        const std::uint32_t top_offset = load & 0xFFFF;

        const std::uint32_t compare = 0x7C001840 | (top_reg << 16);  // cmplw rA,r3
        const std::uint32_t store = 0x906D0000 | top_offset;          // stw r3,top(r13)
        if (code.at(a + 8) != compare || code.at(a + 12) != kBleSkipOne) return;
        if (bl_target(a + 16, code.at(a + 16)) != getter || code.at(a + 20) != store) return;

        found.push_back({a, a + 16});
    });
    return found;
}

std::vector<std::uint32_t> find_gc_aram_ends_after_base(const std::vector<CodeRange>& text) {
    const Words code(text);
    std::vector<std::uint32_t> found;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        const std::uint32_t getter = bl_target(a, w);
        const bool base_getter = getter != 0 && code.has(getter + 4) && code.at(getter) == 0x38604000 &&
                                 code.at(getter + 4) == kBlr;  // li r3,0x4000; blr
        if (!base_getter) return;
        // The words after the call, followed value by value: which
        // registers hold the base (r3, or one made from it by addi or mr),
        // and the end's `lis` with its register left alone up to the subf.
        std::uint32_t from_base = 1u << 3;
        std::uint32_t lis_at = 0;
        unsigned end_reg = 0;
        for (std::uint32_t b = a + 4; b <= a + 24 && code.has(b); b += 4) {
            const std::uint32_t x = code.at(b);
            const unsigned opcode = x >> 26, field_d = (x >> 21) & 31, field_a = (x >> 16) & 31;
            const unsigned field_b = (x >> 11) & 31;
            const std::uint32_t end = x & 0xFFFF;
            const bool subf = (x & 0xFC0007FE) == 0x7C000050;  // subf rD,rA,rB: rB - rA
            if (subf && lis_at != 0 && field_b == end_reg && (from_base >> field_a) & 1) {
                found.push_back(lis_at);
                return;
            }
            const bool lis = opcode == 15 && field_a == 0;
            if (lis && lis_at == 0 && end != 0 && end <= 0x100 && b <= a + 12) {
                lis_at = b;
                end_reg = field_d;
                from_base &= ~(1u << field_d);
                continue;
            }
            // Only addi/li, lis, ori and mr may come between: anything else
            // (a branch, a compare, a load, a store, other arithmetic) ends
            // the search, so what the words do is never guessed.
            const bool mr = opcode == 31 && ((x >> 1) & 0x3FF) == 444 && field_d == field_b;  // or rA,rS,rS
            const bool addi = opcode == 14, ori = opcode == 24;
            if (!mr && !addi && !ori && !lis) return;
            const unsigned written = mr || ori ? field_a : field_d;  // or/ori write rA
            if (lis_at != 0 && written == end_reg) return;  // the end changed before the subtraction
            const bool derived = (addi && field_a != 0 && ((from_base >> field_a) & 1)) ||
                                 (mr && ((from_base >> field_d) & 1));
            if (derived) from_base |= 1u << written;
            else from_base &= ~(1u << written);
        }
    });
    return found;
}

std::vector<std::uint32_t> find_gc_aram_tops_below_size(const std::vector<CodeRange>& text) {
    const Words code(text);
    std::vector<std::uint32_t> found;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        const std::uint32_t getter = bl_target(a, w);
        if (getter == 0 || !is_r13_word_getter(code, getter) || !code.has(a + 4)) return;

        // addi rD,r3,-N: the top, N below what ARGetSize answered.
        const std::uint32_t below = code.at(a + 4);
        const bool addi_from_r3 = (below >> 26) == 14 && ((below >> 16) & 31) == 3;
        const std::int32_t delta = static_cast<std::int16_t>(below & 0xFFFF);
        if (!addi_from_r3 || delta >= 0 || delta < -0x10000 || (delta & 31) != 0) return;
        const std::uint32_t top_reg = (below >> 21) & 31;

        // stw rD,top(r13) within the next two words. Only a nop or an mr that
        // leaves rD alone may come before it (NightFire's mr r3,r0); anything else
        // (a branch, a word that writes rD) ends the search.
        const std::uint32_t store = 0x900D0000 | (top_reg << 21);  // stw rD,d(r13), d masked out
        bool stored = false;
        for (std::uint32_t b = a + 8; b <= a + 12 && code.has(b); b += 4) {
            const std::uint32_t x = code.at(b);
            if ((x & 0xFFFF0000) == store) {
                stored = true;
                break;
            }
            const bool mr = (x >> 26) == 31 && ((x >> 1) & 0x3FF) == 444 && ((x >> 21) & 31) == ((x >> 11) & 31);
            const bool writes_top = ((x >> 16) & 31) == top_reg;
            if (x == 0x60000000) continue;  // nop
            if (!mr || writes_top) break;
        }
        if (stored) found.push_back(a);
    });
    return found;
}

}  // namespace riftwii
