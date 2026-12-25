// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/motionplus.hpp"

#include "riftwii/byteorder.hpp"

namespace riftwii {
namespace {

constexpr std::uint32_t kReturn = 0x4E800020;           // blr
constexpr std::uint32_t kReturnIfEqual = 0x4D820020;    // beqlr
constexpr std::uint32_t kRotationBytes = 60;            // speed, angle and direction: 15 floats
constexpr std::uint32_t kKpadReadWords = 0x240;         // more than the longest KPAD read seen
constexpr std::uint32_t kIntegrateWords = 0x120;

unsigned opcode(std::uint32_t w) { return w >> 26; }
unsigned reg_d(std::uint32_t w) { return (w >> 21) & 31u; }
unsigned reg_a(std::uint32_t w) { return (w >> 16) & 31u; }
std::int32_t simm(std::uint32_t w) { return static_cast<std::int16_t>(w & 0xFFFFu); }

class Code {
public:
    explicit Code(const std::vector<CodeRange>& text) : text_(text) {}
    // The word at `address`, 0 (no instruction) outside the program.
    std::uint32_t at(std::uint32_t address) const {
        for (const CodeRange& r : text_) {
            if (r.bytes != nullptr && address >= r.address && address - r.address + 4 <= r.size)
                return be32(r.bytes + (address - r.address));
        }
        return 0;
    }
    // Where the `bl` at `address` goes, 0 for anything else.
    std::uint32_t call(std::uint32_t address) const {
        const std::uint32_t w = at(address);
        if ((w & 0xFC000003u) != 0x48000001u) return 0;
        std::uint32_t distance = w & 0x03FFFFFCu;
        if (distance & 0x02000000u) distance |= 0xFC000000u;
        return address + distance;
    }
    // The one place where all the words match (0xFFFFFFFF in `mask` for a
    // whole word). 0 when there is none, or more than one.
    template <std::size_t N>
    std::uint32_t only(const std::uint32_t (&words)[N], const std::uint32_t (&mask)[N]) const {
        std::uint32_t found = 0;
        for (const CodeRange& r : text_) {
            if (r.bytes == nullptr) continue;
            for (std::size_t off = 0; off + N * 4 <= r.size; off += 4) {
                std::size_t k = 0;
                while (k < N && ((be32(r.bytes + off + k * 4) ^ words[k]) & mask[k]) == 0) ++k;
                if (k < N) continue;
                if (found != 0) return 0;
                found = r.address + static_cast<std::uint32_t>(off);
            }
        }
        return found;
    }

private:
    const std::vector<CodeRange>& text_;
};

constexpr std::uint32_t kAll = 0xFFFFFFFF;
constexpr std::uint32_t kHigh = 0xFFFF0000;  // a word whose low half (an offset) is read, not matched

// lis rB / addi rB,rB: the address the pair makes.
bool pair_address(std::uint32_t lis, std::uint32_t addi, std::uint32_t& address) {
    if (opcode(lis) != 15 || reg_a(lis) != 0 || opcode(addi) != 14 || reg_a(addi) != reg_d(lis) ||
        reg_d(addi) != reg_d(lis))
        return false;
    address = (lis << 16) + static_cast<std::uint32_t>(simm(addi));
    return true;
}

}  // namespace

MotionPlusSites find_motion_plus(const std::vector<CodeRange>& text, std::uint32_t kpad_read,
                                 std::uint32_t kpad_status_bytes, std::uint32_t wpad_probe,
                                 std::uint32_t small_data_base, std::string& missing) {
    missing.clear();
    MotionPlusSites out;
    const Code code(text);
    if (kpad_read == 0 || wpad_probe == 0) return {};

    // The controller read asks whether the Motion Plus work is set up:
    // lwz r3,X(r13) / neg r0,r3 / or r0,r0,r3 / srwi r3,r0,31 / blr.
    std::uint32_t asks = 0, load = 0;
    for (std::uint32_t k = 0; k < kKpadReadWords && asks == 0; ++k) {
        const std::uint32_t target = code.call(kpad_read + k * 4);
        if (target == 0) continue;
        load = code.at(target);
        if ((load & kHigh) == 0x806D0000u && code.at(target + 4) == 0x7C0300D0u &&
            code.at(target + 8) == 0x7C001B78u && code.at(target + 12) == 0x54030FFEu &&
            code.at(target + 16) == kReturn)
            asks = kpad_read + k * 4;
    }
    if (asks == 0) return {};  // no Motion Plus in this library
    const std::uint32_t offset = load & 0xFFFFu;
    const auto lost = [&missing](const char* what) {
        missing = what;
        return MotionPlusSites{};
    };
    if (small_data_base == 0) return lost("the program's small data");
    out.work_pointer = small_data_base + static_cast<std::uint32_t>(simm(load));

    // Then it hands over the samples, the callback and, third, works out
    // the rotation into the status it is filling (addi r4,rX,offset).
    std::uint32_t integrate = 0, samples = 0;
    unsigned calls = 0;
    for (std::uint32_t at = asks + 4; at < asks + 0x100 && integrate == 0; at += 4) {
        const std::uint32_t w = code.at(at), target = code.call(at);
        if (opcode(w) == 14 && reg_d(w) == 4 && reg_a(w) != 0) out.result_offset = static_cast<std::uint32_t>(simm(w));
        if (target == 0) continue;
        ++calls;
        if (calls == 1) samples = target;
        if (calls == 3) integrate = target;
    }
    // lwz r7,X(r13) / mulli r0,r3,K
    const std::uint32_t scale = code.at(samples + 4);
    if (integrate == 0 || code.at(samples) != (0x80ED0000u | offset) || (scale & kHigh) != 0x1C030000u)
        return lost("the step that works out the rotation");
    out.channel_bytes = scale & 0xFFFFu;
    if (out.channel_bytes < 256 || out.channel_bytes > 0x4000 || (out.channel_bytes & 3u) != 0)
        return lost("the size of a channel's part of the work block");
    // A negative offset is a huge one here: compared without adding to it.
    if (out.result_offset < 132 || kpad_status_bytes < kRotationBytes ||
        out.result_offset > kpad_status_bytes - kRotationBytes)
        return lost("the rotation's place in the controller status");

    // That step asks for the device, then for the Motion Plus mode.
    for (std::uint32_t k = 0; k < kIntegrateWords && out.status == 0; ++k) {
        if (code.call(integrate + k * 4) != wpad_probe) continue;
        for (std::uint32_t next = k + 1; next < k + 20 && out.status == 0; ++next)
            out.status = code.call(integrate + next * 4);
        break;
    }
    const std::uint32_t status = out.status;
    out.status = 0;  // set last: it says that everything was found
    if (status == 0 || code.at(status) == 0) return lost("the Motion Plus mode");

    // The progress of measuring the zero point, and ending it. A game that
    // never asks either has neither in its program (Wii Play: Motion,
    // SC8E01, keeps only the start), and then there is nothing to change.
    const std::uint32_t progress[] = {0x808D0000u | offset, scale, 0x2C040000u, 0x7C640214u, 0x4082000Cu, 0xC0220000u,
                                      kReturn, 0x88030000u};
    const std::uint32_t progress_mask[] = {kAll, kAll, kAll, kAll, kAll, kHigh, kAll, kHigh};
    out.progress = code.only(progress, progress_mask);
    if (out.progress != 0) {
        out.progress_done = code.at(out.progress + 20);
        const std::uint32_t measuring = code.at(out.progress + 28) & 0xFFFFu;
        if (measuring >= out.channel_bytes) return lost("the zero point's place in the work block");
        out.measuring_offset = measuring;
        const std::uint32_t end[] = {0x80AD0000u | offset, 0x2C050000u, kReturnIfEqual, scale, 0x38800000u,
                                     0x7C650214u, 0x98830000u | measuring, kReturn};
        const std::uint32_t end_mask[] = {kAll, kAll, kAll, kAll, kAll, kAll, kAll, kAll};
        out.end_measuring = code.only(end, end_mask);
        if (out.end_measuring == 0) return lost("the end of measuring the zero point");
    }
    const std::uint32_t ready[] = {0x80AD0000u | offset, scale, 0x2C050000u, 0x7C650214u, kReturnIfEqual, 0x2C040000u,
                                   0x40820010u, 0x38000001u, 0x98030000u, kReturn, 0x3800FFFFu, 0x98030000u, kReturn};
    const std::uint32_t ready_mask[] = {kAll, kAll, kAll, kAll, kAll, kAll, kAll, kAll, kHigh, kAll, kAll, kHigh, kAll};
    const std::uint32_t ready_at = code.only(ready, ready_mask);
    if (ready_at == 0) return lost("the step after a write to the Remote");
    out.ready_offset = code.at(ready_at + 32) & 0xFFFFu;
    if (out.ready_offset >= out.channel_bytes) return lost("the write's place in the work block");

    // KPAD's own block: its stride from the controller read, then the
    // function that keeps the mode the game asks for.
    for (std::uint32_t k = 0; k < 40 && out.kpad_stride == 0; ++k) {
        const std::uint32_t w = code.at(kpad_read + k * 4);
        if (opcode(w) == 7 && reg_a(w) == 3 && simm(w) >= 256) out.kpad_stride = static_cast<std::uint32_t>(simm(w));
    }
    const std::uint32_t enable[] = {0x1C030000u | out.kpad_stride, 0x3C600000u, 0x38630000u, 0x7C630214u, 0x98830000u,
                                    0x88030000u, 0x2C000000u, kReturnIfEqual, 0x98830000u, kReturn};
    const std::uint32_t enable_mask[] = {kAll, kHigh, kHigh, kAll, kHigh, kHigh, kAll, kAll, kHigh, kAll};
    const std::uint32_t enable_at = out.kpad_stride != 0 ? code.only(enable, enable_mask) : 0;
    if (enable_at == 0 || !pair_address(code.at(enable_at + 4), code.at(enable_at + 8), out.kpad_block))
        return lost("the switch to Motion Plus");
    out.wanted_offset = code.at(enable_at + 16) & 0xFFFFu;
    out.enable = enable_at;
    // Switching off is the same with li r4,0 after the lis.
    const std::uint32_t disable[] = {enable[0], enable[1], 0x38800000u, enable[2], enable[3], enable[4],
                                     enable[5], enable[6], enable[7], enable[8], enable[9]};
    const std::uint32_t disable_mask[] = {kAll, kHigh, kAll, kHigh, kAll, kHigh, kHigh, kAll, kAll, kHigh, kAll};
    out.disable = code.only(disable, disable_mask);
    if (out.disable == 0) return lost("the switch from Motion Plus");

    // The callback's setter: mulli r0,rX,stride / lis / addi / add / stw,
    // as KPAD's other callbacks have; this one's word is the first after
    // the asked mode.
    constexpr std::uint32_t kNear = 16;
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr) continue;
        for (std::size_t off = 0; off + 20 <= r.size; off += 4) {
            const std::uint8_t* p = r.bytes + off;
            const std::uint32_t multiply = be32(p), store = be32(p + 16);
            if ((multiply & 0xFFE0FFFFu) != (0x1C000000u | out.kpad_stride)) continue;
            std::uint32_t block = 0;
            if (!pair_address(be32(p + 4), be32(p + 8), block) || block != out.kpad_block) continue;
            const unsigned base = reg_d(be32(p + 4));
            if (be32(p + 12) != (0x7C000214u | base << 21 | base << 16) || opcode(store) != 36 || reg_a(store) != base)
                continue;
            const std::uint32_t word = store & 0xFFFFu;
            if (word <= out.wanted_offset || word > out.wanted_offset + kNear) continue;
            if (out.callback_offset != 0 && word >= out.callback_offset) continue;
            out.callback_offset = word;
            out.set_callback = r.address + static_cast<std::uint32_t>(off);
            for (unsigned k = 0; k < 5; ++k) out.set_callback_words[k] = be32(p + k * 4);
        }
    }
    if (out.callback_offset == 0) return lost("the game's Motion Plus callback");
    // Both are written in every channel's part of the block.
    if (out.wanted_offset >= out.kpad_stride || (out.callback_offset & 3u) != 0 ||
        out.callback_offset > out.kpad_stride - 4)
        return lost("the Motion Plus words inside the controller's block");
    // Netplay reads and writes at both through the game: the pointer to the
    // work block and the four channels of KPAD's own block must be memory of
    // the game's program.
    constexpr std::uint32_t kProgram = 0x80004000u, kProgramEnd = 0x81800000u, kChannels = 4;
    const auto in_program = [](std::uint32_t address, std::uint32_t bytes) {
        return (address & 3u) == 0 && address >= kProgram && address < kProgramEnd && bytes <= kProgramEnd - address;
    };
    if (!in_program(out.work_pointer, 4) || (out.kpad_stride & 3u) != 0 ||
        !in_program(out.kpad_block, kChannels * out.kpad_stride))
        return lost("the controller library's memory");
    out.status = status;
    return out;
}

