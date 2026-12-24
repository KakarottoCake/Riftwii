// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

// IOS's file system keeps the Wii Menu's files to the Wii Menu: in its
// Thumb code, "cmp r3, r1; beq" before "movs r5, #0x66" (-102). Turning
// the beq into an unconditional branch opens the check for that IOS
// (wii/launch/nandpermissions.cpp). The search and the store's
// arithmetic are here so the tests can check them on a copy of memory.
namespace riftwii {

constexpr std::uint8_t kNandCheck[6] = {0x42, 0x8B, 0xD0, 0x01, 0x25, 0x66};

// The first place in `mem` (`size` bytes, 2-byte steps: Thumb code) that
// holds kNandCheck, or false.
bool find_nand_check(const std::uint8_t* mem, std::size_t size, std::size_t& offset);

// Where IOS's own part of MEM2 starts, as a cached address, from the end
// of the PowerPC's IPC buffer that IOS writes to low memory (0x80003134):
// 0x93400000 under most IOS, 0x935E0000 under those that leave the
// PowerPC more. A value outside IOS's code range (0x93400000-0x94000000)
// is held to it, and one between lines is rounded up to the next 32-byte
// cache line, so a line that holds any of the PowerPC's memory counts as
// the PowerPC's.
std::uint32_t ios_memory_from(std::uint32_t ipc_buffer_end);

// A piece of the search, [from, from + length) as cached addresses, split
// where IOS's memory starts: the PowerPC's part below `ios_from` is flushed
// from the cache (its unwritten lines go out, none lost), IOS's part is
// invalidated (a line left from the PowerPC's use of that memory under
// another IOS is dropped, never written over IOS's code). Either part may
// be empty (length 0).
struct CacheSplit {
    std::uint32_t flush_from = 0, flush_length = 0;
    std::uint32_t invalidate_from = 0, invalidate_length = 0;
};
CacheSplit split_for_cache(std::uint32_t from, std::uint32_t length, std::uint32_t ios_from);

// The same search `piece` bytes at a time (an even number, so the 2-byte
// steps stay the same), with `touch(start, length)` called on each piece's
// bytes before and after they are read: the Wii takes them out of the
// cache there (wii/launch/nandpermissions.cpp, with split_for_cache), so
// only what the search reads leaves the cache. Each piece runs a few
// bytes past its end, so a match that starts at its end is seen whole; a
// match starting past its end is the next piece's. Finds the same first
// match as find_nand_check.
template <typename Touch>
bool find_nand_check_in_pieces(const std::uint8_t* mem, std::size_t size, std::size_t piece, std::size_t& offset,
                               Touch touch) {
    if (!mem || piece == 0 || piece % 2 != 0) return false;
    for (std::size_t start = 0; start < size; start += piece) {
        const std::size_t wanted = piece + sizeof kNandCheck - 1;
        const std::size_t length = wanted < size - start ? wanted : size - start;
        touch(start, length);
        std::size_t found_at = 0;
        const bool found = find_nand_check(mem + start, length, found_at);
        touch(start, length);
        if (found) {
            offset = start + found_at;
            return true;
        }
    }
    return false;
}

// The branch (at match + 2) is written with one aligned 32-bit store: a
// 16-bit store through MEM2's uncached mirror may not keep the bytes
// around it (it hung consoles). `word` is that store's address, `shift`
// where the halfword sits in it (big-endian).
struct NandCheckStore {
    std::uint32_t word = 0;
    unsigned shift = 0;
};
NandCheckStore nand_check_store(std::uint32_t match_address);
// A note left by an earlier start names a word of IOS's code. It is acted
// on only when that word is where kNandCheck is: `before` (the word as the
// note saved it) and the halfword of kNandCheck outside that word, which
// RiftWii never writes, must both be the check's. nand_check_neighbour is
// the address of the word holding that halfword (0 when it would lie
// outside IOS's code); `neighbour` is what it reads.
std::uint32_t nand_check_neighbour(std::uint32_t word, unsigned shift);
bool nand_check_at(std::uint32_t before, std::uint32_t neighbour, unsigned shift);
// The word with the beq (0xD001) made "b +2" (0xE001).
std::uint32_t nand_check_opened(std::uint32_t word, unsigned shift);
// The halfword the store puts there, as read back.
std::uint16_t nand_check_half(std::uint32_t word, unsigned shift);
// The close: when the patched halfword of `current` (the word as read
// now) still holds the opening, `out` is `current` with that halfword put
// back as `before` had it, and the other halfword as IOS has it now: only
// the patched halfword is ours. False, with nothing to write, when that
// halfword holds anything else.
bool nand_check_closed(std::uint32_t current, std::uint32_t before, unsigned shift, std::uint32_t& out);

// Saved before writing IOS, outside the loader's BSS, so a later start
// can undo its own interrupted write without scanning for patched code.
struct NandPermissionNote {
    std::uint32_t magic = 0;
    std::uint32_t ios = 0;
    std::uint32_t word = 0;
    std::uint32_t before = 0;
    std::uint32_t after = 0;
    std::uint32_t shift = 0;
    std::uint32_t opened = 0;  // 1 once the opening write read back whole
    // The word as RiftWii's last store left it, read back: a store that
    // damaged the patched halfword is still recognized as RiftWii's own.
    std::uint32_t left = 0;
    std::uint32_t checksum = 0;
};

inline std::uint32_t nand_permission_checksum(const NandPermissionNote& note) {
    return 0x4E414E44 ^ note.ios ^ note.word ^ note.before ^ note.after ^ note.shift ^ note.opened ^ note.left;
}

inline bool nand_permission_note_valid(const NandPermissionNote& note) {
    return note.magic == 0x52574E50 && note.ios >= 3 && note.ios <= 255 &&
           note.word >= 0xD3400000 && note.word < 0xD4000000 && (note.word & 3) == 0 &&
           (note.shift == 0 || note.shift == 16) && note.opened <= 1 &&
           nand_check_half(note.before, note.shift) == 0xD001 &&
           note.after == nand_check_opened(note.before, note.shift) &&
           note.checksum == nand_permission_checksum(note);
}

}  // namespace riftwii
