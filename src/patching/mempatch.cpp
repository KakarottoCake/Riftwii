// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/mempatch.hpp"

#include "riftwii/checkedalloc.hpp"

#include <algorithm>
#include <cstring>
#include <iterator>

namespace riftwii {
namespace {

constexpr std::uint32_t kBlr = 0x4E800020u;
constexpr std::size_t kSearchChunk = 0x8000;
// The most matches one <memory search> takes. Each match reads a chunk
// again: a one-byte pattern of zeros matched tens of millions of times and
// the launch never ended (BUG-07). Real searches find a handful.
constexpr std::size_t kMaxSearchMatches = 65536;
// What the searches of one launch share: the read budget, and the chunk
// last read, so the matches of one search come from the chunk in hand
// rather than each reading 32 KiB again. A search only writes below where
// it goes on looking, so the chunk past that stays true; it is dropped
// before each patch, as the patch before may have written anywhere.
struct SearchState {
    std::uint64_t budget = kMaxSearchBytes;
    std::uint64_t chunk_start = 0;
    std::vector<std::uint8_t> chunk;
};

std::string hex32(std::uint32_t v) {
    static const char digits[] = "0123456789abcdef";
    std::string s = "0x";
    for (int shift = 28; shift >= 0; shift -= 4) s += digits[(v >> shift) & 0xF];
    return s;
}

bool inside(const std::vector<MemoryRegion>& regions, std::uint32_t address, std::size_t length) {
    for (const MemoryRegion& r : regions) {
        if (address >= r.address && length <= r.length && address - r.address <= r.length - length) return true;
    }
    return false;
}

// Game RAM the console maps for the game. A plain patch's `original` is
// only read, so it stays eligible anywhere in here, even where RiftWii
// keeps its own code (readable but not writable); outside here a direct
// read would fault instead of failing the launch.
constexpr std::uint32_t kGameRam1Start = 0x80000000u;
constexpr std::uint32_t kGameRam1End = 0x81800000u;
constexpr std::uint32_t kGameRam2Start = 0x90000000u;
constexpr std::uint32_t kGameRam2End = 0x94000000u;

bool inside_game_ram(std::uint32_t address, std::size_t length) {
    const std::uint64_t end = static_cast<std::uint64_t>(address) + length;
    if (end > (std::uint64_t(1) << 32) || end < address) return false;
    const bool in_mem1 = address >= kGameRam1Start && end <= kGameRam1End;
    const bool in_mem2 = address >= kGameRam2Start && end <= kGameRam2End;
    return in_mem1 || in_mem2;
}

bool write_checked(const std::vector<MemoryRegion>& writable, MemoryAccess& memory, std::uint32_t address,
                   const std::vector<std::uint8_t>& bytes, std::string& error) {
    if (!inside(writable, address, bytes.size())) {
        error = "memory patch writes outside RAM at " + hex32(address);
        return false;
    }
    if (!memory.write(address, bytes.data(), bytes.size())) {
        error = "memory write failed at " + hex32(address);
        return false;
    }
    return true;
}

// The first address in `loaded` (load order, `align` stride), at or after
// `from`, holding `pattern`; the region is read in chunks that overlap by
// the pattern's length, so no whole-region copy is needed.
bool find_pattern(const std::vector<MemoryRegion>& loaded, MemoryAccess& memory, const std::vector<std::uint8_t>& pattern,
                  std::uint64_t align, std::uint32_t& found, std::size_t& region_index, std::string& error,
                  SearchState& state, std::uint64_t from = 0) {
    align = search_stride(align);
    const std::size_t n = pattern.size();
    for (std::size_t ri = 0; ri < loaded.size(); ++ri) {
        const MemoryRegion& r = loaded[ri];
        if (r.length < n) continue;
        std::uint64_t pos = std::max<std::uint64_t>(r.address, from);
        if (pos % align != 0) pos += align - pos % align;
        const std::uint64_t last = static_cast<std::uint64_t>(r.address) + r.length - n;  // last start
        while (pos <= last) {
            // A chunk starting at `pos` covering as many candidate starts as fit.
            const std::uint64_t region_end = static_cast<std::uint64_t>(r.address) + r.length;
            std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(kSearchChunk + n, region_end - pos));
            const std::uint8_t* bytes = nullptr;
            const std::uint64_t chunk_end = state.chunk_start + state.chunk.size();
            if (!state.chunk.empty() && pos >= state.chunk_start && pos < chunk_end && chunk_end - pos >= n) {
                // The rest of the chunk in hand, as far as this region goes.
                want = static_cast<std::size_t>(std::min<std::uint64_t>(chunk_end - pos, region_end - pos));
                bytes = state.chunk.data() + (pos - state.chunk_start);
            } else {
                if (want > state.budget) {
                    error = "the pack's memory searches read more than " + std::to_string(kMaxSearchBytes >> 20) +
                            " MiB of the game's memory in all";
                    return false;
                }
                state.budget -= want;
                state.chunk.resize(want);
                state.chunk_start = pos;
                if (!memory.read(static_cast<std::uint32_t>(pos), state.chunk.data(), want)) {
                    state.chunk.clear();
                    error = "memory read failed at " + hex32(static_cast<std::uint32_t>(pos));
                    return false;
                }
                bytes = state.chunk.data();
            }
            const std::size_t starts = want >= n ? want - n + 1 : 0;
            for (std::size_t i = 0; i < starts; i += static_cast<std::size_t>(align)) {
                if (std::memcmp(bytes + i, pattern.data(), n) == 0) {
                    found = static_cast<std::uint32_t>(pos + i);
                    region_index = ri;
                    return true;
                }
            }
            if (starts == 0) break;
            // Next chunk begins at the first candidate not yet examined.
            std::uint64_t next = pos + starts;
            if (next % align != 0) next += align - next % align;
            pos = next;
        }
    }
    found = 0;
    region_index = loaded.size();
    return true;
}

bool apply_plain(const MemoryPatch& p, const std::vector<MemoryRegion>& writable, MemoryAccess& memory,
                 std::vector<std::string>& notes, std::string& error) {
    if (!p.has_offset) {
        error = "memory patch without offset";
        return false;
    }
    if (p.value.empty()) {
        error = "memory patch without value";
        return false;
    }
    const std::uint32_t address = memory_patch_target(p);
    if (!p.original.empty()) {
        // The original is only compared, not written: a patch whose bytes
        // differ is skipped even where nothing may be written (a hook
        // RiftWii placed, as a search passes such matches over), instead
        // of failing the launch. What cannot be read at all still fails,
        // and an original outside game RAM never reaches the reader.
        if (!inside_game_ram(address, p.original.size())) {
            error = "memory patch reads outside RAM at " + hex32(address);
            return false;
        }
        std::vector<std::uint8_t> current(p.original.size());
        if (!memory.read(address, current.data(), current.size())) {
            error = "memory read failed at " + hex32(address);
            return false;
        }
        if (current != p.original) {
            notes.push_back("memory " + hex32(address) + ": skipped, original differs");
            return true;
        }
    }
    if (!write_checked(writable, memory, address, p.value, error)) return false;
    notes.push_back("memory " + hex32(address) + ": " + std::to_string(p.value.size()) + " bytes written");
    return true;
}

bool apply_search(const MemoryPatch& p, const std::vector<MemoryRegion>& loaded, const std::vector<MemoryRegion>& writable,
                  MemoryAccess& memory, std::vector<std::string>& notes, std::string& error, SearchState& state) {
    if (p.original.empty()) {
        error = "memory search patch without original";
        return false;
    }
    if (p.value.empty()) {
        error = "memory search patch without value";
        return false;
    }
    // Every match is written, as Riivolution does on a Wii (Dolphin writes
    // only the first): mods made on a console may count on it. The search
    // goes on after what was written, so a value never matches itself.
    const std::uint64_t step = std::max(p.original.size(), p.value.size());
    std::uint64_t from = 0;
    std::size_t matches = 0;
    std::size_t kept_out = 0;
    bool capped = false;
    std::string where;
    for (;;) {
        std::uint32_t at = 0;
        std::size_t region = 0;
        if (!find_pattern(loaded, memory, p.original, p.align, at, region, error, state, from)) return false;
        if (region == loaded.size()) break;
        from = static_cast<std::uint64_t>(at) + step;
        if (matches + kept_out >= kMaxSearchMatches) {
            capped = true;
            break;
        }
        // A match where nothing may be written (a hook RiftWii placed, or
        // memory it keeps for itself) is passed over: the rest of the
        // search still applies, where it used to fail the launch (MIN-07).
        if (!inside(writable, at, p.value.size())) {
            ++kept_out;
            continue;
        }
        if (!write_checked(writable, memory, at, p.value, error)) return false;
        if (matches < 4) where += (matches ? ", " : "") + hex32(at);
        ++matches;
    }
    std::string note;
    if (matches == 0) {
        note = "memory search: no match for " + std::to_string(p.original.size()) + " bytes";
    } else {
        note = "memory search: " + std::to_string(p.value.size()) + " bytes written at " + where +
               (matches > 4 ? " and " + std::to_string(matches - 4) + " more" : "");
    }
    if (kept_out != 0) note += "; " + std::to_string(kept_out) + " match(es) where RiftWii keeps its own code, passed over";
    if (capped) note += "; stopped after " + std::to_string(kMaxSearchMatches) + " matches";
    notes.push_back(note);
    return true;
}

bool apply_ocarina(const MemoryPatch& p, const std::vector<MemoryRegion>& loaded, const std::vector<MemoryRegion>& writable,
                   MemoryAccess& memory, std::vector<std::string>& notes, std::string& error, SearchState& state) {
    if (!p.has_offset) {
        error = "ocarina patch without offset";
        return false;
    }
    if (p.value.empty()) {
        error = "ocarina patch without value";
        return false;
    }
    // Code is looked at in instructions: the pattern is sought at 4-byte
    // steps (`align` does not apply) and the blr scan starts at the match
    // itself, so a pattern that ends in a blr names that one. Dolphin's
    // implementation does both the same way.
    std::uint32_t at = 0;
    std::size_t region = 0;
    if (!find_pattern(loaded, memory, p.value, 4, at, region, error, state)) return false;
    if (region == loaded.size()) {
        notes.push_back("ocarina: no match for " + std::to_string(p.value.size()) + " bytes");
        return true;
    }
    const MemoryRegion& r = loaded[region];
    const std::uint64_t region_end = static_cast<std::uint64_t>(r.address) + r.length;
    // The blr after it, read a chunk at a time from the launch's search
    // budget, where each word was read on its own and charged to nothing:
    // a match near a region's start could read the whole region for every
    // ocarina patch (CodeRabbit on #168, CAV-02).
    std::uint64_t scan = at;
    std::vector<std::uint8_t> chunk;
    std::uint64_t chunk_start = 0;
    for (; scan + 4 <= region_end; scan += 4) {
        if (chunk.empty() || scan + 4 > chunk_start + chunk.size()) {
            const std::size_t want =
                static_cast<std::size_t>(std::min<std::uint64_t>(kSearchChunk, (region_end - scan) & ~std::uint64_t(3)));
            if (want > state.budget) {
                error = "the pack's memory searches read more than " + std::to_string(kMaxSearchBytes >> 20) +
                        " MiB of the game's memory in all";
                return false;
            }
            state.budget -= want;
            chunk.resize(want);
            chunk_start = scan;
            if (!memory.read(static_cast<std::uint32_t>(scan), chunk.data(), want)) {
                error = "memory read failed at " + hex32(static_cast<std::uint32_t>(scan));
                return false;
            }
        }
        const std::uint8_t* word = chunk.data() + (scan - chunk_start);
        const std::uint32_t v = (std::uint32_t(word[0]) << 24) | (std::uint32_t(word[1]) << 16) |
                                (std::uint32_t(word[2]) << 8) | std::uint32_t(word[3]);
        if (v != kBlr) continue;
        const std::uint32_t blr = static_cast<std::uint32_t>(scan);
        const std::uint32_t target = memory_patch_target(p);
        const std::int64_t displacement = static_cast<std::int64_t>(target) - static_cast<std::int64_t>(blr);
        if ((target & 3) != 0 || displacement < -0x2000000 || displacement > 0x1FFFFFC) {
            error = "ocarina target " + hex32(target) + " is out of branch range from " + hex32(blr);
            return false;
        }
        const std::uint32_t branch = 0x48000000u | (static_cast<std::uint32_t>(displacement) & 0x03FFFFFCu);
        const std::vector<std::uint8_t> bytes = {static_cast<std::uint8_t>(branch >> 24), static_cast<std::uint8_t>(branch >> 16),
                                                 static_cast<std::uint8_t>(branch >> 8), static_cast<std::uint8_t>(branch)};
        if (!write_checked(writable, memory, blr, bytes, error)) return false;
        notes.push_back("ocarina: match at " + hex32(at) + ", blr at " + hex32(blr) + " -> b " + hex32(target));
        return true;
    }
    notes.push_back("ocarina: match at " + hex32(at) + " but no blr after it");
    return true;
}

}  // namespace