void motion_plus_netplay_words(const MotionPlusSites& sites, std::uint32_t asked, std::uint32_t callbacks,
                               MotionPlusWord (&words)[kMotionPlusWords]) {
    constexpr std::uint32_t kStoreMode = 0x98830000;  // stb r4,0(r3)
    constexpr std::uint32_t kNothing = 0x60000000;    // nop
    constexpr std::uint32_t kNotReady = 0x38000000;   // li r0,0
    // lis and addi, whose half is signed.
    const auto high = [](std::uint32_t address) { return (address + 0x8000u) >> 16; };
    const auto low = [](std::uint32_t address) { return address & 0xFFFFu; };
    std::size_t n = 0;
    const auto put = [&words, &n](std::uint32_t address, std::uint32_t value) { words[n++] = {address, value}; };
    // Both switches: the block and its stride become `asked` and 1. What
    // they read next (whether the channel is ready) only skipped the second
    // store, which is gone.
    for (const std::uint32_t at : {sites.enable, sites.disable}) {
        const std::uint32_t later = at == sites.disable ? 4u : 0u;  // its li r4,0 after the lis
        put(at, 0x1C030001);                                       // mulli r0,r3,1
        put(at + 4, 0x3C600000 | high(asked));                     // lis r3
        put(at + 8 + later, 0x38630000 | low(asked));              // addi r3,r3
        put(at + 16 + later, kStoreMode);
        put(at + 20 + later, kNotReady);  // was read from the block
        put(at + 32 + later, kNothing);
    }
    // The callback's: the same instructions with `callbacks` and 4.
    put(sites.set_callback, (sites.set_callback_words[0] & 0xFFFF0000u) | 4u);
    put(sites.set_callback + 4, (sites.set_callback_words[1] & 0xFFFF0000u) | high(callbacks));
    put(sites.set_callback + 8, (sites.set_callback_words[2] & 0xFFFF0000u) | low(callbacks));
    put(sites.set_callback + 16, sites.set_callback_words[4] & 0xFFFF0000u);
    // Measuring the zero point goes at each Remote's own pace, on its own
    // console only: the game hears that it is done, and can't end it early.
    // Without them (the game never measures that way) the three places
    // repeat the first change, so the list keeps its length.
    if (sites.progress != 0) {
        put(sites.progress, sites.progress_done);
        put(sites.progress + 4, kReturn);
        put(sites.end_measuring, kReturn);
    } else {
        while (n < kMotionPlusWords) put(words[0].address, words[0].value);
    }
}