const MemoryRegion* overlapped_region(const std::vector<MemoryRegion>& regions, std::uint32_t start, std::uint32_t length) {
    const std::uint64_t end = std::uint64_t{start} + length;
    for (const MemoryRegion& r : regions) {
        if (start < std::uint64_t{r.address} + r.length && end > r.address) return &r;
    }
    return nullptr;
}

bool HeldWrites::read(std::uint32_t address, std::uint8_t* out, std::size_t length) {
    if (!memory_.read(address, out, length)) return false;
    const std::uint64_t end = std::uint64_t{address} + length;
    for (const Waiting& w : waiting_) {
        const std::uint64_t from = std::max(w.address, address);
        const std::uint64_t to = std::min(std::uint64_t{w.address} + w.bytes.size(), end);
        if (from < to) std::memcpy(out + (from - address), w.bytes.data() + (from - w.address), static_cast<std::size_t>(to - from));
    }
    return true;
}

bool HeldWrites::write(std::uint32_t address, const std::uint8_t* bytes, std::size_t length) {
    const std::uint32_t size = static_cast<std::uint32_t>(length);
    if (overlapped_region(held_, address, size) == nullptr) return memory_.write(address, bytes, length);
    std::vector<MemoryRegion> whole;
    std::vector<MemoryRegion> now;
    std::vector<MemoryRegion> later;
    if (!try_push_back(whole, MemoryRegion{address, size}) || !try_subtract_memory_regions(whole, held_, now) ||
        !try_subtract_memory_regions(whole, now, later)) {
        return false;
    }
    // Everything that needs memory comes first, so a write there is no room
    // for changes nothing.
    std::vector<Waiting> kept;
    if (!try_reserve(kept, later.size())) return false;
    for (const MemoryRegion& part : later) {
        Waiting w{part.address, {}};
        if (!try_resize(w.bytes, part.length)) return false;
        std::memcpy(w.bytes.data(), bytes + (part.address - address), part.length);
        kept.push_back(std::move(w));
    }
    const std::size_t before = waiting_.size();
    if (!try_append(waiting_, std::make_move_iterator(kept.begin()), std::make_move_iterator(kept.end()))) return false;
    for (const MemoryRegion& part : now) {
        if (memory_.write(part.address, bytes + (part.address - address), part.length)) continue;
        waiting_.erase(waiting_.begin() + static_cast<std::ptrdiff_t>(before), waiting_.end());
        return false;
    }
    return true;
}