unsigned patch_motion_plus_video_seen(std::uint8_t* bytes, std::size_t size) {
    // li r4,36 (the setting) / stw r0,20(r1) / addi r3,r1,8 / bl / cmpwi
    // r3,0 / bne +12 / li r0,0 (not shown) / stw r0,8(r1) / lwz r0,20(r1) /
    // lwz r3,8(r1): the last becomes li r3,1.
    constexpr std::uint32_t kReader[] = {0x38800024u, 0x90010014u, 0x38610008u, 0x48000001u, 0x2C030000u,
                                         0x4082000Cu, 0x38000000u, 0x90010008u, 0x80010014u, 0x80610008u};
    constexpr std::size_t kWords = sizeof(kReader) / sizeof(kReader[0]);
    constexpr std::size_t kCall = 3;
    unsigned changed = 0;
    if (bytes == nullptr) return 0;
    for (std::size_t at = 0; at + kWords * 4 <= size; at += 4) {
        std::size_t k = 0;
        while (k < kWords && ((be32(bytes + at + k * 4) ^ kReader[k]) & (k == kCall ? 0xFC000003u : kAll)) == 0) ++k;
        if (k < kWords) continue;
        std::uint8_t* last = bytes + at + (kWords - 1) * 4;
        last[0] = 0x38;
        last[1] = 0x60;
        last[2] = 0x00;
        last[3] = 0x01;
        ++changed;
    }
    return changed;
}

}  // namespace riftwii