bool HeldWrites::release() const {
    for (const Waiting& w : waiting_) {
        if (!memory_.write(w.address, w.bytes.data(), w.bytes.size())) return false;
    }
    return true;
}

std::uint32_t memory_patch_target(const MemoryPatch& p) {
    std::uint32_t address = static_cast<std::uint32_t>(p.offset);
    if ((address & 0xE0000000u) == 0xC0000000u) address -= 0x40000000u;
    return address | 0x80000000u;
}

std::uint32_t search_write_overrun(const std::vector<MemoryPatch>& patches) {
    std::size_t most = 0;
    for (const MemoryPatch& p : patches) {
        if (p.search && p.value.size() > p.original.size()) most = std::max(most, p.value.size() - p.original.size());
    }
    return static_cast<std::uint32_t>(std::min<std::size_t>(most, 0xFFFFFFFFu));
}

// What `memory` holds at `address` with the writes so far over it.
bool PatchedCode::read(MemoryAccess& memory, std::uint32_t address, std::vector<std::uint8_t>& out) const {
    if (!memory.read(address, out.data(), out.size())) return false;
    const std::uint64_t end = std::uint64_t{address} + out.size();
    for (const Write& w : writes_) {
        const std::uint64_t stop = std::uint64_t{w.address} + w.size;
        if (stop <= address || w.address >= end) continue;
        const std::uint64_t from = std::max<std::uint64_t>(w.address, address);
        const std::uint64_t to = std::min(stop, end);
        std::memcpy(out.data() + (from - address), w.bytes + (from - w.address), static_cast<std::size_t>(to - from));
    }
    return true;
}

bool PatchedCode::build(const std::vector<MemoryPatch>& patches, MemoryAccess& memory, std::string& error) {
    writes_.clear();
    joined_.clear();
    ranges_.clear();
    // The preview's loops grow with the square of the plain patches it
    // keeps; past this many (macros can repeat a patch thousands of times)
    // it gives up rather than hold the launch up, and the game's own
    // PADRead is searched as before.
    std::size_t plain = 0;
    for (const MemoryPatch& p : patches) {
        if (p.has_offset && !p.search && !p.ocarina && !p.value.empty()) ++plain;
    }
    if (plain > kMaxPreviewedPatches) {
        error = std::to_string(plain) + " plain memory patches, more than the " +
                std::to_string(kMaxPreviewedPatches) + " the preview reads";
        return false;
    }
    if (!try_reserve(writes_, plain)) {
        error = "no memory to read the packs' memory patches";
        return false;
    }
    for (const MemoryPatch& p : patches) {
        if (!p.has_offset || p.search || p.ocarina || p.value.empty()) continue;
        const std::uint32_t address = memory_patch_target(p);
        // What apply_plain refuses (outside game RAM) fails the launch
        // there, with its own message; it isn't previewed.
        if (!inside_game_ram(address, p.value.size()) || !inside_game_ram(address, p.original.size())) continue;
        if (!p.original.empty()) {
            std::vector<std::uint8_t> current;
            if (!try_resize(current, p.original.size())) {
                error = "no memory to read the packs' memory patches";
                writes_.clear();
                return false;
            }
            if (!read(memory, address, current) || current != p.original) continue;  // skipped, as when applied
        }
        writes_.push_back(Write{address, p.value.data(), p.value.size()});
    }
    if (!join(memory)) {
        error = "no memory to read the packs' memory patches";
        writes_.clear();
        joined_.clear();
        ranges_.clear();
        return false;
    }
    return true;
}

// The writes as address ranges: each run of touching or overlapping
// writes once, the later ones on top, widened to whole words (code is
// word-aligned; the rest of a partly written word is the game's). A lone
// whole-word write is used in place.
bool PatchedCode::join(MemoryAccess& memory) {
    std::vector<std::size_t> order;
    if (!try_resize(order, writes_.size()) || !try_reserve(ranges_, writes_.size()) ||
        !try_reserve(joined_, writes_.size())) {
        return false;
    }
    // By address, document order kept among equals (insertion sort: a
    // pack has few plain patches, and the standard sorts' code is several
    // kilobytes in the DOL).
    for (std::size_t k = 0; k < order.size(); ++k) {
        std::size_t at = k;
        while (at > 0 && writes_[order[at - 1]].address > writes_[k].address) {
            order[at] = order[at - 1];
            --at;
        }
        order[at] = k;
    }
    std::size_t first = 0;
    while (first < order.size()) {
        const Write& head = writes_[order[first]];
        const std::uint64_t lo = head.address;
        std::uint64_t hi = lo + head.size;
        std::size_t last = first + 1;
        // Grouped by whole words: two writes into the same word are one
        // run, or each copy would hold only one of them.
        while (last < order.size() && (writes_[order[last]].address & ~3u) <= ((hi + 3u) & ~std::uint64_t{3})) {
            hi = std::max(hi, std::uint64_t{writes_[order[last]].address} + writes_[order[last]].size);
            ++last;
        }
        const std::uint64_t begin = lo & ~std::uint64_t{3};
        const std::uint64_t end = (hi + 3u) & ~std::uint64_t{3};
        if (last - first == 1 && begin == lo && end == hi) {
            ranges_.push_back(CodeRange{head.address, head.bytes, head.size});
        } else {
            std::vector<std::uint8_t> run;
            if (!try_resize(run, static_cast<std::size_t>(end - begin))) return false;
            // The game's bytes first, for the parts of the edge words no
            // write covers; then the run's writes in document order, so
            // the later one wins.
            if (!memory.read(static_cast<std::uint32_t>(begin), run.data(), run.size())) return false;
            for (const Write& w : writes_) {
                if (w.address < lo || w.address >= hi) continue;
                std::memcpy(run.data() + (w.address - begin), w.bytes, w.size);
            }
            joined_.push_back(std::move(run));
            ranges_.push_back(CodeRange{static_cast<std::uint32_t>(begin), joined_.back().data(),
                                        static_cast<std::size_t>(end - begin)});
        }
        first = last;
    }
    return true;
}

namespace {

// How subtract_regions asks for memory: checked, or straight from the
// library (which stops RiftWii when there is none).
struct CheckedGrowth {
    template <typename T>
    static bool reserve(std::vector<T>& v, std::size_t count) { return try_reserve(v, count); }
    template <typename T>
    static bool push(std::vector<T>& v, const T& value) { return try_push_back(v, value); }
};
struct LibraryGrowth {
    template <typename T>
    static bool reserve(std::vector<T>& v, std::size_t count) {
        v.reserve(count);
        return true;
    }
    template <typename T>
    static bool push(std::vector<T>& v, const T& value) {
        v.push_back(value);
        return true;
    }
};

template <typename Growth>
bool subtract_regions(const std::vector<MemoryRegion>& regions, const std::vector<MemoryRegion>& exclusions,
                      std::vector<MemoryRegion>& result) {
    struct Interval {
        std::uint64_t begin;
        std::uint64_t end;
    };
    constexpr std::uint64_t kAddressEnd = std::uint64_t{1} << 32;

    std::vector<Interval> blocked;
    if (!Growth::reserve(blocked, exclusions.size())) return false;
    for (const MemoryRegion& r : exclusions) {
        if (r.length == 0) continue;
        const std::uint64_t begin = r.address;
        const std::uint64_t end = std::min(kAddressEnd, begin + r.length);
        if (begin < end) blocked.push_back({begin, end});
    }
    std::sort(blocked.begin(), blocked.end(), [](const Interval& a, const Interval& b) {
        return a.begin != b.begin ? a.begin < b.begin : a.end < b.end;
    });
    std::vector<Interval> merged;
    if (!Growth::reserve(merged, blocked.size())) return false;
    for (const Interval& next : blocked) {
        if (merged.empty() || next.begin > merged.back().end) {
            merged.push_back(next);
        } else if (next.end > merged.back().end) {
            merged.back().end = next.end;
        }
    }

    for (const MemoryRegion& r : regions) {
        if (r.length == 0) continue;
        const std::uint64_t begin = r.address;
        const std::uint64_t end = std::min(kAddressEnd, begin + r.length);
        std::uint64_t cursor = begin;
        for (const Interval& cut : merged) {
            if (cut.end <= cursor) continue;
            if (cut.begin >= end) break;
            if (cut.begin > cursor) {
                const MemoryRegion left{static_cast<std::uint32_t>(cursor), static_cast<std::uint32_t>(cut.begin - cursor)};
                if (!Growth::push(result, left)) return false;
            }
            if (cut.end > cursor) cursor = std::min(cut.end, end);
            if (cursor == end) break;
        }
        if (cursor < end) {
            const MemoryRegion left{static_cast<std::uint32_t>(cursor), static_cast<std::uint32_t>(end - cursor)};
            if (!Growth::push(result, left)) return false;
        }
    }
    return true;
}

}  // namespace

std::vector<MemoryRegion> subtract_memory_regions(const std::vector<MemoryRegion>& regions,
                                                   const std::vector<MemoryRegion>& exclusions) {
    std::vector<MemoryRegion> result;
    subtract_regions<LibraryGrowth>(regions, exclusions, result);
    return result;
}

bool try_subtract_memory_regions(const std::vector<MemoryRegion>& regions, const std::vector<MemoryRegion>& exclusions,
                                 std::vector<MemoryRegion>& out) {
    out.clear();
    if (subtract_regions<CheckedGrowth>(regions, exclusions, out)) return true;
    out.clear();
    return false;
}

bool apply_memory_patches(const std::vector<MemoryPatch>& patches, const std::vector<MemoryRegion>& loaded,
                          const std::vector<MemoryRegion>& writable, MemoryAccess& memory,
                          std::vector<std::string>& notes, std::string& error) {
    SearchState searches;
    for (const MemoryPatch& p : patches) {
        searches.chunk.clear();  // the patch before may have written into it
        if (!p.valuefile.empty() && p.value.empty()) {
            error = "memory patch valuefile '" + p.valuefile + "' was not read";
            return false;
        }
        if (p.ocarina && p.search) {
            error = "memory patch is both ocarina and search";
            return false;
        }
        bool ok;
        if (p.ocarina) {
            ok = apply_ocarina(p, loaded, writable, memory, notes, error, searches);
        } else if (p.search) {
            ok = apply_search(p, loaded, writable, memory, notes, error, searches);
        } else {
            ok = apply_plain(p, writable, memory, notes, error);
        }
        if (!ok) return false;
    }
    error.clear();
    return true;
}

}  // namespace riftwii
