// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// RiftWii's GameCube loader, the gamecube plugin's work (docs/PLUGINS.md,
// "Stage (b)"): moved out of the DOL as it was, with what it used to ask
// the menu's C++ for (the settings, the launch's extras, the way back, the
// crash screen) handed in by gcentry.cpp, and libogc and the card reached
// through RiftWii's table (gchost.hpp).
#include "gchost.hpp"
#include "riftwii/plugin_gamecube.h"

#include <sys/stat.h>
#include <ogc/machine/processor.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

#include "gc_rt.h"
#if GC_BBA
#include "gc_bba.h"
#endif
#include "gc_bbanet.h"
#if GC_NETPLAY
#include "gc_netplay.h"
#endif
#include "gc_bt.h"
#include "gc_gcad.h"
#include "gc_card.h"
#include "gc_disc.h"
#if GC_PROGRAMS
#include "gc_programs.h"
#endif
#include "gc_rvz.h"
#if GC_TRIFORCE
#include "gc_tri.h"
#endif
#include "gc_video.h"
#include "gc_volume.h"
#if GC_SAVE_STATES
#include "gc_state.h"
#endif
#include "gcblobs.h"
#include "rtzstd.h"
#include "riftwii/byteorder.hpp"
#include "riftwii/codehook.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/fat32.hpp"
#include "riftwii/meet.hpp"
#include "riftwii/gcaram.hpp"
#include "riftwii/gccard.hpp"
#include "riftwii/gcclock.hpp"
#include "riftwii/gccontrols.hpp"
#include "riftwii/gcdiscs.hpp"
#include "riftwii/gcdsp.hpp"
#include "riftwii/gcexi.hpp"
#include "riftwii/gcfont.hpp"
#include "riftwii/gclayout.hpp"
#include "riftwii/gcload.hpp"
#if GC_NETPLAY
#include "riftwii/gcnetsearch.hpp"
#endif
#if GC_PROGRAMS
#include "riftwii/gcprograms.hpp"
#endif
#include "riftwii/gcreset.hpp"
#if GC_PROGRAMS
#include "riftwii/gctgc.hpp"
#endif
#if GC_TRIFORCE
#include "riftwii/gctriforce.hpp"
#endif
#include "riftwii/gcvideo.hpp"
#include "riftwii/gcoverlay.hpp"
#include "riftwii/gcmempatch.hpp"
#include "riftwii/gxpatches.hpp"
#include "riftwii/videopatch.hpp"
#include "riftwii/hook.hpp"
#include "riftwii/launch.hpp"
#include "riftwii/rvz.hpp"
#include "riftwii/symsearch.hpp"
#include "../../src/patching/codescan.hpp"
#include "zstd.h"

namespace riftwii::wii {

namespace {

constexpr std::uint32_t kMem1Top = 0x81800000;
constexpr std::uint32_t kLoaderStart = 0x80A00000;  // RiftWii's own image (Makefile.wii)
constexpr std::uint32_t kLoaderCeiling = 0x81200000;  // its heap's top (memlimits.hpp)
constexpr std::uint32_t kGameFloor = 0x80003100;
// Where in BI2's copy a switched-to program's OSExecParams go: below the
// arguments (gc_pack_exec_args keeps those in the upper half).
constexpr std::uint32_t kGcExecParamsOffset = 0xF00;
constexpr std::uint32_t kBounceBytes = 0x8000;
constexpr std::uint32_t kBi2Bytes = 0x2000;
static_assert(GC_CARD_IMAGE == kGcCardBase, "The runtime and loader must agree where ARAM ends.");
// The stack gc_on_program_start runs on when a program the game loads
// itself starts (gc_programs.h), in MEM2's data: it drains the I/O and
// writes the card back, as the restart does on its 4 KB.
constexpr std::uint32_t kGcProgramStackBytes = 0x2000;
// Both RVZ readers use the same caller-owned decoder workspace.
constexpr std::uint32_t kGcRvzDecoderBytes = RTZSTD_WORKSPACE_BYTES;
// Disc audio read ahead (the ring of runtime/gc's gc_rt_stream): about 0.6 s,
// four top-ups of GC_STREAM_CHUNK, so several frames without one (the card
// busy with the game's own reads) do not run it dry.
constexpr std::uint32_t kStreamBytes = 4 * GC_STREAM_CHUNK;
// Hollywood's registers through the uncached mirror: AHBPROT, whose all
// ones means the PPC may read the rest, and HW_CLOCKS (riftwii/gcclock.hpp).
constexpr std::uint32_t kAhbprot = 0xCD800064;
constexpr std::uint32_t kHwClocks = 0xC0000000 | kHwClocksAddress;

struct Section {
    std::uint32_t address = 0;
    std::vector<std::uint8_t> bytes;
    std::uint8_t* parked = nullptr;
    std::size_t parked_size = 0;

    const std::uint8_t* data() const { return parked != nullptr ? parked : bytes.data(); }
    std::size_t size() const { return parked != nullptr ? parked_size : bytes.size(); }
};

struct Dol {
    std::vector<Section> text;
    std::vector<Section> data;
    std::uint32_t bss = 0;
    std::uint32_t bss_size = 0;
    std::uint32_t entry = 0;
};

// A GameCube launch does not use the Wii apploader's space between the
// loader's heap ceiling and the resident runtime. Park the patched main
// program there while patching its ELFs, so it does not keep another
// whole program in the heap. Its final destinations stay untouched until
// IOS shuts down, particularly the IOS globals at 0x80003100.
#if GC_PROGRAMS
bool park_main_program(Dol& dol, std::uint32_t ceiling) {
    std::size_t bytes = 0;
    for (const Section& section : dol.text) bytes += section.size();
    for (const Section& section : dol.data) bytes += section.size();
    if (ceiling < kLoaderCeiling || bytes > ceiling - kLoaderCeiling) return false;

    auto* next = reinterpret_cast<std::uint8_t*>(kLoaderCeiling);
    const auto park = [&](Section& section) {
        section.parked = next;
        section.parked_size = section.bytes.size();
        std::memcpy(next, section.bytes.data(), section.bytes.size());
        next += section.bytes.size();
        std::vector<std::uint8_t>().swap(section.bytes);
    };
    for (Section& section : dol.text) park(section);
    for (Section& section : dol.data) park(section);
    logf("GameCube: the main program's %u KiB waits outside the heap while its ELF programs are patched.\n",
         static_cast<unsigned>(bytes / 1024));
    return true;
}
#endif /* GC_PROGRAMS */

bool read_at(const ByteSource& disc, std::uint64_t offset, void* out, std::size_t length) {
    return disc.read(offset, static_cast<std::uint8_t*>(out), length);
}

bool read_dol(const ByteSource& f, std::uint32_t at, Dol& out, std::string& error) {
    std::uint8_t h[0x100];
    if (!read_at(f, at, h, sizeof(h))) {
        error = "cannot read the game's executable";
        return false;
    }
    for (int i = 0; i < 18; ++i) {
        const std::uint32_t offset = be32(h + 4 * i);
        const std::uint32_t address = be32(h + 0x48 + 4 * i);
        const std::uint32_t size = be32(h + 0x90 + 4 * i);
        if (size == 0) continue;
        // Disc header values may wrap when added; bound before allocating or copying.
        if (address < kGameFloor || address > kLoaderStart || size > kLoaderStart - address) {
            error = "the game's executable reaches memory RiftWii is still in (not handled yet)";
            return false;
        }
        Section s;
        s.address = address;
        s.bytes.resize(size);
        if (!read_at(f, std::uint64_t(at) + offset, s.bytes.data(), size)) {
            error = "cannot read the game's executable";
            return false;
        }
        (i < 7 ? out.text : out.data).push_back(std::move(s));
    }
    out.bss = be32(h + 0xD8);
    out.bss_size = be32(h + 0xDC);
    out.entry = be32(h + 0xE0);
    if (out.bss_size != 0 && (out.bss < kGameFloor || out.bss > kLoaderStart ||
                              out.bss_size > kLoaderStart - out.bss)) {
        error = "the game's memory reaches memory RiftWii is still in (not handled yet)";
        return false;
    }
    return !out.text.empty();
}

#if GC_PROGRAMS
std::string hex32(std::uint32_t value) {
    char text[12];
    std::snprintf(text, sizeof(text), "%08x", static_cast<unsigned>(value));
    return text;
}

// A game packed in a TGC image, which the disc's menu started last time
// (exec.txt's gc_tgc, gc_on_tgc_read): the TGC must be a file of the
// disc's own FST, so the offset from the SD card names nothing else, and
// everything its header gives is bounded by that file (gctgc.hpp). Gives
// the TGC's boot.bin, with the program's and FST's places made the outer
// disc's, its BI2, and its FST with the files' offsets on the outer disc.
bool open_gc_tgc(const ByteSource& f, const std::vector<std::uint8_t>& disc_boot, std::uint32_t tgc_offset, GcTgc& tgc,
                 std::vector<std::uint8_t>& boot, std::vector<std::uint8_t>& bi2, std::vector<std::uint8_t>& fst,
                 std::string& error) {
    const std::uint32_t disc_fst_size = be32(&disc_boot[0x428]);
    if (disc_fst_size == 0 || disc_fst_size > kGcTgcFstLimit) {
        error = "the disc's FST size is not one a disc has, so its TGC image cannot be found";
        return false;
    }
    std::vector<std::uint8_t> disc_fst(disc_fst_size);
    if (!read_at(f, be32(&disc_boot[0x424]), disc_fst.data(), disc_fst.size())) {
        error = "cannot read the disc's FST to find its TGC image";
        return false;
    }
    GcFstFile file;
    if (!find_gc_fst_file_at(disc_fst, tgc_offset, file)) {
        error = "no file of the disc starts at the TGC image's offset 0x" + hex32(tgc_offset);
        return false;
    }
    std::uint8_t header[kGcTgcHeaderBytes];
    std::string why;
    if (!read_at(f, tgc_offset, header, sizeof(header)) ||
        !parse_gc_tgc(header, sizeof(header), file.offset, file.size, f.size(), tgc, why)) {
        error = "the TGC image at 0x" + hex32(tgc_offset) + " cannot be started: " + (why.empty() ? "unreadable" : why);
        return false;
    }
    std::uint8_t dol_header[0x100];
    if (!read_at(f, tgc.dol_at(), dol_header, sizeof(dol_header)) ||
        !gc_tgc_dol_fits(dol_header, sizeof(dol_header), tgc.dol_size, why)) {
        error = "the TGC image's program cannot be started: " + (why.empty() ? "unreadable" : why);
        return false;
    }
    fst.assign(tgc.fst_size, 0);
    if (!read_at(f, tgc.boot_at(), boot.data(), boot.size()) || !read_at(f, tgc.bi2_at(), bi2.data(), bi2.size()) ||
        !read_at(f, tgc.fst_at(), fst.data(), fst.size())) {
        error = "cannot read the TGC image's header, BI2 or FST";
        return false;
    }
    if (!gc_tgc_rebase_fst(fst, tgc, why)) {
        error = "the TGC image's FST cannot be used: " + why;
        return false;
    }
    // Where the loader below takes the program and the FST from, as for a
    // disc of its own. The packed boot.bin has the TGC's own numbers there.
    put_be32(&boot[0x420], tgc.dol_at());
    put_be32(&boot[0x424], tgc.fst_at());
    put_be32(&boot[0x428], tgc.fst_size);
    put_be32(&boot[0x42C], tgc.fst_max);
    logf("GameCube: the game packed in the TGC image at disc offset 0x%08x (%u bytes): %.6s, its program at 0x%08x "
         "(%u bytes), its FST at 0x%08x (%u bytes, its files moved by %d bytes onto the disc)\n",
         tgc.disc_offset, tgc.bytes, reinterpret_cast<const char*>(boot.data()), tgc.dol_at(), tgc.dol_size,
         tgc.fst_at(), tgc.fst_size,
         static_cast<int>(std::int64_t(tgc.disc_offset) + tgc.file_area_offset - tgc.file_area_virtual));
    return true;
}

// The TGC images among the disc's files (`fst`, as the game will have it),
// at most GC_TGC_MAX, each with a header that stays within its file: the
// ones a bonus disc's menu can start a game from. One that does not parse
// is left as the disc has it, and the log says why; so are any past the
// first GC_TGC_MAX.
std::vector<GcTgc> find_gc_tgc_starts(const ByteSource& f, const std::vector<std::uint8_t>& fst) {
    std::vector<GcTgc> starts;
    std::vector<GcFstFile> files = find_gc_tgc_files(fst, GC_TGC_MAX + 1);
    if (files.size() > GC_TGC_MAX) {
        logf("GameCube: the disc has more than %u TGC images; the menu's start of a game from one after the first %u "
             "runs as the menu makes it, unpatched\n",
             static_cast<unsigned>(GC_TGC_MAX), static_cast<unsigned>(GC_TGC_MAX));
        files.resize(GC_TGC_MAX);
    }
    for (const GcFstFile& file : files) {
        std::uint8_t header[kGcTgcHeaderBytes];
        GcTgc tgc;
        std::string why = "unreadable";
        if (read_at(f, file.offset, header, sizeof(header)) &&
            parse_gc_tgc(header, sizeof(header), file.offset, file.size, f.size(), tgc, why)) {
            logf("GameCube: a TGC image at disc offset 0x%08x (%u bytes), its program at 0x%08x to 0x%08x\n",
                 tgc.disc_offset, tgc.bytes, tgc.dol_at(), tgc.dol_end());
            starts.push_back(tgc);
        } else {
            logf("GameCube: the file at disc offset 0x%08x is named as a TGC image but is left as it is: %s\n",
                 file.offset, why.c_str());
        }
    }
    return starts;
}
#endif /* GC_PROGRAMS */

// The game's code as words by address, for the search below.
class Code {
public:
    explicit Code(std::vector<Section>& text) : text_(text) {}
    bool has(std::uint32_t a) const { return find(a) != nullptr; }
    std::uint32_t at(std::uint32_t a) const {
        const std::uint8_t* p = find(a);
        return p ? be32(p) : 0;
    }
    void put(std::uint32_t a, std::uint32_t word) {
        std::uint8_t* p = const_cast<std::uint8_t*>(find(a));
        put_be32(p, word);
    }
    template <class F>
    void each(F f) const {
        for (const Section& s : text_)
            for (std::uint32_t i = 0; i + 4 <= s.size(); i += 4) f(s.address + i, be32(s.data() + i));
    }
    GcCodeReader reader() const {
        return [this](std::uint32_t address, std::uint32_t& word) {
            const std::uint8_t* bytes = find(address);
            if (!bytes) return false;
            word = be32(bytes);
            return true;
        };
    }
    std::vector<GcTextRange> text_ranges() const {
        std::vector<GcTextRange> ranges;
        for (const Section& section : text_)
            ranges.push_back({section.address, section.address + static_cast<std::uint32_t>(section.size())});
        return ranges;
    }
    // The same code for the host-tested finders (riftwii/gcvideo.hpp).
    std::vector<CodeRange> ranges() const {
        std::vector<CodeRange> out;
        for (const Section& s : text_) out.push_back(CodeRange{s.address, s.data(), s.size()});
        return out;
    }

private:
    const std::uint8_t* find(std::uint32_t a) const {
        for (const Section& s : text_)
            if (a >= s.address && a + 4 <= s.address + s.size()) return s.data() + (a - s.address);
        return nullptr;
    }
    std::vector<Section>& text_;
};

bool is_lis(std::uint32_t w, std::uint16_t value) { return (w & 0xFC1F0000) == 0x3C000000 && (w & 0xFFFF) == value; }
bool is_oris(std::uint32_t w, std::uint16_t value) { return (w >> 26) == 25 && (w & 0xFFFF) == value; }
std::uint32_t bl_target(std::uint32_t at, std::uint32_t w) {
    if ((w & 0xFC000003) != 0x48000001) return 0;
    std::int32_t d = static_cast<std::int32_t>(w & 0x03FFFFFC);
    if (d & 0x02000000) d -= 0x04000000;
    return at + d;
}

// The "lis rX,H" whose register later gets "ori rX,rX,L" (L < 0x8000), with
// nothing between them that branches or gives rX another value: the
// address of the ori, or 0. Then rX's low half is still zero, so "addi
// rX,rX,L" gives the same value.
std::uint32_t later_ori(const Code& code, std::uint32_t at, unsigned reg) {
    if (reg == 0) return 0;  // "addi r0,r0,L" would read r0 as 0: li r0,L
    for (std::uint32_t a = at + 4; a <= at + 64 && code.has(a); a += 4) {
        const std::uint32_t w = code.at(a);
        const unsigned op = w >> 26, d = (w >> 21) & 31, ra = (w >> 16) & 31;
        if (op == 24 && d == reg && ra == reg) return (w & 0xFFFF) < 0x8000 ? a : 0;
        if (op == 16 || op == 18 || op == 19) return 0;  // a branch: another path may join here
        if (op == 31 || (op >= 20 && op <= 30)) {
            if (ra == reg) return 0;  // logical, rotate and X-form results go to rA
            if (op == 31 && d == reg) return 0;  // and arithmetic X-forms to rD
        } else if (d == reg && op != 36 && op != 37 && op != 38 && op != 39 && op != 44 && op != 45 &&
                   op != 47 && op != 52 && op != 53 && op != 54 && op != 55) {
            return 0;  // a load or an immediate into rX (stores only read rD)
        }
    }
    return 0;
}

// Most GameCube games build a hardware register's address as "lis
// rX,0xCC00" and then use it with an offset (lwz rY,0x6008(rX)) or an
// addi, which the finders below follow. Sonic Riders Tournament Edition
// (GXSRTE), built with another compiler, loads 0xCC00 into each register
// first and ORs the register's offset in later (674 of its 687 such
// places; a few of a retail game's ~170). For such a game, those ori
// become the addi that give the same value, so the finders read its code
// as they read the others'; a retail game's code is left as it is.
// Returns how many were changed.
unsigned ori_to_addi(Code& code) {
    unsigned bases = 0, with_ori = 0;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (!is_lis(w, 0xCC00)) return;
        ++bases;
        if (later_ori(code, a, (w >> 21) & 31)) ++with_ori;
    });
    if (bases < 20 || with_ori * 2 < bases) return 0;
    std::vector<std::uint32_t> changes;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if ((w & 0xFC1F0000) != 0x3C000000) return;  // lis rX,H (addis rX,0,H)
        if (std::uint32_t o = later_ori(code, a, (w >> 21) & 31)) changes.push_back(o);
    });
    for (std::uint32_t o : changes) code.put(o, (code.at(o) & 0x03FFFFFF) | (14u << 26));  // ori rA,rS -> addi rD,rA: same fields
    return static_cast<unsigned>(changes.size());
}

// libogc (gc_rt.h, "libogc"). Its SYS_SetAlarm(handle, timespec, cb, arg)
// starts by refusing the null handle (cmpwi r3,-1) and checking the
// handle's type in its top half (srwi rX,r3,16), where OSSetAlarm takes an
// OSAlarm's address. find_dvd_low's OSSetAlarm (the timeout alarm the
// disc code sets) is this in a libogc game.
bool is_ogc_set_alarm(const Code& code, std::uint32_t fn) {
    if (fn == 0 || code.at(fn) != 0x2C03FFFF) return false;
    for (std::uint32_t a = fn + 4; a <= fn + 16; a += 4)
        if ((code.at(a) & 0xFFE0FFFF) == 0x5460843E) return true;  // rlwinm rX,r3,16,16,31
    return false;
}

// libogc's DVD_Init: IRQ_Request(21, __DVDInterruptHandler, NULL), the DI
// interrupt's handler built into r4 just before, then __UnmaskIrq and
// SYS_CreateAlarm(&the disc's timeout alarm), its address r13-relative
// ("addi r3,r13,X"). Both, or false.
bool find_ogc_di_irq(const Code& code, std::uint32_t& handler, std::uint32_t& create) {
    bool found = false;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (found || w != 0x38600015) return;  // li r3,21
        std::uint32_t r4 = 0;
        bool r4_known = false;
        for (std::uint32_t b = a - 24; b < a + 24; b += 4) {
            const std::uint32_t x = code.at(b);
            const unsigned op = x >> 26, d = (x >> 21) & 31, ra = (x >> 16) & 31;
            if (op == 15 && d == 4 && ra == 0) {
                r4 = (x & 0xFFFF) << 16;
                r4_known = true;
            } else if (op == 14 && d == 4 && ra == 4 && r4_known) {
                r4 += static_cast<std::int16_t>(x & 0xFFFF);
            } else if (op == 24 && d == 4 && ra == 4 && r4_known) {
                r4 |= x & 0xFFFF;
            }
            if (b <= a || !bl_target(b, x)) continue;
            // The call: then SYS_CreateAlarm within the next few words.
            for (std::uint32_t c = b + 4; c < b + 32; c += 4) {
                if ((code.at(c) & 0xFFFF0000) != 0x386D0000) continue;  // addi r3,r13,X
                if (std::uint32_t t = bl_target(c + 4, code.at(c + 4))) {
                    if (r4_known && code.has(r4)) {
                        handler = r4;
                        create = t;
                        found = true;
                    }
                }
                break;
            }
            break;
        }
    });
    return found;
}

// The stores that start a DI command: a word stored at 0xCC00601C (DICR),
// its address followed through lis, addi, addis and ori within each
// function. Run before redirect_di_registers moves the bases.
std::vector<std::uint32_t> find_di_starts(const Code& code) {
    std::vector<std::uint32_t> sites;
    std::uint32_t value[32] = {};
    bool known[32] = {};
    code.each([&](std::uint32_t a, std::uint32_t w) {
        const unsigned op = w >> 26, d = (w >> 21) & 31, ra = (w >> 16) & 31;
        const std::int32_t imm = static_cast<std::int16_t>(w & 0xFFFF);
        if (op == 15) {  // lis, addis
            const bool from = ra != 0 && known[ra];
            value[d] = (ra == 0 ? 0 : value[ra]) + (static_cast<std::uint32_t>(imm) << 16);
            known[d] = ra == 0 || from;
        } else if (op == 14) {  // li, addi
            value[d] = (ra == 0 ? 0 : value[ra]) + imm;
            known[d] = ra == 0 || known[ra];
        } else if (op == 24) {  // ori rA,rS
            value[ra] = value[d] | (w & 0xFFFF);
            known[ra] = known[d];
        } else if ((op == 36 || op == 37) && ra != 0 && known[ra] && value[ra] + imm == 0xCC00601C) {  // stw, stwu
            sites.push_back(a);
        } else if ((op >= 32 && op <= 35) || (op >= 40 && op <= 43) || op == 46 || op == 7 || op == 8 ||
                   op == 12 || op == 13) {
            known[d] = false;  // a load or an arithmetic immediate into rD
        } else if (op >= 20 && op <= 29) {
            known[ra] = false;  // the other logical and rotate forms write rA
        } else if (op == 31) {
            known[d] = known[ra] = false;  // X-forms: one of the two
        }
        if (op == 37) known[ra] = false;  // stwu moved its base
        if (bl_target(a, w)) {  // a call: the volatile registers are the callee's
            known[0] = false;
            for (unsigned r = 3; r <= 12; ++r) known[r] = false;
        }
        if (w == 0x4E800020) std::fill(std::begin(known), std::end(known), false);  // blr
    });
    return sites;
}

// The DVDLow* functions, found by the DI command each one writes (the
// command words are the drive's, documented on wiibrew and in yagcd).
struct DvdLow {
    std::uint32_t read = 0, seek = 0, disk_id = 0, inquiry = 0, stop_motor = 0, request_error = 0;
    std::uint32_t audio_stream = 0, audio_status = 0, audio_config = 0, reset = 0;
    std::uint32_t set_alarm = 0;
    bool triforce = false;  // the arcade SDK's disc layer (find_triforce_dvd_low)
};

// The start of the function holding `at`: the word after the previous blr.
std::uint32_t branch(std::uint32_t from, std::uint32_t to) { return 0x48000000 | ((to - from) & 0x03FFFFFC); }

#if GC_NETPLAY
// A polling pad manager can wait at the start of its thread-side read.
// A retrace callback cannot: find the main loop that checks the same
// pause flag, then call the sampler once per admitted update instead.
std::uint32_t find_net_update(Code& code, std::uint32_t pad, gc_netplay& play) {
    if (!pad) return 0;
    std::uint32_t manager = 0, callback = 0, generator = 0;
    std::uint32_t global_manager = 0;
    code.each([&](std::uint32_t site, std::uint32_t word) {
        if (bl_target(site, word) == pad) {
            // A second JSystem layout reads into a global pad array. Its
            // utility callers also poll while waiting, so gate the game's
            // update wrapper rather than every invocation of the manager.
            if (code.at(site - 24) == 0x9421ffb0 && code.at(site - 20) == 0x7c0802a6 &&
                code.at(site - 16) == 0x90010054 && code.at(site - 12) == 0xbe810020 &&
                code.at(site - 8) >> 16 == 0x3c60 && code.at(site - 4) >> 16 == 0x3863 &&
                code.at(site + 4) >> 16 == 0x906d) global_manager = site - 24;
            if (code.at(site - 28) == 0x7c0802a6 && code.at(site - 16) == 0x9421fea0 &&
                code.at(site - 12) == 0xbe810130 && code.at(site - 4) == 0x387f0000 &&
                code.at(site + 4) == 0x7fe3fb78) manager = site - 28;
            if (code.at(site - 36) == 0x9421ffb0 && code.at(site - 4) == 0x38610008 &&
                code.at(site - 16) >> 16 == 0x800d && code.at(site - 12) == 0x2c000000) callback = site - 36;
        }
        if (word != 0x3c6041c6 || code.at(site + 12) != 0x38033039) return;
        // Two compiler schedules for state = state * 1103515245 + 12345.
        if (code.at(site + 4) == 0x38634e6d && code.at(site + 8) == 0x7c6019d6 &&
            code.at(site - 4) >> 16 == 0x800d && code.at(site + 16) == (code.at(site - 4) | 0x10000000)) {
            generator = site - 4;
            play.random_word[0] = static_cast<std::int16_t>(code.at(site - 4));
        }
    });
    if (global_manager && !manager && !callback) {
        std::uint32_t wrapper = 0;
        code.each([&](std::uint32_t site, std::uint32_t word) {
            if (bl_target(site, word) == global_manager && code.at(site - 12) == 0x9421fff0 &&
                code.at(site - 8) == 0x7c0802a6 && code.at(site - 4) == 0x90010014 &&
                code.at(site + 4) >> 16 == 0x880d && code.at(site + 8) == 0x28000000) wrapper = site - 12;
            if (word == 0x3c6041c6 && code.at(site + 4) == 0x3be34e6d && code.at(site + 8) >> 16 == 0x800d &&
                code.at(site + 12) == 0x7c60f9d6 && code.at(site + 16) == 0x38033039 &&
                code.at(site + 20) == (code.at(site + 8) | 0x10000000))
                play.random_word[0] = static_cast<std::int16_t>(code.at(site + 8));
        });
        return play.random_word[0] ? wrapper : 0;
    }
    if (manager && !callback) {
        // Only this direct manager chains reads on the delivery update.
        // With the wrapper above a worker can request the next chunk one
        // update later on just one console (Double Dash, opening logo).
        play.direct_stream = 1;
        code.each([&](std::uint32_t site, std::uint32_t word) {
            if (word == 0x3c6041c6 && code.at(site + 4) >> 16 == 0x808d &&
                code.at(site + 8) == 0x38034e6d && code.at(site + 12) == 0x7c6401d6 &&
                code.at(site + 16) == 0x38033039 && code.at(site + 20) >> 16 == 0x900d &&
                (code.at(site + 4) & 0xffff) == (code.at(site + 20) & 0xffff))
                play.random_word[0] = static_cast<std::int16_t>(code.at(site + 4));
        });
        return play.random_word[0] ? manager : 0;
    }
    if (!callback) return 0;
    std::uint32_t registration = 0, update = 0;
    code.each([&](std::uint32_t site, std::uint32_t word) {
        if (word >> 16 == 0x3863 && code.at(site - 4) >> 16 == 0x3c60 &&
            (code.at(site - 4) << 16) + static_cast<std::int16_t>(word) == callback &&
            code.at(site - 8) == 0x7c7e1b78 && bl_target(site + 4, code.at(site + 4))) registration = site;
        if (word == code.at(callback + 20) && code.at(site + 4) == 0x2c000000 && code.at(site + 8) == 0x4082ffe4) {
            const auto target = bl_target(site + 12, code.at(site + 12));
            if (code.at(target) == 0x9421fff0 && code.at(target + 12) == code.at(target + 24) &&
                code.at(target + 12) == code.at(target + 36) && code.at(target + 60) == 0x4e800020) update = target;
        }
        if (word >> 16 == 0x806d && code.at(site + 4) == 0x38030001 &&
            code.at(site + 8) == (0x900d0000 | (word & 0xffff)) && code.at(site + 12) == 0x4bfffed8)
            play.logic_word = static_cast<std::int16_t>(word);
        if (generator && word >> 16 == 0x83ed && code.at(site + 4) == 0x281f0000 &&
            bl_target(site + 12, code.at(site + 12)) == generator && code.at(site + 28) == 0x7fff2278 &&
            !play.random_word[1]) play.random_word[1] = static_cast<std::int16_t>(word);
        if (word >> 16 == 0x908d && code.at(site + 20) == (0x800d0000 | (word & 0xffff)) &&
            code.at(site + 24) == 0x3c600019 && code.at(bl_target(site - 4, code.at(site - 4))) == 0x7c6d42e6)
            play.random_word[2] = static_cast<std::int16_t>(word);
    });
    if (!registration || !update) {
        for (auto& word : play.random_word) word = 0;
        play.logic_word = 0;
        return 0;
    }
    code.put(registration, 0x38600000);
    play.callback = callback;
    return update;
}

std::uint32_t find_dvd_queue_push(const Code& code);

// Kinds of disc file whose reads netplay leaves to each console in one game
// (gc_net_media_file, GC_NET_LOCAL_*). Other games keep level data in these
// kinds of file, so they stay shared there.
// - Kirby Air Ride (GKY), .dat: its loader threads take two .dat files in a
//   different order on each console at the same update (EfCommon.dat and
//   MnLoadingAll.dat), which split the shared read history; the bytes still
//   arrive before the game uses them.
// - Soulcalibur II (GRS), .afs: its only two, bgm.afs and movie.afs, hold the
//   music and the movies (the fights' data is in root.olk). The player refills
//   its buffer by how much each console has played on its own clock, so the
//   fifth piece of the opening movie was 370,688 bytes on one console and
//   362,496 on the other, and the shared read history split at update 2,460.
std::uint32_t gc_net_local_files(const std::string& game_id) {
    if (game_id.compare(0, 3, "GKY") == 0) return GC_NET_LOCAL_DAT;
    if (game_id.compare(0, 3, "GRS") == 0) return GC_NET_LOCAL_AFS;
    return 0;
}

// Recognize blocking DVD calls without racing the caller to sleep.
void hook_net_waiters(Code& code, gc_netplay& play, std::uint32_t hook) {
    play.push = find_dvd_queue_push(code);
    if (!play.push) {
        logf("GameCube: Netplay could not find the disc queue, so worker reads use the normal update gate.\n");
        return;
    }
    unsigned callers = 0;
    code.each([&](std::uint32_t site, std::uint32_t word) {
        if (bl_target(site, word) != play.push) return;
        code.put(site, branch(site, hook) | 1);
        ++callers;
    });
    logf("GameCube: Netplay checks for blocking reads at the disc queue %08x (%u callers).\n", play.push, callers);
}

// Hudson's Mario Party engine runs a level's setup on the OS idle thread
// and draws a loading wipe until that thread stores 2 ("finished") in a
// small-data word; the game loop then frees the setup's stack and goes on.
// The idle thread only runs while the game thread sleeps, so each console
// finishes on its own update (Mario Party 6 split on its spinning-book
// screen). The store becomes GC_NET_LOAD_HELD, and the runtime writes the 2
// itself at an update every console agrees on (gc_netplay.h, load_word).
// The idle function's tail, found by shape:
//   mtctr r12; bctrl            call the setup
//   li r0,2; stw r0,d(r13)      finished
//   lis r3; addi r3; crclr 6; bl   OSReport("Init All Finished")
//   lwz r3,thread(r13); bl      OSCancelThread
// and the game loop must compare the same word with 2.
void hook_net_loads(Code& code, gc_netplay& play) {
    std::uint32_t store = 0;
    unsigned matches = 0;
    code.each([&](std::uint32_t address, std::uint32_t word) {
        if (word != 0x7d8903a6 || code.at(address + 4) != 0x4e800421 || code.at(address + 8) != 0x38000002 ||
            code.at(address + 12) >> 16 != 0x900d || code.at(address + 16) >> 16 != 0x3c60 ||
            code.at(address + 20) >> 16 != 0x3863 || code.at(address + 24) != 0x4cc63182 ||
            !bl_target(address + 28, code.at(address + 28)) || code.at(address + 32) >> 16 != 0x806d ||
            !bl_target(address + 36, code.at(address + 36)))
            return;
        store = address + 8;
        ++matches;
    });
    if (matches != 1) return;
    const std::uint32_t offset = code.at(store + 4) & 0xffff;
    // load_word == 0 means "no held load", so displacement 0 cannot be counted.
    if (offset == 0) return;
    bool checked = false;
    code.each([&](std::uint32_t address, std::uint32_t word) {
        // lwz rX,offset(r13) then cmpwi rX,2
        if ((word >> 26) == 32 && ((word >> 16) & 31) == 13 && (word & 0xffff) == offset &&
            (code.at(address + 4) & 0xfc1fffff) == 0x2c000002 &&
            ((code.at(address + 4) >> 16) & 31) == ((word >> 21) & 31))
            checked = true;
    });
    if (!checked) return;
    code.put(store, 0x38000000 | GC_NET_LOAD_HELD);
    play.load_word = static_cast<std::int16_t>(offset);
    logf("GameCube: Netplay finishes background loads together (idle-thread store at %08x).\n", store);
}

bool hook_net_sdk(Code& code, gc_netplay& play, std::uint32_t front, const gc_rt_header& header,
                  std::uint32_t& disable_irq, std::uint32_t& restore_irq,
                  std::uint32_t& text_end, std::vector<std::uint32_t>& sdk_anchors) {
    std::uint32_t clock = 0, status = 0, drive = 0, status_disable = 0;
    code.each([&](std::uint32_t address, std::uint32_t word) {
        text_end = std::max(text_end, address + 4);
        // OSGetTime retries on an upper-word rollover. OSGetTick follows it.
        if (word == 0x7c6d42e6 && code.at(address + 4) == 0x7c8c42e6 &&
            code.at(address + 8) == 0x7cad42e6 && code.at(address + 12) == 0x7c032800 &&
            code.at(address + 16) == 0x4082fff0 && code.at(address + 20) == 0x4e800020 &&
            code.at(address + 24) == 0x7c6c42e6 && code.at(address + 28) == 0x4e800020) clock = address;
        // DVDGetCommandBlockStatus maps state 3 to busy. Its neighbour
        // DVDGetDriveStatus checks the executing command against null.
        if (word == 0x801f000c && code.at(address + 4) == 0x2c000003 &&
            code.at(address + 8) == 0x4082000c && code.at(address + 12) == 0x3be00001 &&
            code.at(address - 8) == 0x7c7f1b78) status = address - 4;
    });
    // An older Dolphin SDK (Melee) inlines that state test inside
    // DVDGetDriveStatus after a second OSDisableInterrupts call, with
    // the same register for the command and the result:
    //   bl OSDisableInterrupts; lwz rD,0xc(rD); cmpwi rD,3; bne +8; li rD,1
    if (!status) {
        unsigned matches = 0;
        code.each([&](std::uint32_t site, std::uint32_t word) {
            const std::uint32_t target = bl_target(site, word);
            if (!target || code.at(target) != 0x7c6000a6 || code.at(target + 4) != 0x5464045e ||
                code.at(target + 8) != 0x7c800124 || code.at(target + 12) != 0x54638ffe) return;
            const std::uint32_t load = code.at(site + 4);
            if ((load >> 26) != 32 || (load & 0xffff) != 12) return;
            const unsigned reg = (load >> 21) & 31;
            if (((load >> 16) & 31) != reg) return;
            if (code.at(site + 8) != (0x2c000003u | (reg << 16)) || code.at(site + 12) != 0x40820008u ||
                code.at(site + 16) != (0x38000001u | (reg << 21))) return;
            ++matches;
            if (matches == 1) {
                status = site;
                status_disable = target;
            }
        });
        if (matches != 1) status = 0;
    }
    if (!clock || !status) return false;
    const auto disable = status_disable ? status_disable : bl_target(status, code.at(status));
    if (code.at(disable) != 0x7c6000a6 || code.at(disable + 4) != 0x5464045e ||
        code.at(disable + 8) != 0x7c800124 || code.at(disable + 12) != 0x54638ffe) return false;
    disable_irq = disable;
    for (auto site = status + 4; site < status + 256; site += 4) {
        if (bl_target(site, code.at(site)) != disable || code.at(site + 4) >> 16 != 0x800d ||
            code.at(site + 48) >> 16 != 0x83ed || code.at(site + 52) != 0x281f0000) continue;
        drive = site;
        play.executing_offset = static_cast<std::int16_t>(code.at(site + 48));
        break;
    }
    if (!drive) {
        // In that older layout the executing-command check follows the
        // first OSDisableInterrupts call in the same function, before
        // the inline state test, so look anywhere for the one site.
        unsigned matches = 0;
        code.each([&](std::uint32_t site, std::uint32_t word) {
            if (bl_target(site, word) != disable || code.at(site + 4) >> 16 != 0x800d ||
                code.at(site + 48) >> 16 != 0x83ed || code.at(site + 52) != 0x281f0000) return;
            ++matches;
            if (matches == 1) {
                drive = site;
                play.executing_offset = static_cast<std::int16_t>(code.at(site + 48));
            }
        });
        if (matches != 1) drive = 0;
    }
    if (!drive) return false;
    // VIWaitForRetrace sleeps until the counter changes. Find the same
    // OSSleepThread call in DVDReadPrio's cancelled/read-again loop.
    std::uint32_t retrace_candidate = 0, sleep_candidate = 0;
    code.each([&](std::uint32_t address, std::uint32_t word) {
        if (word != 0x7c7f1b78 || code.at(address - 4) >> 16 != 0x83cd ||
            code.at(address + 4) >> 16 != 0x386d || code.at(address + 16) != 0x7c1e0040 ||
            code.at(address + 20) != 0x4182fff0 || code.at(address - 28) != 0x7c0802a6 ||
            bl_target(address - 8, code.at(address - 8)) != disable) return;
        const auto sleep = bl_target(address + 8, code.at(address + 8));
        if (!sleep) return;
        retrace_candidate = address - 28;
        sleep_candidate = sleep;
        // SDK libraries can be linked in either order. Search executable
        // sections, not the interval from the clock to the drive code.
        code.each([&](std::uint32_t site, std::uint32_t instruction) {
            if (instruction != 0x3be0fffd || code.at(site + 4) != 0x48000010 ||
                code.at(site + 8) >> 16 != 0x386d || bl_target(site + 12, code.at(site + 12)) != sleep) return;
            play.retrace = address - 28;
            play.dvd_queue = static_cast<std::int16_t>(code.at(site + 8));
        });
    });
    if (retrace_candidate) {
        restore_irq = find_gc_os_restore_interrupts(code.ranges(), retrace_candidate);
        if (!play.dvd_queue && sleep_candidate && restore_irq) {
            play.dvd_queue = find_gc_dvd_queue_fallback(code.ranges(), sleep_candidate, restore_irq);
            if (play.dvd_queue) play.retrace = retrace_candidate;
        }
    }
    if (!play.retrace || !play.dvd_queue) return false;
    hook_net_waiters(code, play, front + header.hook_net_push);
    hook_net_loads(code, play);
    code.put(status, branch(status, front + header.hook_net_poll) | 1);
    code.put(drive, branch(drive, front + header.hook_net_poll) | 1);
    code.put(clock, branch(clock, front + header.hook_net_clock));
    code.put(clock + 24, branch(clock + 24, front + header.hook_net_tick));
    sdk_anchors.push_back(clock);
    sdk_anchors.push_back(status);
    sdk_anchors.push_back(drive);
    sdk_anchors.push_back(disable_irq);
    if (restore_irq) sdk_anchors.push_back(restore_irq);
    sdk_anchors.push_back(play.retrace);
    logf("GameCube: Shared clock at %08x, disc status checks at %08x and %08x.\n", clock, status, drive);
    return true;
}
#endif /* GC_NETPLAY */

std::uint32_t function_start(const Code& code, std::uint32_t at) {
    for (std::uint32_t a = at - 4; code.has(a) && at - a < 0x400; a -= 4)
        if (code.at(a) == 0x4E800020) return a + 4;
    return 0;
}

// OSSetAlarm, when `called` is the DVD library's timeout helper in front
// of it: a short function whose last call gets a fixed handler in r7
// ("lis rX" then "addi r7,rX,..."), the helper's own; else `called`. A
// build that keeps the helper as a function of its own (EA's 007
// Everything or Nothing, boot.elf, an SDK build with its asserts on) calls
// it from Seek in place of OSSetAlarm, and taken for OSSetAlarm it set the
// helper's alarm with the blob's arguments: the assert on the ticks failed
// and OSPanic stopped the game before its first picture. OSSetAlarm itself
// passes its own handler on in a register, never a constant.
std::uint32_t through_timeout_helper(const Code& code, std::uint32_t called) {
    std::uint32_t last_target = 0;
    bool last_gets_constant = false;  // the last call's r7 is a constant
    bool handler_constant = false;    // r7 is a constant since the last call
    std::uint32_t lis_register = 32;  // none
    std::uint32_t a = called;
    for (; code.has(a) && a - called < 0x80; a += 4) {
        const std::uint32_t w = code.at(a);
        if (w == 0x4E800020) break;
        const unsigned op = w >> 26, d = (w >> 21) & 31, ra = (w >> 16) & 31;
        // Only a helper with one path: a branch (other than its calls and
        // the blr) could take another call than the last for OSSetAlarm.
        // Everything or Nothing's helper is straight: two calls and blr.
        const unsigned xl = (w >> 1) & 0x3FF;
        const bool branch = op == 16 || (op == 18 && (w & 1) == 0) || (op == 19 && (xl == 16 || xl == 528));
        if (branch) return called;
        if (const std::uint32_t target = bl_target(a, w)) {
            last_target = target;
            last_gets_constant = handler_constant;
            handler_constant = false;
            lis_register = 32;
        } else if (op == 15 && ra == 0) {
            lis_register = d;
            if (d == 7) handler_constant = false;
        } else if (op == 14 && d == 7 && ra == lis_register) {
            handler_constant = true;
        } else {
            // Anything else written to r7 or to the lis register leaves no
            // constant there.
            if (codescan::writes_register(w, 7)) handler_constant = false;
            if (lis_register != 32 && codescan::writes_register(w, lis_register)) lis_register = 32;
        }
    }
    const bool short_function = code.has(a) && code.at(a) == 0x4E800020;
    if (short_function && last_target != 0 && last_gets_constant) return last_target;
    return called;
}

// Whether the function at `function` (`after`, as patched), or one it
// calls or jumps to up to `depth` steps deeper, has a word that differs
// from `before`, the program as the disc has it. A function is read to a
// blr that no branch inside it jumps past. A jump (b) out of it is
// followed like a call; anything the scan cannot follow counts as changed,
// as nothing proves it is not: a function past 0x1000 bytes or out of the
// program, a step deeper than `depth`, a conditional branch out of the
// function, an absolute branch, or a branch through CTR.
bool reaches_patched_code(const Code& before, const Code& after, std::uint32_t function, unsigned depth) {
    constexpr std::uint32_t kReach = 0x1000;
    std::uint32_t furthest = function;  // the furthest place a branch inside jumps to
    for (std::uint32_t a = function; a - function < kReach; a += 4) {
        if (!after.has(a)) return true;
        const std::uint32_t w = after.at(a);
        if (w != before.at(a)) return true;
        const unsigned op = w >> 26;
        const bool absolute = (w & 2) != 0;
        if (op == 19 && ((w >> 1) & 0x3FF) == 528) return true;  // bctr, bctrl
        if (op == 18 || op == 16) {
            if (absolute) return true;
            std::int32_t offset = op == 18 ? static_cast<std::int32_t>(w & 0x03FFFFFC) : static_cast<std::int32_t>(w & 0xFFFC);
            if (op == 18 && (offset & 0x02000000)) offset -= 0x04000000;
            if (op == 16 && (offset & 0x8000)) offset -= 0x10000;
            const std::uint32_t target = a + static_cast<std::uint32_t>(offset);
            const bool links = (w & 1) != 0;
            const bool inside = target - function < kReach && !links;
            if (inside) {
                if (target > furthest) furthest = target;
            } else if (op == 16) {
                return true;
            } else if (depth == 0 || reaches_patched_code(before, after, target, depth - 1)) {
                return true;
            }
        }
        if (w == 0x4E800020 && a >= furthest) return false;
    }
    return true;
}

// Whether one of the sixteen instructions after `at` is "addi rD,`reg`,`value`"
// or "ori rA,`reg`,`value`", before anything else loads `reg`. Most SDK
// builds add right after the lis; Sonic Riders Tournament Edition (GXSRTE)
// loads every register's 0xCC00 first and ORs the 0x40 in 9 to 13
// instructions later.
bool adds_to_register(const Code& code, std::uint32_t at, unsigned reg, std::uint16_t value) {
    for (std::uint32_t a = at + 4; a <= at + 64 && code.has(a); a += 4) {
        const std::uint32_t w = code.at(a);
        const unsigned op = w >> 26, d = (w >> 21) & 31, ra = (w >> 16) & 31;
        if (op == 14 && ra == reg && (w & 0xFFFF) == value) return true;
        if (op == 24 && d == reg && (w & 0xFFFF) == value) return true;  // ori: the source is in the D field
        const bool loads = (op >= 32 && op <= 35) || (op >= 40 && op <= 43) || op == 46;
        const bool immediate = op == 7 || (op >= 12 && op <= 15);  // mulli, addic, addi, addis
        const bool logical = op >= 24 && op <= 29;                  // ori, oris, xori, xoris, andi., andis.
        if (d == reg && (loads || immediate)) return false;  // reg gets another value
        if (ra == reg && logical) return false;
    }
    return false;
}

// DVDLowReset: near the others, toggles the DI reset bit in PI's reset
// register (0xCC003024) with "ori 1" then "ori 5".
void find_dvd_reset(const Code& code, std::uint32_t lo, std::uint32_t hi, DvdLow& out) {
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (a < lo || a > hi || out.reset != 0) return;
        if ((w >> 26) == 24 && (w & 0xFFFF) == 5 && (code.at(a + 4) & 0xFC00FFFF) == 0x90000000) {
            for (std::uint32_t b = a; b > a - 0x80; b -= 4)
                if ((code.at(b) >> 26) == 24 && (code.at(b) & 0xFFFF) == 1) {
                    out.reset = function_start(code, b);
                    break;
                }
        }
    });
}

// The arcade (Triforce) SDK's disc layer, as Mario Kart Arcade GP 2 has
// it: every command goes through one helper that scrambles the three
// command words before it writes them to the DI (each XORed with a key
// that changes at every call; the media board unscrambles them), called
// as helper(command, offset / 4, length) with the command a small number
// in r3: 0xA8 a read, 0xAA a write to the board's memory. DVDLowRead is a
// small wrapper round the function that sends the 0xA8, and DVDLowSeek,
// DVDLowReadDiskID, DVDLowInquiry, DVDLowStopMotor, DVDLowRequestError and
// the audio commands are stubs that return FALSE (the board answers for
// the drive), so only the read, OSSetAlarm (the read's timeout) and
// DVDLowReset are found. The helper is the function both a "li r3,0xA8"
// and a "li r3,0xAA" are passed to (within 8 instructions of the call).
// Behaviour read from naari3's Mario Kart Arcade GP2 decompilation (CC0),
// src/triforce/dvdlow.c.
#if GC_TRIFORCE
bool find_triforce_dvd_low(const Code& code, const std::map<std::uint32_t, std::vector<std::uint32_t>>& calls,
                           DvdLow& out) {
    const auto command_before = [&](std::uint32_t site, std::uint32_t command) {
        const std::uint32_t li_r3 = 0x38600000 | command;
        for (std::uint32_t a = site - 4; a + 32 >= site && code.has(a); a -= 4)
            if (code.at(a) == li_r3) return true;
        return false;
    };
    std::uint32_t read_low = 0;
    for (const auto& callee : calls) {
        std::uint32_t read_site = 0;
        bool writes = false;
        for (std::uint32_t site : callee.second) {
            if (read_site == 0 && command_before(site, 0xA8)) read_site = site;
            if (command_before(site, 0xAA)) writes = true;
        }
        if (read_site != 0 && writes) {
            read_low = function_start(code, read_site);
            break;
        }
    }
    if (read_low == 0) return false;
    // DVDLowRead: the wrapper the rest of the game calls, else the function itself.
    out.read = read_low;
    const auto found = calls.find(read_low);
    if (found != calls.end()) {
        for (std::uint32_t site : found->second) {
            const std::uint32_t f = function_start(code, site);
            if (f != 0 && f > read_low && f - read_low < 0x200 && calls.count(f)) {
                out.read = f;
                break;
            }
        }
    }
    // OSSetAlarm: the read's last call sets its timeout alarm.
    for (std::uint32_t a = read_low; code.has(a) && code.at(a) != 0x4E800020; a += 4)
        if (std::uint32_t t = bl_target(a, code.at(a))) out.set_alarm = t;
    if (out.set_alarm != 0) out.set_alarm = through_timeout_helper(code, out.set_alarm);
    const std::uint32_t lo = read_low - 0x1000, hi = read_low + 0x1000;
    find_dvd_reset(code, lo, hi, out);
    return out.set_alarm != 0;
}
#endif /* GC_TRIFORCE */

bool find_dvd_low(const Code& code, DvdLow& out, std::string& error) {
    std::uint32_t just_read = 0;
    std::map<std::uint32_t, std::vector<std::uint32_t>> calls;  // target -> call sites
    // Each command's candidates; the same words turn up elsewhere in a
    // game, so only those beside the read, seek and disc ID are taken.
    std::map<std::uint32_t*, std::vector<std::uint32_t>> found;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (std::uint32_t t = bl_target(a, w)) calls[t].push_back(a);
        auto take = [&](std::uint32_t& slot) {
            const std::uint32_t f = function_start(code, a);
            if (f != 0) found[&slot].push_back(f);
        };
        if (is_lis(w, 0xA800)) {
            // ReadDiskID adds 0x40 to the read command, within a few
            // instructions: Luigi's Mansion (USA), an early SDK, stores the
            // link register in between (lis r5; stw r0,4(r1); addi r0,r5,0x40).
            if (adds_to_register(code, a, (w >> 21) & 31, 0x40)) take(out.disk_id);
            else take(just_read);
        } else if (is_lis(w, 0xAB00)) take(out.seek);
        else if (is_lis(w, 0x1200)) take(out.inquiry);
        else if (is_lis(w, 0xE300)) take(out.stop_motor);
        else if (is_lis(w, 0xE000)) take(out.request_error);
        else if (is_oris(w, 0xE100)) take(out.audio_stream);
        else if (is_oris(w, 0xE200)) take(out.audio_status);
        else if (is_oris(w, 0xE400)) take(out.audio_config);
    });
    // The read, seek and disc ID functions sit together: the read that has
    // a seek within 4 KB.
    for (std::uint32_t r : found[&just_read])
        for (std::uint32_t k : found[&out.seek])
            for (std::uint32_t d : found[&out.disk_id])
                if (just_read == 0 && std::max({r, k, d}) - std::min({r, k, d}) < 0x1000) {
                    just_read = r;
                    out.seek = k;
                    out.disk_id = d;
                }
    if (just_read == 0) {
        out = DvdLow{};
#if GC_TRIFORCE
        if (find_triforce_dvd_low(code, calls, out)) {
            out.triforce = true;
            return true;
        }
#endif
        error = "the game's disc functions were not found";
        return false;
    }
    // DVDLowRead may be a wrapper round the function that writes the
    // command (older SDKs seek first on some drives): of the two, the one
    // the rest of the game calls.
    const std::uint32_t lo = std::min({just_read, out.seek, out.disk_id}) - 0x1000;
    const std::uint32_t hi = std::max({just_read, out.seek, out.disk_id}) + 0x1000;
    for (std::uint32_t* slot : {&out.inquiry, &out.stop_motor, &out.request_error, &out.audio_stream,
                                &out.audio_status, &out.audio_config})
        for (std::uint32_t f : found[slot])
            if (*slot == 0 && f >= lo && f <= hi) *slot = f;
    auto outside = [&](std::uint32_t target) {
        std::size_t n = 0;
        for (std::uint32_t site : calls[target])
            if (site < lo || site > hi) ++n;
        return n;
    };
    out.read = just_read;
    std::size_t best = outside(just_read);
    for (std::uint32_t site : calls[just_read]) {
        const std::uint32_t f = function_start(code, site);
        if (f != 0 && f >= lo && f <= hi && outside(f) > best) {
            best = outside(f);
            out.read = f;
        }
    }
    // OSSetAlarm: Seek's last call (its timeout alarm), or the call its
    // timeout helper makes.
    for (std::uint32_t a = out.seek; code.has(a) && code.at(a) != 0x4E800020; a += 4)
        if (std::uint32_t t = bl_target(a, code.at(a))) out.set_alarm = t;
    if (out.set_alarm != 0) out.set_alarm = through_timeout_helper(code, out.set_alarm);
    find_dvd_reset(code, lo, hi, out);
    if (out.set_alarm == 0) {
        error = "the game's OSSetAlarm was not found";
        return false;
    }
    return true;
}

// __OSUnhandledException(exception, context, dsisr, dar), the GameCube
// OS's last stop for a crash: the function that prints "Unhandled
// Exception %d". The SDK loads the address of its block of strings once
// (lis/addi) and adds each string's offset, so a function whose base is
// at most 0x200 bytes before the string and that adds the difference.
std::uint32_t find_unhandled_exception(const Code& code, const Dol& dol) {
    static const char kText[] = "Unhandled Exception %d";
    std::uint32_t text = 0;
    for (const Section& s : dol.data) {
        const auto at = std::search(s.bytes.begin(), s.bytes.end(), kText, kText + sizeof(kText));
        if (at != s.bytes.end()) {
            text = s.address + static_cast<std::uint32_t>(at - s.bytes.begin());
            break;
        }
    }
    if (text == 0) return 0;
    return find_gc_unhandled_exception(code.reader(), code.text_ranges(), text);
}

// ARAM DMA moves nothing in Wii mode (the blob's gc_aram_copy does the
// game's transfers instead), so __ARChecksize (the function that writes
// 0xDEADBEEF test patterns into ARAM to look for an expansion) would read
// back nonsense. It is sent from where it records "no expansion" (`li r0,0`, then `stw
// r0,x(r13)`) to its last block, which writes the ARAM mode register and
// the size: the 16 MB every console has, none of the test DMAs.
std::uint32_t find_aram_check(const Code& code) {
    std::uint32_t check = 0;
    // __ARChecksize, found by 0xDEADBEEF itself: `lis rX,0xDEAE`, then `addi rY,rX,0xBEEF` within
    // sixteen words. The OS's thread code builds 0xDEADBABE the same way, and
    // matching only the `lis` picked that function in Super Mario Eclipse,
    // so the real check ran (in Dolphin its test DMAs reach main memory).
    // Kirby Air Ride's compiler put twelve other instructions between the
    // two (the `addi` 0x34 bytes on), so with a window of four words its
    // ARAM addresses were never raised and its sound played from MEM1.
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (check != 0 || (w & 0xFC1FFFFF) != 0x3C00DEAE) return;  // lis rX,0xDEAE
        const std::uint32_t high = (w >> 21) & 31;
        for (std::uint32_t b = a + 4; b <= a + 64 && code.has(b); b += 4) {
            const std::uint32_t x = code.at(b);
            if (x == 0x4E800020) break;  // blr: the function ended without it
            if ((x >> 26) == 14 && ((x >> 16) & 31) == high && (x & 0xFFFF) == 0xBEEF) {  // addi rY,rX,0xBEEF
                check = function_start(code, a);
                return;
            }
        }
    });
    return check;
}

// The 2001 SDK's __ARChecksize (Luigi's Mansion USA) records no "no
// expansion" in r13's data: it keeps the mode bits and the size in two
// registers to the end, and its first test already looks for 32 MB of
// ARAM, writing past 16 MB (in Dolphin that is MEM2 at 0x91000000, the
// memory card's image, whose header it overwrote). So right after the mode
// register's address is set (`sthu rX,0x12(rM)`), the registers get the
// function's own 16 MB answer (`li rMode,N` then `lis rSize,0x100`) and it
// goes to its last block. `to` is that block, `end` the function's blr.
bool skip_aram_size_check_2001(Code& code, std::uint32_t check, std::uint32_t to, std::uint32_t end) {
    // The last block's registers: `or rA,rA,rMode` after the clrrwi, and
    // the size stored to 0x800000D0 (`stw rSize,0xD0(rX)`).
    unsigned mode_reg = 32, size_reg = 32;
    const std::uint32_t or_word = code.at(to + 8);
    if ((or_word >> 26) == 31 && ((or_word >> 1) & 0x3FF) == 444) mode_reg = (or_word >> 11) & 31;  // or rA,rS,rB
    for (std::uint32_t a = to; a < end; a += 4) {
        const std::uint32_t w = code.at(a);
        if ((w >> 26) == 36 && (w & 0xFFFF) == 0xD0) size_reg = (w >> 21) & 31;  // stw rS,0xD0(rX)
    }
    if (mode_reg == 32 || size_reg == 32) return false;
    // The 16 MB answer: `li rMode,N` right before `lis rSize,0x100`.
    std::uint32_t mode = 0x10000;
    for (std::uint32_t a = check + 4; a < to && mode == 0x10000; a += 4)
        if (code.at(a) == ((15u << 26) | (size_reg << 21) | 0x100u)) {
            const std::uint32_t prev = code.at(a - 4);
            if ((prev & 0xFFFF0000u) == ((14u << 26) | (mode_reg << 21))) mode = prev & 0xFFFF;
        }
    // Where the mode register's address is set.
    std::uint32_t after = 0;
    for (std::uint32_t a = check; a < to && after == 0; a += 4) {
        const std::uint32_t w = code.at(a);
        if ((w >> 26) == 45 && (w & 0xFFFF) == 0x12) after = a + 4;  // sthu rX,0x12(rM)
    }
    if (mode == 0x10000 || after == 0 || after + 8 >= to) return false;
    code.put(after, (14u << 26) | (mode_reg << 21) | mode);       // li rMode,N
    code.put(after + 4, (15u << 26) | (size_reg << 21) | 0x100u);  // lis rSize,0x100 (16 MB)
    code.put(after + 8, 0x48000000 | ((to - (after + 8)) & 0x03FFFFFC));  // b to
    return true;
}

bool skip_aram_size_check(Code& code) {
    const std::uint32_t check = find_aram_check(code);
    if (check == 0) return false;
    std::uint32_t from = 0, to = 0, end = 0;
    for (std::uint32_t a = check; code.has(a) && a < check + 0x1000; a += 4)
        if (code.at(a) == 0x4E800020) {
            end = a;
            break;
        }
    if (end == 0) return false;
    for (std::uint32_t a = check + 4; a < end && from == 0; a += 4) {
        const std::uint32_t w = code.at(a);
        const std::uint32_t prev = code.at(a - 4);
        // stw rX,d(r13) right after li rX,0
        if ((w >> 26) == 36 && ((w >> 16) & 31) == 13 && prev == ((14u << 26) | (w & 0x03E00000)))
            from = a + 4;
    }
    // The last block: `lhz rA,0(rM)` then `clrrwi rA,rA,6` (the mode register).
    for (std::uint32_t a = end; a > check && to == 0; a -= 4) {
        const std::uint32_t w = code.at(a);
        const std::uint32_t reg = (w >> 21) & 31;
        if (w == ((21u << 26) | (reg << 21) | (reg << 16) | (25u << 1)) && (code.at(a - 4) >> 26) == 40) to = a - 4;
    }
    if (to != 0 && from == 0) return skip_aram_size_check_2001(code, check, to, end);
    if (from == 0 || to == 0 || to <= from) return false;
    code.put(from, 0x48000000 | ((to - from) & 0x03FFFFFC));  // b to
    return true;
}

// The game's ARAM addresses with bit 28 set (0x10004000 up instead of
// 0x4000 up), so its sound program's reads of ARAM samples go to MEM2,
// where the blob keeps ARAM (gc_aram_copy masks the bit off). On a Wii
// in Wii mode the DSP's reads with bit 28 go to MEM2 and those without
// it to MEM1; Dolphin's DSP does the same. This leaves the game's sound
// program as it is, which Dolphin's fast HLE audio needs: it recognises
// a program by its checksum and stopped on the patched ones.
// ARInit (the function that calls __ARChecksize) starts the allocator at
// `li rX,0x4000`, and returns that base again when called twice; each
// such `li` becomes a branch to a stub of `lis rX,0x1000`, `ori
// rX,rX,0x4000` and a branch back. ARGetBaseAddress (`li r3,0x4000`,
// `blr`, beside ARInit) is changed the same way. Returns how many.
constexpr std::uint32_t kStubBytes = 0x40;  // five stubs of three words
unsigned raise_aram_base(Code& code, std::uint32_t check, std::uint32_t stubs, std::vector<std::uint32_t>& words) {
    if (check == 0) return 0;
    std::uint32_t init = 0;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (init == 0 && bl_target(a, w) == check) init = function_start(code, a);
    });
    if (init == 0) return 0;
    std::vector<std::uint32_t> sites;
    auto is_li_4000 = [](std::uint32_t w) { return (w & 0xFC1FFFFF) == 0x38004000; };  // li rX,0x4000
    for (std::uint32_t a = init; code.has(a) && a < init + 0x400; a += 4) {
        const std::uint32_t w = code.at(a);
        if (w == 0x4E800020) break;
        if (is_li_4000(w)) sites.push_back(a);
    }
    if (sites.empty()) return 0;
    for (std::uint32_t a = init - 0x800; a < init + 0x800; a += 4)
        if (code.has(a) && code.has(a + 4) && code.has(a - 4) && code.at(a) == 0x38604000 &&
            code.at(a + 4) == 0x4E800020 && code.at(a - 4) == 0x4E800020)
            sites.push_back(a);
    words.clear();
    for (std::uint32_t a : sites) {
        if (words.size() + 3 > kStubBytes / 4) break;
        const std::uint32_t reg = (code.at(a) >> 21) & 31;
        const std::uint32_t stub = stubs + 4 * static_cast<std::uint32_t>(words.size());
        words.push_back(0x3C001000 | (reg << 21));                // lis rX,0x1000
        words.push_back(0x60004000 | (reg << 21) | (reg << 16));  // ori rX,rX,0x4000
        words.push_back(branch(stub + 8, a + 4));
        code.put(a, branch(a, stub));
    }
    return static_cast<unsigned>(words.size() / 3);
}

// With the ARAM addresses raised (raise_aram_base), a sound engine that
// keeps its own heap in ARAM from what ARAlloc gives it up to ARGetSize(),
// at most 16 MB, would end its heap below where it starts: HAL's engine
// in Kirby Air Ride does `bl ARGetSize`, `lis rX,0x100`, `cmplw r3,rX`
// and keeps the smaller, found no room for its sounds and waited for good
// after its save screen (Melee, by the same studio, does not clamp). Such
// a limit is raised with the addresses: the `lis` gives 0x11000000 and
// the comparison's operands swap, so the raised limit is always taken
// (ARAM is 16 MB on every GameCube). ARGetSize is `lwz r3,d(r13)`, `blr`.
// MusyX clamps its pool's top to ARGetSize() in another shape (Doshin the
// Giant PAL could allocate no sound stream, and restarted itself through
// its error screen 0.2 s in, again and again; riftwii/gcaram.hpp): both of
// that clamp's calls answer the raised end instead. EA's ARAM allocator
// keeps its top 16 KB below ARGetSize() and stopped in OSPanic, "ARAM
// Full", at its first allocation (007: NightFire): that call answers the
// raised end too. A sound engine that sizes its pool as a fixed end less
// ARGetBaseAddress() (NightFire's driving.elf) has that end raised with
// the base: `ends_after_base`, found before the base was raised. Returns
// how many limits were raised.
unsigned raise_aram_limits(Code& code, const std::vector<std::uint32_t>& ends_after_base) {
    unsigned raised = 0;
    // A pool's fixed end less ARAM's base (riftwii/gcaram.hpp): the end
    // goes up with the base, by 0x10000000.
    for (std::uint32_t lis : ends_after_base) {
        code.put(lis, code.at(lis) | 0x1000);
        ++raised;
    }
    for (const GcAramClamp& clamp : find_gc_aram_size_clamps(code.ranges())) {
        code.put(clamp.first_call, kGcAramRaisedEndWord);
        code.put(clamp.second_call, kGcAramRaisedEndWord);
        ++raised;
    }
    for (std::uint32_t call : find_gc_aram_tops_below_size(code.ranges())) {
        code.put(call, kGcAramRaisedEndWord);
        ++raised;
    }
    code.each([&](std::uint32_t a, std::uint32_t w) {
        const std::uint32_t target = bl_target(a, w);
        if (target == 0 || !code.has(target + 4)) return;
        const bool returns_r13_word = (code.at(target) & 0xFFFF0000) == 0x806D0000 && code.at(target + 4) == 0x4E800020;
        if (!returns_r13_word || !code.has(a + 8)) return;
        const std::uint32_t lis = code.at(a + 4);
        if (!is_lis(lis, 0x0100)) return;
        const std::uint32_t reg = (lis >> 21) & 31;
        const std::uint32_t cmplw_r3 = 0x7C030040 | (reg << 11);  // cmplw r3,rX
        if (code.at(a + 8) != cmplw_r3) return;
        code.put(a + 4, (lis & 0xFFFF0000) | 0x1100);              // lis rX,0x1100
        code.put(a + 8, 0x7C000040 | (reg << 16) | (3 << 11));   // cmplw rX,r3
        ++raised;
    });
    return raised;
}

// __AI_SRC_INIT times the audio interface by switching its disc-stream
// playback on and waiting for the stream's sample counter (0xCC006C08)
// to move: `lwz r0,0(rC)`, `cmplw r3,r0`, `beq` back, twice, with
// interrupts off. On a GameCube the drive's streaming ticks it; on a Wii
// in Wii mode nothing does, and Super Mario Eclipse hung there for good
// (Dolphin ticks it anyway). The waits become nops: the calibration sees
// no time pass and keeps its first, normal answer.
unsigned skip_ai_stream_waits(Code& code) {
    unsigned patched = 0;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if ((w & 0xFFE0FFFF) != 0x80000000) return;  // lwz r0,0(rC)
        if (code.at(a + 4) != 0x7C030040 || code.at(a + 8) != 0x4182FFF8) return;  // cmplw r3,r0; beq- -8
        // Only in a function that drives the AI's control register (0x6C00).
        const std::uint32_t f = function_start(code, a);
        bool ai = false;
        for (std::uint32_t b = f; f != 0 && b < a; b += 4)
            if ((code.at(b) & 0xFFFF) == 0x6C00 && (code.at(b) >> 26) == 32) ai = true;  // lwz rX,0x6C00(rY)
        if (!ai) return;
        code.put(a + 8, 0x60000000);  // nop
        ++patched;
    });
    return patched;
}

// The function that stores to each of `addresses` (DSP registers, built
// from "lis rX,0xCC00" and adds, which a walk through each function
// follows):
// - AIInitDMA: the AI DMA start (0xCC005030, 0xCC005032) and length (0xCC005036);
// - ARStartDMA: the ARAM DMA's main memory address (0xCC005020/22), ARAM
//   address (0xCC005024/26) and length with direction (0xCC005028/2A).
std::uint32_t find_dsp_stores(const Code& code, const std::vector<std::uint32_t>& addresses) {
    std::uint32_t found = 0;
    std::uint32_t fn = 0;
    std::uint32_t value[32] = {};
    bool known[32] = {};
    std::uint32_t seen = 0;
    const std::uint32_t all = (1u << addresses.size()) - 1;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (found) return;
        if (fn == 0) {
            fn = a;
            std::fill(std::begin(known), std::end(known), false);
            seen = 0;
        }
        const unsigned op = w >> 26, d = (w >> 21) & 31, ra = (w >> 16) & 31;
        const std::int32_t imm = static_cast<std::int16_t>(w & 0xFFFF);
        if (op == 15 && ra == 0) {  // lis
            value[d] = static_cast<std::uint32_t>(imm) << 16;
            known[d] = true;
        } else if (op == 14 && ra != 0 && known[ra]) {  // addi
            value[d] = value[ra] + imm;
            known[d] = true;
        } else if (op == 24 && known[d]) {  // ori rA,rS: GCC's way (gc_rt.h, "libogc")
            value[ra] = value[d] | (w & 0xFFFF);
            known[ra] = true;
        } else if ((op == 44 || op == 45) && known[ra]) {  // sth, sthu
            const std::uint32_t at = value[ra] + imm;
            for (std::size_t i = 0; i < addresses.size(); ++i)
                if (at == addresses[i]) seen |= 1u << i;
            if (seen == all) found = fn;
        } else if (op >= 32 && op <= 43) {  // a load replaces its target
            known[d] = false;
        }
        if (w == 0x4E800020) fn = 0;  // blr: the next word starts a function
    });
    return found;
}

std::uint32_t most_pad_sites(const std::map<std::uint32_t, unsigned>& sites) {
    std::uint32_t best = 0;
    unsigned most = 2;
    for (auto& [f, n] : sites)
        if (n > most) {
            most = n;
            best = f;
        }
    return best;
}

// PADRead(PADStatus status[4]): for each port it cannot read, it stores
// the error into the status's `err` byte (offset 10) and clears the 10
// bytes before it (`stb rE,10(rS)`, then `li r5,10` and a call): the
// function with the most such places, at least three.
std::uint32_t find_pad_read(const Code& code) {
    std::map<std::uint32_t, unsigned> sites;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if ((w >> 26) != 38 || (w & 0xFFFF) != 10) return;  // stb rX,10(rY)
        for (std::uint32_t b = a + 4; b <= a + 16; b += 4)
            if (code.at(b) == 0x38A0000A) {  // li r5,10
                if (std::uint32_t f = function_start(code, a)) sites[f]++;
                break;
            }
    });
    return most_pad_sites(sites);
}

// The start of the function holding `at` in GCC's code (gc_rt.h,
// "libogc"), which puts a function's epilogue and its blr in the middle:
// the nearest "stwu r1,-N(r1)" before `at` that follows a blr or a b. 0
// for none within 4 KB (a leaf function without a frame).
std::uint32_t gcc_function_start(const Code& code, std::uint32_t at) {
    for (std::uint32_t a = at; code.has(a) && at - a < 0x1000; a -= 4) {
        if ((code.at(a) & 0xFFFF8000) != 0x94218000) continue;  // stwu r1,-N(r1)
        const std::uint32_t before = code.at(a - 4);
        if (before == 0x4E800020 || (before & 0xFC000003) == 0x48000000) return a;
    }
    return 0;
}

// PADRead as GCC builds it (Sonic Riders Tournament Edition): the
// PADStatus of a port it cannot read is cleared by three word stores (0,
// 4, 8) and its err byte (10) written, where the SDK's calls memset with
// 10; the function with the most such places, at least three.
std::uint32_t find_pad_read_gcc(const Code& code) {
    std::map<std::uint32_t, unsigned> sites;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if ((w >> 26) != 38 || (w & 0xFFFF) != 10) return;  // stb rE,10(rS)
        const unsigned status = (w >> 16) & 31;
        unsigned cleared = 0;
        for (std::uint32_t b = a - 12; b < a; b += 4) {
            const std::uint32_t x = code.at(b);
            const std::uint32_t disp = x & 0xFFFF;
            if ((x >> 26) == 36 && ((x >> 16) & 31) == status && (disp == 0 || disp == 4 || disp == 8)) ++cleared;
        }
        if (cleared == 3)
            if (std::uint32_t f = gcc_function_start(code, a)) sites[f]++;
    });
    return most_pad_sites(sites);
}

// Sends the game's DI register accesses to `base` (where 0xCC006000 was):
// each "lis rX,0xCC00" whose register is then only used at 0x6000-0x603F
// gets `base`'s upper half. Returns how many.
unsigned redirect_di_registers(Code& code, std::uint32_t base) {
    std::vector<std::uint32_t> patch;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (!is_lis(w, 0xCC00)) return;
        const unsigned r = (w >> 21) & 31;
        bool di = false, other = false;
        for (std::uint32_t b = a + 4; b < a + 4 * 40 && code.has(b); b += 4) {
            const std::uint32_t x = code.at(b);
            const unsigned op = x >> 26, d = (x >> 21) & 31, ra = (x >> 16) & 31;
            const std::uint32_t disp = x & 0xFFFF;
            // A D-form with rA = 0 takes 0, not r0 (li, absolute loads):
            // GCC builds bases in r0 too (gc_rt.h, "libogc").
            if (((op == 14 || (op >= 32 && op <= 47)) && ra == r && ra != 0) || (op == 24 && d == r)) {
                if (disp >= 0x6000 && disp < 0x6040) di = true;
                else other = true;
            }
            if (x == 0x4E800020) break;
            if (op >= 20 && op <= 29 && ra == r) break;  // an ori or rotate into it (GCC's code, gc_rt.h "libogc")
            if ((op == 14 || op == 15 || (op >= 32 && op <= 43)) && d == r)
                break;  // the register gets another value
        }
        if (di && !other) patch.push_back(a);
    });
    for (std::uint32_t a : patch) code.put(a, (code.at(a) & 0xFFFF0000) | ((base - 0x6000) >> 16));
    return static_cast<unsigned>(patch.size());
}

// The serial interface (GameCube controllers), EXI (memory cards) and the
// audio interface sit at 0xCD006400-0xCD006FFF on a Wii in Wii mode; a
// GameCube game reaches for them at 0xCC006400-0xCC006FFF, which goes
// nowhere there (so its sound played at the Wii's 48 kHz, 1.5 times too
// fast, and it found no memory card; Dolphin answers at both). Each
// "lis rX,0xCC00" whose register is then only used in that range gets
// 0xCD00. Returns how many; `mixed` counts those also used elsewhere,
// left alone.
unsigned redirect_wii_blocks(Code& code, unsigned& mixed) {
    std::vector<std::uint32_t> patch;
    mixed = 0;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        // "lis rX,0xCC00", or GCC's "addis rX,rY,0xCC00" that adds the base
        // to a channel's index (libogc's SI and EXI, gc_rt.h "libogc").
        if ((w >> 26) != 15 || (w & 0xFFFF) != 0xCC00) return;
        const unsigned r = (w >> 21) & 31;
        bool moved = false, other = false;
        for (std::uint32_t b = a + 4; b < a + 4 * 40 && code.has(b); b += 4) {
            const std::uint32_t x = code.at(b);
            const unsigned op = x >> 26, d = (x >> 21) & 31, ra = (x >> 16) & 31;
            const std::uint32_t disp = x & 0xFFFF;
            // A D-form with rA = 0 takes 0, not r0 (li, absolute loads):
            // GCC builds bases in r0 too (gc_rt.h, "libogc").
            if (((op == 14 || (op >= 32 && op <= 47)) && ra == r && ra != 0) || (op == 24 && d == r)) {
                const bool wii_block = disp >= 0x6400 && disp < 0x7000;
                if (wii_block) moved = true;
                else other = true;
                // An update form (lwzu, sthu...) leaves the register on that
                // block's register: what follows is relative to it.
                if (op >= 32 && (op & 1) && disp >= 0x6400 && disp < 0x7000) break;
            }
            if (x == 0x4E800020) break;
            if ((op == 14 || op == 15 || (op >= 32 && op <= 43)) && d == r) break;  // the register gets another value
            if (op >= 20 && op <= 29 && ra == r) break;  // an ori or rotate into it (GCC's code, gc_rt.h "libogc")
            const unsigned xo = (x >> 1) & 0x1FF;
            if (op == 31 && d == r && (xo == 266 || xo == 40 || xo == 10)) break;  // add, subf, addc into it
        }
        if (moved && !other) patch.push_back(a);
        if (moved && other) ++mixed;
    });
    for (std::uint32_t a : patch) code.put(a, (code.at(a) & 0xFFFF0000) | 0xCD00);
    return static_cast<unsigned>(patch.size());
}

// The sound chip's ARAM in Wii mode. A GameCube game copies its samples
// to ARAM addresses below 16 MB and has the DSP read them back from
// there; in Wii mode the blob keeps ARAM at the start of MEM2 (its ARAM
// DMA moves nothing there), but the DSP's own reads below 0x10000000 go
// to MEM1, so it plays the game's code and data as sound. Each known
// sound program (DSP microcode) the game carries is patched to look in
// MEM2 (riftwii/gcdsp.hpp): the simple kind gets a call to free words
// doing "ori $AC0.M, #0x1000", the AX kind a rewrite that sets the MEM2
// bit for the sample format each sound uses. Used on a Wii (see the
// choice in LaunchGcNative): in Dolphin the game's ARAM addresses are
// raised instead (raise_aram_base).

// Patches every known sound program in the executable; returns how many.
// Unknown ones are left alone (their sound plays from the wrong memory).
unsigned patch_dsp_programs(Dol& dol) {
    unsigned patched = 0;
    auto patch_in = [&](Section& sec) {
        std::vector<std::uint8_t>& b = sec.bytes;
        for (std::size_t i = 0; i + 16 <= b.size();) {
            const GcDspFix* fix = gcdsp_find(&b[i], b.size() - i);
            if (fix == nullptr) {
                i += 2;
                continue;
            }
            if (!gcdsp_apply(*fix, &b[i], b.size() - i)) {
                i += 2;
                continue;
            }
            logf("GameCube: the %s sound program at 0x%08x reads its samples from MEM2 now\n", fix->name,
                 sec.address + static_cast<std::uint32_t>(i));
            ++patched;
            i += fix->length - 2;
        }
    };
    for (Section& sec : dol.text) patch_in(sec);
    for (Section& sec : dol.data) patch_in(sec);
    return patched;
}


// IOS keeps live globals in 0x80003100-0x800031ff on a Wii and rewrites
// a counter at 0x800031a0 several times a second, but a GameCube game has
// code there (Eclipse: memset's fill loop). The function holding that
// word runs from a copy instead: up to 0x100 bytes from its start, with
// the relative branches that leave the copy aimed back where they went;
// the original's first word becomes a branch to the copy. The blob's
// guard still puts IOS's writes back, for anything else in the area.
constexpr std::uint32_t kIosCounter = GC_COUNTER_LINE;
constexpr std::uint32_t kMovedBytes = 0x100;

bool move_out_of_ios(Code& code, std::uint32_t moved_addr, std::vector<std::uint32_t>& moved) {
    if (!code.has(kIosCounter)) return false;
    const std::uint32_t start = function_start(code, kIosCounter);
    if (start == 0 || start == kIosCounter) return false;
    // Up to the function's blr. A longer function is copied as far as the
    // copy has room for, and its last word jumps back to the rest: without
    // that, it ran on past the copy into whatever followed.
    std::uint32_t length = 0;
    bool whole = false;
    while (length + 4 < kMovedBytes && code.has(start + length)) {
        const bool last = code.at(start + length) == 0x4E800020;
        length += 4;
        if (last) {
            whole = true;
            break;
        }
    }
    if (start + length <= kIosCounter) return false;  // the counter's word would stay where it is
    moved.clear();
    for (std::uint32_t at = 0; at < length; at += 4) {
        std::uint32_t w = code.at(start + at);
        const std::uint32_t op = w >> 26;
        const bool absolute = (w & 2) != 0;
        if (op == 18 && !absolute) {  // b / bl
            std::int32_t d = static_cast<std::int32_t>(w & 0x03FFFFFC);
            if (d & 0x02000000) d -= 0x04000000;
            const std::uint32_t target = start + at + d;
            if (target < start || target >= start + length)
                w = (w & 0xFC000003) | ((target - (moved_addr + at)) & 0x03FFFFFC);
        } else if (op == 16 && !absolute) {  // bc
            const std::int32_t d = static_cast<std::int16_t>(w & 0xFFFC);
            const std::uint32_t target = start + at + d;
            if (target < start || target >= start + length) return false;  // out of a bc's reach from the copy
        }
        moved.push_back(w);
    }
    if (!whole) moved.push_back(branch(moved_addr + length, start + length));  // on with the rest, where it is
    code.put(start, branch(start, moved_addr));
    return true;
}


void store32(std::uint32_t a, std::uint32_t v) { *reinterpret_cast<volatile std::uint32_t*>(a) = v; }
std::uint32_t load32(std::uint32_t a) { return *reinterpret_cast<volatile std::uint32_t*>(a); }

// The clocks the game is told at 0x800000F8 and 0x800000FC, with the
// GameCube clocks built into its code moved to them (riftwii/gcclock.hpp).
// They are the Wii's: only IOS's own processor can switch Hollywood and
// Broadway to a GameCube's 162 and 486 MHz, with Broadway held stopped
// meanwhile (docs/ARCHITECTURE.md, "Clock speed"), and nothing does in
// Wii mode. HW_CLOCKS is read only for the log: the blob's own waits
// (gc_rt.c's drive timing) count the Wii's time base too, so a register
// that read otherwise would be a misreading to report, not a reason to
// tell the game a speed nothing else here runs at.
GcClocks match_game_to_clocks(Code& code) {
    const GcClocks clocks = kWiiClocks;
    const std::uint32_t time_base_khz = gc_time_base_hz(clocks) / 1000;
    char register_text[96] = "HW_CLOCKS not read: no hardware access";
    if (load32(kAhbprot) == 0xFFFFFFFF) {
        const std::uint32_t hw_clocks = load32(kHwClocks);
        const bool agrees = gc_clocks_from_hw_clocks(hw_clocks).cpu == clocks.cpu;
        std::snprintf(register_text, sizeof(register_text), "HW_CLOCKS 0x%08x: %s", static_cast<unsigned>(hw_clocks),
                      agrees ? "Wii speed, as expected" : "says GameCube speed, which Wii mode never sets");
    }
    logf("GameCube: clock %u MHz CPU and %u MHz bus, time base %u.%03u MHz, as the game is told (%s)\n",
         clocks.cpu / 1000000, clocks.bus / 1000000, time_base_khz / 1000, time_base_khz % 1000, register_text);

    const GcCodeReader read = code.reader();
    const auto text_ranges = code.text_ranges();
    const std::vector<GcClockFix> fixes = find_gc_clock_values(read, text_ranges, clocks);
    for (const GcClockFix& fix : fixes) {
        code.put(fix.high_at, fix.high_word);
        code.put(fix.low_at, fix.low_word);
        logf("GameCube: clock value %u built into the game's code at 0x%08x changed to %u, the speed it runs at\n",
             fix.old_value, fix.high_at, fix.new_value);
    }
    for (const GcMovieTimerFix& timer : find_gc_movie_timers(read, text_ranges, clocks)) {
        code.put(timer.address + 4, timer.quotient_low);
        code.put(timer.address + 20, timer.divisor_low);
        code.put(timer.address + 28, timer.multiplier_high);
        code.put(timer.address + 36, timer.multiplier_low);
        logf("GameCube: the Bink movie timer at 0x%08x now counts 60750 ticks per millisecond instead of 40500.\n",
             static_cast<unsigned>(timer.address));
    }
    if (fixes.empty())
        logf("GameCube: no full clock frequencies were found in the game's instructions. Other timers may use calculated values.\n");
    else
        logf("GameCube: clock values: %u built into the game's code moved to the Wii's\n",
             static_cast<unsigned>(fixes.size()));
    return clocks;
}

// A formatted, empty 251-block card (gc_card.h), its header made from
// this console's SRAM (the card's flash ID for slot A, the clock bias,
// the language), the time and the DTV register; the layout is the
// library's (src/fs/gccard.cpp). Some games (Eclipse) never offer to
// format a blank card and use it as if it were.
void format_card(std::vector<std::uint8_t>& card, bool shift_jis) {
    GcCardFormat format;
    rwp_sram sram;
    plugin::host().read_sram(&sram);
    format.counter_bias = sram.counter_bias;
    format.language = sram.language;
    format.format_time = gettime();
    static_assert(sizeof(sram.flash_id_a) == std::tuple_size<decltype(format.flash_id)>::value,
                  "rwp_sram's flash ID is not a card's");
    std::memcpy(format.flash_id.data(), sram.flash_id_a, format.flash_id.size());
    format.dtv = *reinterpret_cast<volatile std::uint16_t*>(0xCC00206E);
    format.size_mbits = GC_CARD_ID & 0xFC;
    format.shift_jis = shift_jis;
    gc_card_format(card, format);
}

// Instruction fields, for the searches below.
unsigned opcode(std::uint32_t w) { return w >> 26; }
unsigned reg_d(std::uint32_t w) { return (w >> 21) & 31; }
unsigned reg_a(std::uint32_t w) { return (w >> 16) & 31; }
std::uint32_t li(unsigned reg, std::uint16_t value) { return (14u << 26) | (reg << 21) | value; }  // addi reg,0,value
// rlwinm's shift, first and last mask bits, as its low 16 bits hold them
// (rA is above them).
std::uint32_t rlwinm_low(unsigned shift, unsigned first, unsigned last) {
    return (shift << 11) | (first << 6) | (last << 1);
}
bool is_rlwinm_of(std::uint32_t w, unsigned source, std::uint32_t low) {
    return opcode(w) == 21 && reg_d(w) == source && (w & 0xFFFF) == low;
}

// VIGetDTVStatus: reads the VI's DTV register (0xCC00206E, bit 0 set
// while a component cable is plugged in, YAGCD's VI_DTV) with `lhz
// rX,0x206E(rY)` and keeps its low two bits (`clrlwi rZ,rX,30`). Other
// OS code reads the register too, for its other bits.
std::vector<std::uint32_t> find_dtv_reads(const Code& code) {
    std::vector<std::uint32_t> found;
    const std::uint32_t low_two_bits = rlwinm_low(0, 30, 31);
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (opcode(w) != 40 || (w & 0xFFFF) != 0x206E) return;  // lhz rX,0x206E(rY)
        if (is_rlwinm_of(code.at(a + 4), reg_d(w), low_two_bits)) found.push_back(a);
    });
    return found;
}

#if GC_NETPLAY
// blr, bctr, or a `b` (not bl) that leaves: a tail call or the jump
// ending the previous function. A short forward `b` stays inside the
// function (an if/else: VIGetNextField itself has one between its
// compare and its flip).
bool ends_function(std::uint32_t word) {
    if (word == 0x4E800020 || word == 0x4E800420) return true;
    if ((word & 0xFC000003) != 0x48000000) return false;
    const std::int32_t offset = (static_cast<std::int32_t>(word << 6) >> 6) & ~3;  // LI, sign-extended
    return offset <= 0 || offset > 0x80;
}

// VIGetNextField: works out from the beam's current position which field
// the TV shows next. It divides the horizontal count by the line length
// (`divwu`), doubles the line count (`slwi rN,rN,1`), adds the two and
// compares (`add`, `cmplw`), and before its `blr` flips the answer with
// `xori rX,rY,1`. Its start follows the previous function's end (`blr`,
// `bctr` or a tail-call `b`), and is its prologue (`mflr r0` or
// `stwu r1,-N(r1)`), at most 0x40 bytes before the `divwu`, with no
// function end in between: the patch written there replaces the whole
// function, never a part of one.
// 0 if not exactly one function has that shape.
std::uint32_t find_vi_next_field(const Code& code) {
    auto is_divwu = [](std::uint32_t w) { return (w & 0xFC0007FE) == 0x7C000396; };
    auto is_double = [](std::uint32_t w) { return (w & 0xFC00FFFE) == 0x5400083C && reg_d(w) == reg_a(w); };
    auto is_add = [](std::uint32_t w) { return (w & 0xFC0007FE) == 0x7C000214; };
    auto is_cmplw = [](std::uint32_t w) { return (w & 0xFC6007FF) == 0x7C000040; };
    auto is_flip = [](std::uint32_t w) { return opcode(w) == 26 && (w & 0xFFFF) == 1; };
    auto is_prologue = [](std::uint32_t w) { return w == 0x7C0802A6 || (w & 0xFFFF8000) == 0x94218000; };
    std::uint32_t found = 0;
    unsigned count = 0;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (!is_divwu(w)) return;
        std::uint32_t at = a + 4;
        while (at < a + 16 && code.has(at) && !is_double(code.at(at))) at += 4;
        if (!code.has(at) || !is_double(code.at(at)) || !code.has(at + 4) || !code.has(at + 8)) return;
        if (!is_add(code.at(at + 4)) || !is_cmplw(code.at(at + 8))) return;
        // The flip comes before this function's own end.
        bool flips = false;
        for (std::uint32_t later = at + 12; later < at + 0x48 && code.has(later); later += 4) {
            const std::uint32_t word = code.at(later);
            if (ends_function(word)) break;
            if (is_flip(word)) {
                flips = true;
                break;
            }
        }
        if (!flips) return;
        // The prologue right after the previous function's end.
        std::uint32_t start = 0;
        for (std::uint32_t at_start = a - 4; a - at_start <= 0x40 && code.has(at_start) && code.has(at_start - 4);
             at_start -= 4) {
            const std::uint32_t word = code.at(at_start);
            if (ends_function(word)) return;  // another function's end, with no prologue after it
            if (is_prologue(word) && ends_function(code.at(at_start - 4))) {
                start = at_start;
                break;
            }
        }
        if (start == 0 || start == found) return;
        found = start;
        ++count;
    });
    return count == 1 ? found : 0;
}

// __DVDPushWaitingQueue(priority, block): with interrupts off, appends the
// command to one of the SDK's four circular doubly linked waiting queues
// at base + priority * 8. `slwi r5,r30,3` scales the priority,
// `addi r0,r4,lo` and `add r5,r0,r5` select the queue head, and the
// loads/stores splice the block in behind its old tail
// (lwz r4,4(r5); stw r31,0(r4); lwz r0,4(r5); stw r0,4(r31);
//  stw r5,0(r31); stw r31,4(r5)). OSDisableInterrupts and
// OSRestoreInterrupts bracket it, and it returns 1.
// 0 if not exactly one function has that shape.
std::uint32_t find_dvd_queue_push(const Code& code) {
    auto is_load_store = [](std::uint32_t w, unsigned op, unsigned reg, unsigned base, std::uint16_t off) {
        return opcode(w) == op && reg_d(w) == reg && reg_a(w) == base && (w & 0xFFFF) == off;
    };
    auto reg_b = [](std::uint32_t w) { return (w >> 11) & 31; };
    std::uint32_t found = 0;
    unsigned count = 0;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (w != 0x7C0802A6 || !code.has(a - 4) || !ends_function(code.at(a - 4))) return;  // mflr r0
        for (std::uint32_t offset = 4; offset <= 0x64; offset += 4)
            if (!code.has(a + offset)) return;
        const auto word = [&](unsigned index) { return code.at(a + index * 4); };
        // Prologue: saves LR, r31 and r30 in a 0x18-byte frame; r31 = block,
        // r30 = priority.
        if (word(1) != 0x90010004 || word(2) != 0x9421FFE8 || word(3) != 0x93E10014 ||
            word(4) != 0x3BE40000 || word(5) != 0x93C10010 || word(6) != 0x3BC30000) return;
        const std::uint32_t disable = bl_target(a + 0x1C, word(7));
        if (!disable) return;
        // base + (r30 << 3) selects the queue head.
        if (opcode(word(8)) != 15 || reg_d(word(8)) != 4 || reg_a(word(8)) != 0) return;
        if (!is_rlwinm_of(word(9), 30, rlwinm_low(3, 0, 28)) || reg_a(word(9)) != 5) return;
        if (opcode(word(10)) != 14 || reg_d(word(10)) != 0 || reg_a(word(10)) != 4) return;
        if (opcode(word(11)) != 31 || reg_d(word(11)) != 5 || reg_a(word(11)) != 0 ||
            reg_b(word(11)) != 5 || ((word(11) >> 1) & 0x3FF) != 266) return;  // add r5,r0,r5
        // Splice block (r31) in behind the old tail at 4(r5).
        if (!is_load_store(word(12), 32, 4, 5, 4) || !is_load_store(word(13), 36, 31, 4, 0) ||
            !is_load_store(word(14), 32, 0, 5, 4) || !is_load_store(word(15), 36, 0, 31, 4) ||
            !is_load_store(word(16), 36, 5, 31, 0) || !is_load_store(word(17), 36, 31, 5, 4))
            return;
        const std::uint32_t enable = bl_target(a + 0x48, word(18));
        if (!enable || enable == disable) return;
        // Older Dolphin SDKs restore the stack before returning the link register.
        const bool restore_then_lr = word(23) == 0x38210018 && word(24) == 0x7C0803A6;
        const bool lr_then_restore = word(23) == 0x7C0803A6 && word(24) == 0x38210018;
        if (word(19) != 0x8001001C || word(20) != 0x38600001 || word(21) != 0x83E10014 ||
            word(22) != 0x83C10010 || !(restore_then_lr || lr_then_restore) || word(25) != 0x4E800020)
            return;
        found = a;
        ++count;
    });
    return count == 1 ? found : 0;
}
#endif /* GC_NETPLAY */

// VIConfigure(const GXRenderModeObj* rm): near its start it keeps rm in a
// register, loads rm->viTVMode (`lwz rX,0(rR)`) and takes its low two
// bits (interlaced, double-strike or progressive), reads the start-up TV
// mode at 0x800000CC, and shifts viTVMode right by 2 (its TV format). The
// one function doing all three in its first 0x80 bytes.
// The 2001 SDK's (Luigi's Mansion, 0x801e7c88) is older: viTVMode is
// only 0, 1 or 2 (no TV format bits), compared with 2 (progressive) at
// once, and the start-up TV mode comes from a three-word getter (`lis
// rA,0x8000; lwz r3,0xCC(rA); blr`) it calls. Taken only when no function
// has the newer shape, so a newer game's choice is unchanged.
// 0 if not exactly one of either.
std::uint32_t find_vi_configure(const Code& code) {
    // The 2001 SDK's getter of the start-up TV mode.
    std::vector<std::uint32_t> boot_mode_getters;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (!is_lis(w, 0x8000) || !code.has(a + 8)) return;
        const std::uint32_t load = code.at(a + 4);
        const bool loads_boot_mode = opcode(load) == 32 && reg_d(load) == 3 && reg_a(load) == reg_d(w) &&
                                     (load & 0xFFFF) == 0xCC;
        if (loads_boot_mode && code.at(a + 8) == 0x4E800020) boot_mode_getters.push_back(a);
    });
    std::uint32_t found_2001 = 0;
    unsigned count_2001 = 0;
    std::uint32_t found = 0;
    unsigned count = 0;
    const std::uint32_t low_two_bits = rlwinm_low(0, 30, 31);
    const std::uint32_t shift_right_2 = rlwinm_low(30, 2, 31);
    code.each([&](std::uint32_t start, std::uint32_t) {
        if (!code.has(start - 4) || code.at(start - 4) != 0x4E800020) return;  // a function's first word
        bool takes_interlace = false, reads_boot_mode = false, takes_format = false;
        bool compares_progressive = false, calls_boot_mode_getter = false;
        bool high_8000[32] = {};
        for (std::uint32_t a = start; code.has(a) && a < start + 0x80; a += 4) {
            const std::uint32_t w = code.at(a);
            if (w == 0x4E800020) break;
            if (opcode(w) == 15 && reg_a(w) == 0) high_8000[reg_d(w)] = (w & 0xFFFF) == 0x8000;  // lis rA,0x8000
            if (opcode(w) == 32 && high_8000[reg_a(w)] && (w & 0xFFFF) == 0xCC) reads_boot_mode = true;
            if (opcode(w) == 32 && (w & 0xFFFF) == 0 && reg_a(w) > 3) {  // lwz rX,0(rR), rR kept from r3
                for (std::uint32_t b = a + 4; b < a + 24 && code.has(b); b += 4) {
                    if (is_rlwinm_of(code.at(b), reg_d(w), low_two_bits)) takes_interlace = true;
                    // cmpwi rX,2: the 2001 SDK's viTVMode is progressive
                    const std::uint32_t compare_with_2 = 0x2C000002u | (reg_d(w) << 16);
                    if (code.at(b) == compare_with_2) compares_progressive = true;
                }
            }
            if (opcode(w) == 21 && (w & 0xFFFF) == shift_right_2) takes_format = true;
            if (const std::uint32_t callee = bl_target(a, w)) {
                for (std::uint32_t getter : boot_mode_getters)
                    if (callee == getter) calls_boot_mode_getter = true;
            }
        }
        if (takes_interlace && reads_boot_mode && takes_format) {
            found = start;
            ++count;
        }
        if (compares_progressive && calls_boot_mode_getter) {
            found_2001 = start;
            ++count_2001;
        }
    });
    if (count != 0) return count == 1 ? found : 0;
    return count_2001 == 1 ? found_2001 : 0;
}

// GXSetProjection(f32 mtx[4][4], GXProjectionType type): it compares the
// type with 1 (orthographic) at once and loads mtx's terms GX keeps: [0][0],
// [1][1], [2][2], [2][3] (0x00, 0x14, 0x28, 0x2C) and, by the type, [0][2]
// and [1][2] or [0][3] and [1][3] (0x08, 0x18 or 0x0C, 0x1C). The one
// function that does it all in its first 0x80 bytes; 0 if not exactly one.
std::uint32_t find_gx_set_projection(const Code& code) {
    std::uint32_t found = 0;
    unsigned count = 0;
    code.each([&](std::uint32_t start, std::uint32_t) {
        if (!code.has(start - 4) || code.at(start - 4) != 0x4E800020) return;
        bool compares_type = false;
        std::uint32_t loaded = 0;  // bit n: the word at 4n of mtx
        for (std::uint32_t a = start; code.has(a) && a < start + 0x80; a += 4) {
            const std::uint32_t w = code.at(a);
            if (w == 0x4E800020) break;
            if (w == 0x2C040001 && a < start + 0x20) compares_type = true;  // cmpwi r4,1
            if (opcode(w) == 48 && reg_a(w) == 3 && (w & 0xFFFF) < 0x40 && (w & 3) == 0)  // lfs fX,d(r3)
                loaded |= 1u << ((w & 0xFFFF) / 4);
        }
        const std::uint32_t wanted = (1u << 0) | (1u << 2) | (1u << 3) | (1u << 5) | (1u << 6) | (1u << 7) |
                                     (1u << 10) | (1u << 11);
        if (compares_type && (loaded & wanted) == wanted) {
            found = start;
            ++count;
        }
    });
    return count == 1 ? found : 0;
}

// A program's patches write MEM1 directly, but the context stays staged
// until the last move. Record its final address in the ELF switch table.
struct GcResidentPiece {
    std::uint32_t address;
    std::uint32_t bytes;
    void* staging = nullptr;

    void* storage() const { return staging ? staging : reinterpret_cast<void*>(address); }
};

#if GC_PROGRAMS
std::vector<GcResidentRegion> read_resident(const std::vector<GcResidentPiece>& pieces) {
    std::vector<GcResidentRegion> state;
    for (const GcResidentPiece& piece : pieces) {
        GcResidentRegion region;
        region.address = piece.address;
        const auto* bytes = static_cast<const std::uint8_t*>(piece.storage());
        region.bytes.assign(bytes, bytes + piece.bytes);
        state.push_back(std::move(region));
    }
    return state;
}

void write_resident(const std::vector<GcResidentPiece>& pieces, const std::vector<GcResidentRegion>& state) {
    for (std::size_t index = 0; index < pieces.size(); ++index)
        std::memcpy(pieces[index].storage(), state[index].bytes.data(), pieces[index].bytes);
}
#endif /* GC_PROGRAMS */

void gc_far_jump(std::uint32_t* words, std::uint32_t address) {
    words[0] = 0x3D800000 | (address >> 16);      // lis r12,hi
    words[1] = 0x618C0000 | (address & 0xFFFF);   // ori r12,r12,lo
    words[2] = 0x7D8903A6;                        // mtctr r12
    words[3] = 0x4E800420;                        // bctr
}

// GC_FRONT in gc_entry.S emits one four-word record per entry. Relative
// calls within the body still land at the original replay labels.
bool install_gc_front(const gc_rt_header& header, std::uint32_t front, std::uint32_t body, std::uint8_t* stage) {
    std::memcpy(reinterpret_cast<void*>(front), stage, header.front_bytes);
    for (std::uint32_t offset = header.veneers; offset < header.front_bytes; offset += 16) {
        auto* words = reinterpret_cast<std::uint32_t*>(front + offset);
        const std::uint32_t target = words[0];
        const std::uint32_t reverse = words[1];
        const std::uint32_t replay = words[2];
        if (target < header.front_bytes || target >= header.size || ((target | reverse | replay) & 3)) return false;
        if (reverse != 0) {
            if (reverse < header.front_bytes || reverse > header.size - 16 || replay > header.veneers - 32)
                return false;
            gc_far_jump(reinterpret_cast<std::uint32_t*>(stage + reverse), front + replay);
        }
        gc_far_jump(words, body + target);
    }
    return true;
}

// A program the game loads itself from its ELF file on the disc (`file`),
// as the patches see a disc's own program: the segments with bytes in the
// file as code or data, the largest zeroed tail as the BSS. Below
// `ceiling`, where RiftWii's part of MEM1 starts.
#if GC_PROGRAMS
bool read_elf_program(const ByteSource& f, const GcFstFile& file, std::uint32_t ceiling, GcElfProgram& elf, Dol& out,
                      std::string& why) {
    std::vector<std::uint8_t> head(std::min<std::size_t>(file.size, kGcElfHeadBytes));
    if (!read_at(f, file.offset, head.data(), head.size())) {
        why = "the file could not be read";
        return false;
    }
    if (!parse_gc_elf(head.data(), head.size(), file.size, kGameFloor, ceiling, elf, why)) return false;
    out = Dol();
    out.entry = elf.entry;
    for (const GcElfSegment& segment : elf.segments) {
        if (segment.file_bytes != 0) {
            Section section;
            section.address = segment.address;
            section.bytes.resize(segment.file_bytes);
            if (!read_at(f, std::uint64_t(file.offset) + segment.file_offset, section.bytes.data(),
                         section.bytes.size())) {
                why = "the file could not be read";
                return false;
            }
            (segment.executable ? out.text : out.data).push_back(std::move(section));
        }
        const std::uint32_t zeroed = segment.memory_bytes - segment.file_bytes;
        if (zeroed > out.bss_size) {
            out.bss = segment.address + segment.file_bytes;
            out.bss_size = zeroed;
        }
    }
    return true;
}
#endif /* GC_PROGRAMS */

}  // namespace

// The way back from the game (gc_rt.c's gc_leave): the title holding
// HOME launches, with its ticket view, and /dev/es opened here; IOS keeps
// it open across the jump, as it keeps the SD card's. The RiftWii channel
// when it is installed and Settings > Return to says RiftWii, else the
// Wii Menu: the DOL picks the title and reads its ticket view
// (wii/launch/gcplugin.cpp's way_back_title), so the plugin makes no ES
// calls of its own.
constexpr std::uint32_t kLeaveBytes = GC_LEAVE_BYTES;
constexpr u64 kWiiMenuTitle = 0x0000000100000002ull;
// The ticket view's place in the block (gc_rt.c reads it from there).
constexpr std::uint32_t kLeaveViewOffset = 0x20;

static void prepare_leave(gc_rt_context* ctx, std::uint32_t buf, bool test, const GcLaunchExtras& extras) {
    ctx->leave_fd = 0xFFFFFFFFu;
    ctx->leave_buf = 0;
    ctx->leave_hold = 2 * 60750000u;  // two seconds of the timebase (the bus clock / 4)
    ctx->leave_since = 0;
    // Settings > Leaving a game, HOME only: L, R, Z and Start held leave
    // nothing, so a game's own combos near it can't end the game by
    // accident (players asked after losing progress, #511).
    if (extras.leave_home_only) ctx->flags |= GC_FLAG_HOME_ONLY;
    auto* bytes = reinterpret_cast<std::uint8_t*>(buf);
    std::memset(bytes, 0, kLeaveBytes);
    const bool view_fits = extras.way_back_view_bytes <= GC_LEAVE_REQUEST_OFFSET - kLeaveViewOffset;
    if (const u64 title = view_fits ? extras.way_back_title : 0) {
        const s32 fd = plugin::host().ios_open("/dev/es", 0);
        if (fd < 0) {
            logf("GameCube: no way back to RiftWii: /dev/es did not open (%d)\n", fd);
            return;
        }
        for (unsigned i = 0; i < 8; ++i) bytes[i] = static_cast<std::uint8_t>(title >> (56 - 8 * i));
        std::memcpy(bytes + kLeaveViewOffset, extras.way_back_view, extras.way_back_view_bytes);
        DCFlushRange(bytes, kLeaveBytes);
        ctx->leave_fd = static_cast<std::uint32_t>(fd);
        ctx->leave_buf = buf;
        logf("GameCube: holding HOME%s for two seconds goes to %08x-%08x\n",
             extras.leave_home_only ? " (only HOME: Settings turned L, R, Z and Start off)" : " or L, R, Z and Start",
             static_cast<u32>(title >> 32), static_cast<u32>(title));
        return;
    }
    logf("GameCube: no way back to RiftWii: none of the titles to go back to is installed\n");
    // The test of the way back (sd:/riftwii/gc/test/leave) goes on regardless,
    // to the Wii Menu with no ticket view: IOS refuses, and the game must
    // carry on.
    if (!test) return;
    const s32 fd = plugin::host().ios_open("/dev/es", 0);
    if (fd < 0) return;
    for (unsigned i = 0; i < 8; ++i) bytes[i] = static_cast<std::uint8_t>(kWiiMenuTitle >> (56 - 8 * i));
    DCFlushRange(bytes, kLeaveBytes);
    ctx->leave_fd = static_cast<std::uint32_t>(fd);
    ctx->leave_buf = buf;
    logf("GameCube: the test of the way back goes on without a ticket view, to be refused\n");
}

// Luigi's Mansion's file loader (gc_on_load_queued and on, gc_rt.c): its
// loading thread allocates a load's buffer, and its callbacks what they
// make, from JSystem's current heap, a global, at whatever moment the
// thread runs; with reads at the SD card's speed that was another
// thread's temporary heap. Found by the game's own code:
//   the thread: lbz r3,0x80(r30); bl group; mr; bl align; slwi r4,r3,5;
//               lwz r3,0x60(r30); bl alloc (replaced: gc_on_load_alloc);
//               stw r3,0x64(r30)
//   the queue:  addi r4,r4,31; clrrwi r4,r4,5; stw r4,0x60(r3), then
//               stw rX,0x64(r3) and, a few words on, bl post
// The queue's post is the call replaced (two queue functions, one post).
// Then, further on in the thread, its callbacks: lbz r3,0x80(r30); bl
// group (replaced: gc_on_load_callbacks), and after them mr r3,r29; bl
// group (replaced: gc_on_load_callbacks_done). The current heap's place
// is alloc's first lwz rX,d(r13). Callback steering additionally needs
// find_gc_load_heaps: callbacks on a main heap keep the game's choice.
// Only the games gxpatches.hpp's
// gc_loads_use_queued_heap names are looked at.
struct LmLoader {
    std::uint32_t group = 0, alloc = 0, alloc_site = 0, post = 0;
    std::vector<std::uint32_t> post_sites;
    std::uint32_t heap_offset = 0, callbacks_site = 0, callbacks_done_site = 0;
};

LmLoader find_lm_loader(const std::string& id, const Code& code) {
    LmLoader out;
    if (!gc_loads_use_queued_heap(id)) return out;
    unsigned threads = 0;
    bool one_post = true;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (w != 0x54642834u) return;  // slwi r4,r3,5
        if (!code.has(a - 16) || !code.has(a + 12)) return;
        const std::uint32_t load_group = code.at(a - 16);
        if ((load_group & 0xFFE0FFFFu) != 0x88600080u) return;  // lbz r3,0x80(rR)
        const std::uint32_t r = (load_group >> 16) & 31;
        if (code.at(a + 4) != (0x80600060u | (r << 16)) || code.at(a + 12) != (0x90600064u | (r << 16))) return;
        const std::uint32_t group = bl_target(a - 12, code.at(a - 12));
        const std::uint32_t align = bl_target(a - 4, code.at(a - 4));
        const std::uint32_t alloc = bl_target(a + 8, code.at(a + 8));
        if (group == 0 || align == 0 || alloc == 0 || r != 30) return;
        out.group = group;
        out.alloc = alloc;
        out.alloc_site = a + 8;
        ++threads;
        // The callbacks, further on in the same loop.
        for (std::uint32_t b = a + 16; b < a + 0x100 && code.has(b + 4); b += 4) {
            if (out.callbacks_site == 0 && code.at(b) == 0x887E0080u && bl_target(b + 4, code.at(b + 4)) == group)
                out.callbacks_site = b + 4;
            else if (out.callbacks_site != 0 && code.at(b) == 0x7FA3EB78u && bl_target(b + 4, code.at(b + 4)) == group) {
                out.callbacks_done_site = b + 4;
                break;
            }
        }
    });
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (w != 0x90830060u) return;  // stw r4,0x60(r3)
        if (!code.has(a - 8) || code.at(a - 8) != 0x3884001Fu || code.at(a - 4) != 0x54840034u) return;
        for (std::uint32_t b = a + 4; b < a + 32 && code.has(b); b += 4) {
            if ((code.at(b) & 0xFC1FFFFFu) != 0x90030064u) continue;  // stw rX,0x64(r3)
            for (std::uint32_t c = b + 4; c < b + 16 && code.has(c); c += 4) {
                const std::uint32_t post = bl_target(c, code.at(c));
                if (post == 0) continue;
                if (out.post != 0 && post != out.post) one_post = false;
                out.post = post;
                out.post_sites.push_back(c);
                break;
            }
            break;
        }
    });
    if (threads != 1 || !one_post || out.post_sites.empty() || out.post_sites.size() > 4) return LmLoader{};
    if (out.callbacks_site == 0 || out.callbacks_done_site == 0) return LmLoader{};
    // alloc, or the function it calls first (a wrapper).
    std::uint32_t fn = out.alloc;
    for (int depth = 0; depth < 2 && out.heap_offset == 0 && fn != 0; ++depth) {
        std::uint32_t first_call = 0;
        for (std::uint32_t a = fn; a < fn + 0x40 && code.has(a); a += 4) {
            const std::uint32_t w = code.at(a);
            if ((w >> 26) == 32 && ((w >> 16) & 31) == 13) {  // lwz rX,d(r13)
                out.heap_offset =
                    static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(w & 0xFFFF)));
                break;
            }
            if (first_call == 0) first_call = bl_target(a, w);
            if (w == 0x4E800020u) break;  // blr
        }
        fn = first_call;
    }
    return out;
}

// 240p: the game's own render mode tables, in its data, become
// double-strike ones before it starts, as a Wii game's do
// (riftwii/videopatch.hpp): the game draws and copies its whole
// 480-line picture as before, and the VI sends every other line of it,
// progressive. Nothing runs in the game
// for it. Tables with other heights stay as made, and a game that
// builds its mode in code keeps its own picture (the log says so).
static void apply_240p(Dol& dol) {
    VideoSettings video;
    video.target.line240 = true;  // no format: each table keeps its own
    VideoPatchReport report;
    for (Section& section : dol.data) {
        auto* bytes = const_cast<std::uint8_t*>(section.data());
        patch_video_modes(bytes, section.size(), video, report);
    }
    if (report.modes == 0) {
        logf("GameCube: 240p not applied: no video mode tables were found in the game's data (it builds its "
             "modes in code), so the game keeps its own picture\n");
    } else if (report.converted == 0) {
        logf("GameCube: 240p not applied: %s, none of them a whole 480-line picture to turn into 240p (a "
             "double-strike one is 240p already), so the game keeps its own\n",
             report.describe().c_str());
    } else {
        logf("GameCube: 240p: %s\n", report.describe().c_str());
    }
}

// The game's picture and language options (its Options page), patched
// into the staged code. `replay_hook(fn, entry, replay, back)` hooks a
// function that then runs on (false: it cannot be hooked).
template <class ReplayHook>
static void apply_picture_and_language(const GcImage& image, Code& code, ReplayHook replay_hook, const gc_rt_header& h,
                                       gc_rt_context* ctx, bool test_no_widen, bool test_no_vi_hook) {
    const GcSramReads sram = find_gc_sram_reads(code.ranges());
    // VIConfigure, hooked once for what changes the mode it is given
    // (gc_on_vi_configure): 480p and the picture width.
    const bool pal_480p = image.progressive && gc_pal_game(image.id);
    const bool progressive = image.progressive && !pal_480p;
    std::uint32_t vi_configure = 0;
    bool vi_hooked = false;
    // A 60 Hz game's mode is the game's own: hooked only for the trace's
    // record of the mode it picked.
    // The test of the picture without it (sd:/riftwii/gc/test/novihook):
    // 480p is still offered, and the game switches to its own 480p mode,
    // if it has one, as on a GameCube with a component cable.
    if (test_no_vi_hook) {
        logf("GameCube: VIConfigure left as made, as sd:/riftwii/gc/test/novihook asks: the game picks its own modes\n");
    } else if (progressive || image.vi_width != 0 || image.sixty_hz) {
        vi_configure = find_vi_configure(code);
        vi_hooked = vi_configure != 0 &&
                    replay_hook(vi_configure, h.hook_vi_configure, h.replay_vi_configure, h.continue_vi_configure);
    }
    // 480p. A game offers it only when VIGetDTVStatus says a component
    // cable is in, and many then ask "Display in progressive scan mode?"
    // at every start when the console's 480p setting (OSGetProgressiveMode)
    // is on: Paper Mario: The Thousand-Year Door does (#654), as Luigi's
    // Mansion's 2001 SDK does. So with VIConfigure hooked the game is told
    // there is no component cable: it never asks, starts in its interlaced
    // mode, and VIConfigure turns that into 480p (gc_on_vi_configure).
    // Only without the hook is the game told yes to both, to use its own
    // 480p, asking its question if it has one.
    // With 480p off the game is told there is no cable as well, so a Wii
    // on a component cable doesn't ask about a picture the player turned
    // off. The cable check keeps the register's other bit (0x2, a Japanese
    // console's strap) as this console has it.
    const std::vector<std::uint32_t> dtv = find_dtv_reads(code);
    const std::uint16_t dtv_no_cable =
        static_cast<std::uint16_t>(*reinterpret_cast<volatile std::uint16_t*>(0xCC00206E) & 0x2);
    if (pal_480p) {
        logf("GameCube: 480p left off: %s is a PAL game, its picture is not NTSC's 480 lines\n", image.id.c_str());
    } else if (progressive && vi_hooked) {
        for (std::uint32_t a : dtv) code.put(a, li(reg_d(code.at(a)), dtv_no_cable));  // no component cable
        for (std::uint32_t a : sram.progressive) code.put(a, li(reg_d(code.at(a)), 0));  // the 480p setting is off
        for (std::uint32_t a : sram.progressive_asks) code.put(a, li(reg_d(code.at(a)), 0));
        ctx->flags |= GC_FLAG_PROGRESSIVE;
        logf("GameCube: 480p: %u cable check(s) say no component cable and %u 480p setting read(s) say off, so the "
             "game asks no \"progressive scan?\" question; VIConfigure 0x%08x turns its interlaced modes into 480p\n",
             static_cast<unsigned>(dtv.size()),
             static_cast<unsigned>(sram.progressive.size() + sram.progressive_asks.size()), vi_configure);
    } else if (progressive) {
        for (std::uint32_t a : dtv) code.put(a, li(reg_d(code.at(a)), 1));  // a component cable is in
        for (std::uint32_t a : sram.progressive) code.put(a, li(reg_d(code.at(a)), 0x80));  // the 480p setting is on
        logf("GameCube: 480p: VIConfigure not found or not hooked, so %u cable check(s) and %u 480p setting read(s) "
             "answer yes for the game's own 480p; it may ask its \"progressive scan?\" question, and a game without "
             "its own 480p stays interlaced\n",
             static_cast<unsigned>(dtv.size()), static_cast<unsigned>(sram.progressive.size()));
    } else if (!dtv.empty() || !sram.progressive.empty() || !sram.progressive_asks.empty()) {
        // Both answers, so neither a game that checks the cable nor one that
        // only reads the console's 480p setting turns 480p on. Not the 2001
        // SDK's flag in a European game: there it is the console's 60 Hz
        // setting (riftwii/gcvideo.hpp), which stays the console's (the
        // Game speed block below sets it when 60 Hz is chosen). The cable
        // check alone keeps such a game from 480p.
        const bool flag_is_sixty_hz = gc_pal_game(image.id);
        for (std::uint32_t a : dtv) code.put(a, li(reg_d(code.at(a)), dtv_no_cable));  // no component cable
        for (std::uint32_t a : sram.progressive) code.put(a, li(reg_d(code.at(a)), 0));  // the 480p setting is off
        if (!flag_is_sixty_hz) {
            for (std::uint32_t a : sram.progressive_asks) code.put(a, li(reg_d(code.at(a)), 0));
        }
        const std::size_t setting_reads = sram.progressive.size() + (flag_is_sixty_hz ? 0 : sram.progressive_asks.size());
        logf("GameCube: 480p off: %u cable check(s) say no component cable and %u 480p setting read(s) say off, so "
             "the game stays interlaced and asks no \"progressive scan?\" question\n",
             static_cast<unsigned>(dtv.size()), static_cast<unsigned>(setting_reads));
    }
    // Game speed: a European game is told its TV takes 60 Hz. Each read of
    // either 60 Hz flag (riftwii/gcvideo.hpp) answers yes, and a game with
    // a 60 Hz mode of its own picks it itself, as on a European console
    // set that way. Games made for 50 Hz alone are not converted: their
    // logic runs once a frame, so 60 Hz would play them a fifth faster.
    if (image.sixty_hz) {
        for (std::uint32_t a : sram.sixty_hz) code.put(a, li(reg_d(code.at(a)), 0x40));     // bit 6 at 0x11
        for (std::uint32_t a : sram.progressive) code.put(a, li(reg_d(code.at(a)), 0x80));  // bit 7 at 0x13
        // The 2001 SDK's getter tests the same bit in place (rlwinm.): a
        // European game of that age reads its 60 Hz choice there.
        for (std::uint32_t a : sram.progressive_asks) code.put(a, li(reg_d(code.at(a)), 0x80));
        logf("GameCube: 60 Hz: %u read(s) of the console's 60 Hz setting and %u of the older SDK's flag answer yes; "
             "the game switches only if it has a 60 Hz mode of its own (VIConfigure %s)\n",
             static_cast<unsigned>(sram.sixty_hz.size()),
             static_cast<unsigned>(sram.progressive.size() + sram.progressive_asks.size()),
             vi_hooked ? "hooked, its mode in the trace" : "not hooked");
    }
    // The screen position: VIInit's read of the SRAM's byte becomes the
    // Wii's. The console's SRAM is left as it is.
    if (image.screen_offset_set) {
        const std::uint16_t offset = static_cast<std::uint16_t>(static_cast<std::int16_t>(image.screen_offset));
        for (std::uint32_t a : sram.display_offset) code.put(a, li(reg_d(code.at(a)), offset));
        if (sram.display_offset.empty()) {
            logf("GameCube: screen position %d not applied: VIInit's read of it was not found\n", image.screen_offset);
        } else {
            logf("GameCube: screen position %d (%u read(s) in VIInit)\n", image.screen_offset,
                 static_cast<unsigned>(sram.display_offset.size()));
        }
    }
    // Picture width: VIConfigure draws the picture that wide, centred.
    if (image.vi_width != 0) {
        if (vi_hooked) ctx->vi_width = image.vi_width;
        const std::string wanted = image.vi_width == GC_VI_WIDTH_FRAMEBUFFER ? std::string("the frame buffer's width")
                                                                             : std::to_string(image.vi_width) + " pixels";
        if (vi_hooked) {
            logf("GameCube: picture width %s, centred, through VIConfigure 0x%08x\n", wanted.c_str(), vi_configure);
        } else {
            logf("GameCube: picture width %s not applied: VIConfigure was not found, so the game keeps its own\n",
                 wanted.c_str());
        }
    }
    // 16:9: GXSetProjection widens what the game draws in perspective
    // (gc_hook_projection); its 2D, drawn with orthographic projections,
    // stays as it is and is stretched by the TV.
    if (image.widescreen) {
        const std::uint32_t projection = find_gx_set_projection(code);
        const bool hooked = projection != 0 &&
                            replay_hook(projection, h.hook_projection, h.replay_projection, h.continue_projection);
        // The test of the hook alone (sd:/riftwii/gc/test/nowiden): every
        // projection goes through it and is copied, none is widened.
        if (hooked && !test_no_widen) ctx->flags |= GC_FLAG_WIDEN;
        const char* what = !hooked ? "not hooked: 4:3 as before"
                           : test_no_widen ? "hooked but not widened (the test of the hook alone)"
                                           : "widens 3D";
        logf("GameCube: 16:9: GXSetProjection 0x%08x %s\n", projection, what);
    }
    // Sharper picture: GXSetCopyFilter always writes the weights that copy
    // each line as it is (riftwii/gcvideo.hpp).
    if (image.sharp) {
        const GcCopyFilterSwitch filter = find_gc_copy_filter_switch(code.ranges());
        if (filter.branch != 0) {
            code.put(filter.branch, branch(filter.branch, filter.sharp));
            logf("GameCube: sharper picture: GXSetCopyFilter's blur test at 0x%08x now always takes the sharp "
                 "weights at 0x%08x\n", filter.branch, filter.sharp);
        } else {
            logf("GameCube: sharper picture not applied: GXSetCopyFilter was not found, so the game keeps its own "
                 "blur\n");
        }
    }
    // The language: OSGetLanguage's read of the settings' copy becomes the
    // chosen number. The console's SRAM is left as it is (sram above).
    if (image.language >= 0) {
        for (std::uint32_t a : sram.language)
            code.put(a, li(reg_d(code.at(a)), static_cast<std::uint16_t>(image.language)));
        logf("GameCube: the game is told the language is %s (%u read(s) of the settings at 0x%08x)\n",
             kGcLanguages[image.language], static_cast<unsigned>(sram.language.size()), sram.copy);
    }
}

// An RVZ game's reader as the loader sets it up (gc_rvz.h): the RVZ's
// group table for the disc, written to the card, and where the RVZ and that
// file lie on the card.
struct GcRvzSetup {
    RvzRuntimeTable table;
    RvzBufferSizes sizes;
    std::vector<gc_rvz_extent> extents;        // the RVZ
    std::vector<gc_rvz_extent> table_extents;  // sd:/riftwii/rvz/<ID>.groups
    std::uint32_t disc_bytes = 0;
    std::uint32_t chunk_bytes = 0;
    std::uint8_t header[GC_RVZ_HEADER_BYTES] = {};
};

// A file's pieces on the card as the reader takes them: which of its
// sectors lie where.
std::vector<gc_rvz_extent> extents_of(const Fat32File& file) {
    std::vector<gc_rvz_extent> out;
    std::uint32_t file_sector = 0;
    for (const auto& fragment : file.fragments) {
        gc_rvz_extent e{};
        e.file_sector = file_sector;
        e.device_sector = static_cast<std::uint32_t>(fragment.sector);
        e.count = static_cast<std::uint32_t>(fragment.sector_count);
        out.push_back(e);
        file_sector += e.count;
    }
    return out;
}

// The raw lookups may have cached the directory before the write. Even a
// short write can change it, so refresh the layout on failure too.
bool write_sd_capture(const char* path, const std::vector<std::uint8_t>& bytes, Fat32File& layout, std::string& why) {
    std::FILE* file = std::fopen(path, "wb");
    const bool written = file && std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
    if (file) std::fclose(file);
    forget_sd_layout();
    return written && resolve_sd_file(path, layout, why) && !layout.fragments.empty();
}

static void gc_progress(const char* stage, int percent);

#if GC_SAVE_STATES
// The file a game's save state goes to, and its pieces on the card.
struct GcStateFile {
    std::vector<gc_state_piece> pieces;
    std::uint32_t sectors = 0;
};

const char* gc_state_result_name(std::uint32_t result) {
    switch (result) {
        case GC_STATE_OK: return "worked";
        case GC_STATE_NO_CARD_ACCESS: return "failed: the SD card did not take or give the data";
        case GC_STATE_NO_STATE: return "failed: the file held no finished state";
        case GC_STATE_OTHER_START:
            return "failed: the state was saved with another RiftWii version, or with other options, cheats or mods";
        case GC_STATE_OTHER_PROGRAM: return "failed: the state belongs to another of the disc's programs";
        case GC_STATE_TOO_BIG: return "failed: the state did not fit in its file";
        case GC_STATE_DAMAGED: return "failed: the state's file is damaged";
        case GC_STATE_NOT_READY: return "failed: the game never stood still long enough";
        case GC_STATE_REAL_CARD: return "failed: the game uses a real memory card";
        case GC_STATE_NEEDS_ROOM:
            return "failed: the game also uses the Wii's extra memory, which needs a larger file, made at the next start";
        default: return "ended in a way this version does not know";
    }
}

const char* gc_state_busy_name(std::uint32_t busy) {
    switch (busy) {
        case GC_STATE_BUSY_DISC: return "the disc or the SD card";
        case GC_STATE_BUSY_CARD: return "the memory card";
        case GC_STATE_BUSY_SOUND: return "the sound";
        case GC_STATE_BUSY_CONTROLLERS: return "the controllers";
        case GC_STATE_BUSY_GRAPHICS: return "the graphics chip";
        default: return "nothing";
    }
}

// Heartbeats as seconds, the way the log's sentences give them.
std::string gc_state_seconds(std::uint32_t beats) {
    char text[24];
    std::snprintf(text, sizeof(text), "%u.%u s", static_cast<unsigned>(beats / GC_STATE_BEATS_A_SECOND),
                  static_cast<unsigned>(beats % GC_STATE_BEATS_A_SECOND * 5));
    return text;
}

std::string gc_state_callers_text(const std::uint32_t (&calls)[GC_STATE_CALLS]) {
    std::string text;
    for (const std::uint32_t call : calls) {
        if (call == 0) break;
        char one[16];
        std::snprintf(one, sizeof(one), " %08x", static_cast<unsigned>(call));
        text += one;
    }
    return text.empty() ? " none" : text;
}

// One save or load, and how the game went on after it.
void log_gc_state_entry(std::uint32_t number, const gc_state_log_entry& entry, bool last, bool left) {
    const char* const action = entry.what >> 24 == GC_STATE_SAVE ? "save" : "load";
    const std::uint32_t result = entry.what >> 16 & 0xFF;
    const std::string at = gc_state_seconds(entry.at);
    if (result == GC_STATE_UNDER_WAY) {
        logf("GameCube: save state action %u, a %s %s after the start, never came to an end: the console froze or was "
             "switched off during it\n", static_cast<unsigned>(number), action, at.c_str());
        return;
    }
    logf("GameCube: save state action %u, a %s %s after the start, %s (%u KB in %u ms, after waiting %u ms for %s, the "
         "card's last error %d%s%s%s)\n", static_cast<unsigned>(number), action, at.c_str(), gc_state_result_name(result),
         static_cast<unsigned>(entry.data_bytes / 1024), static_cast<unsigned>(entry.ticks / 60750),
         static_cast<unsigned>(entry.waited / 60750), gc_state_busy_name(entry.what >> 8 & 0xFF),
         static_cast<int>(entry.error),
         (entry.what & GC_STATE_NOTE_CARD_REMOVED) != 0
             ? "; the memory card had changed, so the game was told it was pulled out"
             : "",
         (entry.what & GC_STATE_NOTE_MID_PICTURE) != 0 ? "; in the middle of a picture" : "",
         (entry.what & GC_STATE_NOTE_CHIP_RESET) != 0 ? "; the graphics chip had to be reset" : "");
    const char* end = "; then came the next action";
    if (last && left) end = "; then the game was left through RiftWii";
    else if (last) end = "; that is the last note, so the console froze for good, was switched off or was reset after it";
    if (entry.went_on == 0) {
        logf("GameCube:   the game was not seen going on after it%s\n", end);
        return;
    }
    logf("GameCube:   seen for %s after it, with %u controller reads (none for the last %s, at most %s in a row); the "
         "graphics chip stood still for the last %s, at most %s in a row%s\n",
         gc_state_seconds(entry.went_on).c_str(), static_cast<unsigned>(entry.pad_reads),
         gc_state_seconds(entry.pads_still).c_str(), gc_state_seconds(entry.pads_still_most).c_str(),
         gc_state_seconds(entry.drawing_still).c_str(), gc_state_seconds(entry.drawing_still_most).c_str(), end);
}

// Where the game stood when it had read no controller, or drawn nothing,
// for a while. A loading screen does that too: the entry tells.
void log_gc_state_still(const gc_state_still& still) {
    logf("GameCube: the game stood still %s after the start, after save state action %u: no controller read for %s, the "
         "graphics chip still for %s\n", gc_state_seconds(still.beats).c_str(), static_cast<unsigned>(still.action),
         gc_state_seconds(still.pads_still).c_str(), gc_state_seconds(still.drawing_still).c_str());
    logf("GameCube:   at %08x, lr %08x, msr %08x, thread %08x, called from%s\n", static_cast<unsigned>(still.pc),
         static_cast<unsigned>(still.lr), static_cast<unsigned>(still.msr), static_cast<unsigned>(still.thread),
         gc_state_callers_text(still.calls).c_str());
    logf("GameCube:   graphics chip %08x, its list read at %08x, written at %08x, %u bytes between, breakpoint %08x; "
         "interrupts %08x of %08x; sound %08x; disc %08x, error %d\n", static_cast<unsigned>(still.chip),
         static_cast<unsigned>(still.chip_list[0]), static_cast<unsigned>(still.chip_list[1]),
         static_cast<unsigned>(still.chip_list[2]), static_cast<unsigned>(still.chip_list[3]),
         static_cast<unsigned>(still.interrupts[0]), static_cast<unsigned>(still.interrupts[1]),
         static_cast<unsigned>(still.sound), static_cast<unsigned>(still.disc), static_cast<int>(still.error));
    for (const gc_state_thread& thread : still.threads) {
        if (thread.address == 0) break;
        logf("GameCube:   thread %08x: state %u, suspended %u, waits in %08x, at %08x, called from%s\n",
             static_cast<unsigned>(thread.address), static_cast<unsigned>(thread.state >> 16),
             static_cast<unsigned>(thread.state & 0xFFFF), static_cast<unsigned>(thread.queue),
             static_cast<unsigned>(thread.pc), gc_state_callers_text(thread.calls).c_str());
    }
}

// What the game's saves and loads came to the last time it ran, which only
// the state's file can tell (gc_statelog.h). Logged once. True if a save
// needed a larger file.
bool log_gc_state_file(std::FILE* file) {
    bool needs_room = false;
    gc_state_log log{};
    gc_state_still still{};
    const long at = GC_STATE_LOG_SECTOR * GC_STATE_SECTOR;
    static_assert(GC_STATE_STILL_SECTOR == GC_STATE_LOG_SECTOR + 1, "read one after the other");
    if (std::fseek(file, at, SEEK_SET) != 0 || std::fread(&log, 1, sizeof(log), file) != sizeof(log) ||
        std::fread(&still, 1, sizeof(still), file) != sizeof(still))
        return false;
    if (log.magic != GC_STATE_LOG_MAGIC || log.actions == 0) return false;
    const std::uint32_t kept = std::min<std::uint32_t>(log.actions, GC_STATE_LOG_ENTRIES);
    logf("GameCube: the last time this game ran with save states, %u save(s) and load(s) were asked for; here are the "
         "last %u\n", static_cast<unsigned>(log.actions), static_cast<unsigned>(kept));
    for (std::uint32_t number = log.actions - kept + 1; number != log.actions + 1; ++number) {
        const gc_state_log_entry& entry = log.entries[(number - 1) % GC_STATE_LOG_ENTRIES];
        log_gc_state_entry(number, entry, number == log.actions, log.left != 0);
        if ((entry.what >> 16 & 0xFF) == GC_STATE_NEEDS_ROOM) needs_room = true;
    }
    if (still.magic == GC_STATE_STILL_MAGIC) log_gc_state_still(still);
    const std::uint8_t cleared[2 * GC_STATE_SECTOR] = {};
    if (std::fseek(file, at, SEEK_SET) == 0) (void)std::fwrite(cleared, 1, sizeof(cleared), file);
    return needs_room;
}

// The state's file, made the first time at the size that holds any state:
// the game cannot make a file longer. An unfinished one is made again.
bool prepare_gc_state_file(const std::string& game_id, GcStateFile& out, std::string& why) {
    mkdir("sd:/riftwii/gc/states", 0777);
    const std::string path = "sd:/riftwii/gc/states/" + game_id + ".state";
    struct stat info;
    const bool found = stat(path.c_str(), &info) == 0;
    // A file that opens although its size could not be read is left alone:
    // it may hold a state.
    if (std::FILE* there = found ? nullptr : std::fopen(path.c_str(), "rb")) {
        std::fclose(there);
        why = "the size of its file could not be read";
        return false;
    }
    std::uint32_t file_bytes = GC_STATE_FILE_BYTES;
    bool usable = found && (info.st_size == static_cast<off_t>(GC_STATE_FILE_BYTES) ||
                            info.st_size == static_cast<off_t>(GC_STATE_FILE_BYTES_EXTRA));
    if (std::FILE* file = usable ? std::fopen(path.c_str(), "r+b") : nullptr) {
        if (info.st_size == static_cast<off_t>(GC_STATE_FILE_BYTES_EXTRA)) file_bytes = GC_STATE_FILE_BYTES_EXTRA;
        if (log_gc_state_file(file) && file_bytes != GC_STATE_FILE_BYTES_EXTRA) {
            // An older state in it goes: it is from before the game used
            // that memory, or from a RiftWii that did not know of it.
            file_bytes = GC_STATE_FILE_BYTES_EXTRA;
            usable = false;
        }
        std::fclose(file);
        forget_sd_layout();
    }
    if (!usable) {
        gc_progress("Making room for the save state", 27);
        std::vector<std::uint8_t> zeros;
        if (!try_resize(zeros, 0x10000)) {
            why = "there is not enough memory to make its file";
            return false;
        }
        std::FILE* file = std::fopen(path.c_str(), "wb");
        std::uint32_t left = file_bytes;
        while (file != nullptr && left != 0) {
            const std::uint32_t bytes = std::min<std::uint32_t>(left, zeros.size());
            if (std::fwrite(zeros.data(), 1, bytes, file) != bytes) break;
            left -= bytes;
        }
        const bool closed = file != nullptr && std::fclose(file) == 0;
        forget_sd_layout();
        if (left != 0 || !closed) {
            const rwp_host& host = plugin::host();
            if (RWP_HOST_HAS(&host, remove_path)) host.remove_path(path.c_str());
            forget_sd_layout();
            why = "the SD card has no room for its " + std::to_string(file_bytes >> 20) + " MB file";
            return false;
        }
        logf("GameCube: made %s (%u MB) for this game's save state\n", path.c_str(),
             static_cast<unsigned>(file_bytes >> 20));
    }
    Fat32File layout;
    if (!resolve_sd_file(path, layout, why)) return false;
    out.sectors = file_bytes / GC_STATE_SECTOR;
    std::uint32_t covered = 0;
    if (!try_reserve(out.pieces, layout.fragments.size())) {
        why = "its file is in too many pieces";
        return false;
    }
    for (const Fragment& fragment : layout.fragments) {
        if (covered == out.sectors) break;
        const auto count =
            static_cast<std::uint32_t>(std::min<std::uint64_t>(fragment.sector_count, out.sectors - covered));
        if (count == 0 || fragment.sector > UINT32_MAX - count) {
            why = "its file has an unusable piece";
            return false;
        }
        out.pieces.push_back({static_cast<std::uint32_t>(fragment.sector), count});
        covered += count;
    }
    if (covered != out.sectors) why = "its file's sector list is too short";
    return covered == out.sectors;
}

// What a save state has to have in common with the game it goes into. A
// state brings back all of MEM1, with RiftWii's hooks and the calls under
// way in RiftWii's code, so that code and everything it is placed by must
// be the same: another version, another option that changes the game's
// code, another memory card size. Two sums, as gc_state_card_sum's.
struct GcStateStart {
    std::uint32_t sums[2] = {GC_PACK_SUM_START, 0};

    void add(std::uint32_t word) {
        sums[0] = (sums[0] ^ word) * 0x01000193u;
        sums[1] = (sums[1] << 5 | sums[1] >> 27) + word;
    }
    void add(const std::uint8_t* bytes, std::size_t size) {
        std::size_t at = 0;
        for (; at + 4 <= size; at += 4) {
            std::uint32_t word;
            std::memcpy(&word, bytes + at, 4);
            add(word);
        }
        for (; at < size; ++at) add(bytes[at]);
        add(static_cast<std::uint32_t>(size));
    }
};
#endif  // GC_SAVE_STATES

// `source` is the RVZ's disc as open_gc_disc opened it (the plugin has no
// RTTI to ask a ByteSource what it is).
// `groups_name` names its group table's file (the game ID, and for a
// second disc a suffix: the two discs share the ID).
bool prepare_gc_rvz(const GcImage& image, const RvzDiscSource* source, const Fat32File& file,
                    const std::string& groups_name, GcRvzSetup& out, std::string& error) {
    if (source == nullptr) {
        error = "the RVZ was not opened as one";
        return false;
    }
    const RvzImage& rvz = source->image();
    if (rvz.head().iso_size > 0xFFFFFFFFull) {
        error = "the RVZ's disc is larger than a GameCube disc";
        return false;
    }
    if (!rvz.disc_runtime_table(out.table, error)) {
        error = "the RVZ's groups cannot be read during play: " + error;
        return false;
    }
    out.sizes = rvz_buffer_sizes(out.table);
    out.disc_bytes = static_cast<std::uint32_t>(rvz.head().iso_size);
    out.chunk_bytes = rvz.head().chunk_size;
    std::memcpy(out.header, rvz.head().disc_header.data(), sizeof(out.header));
    out.extents = extents_of(file);
    if (out.extents.size() > GC_RVZ_MAX_EXTENTS) {
        const char* drive = !image.usb_fragments.empty() ? "USB drive" : "SD card";
        error = "the RVZ is in " + std::to_string(out.extents.size()) + " pieces on the " + drive +
                ", more than the " + std::to_string(GC_RVZ_MAX_EXTENTS) +
                " RiftWii can follow during play: copy it to the " + drive + " again";
        return false;
    }
    // The group table, 8 bytes a group (gc_rvz.h), read from the card a
    // sector at a time during play.
    mkdir("sd:/riftwii", 0777);
    mkdir("sd:/riftwii/rvz", 0777);
    const std::string path = "sd:/riftwii/rvz/" + groups_name + ".groups";
    {
        std::FILE* f = std::fopen(path.c_str(), "wb");
        const bool written =
            f && std::fwrite(out.table.entries.data(), 1, out.table.entries.size(), f) == out.table.entries.size();
        if (f) std::fclose(f);
        if (!written) {
            error = "cannot write " + path;
            return false;
        }
    }
    forget_sd_layout();  // the raw lookups' folder listings predate it
    Fat32File groups;
    if (!resolve_sd_file(path, groups, error)) {
        error = path + ": " + error;
        return false;
    }
    out.table_extents = extents_of(groups);
    if (out.table_extents.size() > GC_RVZ_TABLE_EXTENTS) {
        error = path + " is in too many pieces on the SD card";
        return false;
    }
    logf("GameCube: %s, %u groups of %u KiB; group table %s (%u bytes, %u piece(s)), the RVZ in %u piece(s)\n",
         describe_rvz(rvz.head()).c_str(), static_cast<unsigned>(out.table.group_count),
         static_cast<unsigned>(out.chunk_bytes / 1024), path.c_str(),
         static_cast<unsigned>(out.table.entries.size()), static_cast<unsigned>(out.table_extents.size()),
         static_cast<unsigned>(out.extents.size()));
    return true;
}

// A two-disc game's second disc (runtime/gc/gc_disc.h), opened for the
// blob to change to: its runs (and RVZ reader), checked against disc 1's
// header (riftwii/gcdiscs.hpp). `on` false: one disc, as before.
struct GcSecondDisc {
    bool on = false;
    bool rvz = false;
    bool on_usb = false;
    std::string path;
    std::vector<std::uint8_t> boot;
    std::vector<GcRun> placed;
    GcRvzSetup rvz_setup;
};

// Any reason it cannot be used is logged, and the game starts with disc 1
// alone (it then stops where it asks for disc 2, as before).
void open_second_disc(const GcImage& image, const std::vector<std::uint8_t>& first_boot, std::uint32_t tgc_offset,
                      GcSecondDisc& out) {
    out = GcSecondDisc();
    if (image.disc2_path.empty()) return;
    auto refuse = [&image](const std::string& why) {
        logf("GameCube: %s is not used as disc 2: %s; the game stops where it asks for it\n",
             image.disc2_path.c_str(), why.c_str());
    };
    if (tgc_offset != 0) return refuse("the game is one packed in a TGC image on a bonus disc");
    GcImage disc2 = image;
    disc2.path = image.disc2_path;
    disc2.rvz = gc_image_name_is_rvz(disc2.path);
    disc2.usb_fragments = image.disc2_usb_fragments;
    disc2.usb_bytes = image.disc2_usb_bytes;
    const bool on_usb = !disc2.usb_fragments.empty();
    if (on_usb != !image.usb_fragments.empty()) return refuse("its pieces on the USB drive were not found");
    // The plain blob reads no RVZ; the RVZ one reads ISOs too.
    if (disc2.rvz && !image.rvz) return refuse("it is an RVZ and disc 1 an ISO: make both discs the same kind");
    std::string error;
    Fat32File file;
    if (on_usb) {
        file.entry.size = static_cast<std::uint32_t>(disc2.usb_bytes);
        file.fragments = disc2.usb_fragments;
    } else if (!resolve_sd_file(disc2.path, file, error)) {
        return refuse(error);
    }
    std::unique_ptr<ByteSource> disc;
    const RvzDiscSource* rvz_disc = nullptr;
    if (!open_gc_disc(disc2, disc, rvz_disc, error)) return refuse(error);
    std::vector<std::uint8_t> boot(kGcDiscHeaderBytes);
    if (!read_at(*disc, 0, boot.data(), boot.size())) return refuse("its header cannot be read");
    if (!gc_second_disc_matches(first_boot.data(), boot.data(), disc->size(), error)) return refuse(error);
    std::vector<GcRun> placed;
    const bool runs_ok = disc2.rvz ? gc_disc_runs_rvz(disc->size(), nullptr, placed, error)
                                   : gc_disc_runs(file.fragments, file.entry.size, nullptr, placed, error, on_usb);
    if (!runs_ok) return refuse(error);
    if (disc2.rvz && !prepare_gc_rvz(disc2, rvz_disc, file, image.id + ".disc2", out.rvz_setup, error))
        return refuse(error);
    out.on = true;
    out.rvz = disc2.rvz;
    out.on_usb = on_usb;
    out.path = disc2.path;
    out.boot = std::move(boot);
    out.placed = std::move(placed);
}

// The game's view of one disc as the blob's runs (gc_rt.h): `fst_source`
// is where the packs' FST (Fst runs) is kept.
void fill_gc_runs(gc_rt_run* runs, const std::vector<GcRun>& placed, std::uint32_t fst_source) {
    for (std::size_t i = 0; i < placed.size(); ++i) {
        const GcRun& r = placed[i];
        runs[i].disc = static_cast<std::uint32_t>(r.disc);
        runs[i].length = static_cast<std::uint32_t>(r.length);
        runs[i].skip = r.skip;
        if (r.kind == GcRun::Kind::Sd) {
            runs[i].kind = GC_RUN_SD;
            runs[i].source = static_cast<std::uint32_t>(r.sector);
        } else if (r.kind == GcRun::Kind::Usb) {
            runs[i].kind = GC_RUN_USB;
            runs[i].source = static_cast<std::uint32_t>(r.sector);
        } else if (r.kind == GcRun::Kind::Image) {
            runs[i].kind = GC_RUN_RVZ;
            runs[i].source = static_cast<std::uint32_t>(r.image_offset);
        } else if (r.kind == GcRun::Kind::Fst) {
            runs[i].kind = GC_RUN_MEM;
            runs[i].source = fst_source + static_cast<std::uint32_t>(r.fst_offset);
        } else {
            runs[i].kind = GC_RUN_ZERO;
            runs[i].source = 0;
        }
    }
}

// The buffers an RVZ reader decodes into (gc_rvz.h), shared by both discs
// of a two-disc game: each the larger of the two needs.
struct GcRvzBuffers {
    std::uint32_t dctx = 0;
    std::uint32_t stored = 0;
    std::uint32_t stored_bytes = 0;
    std::uint32_t slot[GC_RVZ_SLOTS] = {};
    std::uint32_t group_bytes = 0;
};

// An RVZ reader as the loader leaves it: `setup`'s RVZ on its buffers.
void fill_gc_rvz_reader(gc_rvz* reader, const GcRvzSetup& setup, const GcRvzBuffers& buffers, bool on_usb) {
    reader->magic = GC_RVZ_MAGIC;
    reader->disc_bytes = setup.disc_bytes;
    reader->chunk_bytes = setup.chunk_bytes;
    reader->group_count = setup.table.group_count;
    reader->stored_buffer = buffers.stored;
    reader->stored_bytes = buffers.stored ? buffers.stored_bytes : 0;
    reader->dctx_buffer = buffers.dctx;
    reader->dctx_bytes = buffers.dctx ? kGcRvzDecoderBytes : 0;
    for (std::uint32_t s = 0; s < GC_RVZ_SLOTS; ++s) {
        reader->slots[s].buffer = buffers.slot[s];
        reader->slots[s].buffer_bytes = buffers.group_bytes;
        reader->slots[s].group = GC_RVZ_NO_GROUP;
    }
    std::memcpy(reader->header, setup.header, sizeof(reader->header));
    reader->entry_sector = GC_RVZ_NO_GROUP;
    reader->table_extent_count = static_cast<std::uint32_t>(setup.table_extents.size());
    reader->extent_count = static_cast<std::uint32_t>(setup.extents.size());
    std::copy(setup.table_extents.begin(), setup.table_extents.end(), gc_rvz_table_extents(reader));
    reader->extents_on_usb = on_usb ? 1 : 0;  // the group table stays on the card
    std::copy(setup.extents.begin(), setup.extents.end(), reader->extents);
}

// The GameCube runtime blob (plain or RVZ) out of its zstd frame (Makefile.runtime).
bool unpack_gc_blob(const std::uint8_t* src, std::size_t src_size, std::vector<std::uint8_t>& out, std::string& error,
                    const char* what) {
    const unsigned long long bytes = ZSTD_getFrameContentSize(src, src_size);
    if (bytes == ZSTD_CONTENTSIZE_UNKNOWN || bytes == ZSTD_CONTENTSIZE_ERROR || bytes > (1u << 20)) {
        error = std::string("the ") + what + " in this build is damaged";
        return false;
    }
    out.resize(static_cast<std::size_t>(bytes));
    const std::size_t got = ZSTD_decompress(out.data(), out.size(), src, src_size);
    if (ZSTD_isError(got) || got != out.size()) {
        error = std::string("the ") + what + " in this build is damaged";
        return false;
    }
    return true;
}

// Cheats (riftwii/cheats.hpp), picked on the game page as for a Wii game:
// the Gecko code handler at kCodeHandlerAddress and the code list after it
// (to kCodeListEnd), in the GameCube's debugger area. Nothing of RiftWii's
// is there in a GameCube launch (the resident pieces sit outside the arena,
// the buffers in MEM2, the early exception stubs below 0x80000E00), no
// game section loads under kGameFloor, and the game's OS leaves the area
// alone. The handler runs at the end of the
// game's __VIRetraceHandler, once per frame, as in a Wii game.
//
// Some images come patched to run a code handler that Dolphin or another
// loader puts there: they branch to its entry themselves (a tester's
// Phantasy Star Online with Sylverant's patches, every frame from its
// first). With no cheats picked that entry would be empty memory, and the
// game crashed on its first frame (a program exception at 0x800018A8), so
// it gets a lone `blr` there; with cheats, the game's own branch is their
// hook.
struct GcCheats {
    std::vector<std::uint8_t> gct;      // empty: no cheats
    std::uint32_t hook = 0;             // the retrace handler's blr, or the game's own branch
    std::vector<std::uint8_t> handler;  // the code handler as placed (gc_handler_without_fpu)
    std::uint32_t builtin = 0;          // the game's own branch to the handler's entry (0: none)
    std::uint32_t builtin_word = 0;     // that branch, to check no patch of ours took it
};

// The code handler for a GameCube game: the Gecko handler with its FPU use
// taken out. As shipped it turns MSR[FP] on at its start, saves f2 and f3,
// and leaves FP on when it returns. Hooked at the end of the GameCube SDK's
// __VIRetraceHandler, in the OS's interrupt context, that crashed Luigi's
// Mansion on a real Wii at its first retraces with any code on, even one
// plain 04 write (an ISI at 0; with the MSR put back at its end, a hang);
// without the FP enable and the f2/f3 save and restore it boots and the
// codes apply (Jack's Wii, 18 Oct, sd:/riftwii/gc/cheatnofp of a test
// build). Dolphin showed neither. The handler's only other FPU use is the
// float add and multiply of the register operation codes (86/88 with
// operation 9 or A): those now skip to the end of the operation, so such a
// code does nothing in a GameCube game instead of raising an FP-unavailable
// exception in the interrupt. False, with `why`, when the handler is not
// the one these words were found in.
static bool gc_handler_without_fpu(std::vector<std::uint8_t>& image, std::string& why) {
    // Each instruction's place; it must be there exactly once.
    const auto find_once = [&](std::uint32_t w, std::size_t& at) {
        std::size_t found = 0;
        for (std::size_t i = 0; i + 4 <= image.size(); i += 4) {
            if (be32(image.data() + i) != w) continue;
            at = i;
            ++found;
        }
        return found == 1;
    };
    constexpr std::uint32_t kNop = 0x60000000;
    struct Taken {
        std::uint32_t word;
        const char* what;
    };
    const Taken taken[] = {
        {0x7F400124, "mtmsr r26 (FP on)"},
        {0xD8410098, "stfd f2,152(r1)"},
        {0xD86100A0, "stfd f3,160(r1)"},
        {0xC8410098, "lfd f2,152(r1)"},
        {0xC86100A0, "lfd f3,160(r1)"},
    };
    std::size_t places[5];
    for (std::size_t i = 0; i < 5; ++i) {
        if (!find_once(taken[i].word, places[i])) {
            why = std::string("the code handler is not the one RiftWii knows (") + taken[i].what + ")";
            return false;
        }
    }
    std::size_t float_load = 0, float_store = 0;
    if (!find_once(0xC05A0000, float_load) || !find_once(0xD05A0000, float_store) || float_store <= float_load) {
        why = "the code handler is not the one RiftWii knows (its float operations)";
        return false;
    }
    for (std::size_t place : places) put_be32(image.data() + place, kNop);
    // lfs f2,0(r26) becomes a branch past stfs f2,0(r26).
    put_be32(image.data() + float_load, 0x48000000 | static_cast<std::uint32_t>(float_store + 4 - float_load));
    return true;
}

// IOS's globals area and the most of the function there that may run from
// a copy (move_out_of_ios): a hook in it would be undone or left behind.
constexpr std::uint32_t kIosAreaStart = 0x80003100;
constexpr std::uint32_t kIosAreaEnd = kIosCounter + kMovedBytes;

// The launch's cheats and where their hook goes, looked for in the game's
// code before any patch of ours. False, with `why`, when they stay off.
static bool plan_gc_cheats(const Code& code, const GcLaunchExtras& extras, GcCheats& out, std::string& why) {
    out = GcCheats{};
    const auto text = code.ranges();
    out.builtin = find_builtin_handler_branch(text);
    if (out.builtin != 0) {
        for (const CodeRange& r : text) {
            if (out.builtin < r.address || out.builtin - r.address + 4 > r.size) continue;
            const std::uint8_t* at = r.bytes + (out.builtin - r.address);
            out.builtin_word = be32(at);
        }
        logf("Codes: the game branches to a code handler's entry (0x%08x) itself, at 0x%08x (an image patched "
             "to run one): the picked cheats' handler goes there, or a return when no cheats run\n",
             kCodeHandlerEntry, out.builtin);
    }
    if (extras.cheat_gct.empty()) return true;
    // A code build's gameconfig.txt (Project+) is for Wii games: its list
    // place and hook type mean nothing here.
    if (extras.code_build_codes) {
        why = "a code build's own codes are not supported for GameCube games";
        return false;
    }
    // The handler's file ends with the first 8 bytes of its own (empty)
    // code list, at kCodeListAddress: the list written there replaces them.
    if (extras.code_handler_bytes > kCodeListEnd - kCodeHandlerAddress) {
        why = "the code handler is larger than the debugger area";
        return false;
    }
    const std::uint32_t room = kCodeListEnd - kCodeListAddress;
    if (extras.cheat_gct.size() > room) {
        why = "the codes need " + std::to_string(extras.cheat_gct.size()) + " bytes and the code list holds " +
              std::to_string(room) + " (up to 0x80003000, where IOS's globals start); pick fewer cheats";
        return false;
    }
    // The game's own branch runs the handler already: a second hook at the
    // retrace handler's end would run the codes twice a frame.
    const std::uint32_t hook = out.builtin != 0 ? out.builtin : find_gc_cheat_hook(text);
    if (hook == 0) {
        why = "the game's video retrace handler was not found, so there is nowhere to run them from";
        return false;
    }
    if (hook >= kIosAreaStart && hook < kIosAreaEnd) {
        why = "the cheats' hook is in IOS's globals area, where RiftWii moves code";
        return false;
    }
    std::vector<std::uint8_t> handler(extras.code_handler, extras.code_handler + extras.code_handler_bytes);
    if (!gc_handler_without_fpu(handler, why)) return false;
    out.gct = extras.cheat_gct;
    out.hook = hook;
    out.handler = std::move(handler);
    return true;
}

// The branch to the handler, into the staged code, once every other patch
// is in: false, with `why`, when one of them took the hook's word.
static bool hook_gc_cheats(Code& code, const GcCheats& cheats, std::string& why) {
    if (cheats.builtin != 0) {
        if (code.at(cheats.builtin) != cheats.builtin_word) {
            why = "another of RiftWii's patches changed the game's own branch to the code handler";
            return false;
        }
        return true;
    }
    constexpr std::uint32_t kBlr = 0x4E800020;
    if (code.at(cheats.hook) != kBlr) {
        why = "another of RiftWii's patches changed the end of the game's video retrace handler";
        return false;
    }
    const std::uint32_t jump = encode_b(cheats.hook, kCodeHandlerEntry);
    if (jump == 0) {
        why = "the code handler is out of a branch's reach from the game's video retrace handler";
        return false;
    }
    code.put(cheats.hook, jump);
    return true;
}

// The handler and the list into the debugger area: after the jump's clear
// of low memory, before the game runs.
static void place_gc_cheats(const GcCheats& cheats, const std::string& game_id) {
    std::uint8_t* handler = reinterpret_cast<std::uint8_t*>(kCodeHandlerAddress);
    std::memcpy(handler, cheats.handler.data(), cheats.handler.size());
    // Its first bytes hold the game's ID, where cheat tools look for it.
    std::memcpy(handler, game_id.data(), std::min<std::size_t>(6, game_id.size()));
    void* list = reinterpret_cast<void*>(kCodeListAddress);
    std::memset(list, 0, kCodeListEnd - kCodeListAddress);
    std::memcpy(list, cheats.gct.data(), cheats.gct.size());
    ICInvalidateRange(handler, kCodeListEnd - kCodeHandlerAddress);
}

// No cheats, but the game branches to the handler's entry itself: a
// return there, so its branch does nothing (a `b` from a function's end
// returns to that function's caller, a `bl` to the instruction after it).
static void place_gc_handler_return() {
    constexpr std::uint32_t kBlr = 0x4E800020;
    store32(kCodeHandlerEntry, kBlr);
    ICInvalidateRange(reinterpret_cast<void*>(kCodeHandlerEntry), 4);
}

// The packs' <memory> patches worked out against the game as it stands,
// RiftWii's own changes to its code made (riftwii/gcmempatch.hpp): they
// may write in MEM1 below `top_reserved`, except in the bottom reservation
// and its arena bounds, or in the code handler's area when it is in use.
// A patch that writes elsewhere stops the launch before any are applied.
static bool plan_pack_memory(const Dol& dol, const std::vector<MemoryPatch>& patches, std::uint32_t top_reserved,
                             const GcMem1Plan& mem1, const GcCheats& cheats, std::vector<GcMemoryWrite>& writes,
                             std::string& error) {
    std::vector<GcStagedSection> sections;
    for (const Section& s : dol.text) sections.push_back(GcStagedSection{s.address, s.data(), s.size()});
    for (const Section& s : dol.data) sections.push_back(GcStagedSection{s.address, s.data(), s.size()});
    std::vector<MemoryRegion> writable{{0x80000000u, top_reserved - 0x80000000u}};
    std::vector<MemoryRegion> exclusions;
    if (mem1.arena_lo != 0) {
        exclusions.push_back({mem1.bottom_start, mem1.arena_lo - mem1.bottom_start});
        exclusions.push_back({0x80000030, 8});
    }
    if (!cheats.gct.empty()) {
        exclusions.push_back(MemoryRegion{kCodeHandlerAddress, kCodeListEnd - kCodeHandlerAddress});
    } else if (cheats.builtin != 0) {
        exclusions.push_back(MemoryRegion{kCodeHandlerEntry, 4});
    }
    writable = subtract_memory_regions(writable, exclusions);
    std::vector<std::string> notes;
    const bool ok = plan_gc_memory_writes(patches, sections, writable, writes, notes, error);
    for (const std::string& note : notes) logf("Packs: %s\n", note.c_str());
    if (!ok) {
        error = "a pack's memory patch: " + error;
        return false;
    }
    logf("Packs: %u memory patch(es) come to %u write(s), made as the game starts\n",
         static_cast<unsigned>(patches.size()), static_cast<unsigned>(writes.size()));
    return true;
}

// The writes, into the game's memory at the hand-over, after RiftWii's
// own: the log is closed by then.
static void write_pack_memory(const std::vector<GcMemoryWrite>& writes) {
    for (const GcMemoryWrite& w : writes) {
        void* at = reinterpret_cast<void*>(w.address);
        std::memcpy(at, w.bytes.data(), w.bytes.size());
        ICInvalidateRange(at, w.bytes.size());
    }
}

// The Wii Remotes' map for this game (riftwii/gccontrols.hpp): the
// built-in one, then sd:/riftwii/gc/controls/default.txt and the game's
// own file over it, each line said in the log when it could not be used.
static void load_gc_controls(const std::string& game_id, gc_map& map) {
    gc_controls_default(map);
    for (const std::string& path : gc_controls_paths(game_id)) {
        std::FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) continue;
        // One byte more than a file may have, so a larger one is seen as such.
        std::string text(kMaxGcControlsFile + 1, '\0');
        text.resize(std::fread(&text[0], 1, text.size(), f));
        std::fclose(f);
        const std::string name = path.substr(path.rfind('/') + 1);
        std::vector<std::string> notes;
        const std::size_t changed = gc_controls_apply(text, name, map, notes);
        for (const std::string& note : notes) logf("GameCube controls: %s\n", note.c_str());
        logf("GameCube controls: %s read, %u button(s) changed\n", path.c_str(), static_cast<unsigned>(changed));
    }
    static const char* const kKindNames[GC_MAP_KINDS] = {"held sideways", "with a Nunchuk", "a Classic Controller"};
    for (std::uint32_t kind = 0; kind < GC_MAP_KINDS; ++kind)
        if (gc_map_wants_shake(&map, kind))
            logf("GameCube controls: shaking the Wii Remote (%s) presses %s\n", kKindNames[kind],
                 gc_controls_describe(map.to[kind][GC_IN_SHAKE]).c_str());
}

// The launch screen's stage and bar (RiftWii's ProgressStage), from a
// loader that has them: without it the bar stood still at 3% for the
// whole of a GameCube launch, then jumped to the game.
static void gc_progress(const char* stage, int percent) {
    const rwp_host& host = plugin::host();
    if (RWP_HOST_HAS(&host, progress) && host.progress != nullptr) host.progress(stage, percent);
}

static void record_card_connection(const std::string& path, bool connected) {
    if (path.empty()) return;

    // A folder at the record's path must never be removed by the host.
    struct stat info;
    const bool exists = stat(path.c_str(), &info) == 0;
    if (exists && !S_ISREG(info.st_mode)) return;

    const bool updated = connected ? !exists || plugin::host().remove_path(path.c_str()) == 0
                                   : gc_card_off_write(path, GcCardOffRecord::New);
    if (!updated) {
        logf("GameCube: the memory card warning could not be %s at %s.\n", connected ? "cleared" : "saved",
             path.c_str());
    }
}

bool LaunchGcNative(const GcImage& image, const GcOverlayPlan* pack, const GcLaunchExtras& extras, std::string& error,
                     std::uint32_t* error_code) {
#if !GC_NETPLAY
    if (extras.netplay_role != 0) {
        error = "RiftPlay needs RiftWii's gcnet add-on.";
        return false;
    }
#endif
    // Real card in slot B keeps the game's own SD card in slot A, so it
    // counts too (DeepSeek on #666); only the modes with a real card as
    // slot A, and a card used in place from another loader, do not.
    const bool uses_sd_card = !image.real_card && !image.real_card_b_as_a && image.external_card == nullptr;
    const std::uint32_t card_bytes = image.external_card == nullptr ? GC_CARD_BYTES
        : image.external_card_bytes;
    const std::uint32_t dirty_bytes = GC_CARD_FILE_SECTORS / 8;
    const std::uint32_t dirty_addr = GC_CARD_IMAGE + std::max<std::uint32_t>(GC_CARD_BYTES, card_bytes);
    // The plugin runs to the jump from its arena at the top of MEM2: never
    // inside what the launch writes there (the card's image, the blob's
    // buffers, the RVZ's and the Reset restart's copy of MEM1).
    if (!plugin_clear_of(GC_CARD_IMAGE, kGcRestartEnd, error)) return false;
    // Test presses for Dolphin runs with no controller to press with
    // (sd:/riftwii/gc/test/press), read while the card is still the file
    // system's (before it is opened raw). The test switches are files in
    // sd:/riftwii/gc/test/, a folder of their own, away from the player's
    // cards, saves and controls, so a copied folder cannot set one.
    struct stat st_press;
    // The switches that act for the player (presses, the way back, crashes,
    // a Reset, a program or disc change, rumble, the music alone) are in test
    // builds only (make TEST=1), as the test remote is (#506) and autorun is:
    // in a release build a file left from a test run, or one a pack's zip put
    // on the card, is named in boot.log and ignored. The others only trace or
    // leave one of RiftWii's hooks off, for testers' runs on a Wii.
#ifdef RT_TEST_BUILD
    constexpr bool kPlayerTestSwitches = true;
#else
    constexpr bool kPlayerTestSwitches = false;
#endif
    std::string ignored_test_switches;
    const auto player_test_switch = [&](const char* name) {
        const std::string path = std::string("sd:/riftwii/gc/test/") + name;
        if (stat(path.c_str(), &st_press) != 0) return false;
        if (kPlayerTestSwitches) return true;
        ignored_test_switches += ignored_test_switches.empty() ? "" : ", ";
        ignored_test_switches += name;
        return false;
    };
    const bool test_presses = player_test_switch("press");
    const bool test_card_off = uses_sd_card && player_test_switch("cardoff");
    // Repeated traces add SD traffic. Enable them only for a diagnostic
    // run, never as part of normal controller polling.
    // Netplay doesn't turn it on: its mismatch report has its own file
    // (CodeRabbit on #798).
    const bool test_trace = stat("sd:/riftwii/gc/test/trace", &st_press) == 0;
    const bool test_sd_slow = stat("sd:/riftwii/gc/test/sd_slow", &st_press) == 0;
    // A test of the way back (gc_rt.h's GC_FLAG_LEAVE).
    const bool test_leave = player_test_switch("leave");
    // And of the crash screen (GC_FLAG_CRASH).
    const bool test_crash = player_test_switch("crash");
    // And of it on a blanked screen (GC_FLAG_CRASH_BLACK).
    const bool test_crash_black = player_test_switch("crashblack");
    // And of disc audio streaming: the music alone, to compare it with an
    // offline decode (GC_FLAG_STREAM_ONLY).
    const bool test_stream_only = player_test_switch("streamonly");
    // And of the restart: two Reset presses (GC_FLAG_RESET_TEST).
    const bool test_reset = player_test_switch("reset");
    // And of the save states: a save, then loads (GC_FLAG_STATE_TEST).
    const bool test_state = player_test_switch("state");
    // And of a program switch, in a game that has none (gc_on_boot_dol).
    const bool test_exec = player_test_switch("exec");
    // And of the GameCube Broadband Adapter on EXI channel 0, device 2
    // (gc_bba.h, docs/GCNET.md).
    const bool test_bba = !extras.netplay_role && player_test_switch("bba");
    // And of a two-disc game's change, in a game that never asks for one
    // (GC_FLAG_DISC_TEST): on only when there is a second disc.
    const bool test_disc_change = player_test_switch("discchange");
    // And of 16:9's hook without the widening (GC_FLAG_WIDEN).
    const bool test_no_widen = stat("sd:/riftwii/gc/test/nowiden", &st_press) == 0;
    // And of the ARAM addresses left as the SDK gives them in any game
    // (sd:/riftwii/gc/test/keeparam), as gc_keeps_aram_addresses does for its
    // list: tells whether a game's crash comes from the raised addresses
    // without a build for it.
    const bool test_keep_aram = stat("sd:/riftwii/gc/test/keeparam", &st_press) == 0;
    // And of the Wii Remotes' map with no remote to press (a test run
    // cannot press Dolphin's emulated one): a made-up remote instead
    // (gc_bt.h's gc_bt_fake).
    const bool test_fake_remote = player_test_switch("fakeremote");
    // The same with a made-up Wii U Pro Controller (Dolphin has none), in
    // its own report layout (gc_pro.h); it takes the test remote's place.
    const bool test_fake_pro = player_test_switch("fakepro");
    const bool test_rumble = player_test_switch("rumbletest");
    // And of the picture with fewer of RiftWii's hooks, for colours that
    // came out wrong on a Wii through HDMI (18 Oct): VIConfigure as the
    // game made it, and PADControlMotor not hooked (the only hook the
    // build that showed it added since the one that did not).
    const bool test_no_vi_hook = stat("sd:/riftwii/gc/test/novihook", &st_press) == 0;
    const bool test_no_motor = stat("sd:/riftwii/gc/test/nomotor", &st_press) == 0;
    // And of the PAD sampling stand-in in Dolphin, which raises the SI's
    // polling interrupt even with its GameCube ports empty: the blob keeps
    // that interrupt off, as a Wii with no GameCube controller never raises
    // it (gc_sample_tick).
    const bool test_no_si_sample = stat("sd:/riftwii/gc/test/nosisample", &st_press) == 0;
    // And of the Wii's video encoder at the hand-over, for the same colours
    // (red and blue swapped, in 480p only so far): set in NTSC 480p even
    // for a game without 480p, set in NTSC 480i even for one with it (the
    // hand-over of earlier builds), or left as the menu set it.
    const bool test_handover_480p = stat("sd:/riftwii/gc/test/handover480p", &st_press) == 0;
    const bool test_handover_480i = stat("sd:/riftwii/gc/test/handover480i", &st_press) == 0;
    const bool test_ave_keep = stat("sd:/riftwii/gc/test/avekeep", &st_press) == 0;
    // Diagnostics for real-Wii hangs (Super Monkey Ball, GMBE8P / GM2E8P):
    // leave the DSP sound program unpatched, let ARAM DMA interrupts fire
    // immediately without the hold-back alarm, or skip Wii Remote Bluetooth
    // polling during the game.
    const bool test_no_dsp_patch = stat("sd:/riftwii/gc/test/nodsppatch", &st_press) == 0;
    const bool test_no_ar_hold = stat("sd:/riftwii/gc/test/noarhold", &st_press) == 0;
    const bool test_no_bt = stat("sd:/riftwii/gc/test/nobt", &st_press) == 0;
    // The first GameCube line of boot.log names every test switch that is
    // on, so a log from a run with one set (say a copied sd:/riftwii/gc/test/
    // folder) cannot be mistaken for a player's.
    std::string switches;
    const struct {
        bool on;
        const char* name;
    } test_switches[] = {{test_presses, "press"},
#ifdef RT_TEST_BUILD
                         {test_card_off, "cardoff"},
#endif
                         {test_sd_slow, "sd_slow"},
                         {test_trace, "trace"},
                         {test_leave, "leave"},
                         {test_crash, "crash"},
                         {test_crash_black, "crashblack"},
                         {test_stream_only, "streamonly"},
                         {test_no_widen, "nowiden"},
                         {test_keep_aram, "keeparam"},
                         {test_fake_remote, "fakeremote"},
                         {test_fake_pro, "fakepro"},
                         {test_rumble, "rumbletest"},
                         {test_no_vi_hook, "novihook"},
                         {test_no_motor, "nomotor"},
                         {test_no_si_sample, "nosisample"},
                         {test_handover_480p, "handover480p"},
                         {test_handover_480i, "handover480i"},
                         {test_ave_keep, "avekeep"},
                         {test_no_dsp_patch, "nodsppatch"},
                         {test_no_ar_hold, "noarhold"},
                         {test_no_bt, "nobt"},
                         {test_reset, "reset"},
                         {test_state, "state"},
                         {test_exec, "exec"},
                         {test_disc_change, "discchange"},
                         {test_bba, "bba"}};
    for (const auto& test_switch : test_switches) {
        if (!test_switch.on) continue;
        switches += switches.empty() ? " [test switches: " : ", ";
        switches += test_switch.name;
    }
    if (!switches.empty()) switches += "]";
    logf("GameCube (native): %s (%s)%s\n", image.id.c_str(), image.path.c_str(), switches.c_str());
    if (!ignored_test_switches.empty())
        logf("GameCube: sd:/riftwii/gc/test/ has %s, which only test builds (make TEST=1) obey; ignored.\n",
             ignored_test_switches.c_str());
    gc_progress("Reading the game", 10);
    // What the Wii Remotes' buttons press, from the player's files.
    gc_map controls;
    load_gc_controls(image.id, controls);
    const bool rvz = image.rvz;
    const bool on_usb = !image.usb_fragments.empty();  // the image itself (packs may be on the drive too)
    Fat32File file;
    if (on_usb) {
        // On the USB drive: its pieces as the menu found them, before the
        // reload into the d2x cIOS whose /dev/usb2 reads them now.
        file.entry.size = static_cast<std::uint32_t>(image.usb_bytes);
        file.fragments = image.usb_fragments;
        logf("GameCube: the image is on the USB drive (d2x's /dev/usb2 fd %d), in %u piece(s)\n",
             static_cast<int>(image.usb_fd), static_cast<unsigned>(file.fragments.size()));
    } else if (!resolve_sd_file(image.path, file, error)) {
        return false;
    }
    // The disc: the image file itself, or the disc an RVZ holds.
    std::unique_ptr<ByteSource> disc;
    const RvzDiscSource* rvz_disc = nullptr;
    if (!open_gc_disc(image, disc, rvz_disc, error)) return false;
    const ByteSource& f = *disc;
    // A game packed in a TGC image (a bonus disc's menu started it, and
    // exec.txt named the TGC's offset). Zero again below when no TGC the
    // disc has starts there: the disc's own program then starts.
    std::uint32_t tgc_offset = image.tgc_offset;
    // The packs were made for the disc's own FST, not the TGC's.
    if (tgc_offset != 0 && pack != nullptr) {
        logf("GameCube: the packs are left off for the game packed in a TGC image: they change the disc's own files\n");
        pack = nullptr;
    }
    // The game's view of the disc: the image, then the packs' window
    // (gcoverlay.hpp) when there are packs. An RVZ's bytes are read from it
    // by their offset in the image (the blob's RVZ build).
    std::vector<GcRun> placed;
    if (rvz) {
        if (!gc_disc_runs_rvz(disc->size(), pack, placed, error)) return false;
    } else if (!gc_disc_runs(file.fragments, file.entry.size, pack, placed, error, on_usb)) {
        return false;
    }
    GcRvzSetup rvz_setup;
    if (rvz && !prepare_gc_rvz(image, rvz_disc, file, image.id, rvz_setup, error)) return false;

    std::vector<std::uint8_t> boot(0x440), bi2(kBi2Bytes);
    Dol dol;
    bool ok = read_at(f, 0, boot.data(), boot.size()) && read_at(f, 0x440, bi2.data(), bi2.size());
    if (!ok) error = "cannot read " + image.path;
    // A game packed in a TGC image: its own boot.bin, BI2, program and
    // FST, from the TGC, with the FST's files where they are on the disc.
#if GC_PROGRAMS
    GcTgc tgc;
    std::vector<std::uint8_t> tgc_fst;
    if (ok && tgc_offset != 0) {
        const std::vector<std::uint8_t> disc_boot = boot;  // the disc's own, for its FST
        std::string tgc_error;
        if (!open_gc_tgc(f, disc_boot, tgc_offset, tgc, boot, bi2, tgc_fst, tgc_error)) {
            // exec.txt named no TGC the disc has (a hand-made or stale
            // file, or another disc's): the disc starts as itself, its
            // menu back on screen, rather than stopping. boot and BI2 are
            // the disc's again, as open_gc_tgc may have half-filled them
            // with the packed disc's (whose FST size is unchecked).
            logf("GameCube: no game packed in a TGC image started: %s; the disc's own program starts instead\n",
                 tgc_error.c_str());
            tgc_offset = 0;
            tgc = GcTgc();
            tgc_fst.clear();
            boot = disc_boot;
            ok = read_at(f, 0x440, bi2.data(), bi2.size());
            if (!ok) error = "cannot read " + image.path;
        }
    }
    // The game that runs, for the per-game lists (gxpatches.hpp and the
    // like): a game packed in a TGC image is its own game, not the bonus
    // disc's menu. The Mario Party 5 demo on the Mario Kart: Double Dash!!
    // Bonus Disc stopped with a sound error on a black screen, as GP5 is
    // listed to keep the SDK's ARAM addresses but the disc is PM4E01.
    std::string game_id = image.id;
    if (ok && tgc_offset != 0) {
        const std::string packed_id(reinterpret_cast<const char*>(boot.data()), 6);
        const bool printable = std::all_of(packed_id.begin(), packed_id.end(),
                                           [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z'); });
        if (printable) {
            game_id = packed_id;
            logf("GameCube: %s's own fixes apply to the packed game (the disc is %s)\n", game_id.c_str(),
                 image.id.c_str());
        }
    }
    // A switch to another program on the disc (gc_on_boot_dol): that one,
    // with its arguments in BI2 where its start-up code reads them.
    const std::uint32_t dol_offset = image.exec && image.exec_dol != 0 ? image.exec_dol : be32(&boot[0x420]);
    if (ok && image.exec)
        logf("GameCube: the program at disc offset 0x%08x (the game switched to it; the disc's own is at 0x%08x), "
             "%u argument(s), restart code 0x%08x\n",
             static_cast<unsigned>(dol_offset), static_cast<unsigned>(be32(&boot[0x420])),
             static_cast<unsigned>(image.exec_args.size()), static_cast<unsigned>(image.exec_restart));
    ok = ok && read_dol(f, dol_offset, dol, error);
    if (ok && image.exec && !gc_pack_exec_args(bi2, image.exec_args)) {
        error = "the program's arguments do not fit where the game reads them";
        ok = false;
    }
    // A game from a TGC image gets the arguments its menu gave it
    // (gc_on_tgc_read copies them), in the TGC's own BI2 where the game's
    // start-up code reads them. Not when no TGC game started: the disc's
    // menu takes none.
    if (ok && tgc_offset != 0 && !image.exec_args.empty()) {
        if (gc_pack_exec_args(bi2, image.exec_args)) {
            logf("GameCube: the game packed in the TGC image gets the %u argument(s) its menu gave it\n",
                 static_cast<unsigned>(image.exec_args.size()));
        } else {
            error = "the arguments the bonus disc's menu gave its game do not fit where the game reads them";
            ok = false;
        }
    }
#else
    std::string game_id = image.id;
    const std::uint32_t dol_offset = be32(&boot[0x420]);
    ok = ok && read_dol(f, dol_offset, dol, error);
#endif
    // With packs, the header and FST are the plan's (the files moved to
    // its window), and the game reads that FST from memory.
    if (pack) std::copy(pack->header.begin(), pack->header.end(), boot.begin() + 0x420);
    const auto fail_read = [&]() {
        // ByteSource reports only success or failure; keep the RVZ reader's
        // reason for any failed header, program or FST read.
        const std::string why = rvz_disc ? rvz_disc->image().last_error() : std::string();
        if (!why.empty()) error += " (the RVZ: " + why + ")";
        return false;
    };
    // A failed read may leave an empty or partial header. Preserve its
    // error before interpreting those bytes or allocating the FST.
    if (!ok) return fail_read();
    const std::uint32_t fst_size = be32(&boot[0x428]);
    // The game keeps the entire FST in MEM1; reject a corrupt size before
    // letting the disc header choose an allocation in the loader's heap.
    if (fst_size == 0 || fst_size > 0x01800000u) {
        error = "the game's FST is empty or larger than MEM1";
        logf("GameCube: %s\n", error.c_str());
        return false;
    }
    std::uint32_t fst_max = std::max(be32(&boot[0x42C]), fst_size);
    // The room for the FST is MEM1 too. Past it, the layout below wraps:
    // for a libogc game an FST address of 0 with an arena top that
    // passes the loader's checks.
    if (fst_max > 0x01800000u) {
        error = "the game's FST room is larger than MEM1";
        logf("GameCube: %s\n", error.c_str());
        return false;
    }
    std::vector<std::uint8_t> fst(fst_size);
    if (pack) {
        fst = pack->fst;
#if GC_PROGRAMS
    } else if (tgc_offset != 0) {
        fst = tgc_fst;
#endif
    } else if (ok && (fst.empty() || !read_at(f, be32(&boot[0x424]), fst.data(), fst.size()))) {
        error = "cannot read the game's FST";
        ok = false;
    }
    if (!ok) return fail_read();
    // A two-disc game's second disc. The game reads its FST into the same
    // room as disc 1's, which grows to hold the larger with MEM1's layout
    // below (the SDK refuses a disc whose FST is larger than the room
    // 0x8000003C gives).
    GcSecondDisc second;
    open_second_disc(image, boot, tgc_offset, second);


    Code code(dol.text);
    const std::uint32_t line_end = kIosCounter + 28;
    const std::uint32_t loaded_counter = code.at(kIosCounter);
    const std::uint32_t loaded_end = code.at(line_end);
    DvdLow low;
    if (!find_dvd_low(code, low, error)) return false;
#if GC_TRIFORCE
    // A Triforce arcade game: the arcade SDK's functions that talk to its
    // boards (riftwii/gctriforce.hpp), found while the code is the game's own.
    GcTriforceFunctions triforce;
    if (low.triforce) triforce = find_gc_triforce_functions(code.ranges());
    const bool triforce_on = low.triforce && triforce.complete();
#endif
    // The cheats' hook, found while the code is still the game's own.
    GcCheats cheats;
    std::string cheats_off;
    if (!plan_gc_cheats(code, extras, cheats, cheats_off)) logf("Codes are off: %s\n", cheats_off.c_str());
    if (const unsigned changed = ori_to_addi(code))
        logf("GameCube: the game ORs its hardware registers' offsets in (another compiler's code): %u ori "
             "made the addi that give the same value, so the searches below find their places\n",
             changed);
    // A libogc game (gc_rt.h, "libogc"): its disc is answered at the DI's
    // registers instead of through DVDLow hooks.
    std::uint32_t ogc_di_handler = 0, ogc_create_alarm = 0;
    std::vector<std::uint32_t> di_starts;
    const bool ogc = is_ogc_set_alarm(code, low.set_alarm);
    if (ogc) {
        if (!find_ogc_di_irq(code, ogc_di_handler, ogc_create_alarm)) {
            error = "the game is built on libogc, and its DI interrupt handler was not found";
            return false;
        }
        di_starts = find_di_starts(code);
        if (di_starts.empty() || di_starts.size() > GC_DI_SITES) {
            error = "the game is built on libogc, and its DI command starts were not found (" +
                    std::to_string(di_starts.size()) + ")";
            return false;
        }
        logf("GameCube: the game is built on libogc: SYS_SetAlarm 0x%08x, SYS_CreateAlarm 0x%08x, DI interrupt "
             "handler 0x%08x, %u DI command start(s) answered at the DI's registers instead of DVDLow hooks\n",
             low.set_alarm, ogc_create_alarm, ogc_di_handler, static_cast<unsigned>(di_starts.size()));
    }
    gc_progress("Making room for the game", 25);
    logf("GameCube: DVDLowRead 0x%08x, Seek 0x%08x, ReadDiskID 0x%08x, Inquiry 0x%08x, StopMotor 0x%08x, "
         "RequestError 0x%08x, AudioStream 0x%08x, AudioStatus 0x%08x, AudioConfig 0x%08x, Reset 0x%08x, "
         "OSSetAlarm 0x%08x\n",
         low.read, low.seek, low.disk_id, low.inquiry, low.stop_motor, low.request_error, low.audio_stream,
         low.audio_status, low.audio_config, low.reset, low.set_alarm);

    // Where RiftWii's part usually goes. MEM1's top, as the apploader leaves it:
    // the FST, then (ours) the blob with its context, the code moved from
    // IOS's counter, the ARAM stubs, the memory card's struct and the way
    // back's block, packed around the DI registers' stand-in
    // (riftwii/gclayout.hpp), and BI2's copy under them all, right on the
    // arena's top. BI2 sits lowest: a disc whose bi2.bin still has
    // developer arguments (Soulcalibur II's "Final_US.elf -O ...",
    // argument offset 0x1FCC) has the SDK's __start set ArenaHi to BI2
    // plus that offset, and OSInit then clears the arena up to there.
    // Above everything of ours, that wiped the blob; below it, the new
    // ArenaHi stays inside BI2's own copy. Games that use the top of MEM1
    // get RiftWii's pieces below a raised ArenaLo. If BI2 has arguments,
    // its copy goes up by the FST so __start can still lower ArenaHi into it.
    //
    // The blob's data buffers live in MEM2 after the memory card's image
    // (kGcMem2Data): IOS reads and writes MEM2 as well as MEM1, the game
    // never sees it, and it keeps the top of MEM1 small. Some games link
    // their stack and ArenaLo up there: Mario Golf: Toadstool Tour and
    // Mario Power Tennis start the stack at 0x817dc000, 0x24000 bytes under
    // MEM1's end. The 0x2c000 bytes RiftWii's part took there before put
    // ArenaHi under their ArenaLo, and OSInit's arena clear ran past MEM1's
    // end. Code and the blob's context stay in MEM1, within reach of the
    // game's own branches.
    // The blob: the RVZ build for an RVZ (Zstandard and RVZ packing, 50 KB
    // more of MEM1), the plain one for an ISO, both zstd-compressed in the plugin.
    std::vector<std::uint8_t> gc_blob;
    const bool unpacked = rvz ? unpack_gc_blob(riftwii_gc_rvz_zst, riftwii_gc_rvz_zst_size, gc_blob, error,
                                               "GameCube RVZ blob")
                              : unpack_gc_blob(riftwii_gc_zst, riftwii_gc_zst_size, gc_blob, error, "GameCube blob");
    if (!unpacked) return false;
    const std::uint8_t* blob_bytes = gc_blob.data();
    const std::size_t blob_size = gc_blob.size();
    if (blob_size < sizeof(gc_rt_header)) {
        error = "the GameCube blob is damaged";
        return false;
    }
    // Keep the header by value: the MEM2 move may overwrite the heap the
    // RVZ blob was decompressed into. Pikmin 2 jumped through a header
    // word read after that move, reaching the read hook before OSInit.
    const gc_rt_header h = *reinterpret_cast<const gc_rt_header*>(blob_bytes);
    if (h.magic != GC_RT_MAGIC || h.version != GC_RT_VERSION || h.size > blob_size ||
        h.veneers < sizeof(h) || (h.veneers & 3) || h.front_bytes <= h.veneers ||
        (h.front_bytes - h.veneers) % 16 != 0 || h.front_bytes > h.size || h.context_offset < h.front_bytes ||
        h.program_saved > h.size - GC_PROGRAM_SAVED_BYTES || h.fatal_report >= h.size) {
        error = "the GameCube blob is damaged";
        return false;
    }
    // The context the blob reserves (gc_entry.S) must hold the whole
    // struct: one that ends past the blob writes into what lies above it.
    if (h.context_offset > h.size || sizeof(gc_rt_context) > h.size - h.context_offset) {
        error = "the GameCube blob's context is smaller than gc_rt_context";
        return false;
    }
    // The trace and the memory cards live in sd:/riftwii/gc. mkdir makes one
    // level at a time, and a launch that did not come through the menu
    // (autorun, headless) finds no gc folder on a fresh card: without these
    // the game ran with no memory card and no trace.
    mkdir("sd:/riftwii", 0777);
    mkdir("sd:/riftwii/gc", 0777);
    mkdir("sd:/riftwii/gc/cards", 0777);

    // Mapped USB pads keep their bounded setup history as well as a crash.
    // Gameplay writes still require the separate diagnostic setting.
    std::uint32_t trace_sector = 0, trace_count = 0;
    {
        static const char kTrace[] = "sd:/riftwii/gc/trace.bin";
        const auto* hid = static_cast<const rthid_catalog*>(extras.hid_catalog);
        const bool usb_pads = (hid != nullptr && hid->count != 0 && extras.adapter_fd >= 0) || extras.ven_fd >= 0;
        // LAN play writes the Broadband Adapter's counts every 10 s that
        // they change (GC_TRACE_BBA): 16 records keep how the game started
        // and how it went on, for a problem report.
        const bool lan_play = extras.bba_mode != RWP_GC_LAN_OFF;
        const std::uint32_t requested_records = test_trace ? 256 : usb_pads ? 96 : lan_play ? 16 : 1;
        std::vector<std::uint8_t> zeros(requested_records * 512);
        Fat32File tf;
        std::string why;
        if (write_sd_capture(kTrace, zeros, tf, why)) {
            trace_sector = static_cast<std::uint32_t>(tf.fragments[0].sector);
            const std::uint64_t available_records = tf.fragments[0].sector_count;
            trace_count = static_cast<std::uint32_t>(std::min<std::uint64_t>(requested_records, available_records));
        }
        logf("GameCube: SD trace capture is %s (sector %u, %u records)%s%s.\n",
             !trace_count ? "unavailable" : test_trace ? "on for gameplay diagnostics" :
             usb_pads ? "reserved for USB controller setup and a crash" :
             lan_play ? "reserved for LAN play's counts and a crash" : "reserved for a crash only",
             trace_sector, trace_count, why.empty() ? "" : ": ", why.c_str());
        if (test_trace && trace_count != 0)
            logf("GameCube: After a disc music request, trace.bin records the track, bytes read and played, "
                 "stream volume and hardware sample counter at each heartbeat.\n");
    }

    gc_progress("Getting the memory card ready", 35);
    // The memory card in slot A (gc_card.h): the game's own file, the shared one or a
    // named one (the launch's card_path), made and formatted the first time. Its whole image goes to MEM2 at the
    // jump, and the blob writes what the game saves back to its sectors.
    std::vector<std::uint8_t> card_image;
#if GC_NETPLAY
    std::uint32_t options[GC_NET_OPTIONS]{};
#endif
    std::vector<gc_card_run> card_runs;
    // (The memory card's backup, sd:/riftwii/gc/backups/, is made by the
    // DOL before the plugin starts: wii/launch/gcplugin.cpp.)
#if GC_REAL_CARD
    // Slot B's real card: SRAM gets its ID, so a card formatted on another
    // console is accepted, as for slot A. The loader never takes over slot
    // B, so the card itself reaches the game as it is.
    if (image.real_card_b) {
        const rwp_host& host = plugin::host();
        if (!RWP_HOST_HAS(&host, set_sram_flash_id_b) || !host.set_sram_flash_id_b ||
            host.set_sram_flash_id_b(image.real_card_flash_id.data()) < 0) {
            error = RWP_GC_REAL_CARD_SRAM_ERROR;
            if (error_code != nullptr) *error_code = RWP_GC_ERROR_REAL_CARD_SRAM;
            return false;
        }
        logf("GameCube: the real memory card in slot B is the game's too, beside its own card in slot A; SRAM holds "
             "that card's ID\n");
    }
    if (image.real_card_b_as_a || image.real_card) {
        const rwp_host& host = plugin::host();
        if (!RWP_HOST_HAS(&host, set_sram_flash_id_a) || !host.set_sram_flash_id_a ||
            host.set_sram_flash_id_a(image.real_card_flash_id.data()) < 0) {
            error = RWP_GC_REAL_CARD_SRAM_ERROR;
            if (error_code != nullptr) *error_code = RWP_GC_ERROR_REAL_CARD_SRAM;
            return false;
        }
    }
    if (image.real_card_b_as_a) {
        // Slot B's real card as slot A: the EXI hooks below send slot A's
        // card commands to slot B's channel (gc_card.h's real_slot_b), so
        // they go on as for an emulated card, with an image that is never
        // used and no file to write back to. SRAM's slot A holds the card's
        // ID, as a GameCube's mount of it in slot A would leave it.
        card_image.assign(GC_CARD_BYTES, 0xFF);
        logf("GameCube: the real memory card in slot B is the game's slot A; slot B looks empty to the game, and "
             "SRAM's slot A holds that card's ID\n");
    } else if (image.real_card) {
        // No image means no EXI card hooks below. The game's SDK sees the
        // hardware, including its unlock protocol, and can write its saves.
        logf("GameCube: the game saves to the real memory card in slot A (its Memory card option), not to an image "
             "on the SD card; SRAM holds that card's own ID, so a card formatted on another console is accepted\n");
    } else {
        if (image.external_card != nullptr) {
            if (!try_assign_range(card_image, image.external_card, image.external_card + card_bytes)) {
                error = "There is not enough memory to read the memory card.";
                if (error_code) *error_code = RWP_GC_ERROR_CARD_MEMORY;
                return false;
            }
            if (!try_reserve(card_runs, image.card_fragment_count)) {
                error = "There is not enough memory to map the memory card.";
                if (error_code) *error_code = RWP_GC_ERROR_CARD_MEMORY;
                return false;
            }
            // gc_request_check has already checked coverage and sector bounds.
            std::uint32_t sector = 0;
            for (std::uint32_t i = 0; i < image.card_fragment_count; ++i) {
                const rwp_fragment& part = image.card_fragments[i];
                card_runs.push_back({sector, static_cast<std::uint32_t>(part.sector),
                                     static_cast<std::uint32_t>(part.sector_count)});
                sector += static_cast<std::uint32_t>(part.sector_count);
            }
            logf("GameCube: the external memory card on %s has %u pieces.\n",
                 image.card_on_usb ? "USB" : "SD", static_cast<unsigned>(card_runs.size()));
            std::array<std::uint8_t, 12> flash_id{};
            const rwp_host& host = plugin::host();
            if (!gc_card_flash_id(card_image, flash_id) || !RWP_HOST_HAS(&host, set_sram_flash_id_a) ||
                !host.set_sram_flash_id_a || host.set_sram_flash_id_a(flash_id.data()) < 0) {
                error = "The memory card's ID could not be set. The game was not started.";
                if (error_code) *error_code = RWP_GC_ERROR_EXTERNAL_CARD;
                return false;
            }
        } else
#endif /* GC_REAL_CARD */
        {
            // The game's own, the shared or a named card (the Memory card
            // option, as the launch resolved it into card_path).
            const std::string& path = image.card_path;
            // A named card's folder (named or named-jp) on a card that has
            // none yet; the cards folder itself is made above.
            const std::size_t folder_end = path.rfind('/');
            if (folder_end != std::string::npos) mkdir(path.substr(0, folder_end).c_str(), 0777);
            card_image.assign(GC_CARD_BYTES, 0xFF);
            bool ready = false;
            bool exists = false;
            long size = -1;
            std::string why;
            if (std::FILE* f = std::fopen(path.c_str(), "rb")) {
                exists = true;
                std::fseek(f, 0, SEEK_END);
                size = std::ftell(f);
                std::fseek(f, 0, SEEK_SET);
                ready = size == static_cast<long>(GC_CARD_BYTES) &&
                        std::fread(card_image.data(), 1, card_image.size(), f) == card_image.size();
                if (size > 0 && size < static_cast<long>(GC_CARD_BYTES))
                    why = "the file is too short";
                else if (size == static_cast<long>(GC_CARD_BYTES) && !ready)
                    why = "the file could not be read in full";
                std::fclose(f);
            }
            // A card that exists but would not open is not a missing one: the
            // "wb" below would truncate it. Only a card stat cannot find is new.
            bool unreadable = false;
            struct stat card_st;
            if (!exists && stat(path.c_str(), &card_st) == 0) {
                unreadable = true;
                logf("GameCube: %s is there but could not be opened: left as it is, and the game runs without a card\n",
                     path.c_str());
            }
            // A card of another size (a 59-block one from Dolphin or a real
            // card, say) is never overwritten: its saves stay, and the game runs
            // without a card. The menu still reads it, to copy its saves out.
            const bool other_size = exists && size != static_cast<long>(GC_CARD_BYTES) && size != 0;
            // A failed read is not an empty card: never truncate its existing saves.
            // In netplay the card is the game's own, whichever one the player
            // chose, so one with only its header gone isn't formatted there.
            const std::size_t empty_bytes = extras.netplay_role ? card_image.size() : 0x200;
            const bool blank = !other_size && !unreadable && (!exists || size == 0 ||
                                (ready && std::all_of(card_image.begin(), card_image.begin() + empty_bytes,
                                                     [](std::uint8_t b) { return b == 0xFF; })));
            if (other_size) {
                logf("GameCube: %s is %ld bytes, not a 251-block card's %u: left as it is, and the game runs without a card\n",
                     path.c_str(), size, GC_CARD_BYTES);
                ready = false;
            }
            if (blank) {
                // The card belongs to the outer disc, including its encoding.
                const bool shift_jis = gc_card_shift_jis(image.id);
                format_card(card_image, shift_jis);
                logf("GameCube: a newly formatted memory card, %s (%u KB)\n", path.c_str(), GC_CARD_BYTES / 1024);
                std::FILE* f = std::fopen(path.c_str(), "wb");
                ready = f && std::fwrite(card_image.data(), 1, card_image.size(), f) == card_image.size();
                if (f) std::fclose(f);
                forget_sd_layout();
            }
            Fat32File cf;
            if (ready && resolve_sd_file(path, cf, why, GC_CARD_MAX_RUNS)) {
                if (!try_reserve(card_runs, cf.fragments.size())) {
                    error = "There is not enough memory to map the memory card.";
                    if (error_code) *error_code = RWP_GC_ERROR_CARD_MEMORY;
                    return false;
                }
                const std::uint32_t sectors = GC_CARD_BYTES / 512u;
                std::uint32_t at = 0;
                for (const auto& fr : cf.fragments) {
                    if (at == sectors) break;
                    const auto count = static_cast<std::uint32_t>(
                        std::min<std::uint64_t>(fr.sector_count, sectors - at));
                    if (count == 0 || fr.sector > UINT32_MAX || fr.sector + count - 1 > UINT32_MAX) {
                        why = "the file has an unusable disk extent";
                        break;
                    }
                    card_runs.push_back({at, static_cast<std::uint32_t>(fr.sector), count});
                    at += count;
                }
                if (at < sectors) {
                    if (why.empty()) why = "the file's sector list is too short";
                    card_runs.clear();
                }
            }
#if GC_NETPLAY
            if (extras.netplay_role) {
                // A console whose card cannot be mapped must not confirm the
                // shared setup and leave its peer waiting.
                if (!ready || other_size || card_runs.empty() || !extras.sync_card || !extras.netplay_delay ||
                    extras.netplay_delay > 12 ||
                    !extras.sync_card(card_image.data(), GC_CARD_BYTES, boot.data(), options)) {
                    error = "The two copies could not agree on the disc, delay and memory card.";
                    return false;
                }
            }
#endif
            // The unlocked emulated card makes the SDK check SRAM's flash ID
            // and its checksum before VerifyID. Store the card's ID there as
            // a GameCube's mount does, preserving the serial that saves bind
            // to. This runs before shut_down_for_game and before interrupts
            // are disabled, so the host can commit over libogc's working EXI; the
            // game's own SDK later reads that RTC through EXI without libogc.
            // A later format_card reads the new SRAM ID too, consistently.
            // A card formatted just above takes this path as well: format_card
            // copied only SRAM's ID, so if SRAM's checksum is bad the SDK would
            // still call the new card damaged. The setter then finds the ID
            // equal and repairs only the checksum.
            if (ready && !other_size) {
                std::array<std::uint8_t, 12> flash_id{};
                const rwp_host& host = plugin::host();
                bool id_missing = false;
                if (!gc_card_flash_id(card_image, flash_id)) {
                    id_missing = true;
                    logf("GameCube: %s has an invalid header and is left unchanged for the game to report as damaged\n",
                         path.c_str());
                } else if (!RWP_HOST_HAS(&host, set_sram_flash_id_a) || !host.set_sram_flash_id_a) {
                    id_missing = true;
                    logf("GameCube: this host cannot set SRAM's card ID for %s, so the game may report the unchanged "
                         "card as damaged\n",
                         path.c_str());
                } else {
                    // The host compares both ID and checksum under the SRAM
                    // lock, including a bad checksum with an already equal ID.
                    const int32_t written = host.set_sram_flash_id_a(flash_id.data());
                    // A failed write leaves things as they were before: the
                    // launch goes on, and at worst the game calls the card damaged.
                    if (written < 0) {
                        id_missing = true;
                        logf("GameCube: SRAM's card ID for %s could not be written, so the game may report the "
                             "unchanged card as damaged\n", path.c_str());
                    } else if (written > 0) {
                        logf("GameCube: %s needed another card ID or a repaired ID checksum in this Wii's SRAM; "
                             "SRAM now holds the card's ID as on a GameCube mount so the game can verify it, "
                             "and the card itself is unchanged\n", path.c_str());
                    }
                }
                // Not in netplay: this game would see a damaged card and the
                // other players' a good one.
                if (extras.netplay_role && id_missing) {
                    error = "This console could not take over the shared memory card.";
                    return false;
                }
            }
            if (card_runs.empty()) {
                logf("GameCube: no memory card (%s): %s\n", path.c_str(), why.empty() ? "it could not be made" : why.c_str());
                card_image.clear();
            } else {
                logf("GameCube: memory card %s, %u piece(s)\n", path.c_str(), static_cast<unsigned>(card_runs.size()));
            }
        }
#if GC_REAL_CARD
    }
#endif

#if GC_SAVE_STATES
    // Save states (gc_state.h). Left out where a state could not be right:
    // another console plays along (LAN play), the arcade boards keep a
    // state of their own, a libogc game's disc drive answers in the middle
    // of its code, and a real memory card may be another one by the time a
    // state is loaded. After the memory card, whose file comes first on an
    // SD card with little room left.
    GcStateFile state_file;
    bool save_states = image.save_states;
    if (save_states) {
        std::string why;
        save_states = false;
        if (extras.bba_mode != RWP_GC_LAN_OFF || test_bba || extras.bba_active) why = "LAN play is on";
        else if (image.real_card || image.real_card_b || image.real_card_b_as_a) why = "the game uses a real memory card";
        else if (low.triforce) why = "this is a Triforce arcade game";
        else if (ogc) why = "the game is built on libogc";
        else save_states = prepare_gc_state_file(game_id, state_file, why);
        if (!save_states) logf("GameCube: Save states are off for this start: %s\n", why.c_str());
    }
#endif

    // The card's table follows its dirty bitmap, next to the blob's data.
    // Keep the body in the same staged move as the card and disc data.
    const auto card_runs_bytes = static_cast<std::uint32_t>(card_runs.size() * sizeof(gc_card_run));
    const std::uint32_t card_runs_addr = card_runs.empty() ? 0 : dirty_addr + dirty_bytes;
    const std::uint32_t card_reserved = dirty_addr - GC_CARD_IMAGE + dirty_bytes + ((card_runs_bytes + 31u) & ~31u);
    const GcMem2Plan mem2 = plan_gc_mem2(card_reserved, h.size, rvz);
    if (mem2.body == 0) {
        error = "There is not enough extra memory for the GameCube runtime.";
        return false;
    }
    const std::uint32_t kGcMem2Data = mem2.data;
    const std::uint32_t kGcRvzCache = mem2.cache;
    const std::uint32_t kGcRestartWindow = mem2.restart;
    const std::uint32_t kGcRestartWindowBytes = mem2.restart_bytes;
    const std::uint32_t body_bytes = mem2.data - mem2.body;
    const std::uint32_t context_addr = mem2.body + h.context_offset;

    // MEM2, one after another from kGcMem2Data, each 32-byte aligned.
    const std::uint32_t runs_bytes = static_cast<std::uint32_t>(placed.size() * sizeof(gc_rt_run));
    std::uint32_t mem2_next = kGcMem2Data;
    auto mem2_take = [&mem2_next](std::uint32_t bytes) {
        const std::uint32_t at = mem2_next;
        mem2_next = (at + bytes + 31u) & ~31u;
        return at;
    };
    const std::uint32_t bounce_addr = mem2_take(kBounceBytes);
    const std::uint32_t io_stack_addr = mem2_take(GC_IO_STACK_BYTES);
    const std::uint32_t io_buffer_addr = mem2_take(0x10000);
    const std::uint32_t adp_addr = mem2_take(kStreamBytes);
    const std::uint32_t stream_addr = mem2_take(sizeof(gc_rt_stream));
    const std::uint32_t trace_addr = mem2_take(512);
    // The blob's state that MEM1 does not need (gc_rt.h's gc_rt_cold).
    const std::uint32_t cold_addr = mem2_take(sizeof(gc_rt_cold));
    const std::uint32_t bt_addr = mem2_take(sizeof(gc_bt));
#if GC_TRIFORCE
    // A Triforce game's boards (gc_tri.h).
    const std::uint32_t tri_addr = triforce_on ? mem2_take(sizeof(gc_tri)) : 0;
#endif
    // The GameCube adapter's state (gc_gcad.h), when the menu opened it.
    const std::uint32_t gcad_addr = extras.adapter_fd >= 0 ? mem2_take(sizeof(gc_gcad)) : 0;
#if GC_BBA
    // The GameCube Broadband Adapter's state (gc_bba.h), when enabled in
    // the game's settings or by a test build's switch.
    const std::uint32_t bba_addr = (test_bba || extras.bba_active) ? mem2_take(sizeof(gc_bba)) : 0;
#else
    constexpr std::uint32_t bba_addr = 0;
#endif
    const std::uint32_t bba_net_addr =
        ((bba_addr || extras.netplay_role) && extras.bba_socket >= 0 && extras.bba_net_fd >= 0)
            ? mem2_take(sizeof(gc_bbanet_state)) : 0;
#if GC_NETPLAY
    const auto play_addr = extras.netplay_role ? mem2_take(sizeof(gc_netplay)) : 0;
#endif
    // The controllers' calibrations, when any is stored (rtpadcal.h).
    const std::uint32_t pad_cal_addr = extras.pad_calibration != nullptr ? mem2_take(sizeof(rtpadcal_table)) : 0;
    const std::uint32_t crash_addr = mem2_take(GC_CRASH_SCREEN_BYTES);  // the card, then the strip
    const std::uint32_t runs_addr = mem2_take(runs_bytes);
    // An RVZ's reader: its state and the pieces of the RVZ on the card.
    const std::uint32_t rvz_state_bytes =
        rvz ? gc_rvz_state_bytes(rvz_setup.extents.size(), rvz_setup.table_extents.size()) : 0;
    const std::uint32_t rvz_addr = rvz ? mem2_take(rvz_state_bytes) : 0;
    // A two-disc game (gc_disc.h): the disc change's state, disc 2's runs
    // and RVZ reader, and, when disc 1's runs serve the packs' FST from
    // memory, a copy of it here: the game reads disc 2's FST over the one
    // at MEM1's top, and disc 1's must still be there to go back to.
    std::uint32_t disc_change_addr = 0, runs2_addr = 0, rvz2_addr = 0, fst_copy_addr = 0;
    if (second.on) {
        const std::uint32_t mem2_before = mem2_next;
        const bool fst_in_runs = std::any_of(placed.begin(), placed.end(),
                                             [](const GcRun& r) { return r.kind == GcRun::Kind::Fst; });
        disc_change_addr = mem2_take(sizeof(gc_disc_change));
        runs2_addr = mem2_take(static_cast<std::uint32_t>(second.placed.size() * sizeof(gc_rt_run)));
        if (second.rvz) {
            const std::uint32_t second_state_bytes =
                gc_rvz_state_bytes(second.rvz_setup.extents.size(), second.rvz_setup.table_extents.size());
            rvz2_addr = mem2_take(second_state_bytes);
        }
        if (fst_in_runs) fst_copy_addr = mem2_take(static_cast<std::uint32_t>(fst.size()));
        if (mem2_next - kGcMem2Data > kGcMem2DataMax) {
            logf("GameCube: %s is not used as disc 2: its %u run(s) do not fit in the %u KB of MEM2 set aside; the "
                 "game stops where it asks for it\n",
                 second.path.c_str(), static_cast<unsigned>(second.placed.size()),
                 static_cast<unsigned>(kGcMem2DataMax / 1024));
            mem2_next = mem2_before;
            second = GcSecondDisc();
            disc_change_addr = runs2_addr = rvz2_addr = fst_copy_addr = 0;
        }
    }
    // A game that takes all of MEM1's top (gc_game_clears_mem1_top) wipes
    // the FST there after its title (Sonic Adventure 2), so the packs' FST
    // is served from a copy in MEM2, as a two-disc game's is (DeepSeek on
    // #665: a pack's file list read later would have been the wiped bytes).
    const bool fst_copy_for_top = fst_copy_addr == 0 && gc_game_clears_mem1_top(game_id) &&
                                  std::any_of(placed.begin(), placed.end(),
                                              [](const GcRun& r) { return r.kind == GcRun::Kind::Fst; });
    if (fst_copy_for_top) {
        const std::uint32_t mem2_before = mem2_next;
        fst_copy_addr = mem2_take(static_cast<std::uint32_t>(fst.size()));
        if (mem2_next - kGcMem2Data > kGcMem2DataMax) {
            mem2_next = mem2_before;
            fst_copy_addr = 0;
            error = "the packs' FST does not fit in the MEM2 set aside for it";
            return false;
        }
    }
#if GC_SAVE_STATES
    std::uint32_t state_addr = 0, state_work_addr = 0, state_pieces_addr = 0;
    if (save_states) {
        const std::uint32_t mem2_before = mem2_next;
        state_addr = mem2_take(sizeof(gc_state));
        state_work_addr = mem2_take(sizeof(gc_state_work));
        state_pieces_addr = mem2_take(static_cast<std::uint32_t>(state_file.pieces.size() * sizeof(gc_state_piece)));
        // The two buffers below that all of it goes through, tried now: the
        // game starts without save states rather than not at all.
        std::vector<std::uint8_t> stage_room;
        std::vector<std::uint8_t> image_room;
        // At their largest: the programs a game loads itself add to them.
        const std::size_t stage_bytes = body_bytes + kGcMem2DataMax;
        const bool fits = mem2_next - kGcMem2Data <= kGcMem2DataMax && try_reserve(stage_room, stage_bytes) &&
                          try_reserve(image_room, card_reserved + stage_bytes);
        if (!fits) {
            logf("GameCube: Save states are off for this start: there is no room for their %u KB\n",
                 static_cast<unsigned>((mem2_next - mem2_before) / 1024));
            mem2_next = mem2_before;
            state_addr = 0;
        }
    }
#endif
    // Disc 2 dropped after its MEM2 was planned (the RVZ's buffers, MEM1's
    // layout): what MEM2 holds for it stays unused, disc 1 runs as before.
    auto drop_second = [&](const char* why) {
        logf("GameCube: %s is not used as disc 2: %s; the game stops where it asks for it\n", second.path.c_str(),
             why);
        second.on = false;
        disc_change_addr = 0;
        if (!fst_copy_for_top) fst_copy_addr = 0;
    };
    // Grows once more for the programs the game loads itself, at the end.
    std::uint32_t mem2_bytes = mem2_next - kGcMem2Data;
    if (mem2_bytes > kGcMem2DataMax) {
        error = "the packs' disc layout is too large";
        return false;
    }
    // An RVZ's buffers, in their own window after those (kGcRvzCache): the
    // decoder's workspace, a group as stored, and the two slots' decoded
    // groups (the game's reads and the disc audio stream's).
    std::uint32_t rvz_next = kGcRvzCache;
    auto rvz_take = [&rvz_next](std::uint32_t bytes) {
        const std::uint32_t at = rvz_next;
        rvz_next = (at + bytes + 31u) & ~31u;
        return at;
    };
    // Disc 2's reader (an RVZ too) shares them: each the larger of the
    // two. When that is more than the window holds and disc 1's alone is
    // not, disc 2 goes rather than the game.
    auto rvz_cache_bytes = [](const RvzBufferSizes& sizes) {
        auto rounded = [](std::uint32_t bytes) { return (bytes + 31u) & ~31u; };
        return (sizes.decoder ? rounded(kGcRvzDecoderBytes) : 0) + (sizes.stored ? rounded(sizes.stored) : 0) +
               2 * rounded(sizes.group);
    };
    RvzBufferSizes rvz_sizes = rvz_setup.sizes;
    if (second.on && second.rvz) {
        RvzBufferSizes shared = rvz_sizes;
        shared.decoder = shared.decoder || second.rvz_setup.sizes.decoder;
        shared.stored = std::max(shared.stored, second.rvz_setup.sizes.stored);
        shared.group = std::max(shared.group, second.rvz_setup.sizes.group);
        if (rvz_cache_bytes(shared) <= kGcRvzCacheMax) rvz_sizes = shared;
        else drop_second("the two RVZs' chunks together need more buffers than RiftWii sets aside");
    }
    const std::uint32_t rvz_dctx_addr = rvz && rvz_sizes.decoder ? rvz_take(kGcRvzDecoderBytes) : 0;
    const std::uint32_t rvz_stored_addr = rvz && rvz_sizes.stored ? rvz_take(rvz_sizes.stored) : 0;
    const std::uint32_t rvz_slot_addr[GC_RVZ_SLOTS] = {rvz ? rvz_take(rvz_sizes.group) : 0,
                                                       rvz ? rvz_take(rvz_sizes.group) : 0};
    if (rvz_next - kGcRvzCache > kGcRvzCacheMax) {
        logf("GameCube: the RVZ's %u KiB chunks need %u KB of buffers in game, more than the %u KB set aside\n",
             static_cast<unsigned>(rvz_setup.chunk_bytes / 1024), static_cast<unsigned>((rvz_next - kGcRvzCache) / 1024),
             static_cast<unsigned>(kGcRvzCacheMax / 1024));
        error = "This RVZ's chunks are too large to read during play: convert it again in Dolphin with 128 KiB chunks.";
        return false;
    }
    // The game's own layout in MEM1: its stack's top (the r1
    // that __init_registers sets) and ArenaLo (OSInit's __ArenaLo). The
    // arena's top has to stay at or above both, or OSInit's clear wraps
    // and the stack runs down into RiftWii's part.
    const GcCodeReader read_code = code.reader();
    const auto text_ranges = code.text_ranges();
    const GcStackTop stack = find_gc_stack_top(read_code, dol.entry);
    const std::uint32_t arena_lo = find_gc_arena_lo(read_code, text_ranges);
    const std::uint32_t game_floor = std::max(stack.address, arena_lo);
    const bool bottom_mem1 = gc_game_clears_mem1_top(game_id);
    const std::uint32_t bi2_arg_offset = be32(&bi2[8]);
    std::vector<GcAddressRange> occupied_mem1;
    if (bottom_mem1) {
        if (arena_lo == 0 || stack.address == 0 || ogc) {
            error = "RiftWii could not verify where the game's stack and arena start in MEM1";
            return false;
        }
        occupied_mem1 = text_ranges;
        for (const Section& s : dol.data)
            occupied_mem1.push_back({s.address, s.address + static_cast<std::uint32_t>(s.size())});
        if (dol.bss_size != 0) occupied_mem1.push_back({dol.bss, dol.bss + dol.bss_size});
        occupied_mem1.push_back({0x80000000, kGameFloor});
        occupied_mem1.push_back({kLoaderStart, kLoaderCeiling});
    }
    // Test builds: sd:/riftwii/test_limits.txt's "game_mem1_kib = N" takes
    // N KiB more off the top of the game's memory, as it does for a Wii game,
    // to find out whether a game's crash is one of memory (docs/GCMEM2.md).
    // Taken out above the FST, before the plan: the FST and any pieces at
    // the top move down by it, so a game that reads its limit from the
    // FST's address (libogc) or BI2's (boot arguments) sees it as well as
    // one that reads ArenaHi. `squeeze` is what was asked for,
    // `squeeze_room` the room above the FST that takes it from the arena's
    // top: RiftWii's pieces fill gaps, so the two can differ.
    std::uint32_t squeeze = 0;
    std::uint32_t squeeze_room = 0;
#ifdef RT_TEST_BUILD
    if (std::FILE* limits = std::fopen("sd:/riftwii/test_limits.txt", "rb")) {
        // Read by hand: the plugin has no fgets or sscanf.
        char text[1024];
        const std::size_t got = std::fread(text, 1, sizeof text - 1, limits);
        std::fclose(limits);
        text[got] = '\0';
        unsigned squeeze_kib = 0;
        // Line by line, as the Wii side reads the file (memlimits.cpp): a
        // line counts only when it is "game_mem1_kib = N" from its start (past
        // spaces), so "# game_mem1_kib = 0" is a comment. The last one wins.
        static const char kKey[] = "game_mem1_kib";
        const std::size_t key_length = sizeof kKey - 1;
        for (const char* line = text; *line != '\0';) {
            const char* at = line;
            while (*at == ' ' || *at == '\t') ++at;
            // Compared by hand: the plugin has no strncmp either.
            std::size_t matched = 0;
            while (matched < key_length && at[matched] == kKey[matched]) ++matched;
            if (matched == key_length) {
                at += key_length;
                while (*at == ' ' || *at == '\t') ++at;
                if (*at == '=') {
                    ++at;
                    while (*at == ' ' || *at == '\t') ++at;
                    if (*at >= '0' && *at <= '9') {
                        unsigned value = 0;
                        // Digits up to a bound, so a long number can't wrap.
                        while (*at >= '0' && *at <= '9' && value < 100000u) {
                            const unsigned digit = unsigned(*at - '0');
                            value = value * 10u + digit;
                            ++at;
                        }
                        squeeze_kib = value;
                    }
                }
            }
            while (*line != '\0' && *line != '\n') ++line;
            if (*line == '\n') ++line;
        }
        if (squeeze_kib != 0 && squeeze_kib < 16384) squeeze = squeeze_kib << 10;
    }
#endif
    enum Mem1Piece { kPieceBlob, kPieceCard, kPieceMoved, kPieceLeave, kPieceStubs, kPieceDiSlots, kMem1Pieces };
    std::vector<GcMem1Piece> mem1_pieces(kMem1Pieces);
    // ARStartDMA passes a MEM1 bus address to the hardware. Its scratch
    // line follows the front, out of reach of any instruction fetch.
    const std::uint32_t scratch_offset = (h.front_bytes + 31u) & ~31u;
    mem1_pieces[kPieceBlob].bytes = scratch_offset + 32;
    mem1_pieces[kPieceCard].bytes = sizeof(gc_card);
    mem1_pieces[kPieceMoved].bytes = kMovedBytes;
    mem1_pieces[kPieceLeave].bytes = kLeaveBytes;
    mem1_pieces[kPieceStubs].bytes = kStubBytes;
    // A libogc game's DI start slots (gc_layout.h), one per site; none for
    // any other game. Last: a piece of 0 bytes takes no room.
    const std::uint32_t di_slots_bytes = static_cast<std::uint32_t>(di_starts.size()) * GC_DI_SLOT_WORDS * 4;
    mem1_pieces[kPieceDiSlots].bytes = di_slots_bytes;
    std::uint32_t fst_addr = 0;
    std::uint32_t arena_hi = 0;
    GcMem1Plan mem1;
    // The layout for an FST room of `room`; true when it leaves the
    // arena's top above RiftWii's heap and the game's own floor.
    auto plan_mem1 = [&](std::uint32_t room) {
        fst_addr = (kMem1Top - room - squeeze_room) & ~31u;
        if (bottom_mem1) {
            mem1 = plan_gc_mem1_bottom(fst_addr, arena_lo, stack.address, occupied_mem1, mem1_pieces, kBi2Bytes,
                                       bi2_arg_offset);
            arena_hi = mem1.arena_hi;
            return arena_hi >= kLoaderCeiling;
        }
        mem1 = plan_gc_mem1(fst_addr, mem1_pieces, kBi2Bytes);
        arena_hi = mem1.arena_hi;
        // A refused layout (arena top 0) stays refused: the libogc
        // arithmetic below would wrap it into one that passes.
        if (arena_hi == 0) return false;
        // libogc (gc_rt.h, "libogc") does not take ArenaHi from 0x80000034
        // in every version: Sonic Riders Tournament Edition's sets its
        // arena's top to the FST's address less 0x800, so with the FST at
        // MEM1's top its heap covered the blob, and a 1.4 MB read wrote over
        // it. For such a game the FST goes below everything else, and the
        // arena ends 0x800 under it: either way of reading the top leaves
        // the blob, the card and the DI stand-in alone.
        if (ogc) {
            fst_addr = (arena_hi - room) & ~31u;
            arena_hi = (fst_addr - 0x800) & ~31u;
        }
        return arena_hi >= kLoaderCeiling && arena_hi >= game_floor;
    };
    // A two-disc game's room holds the larger FST; when no layout has room
    // for that, disc 2 goes and disc 1's room is planned as before. Decided
    // without the squeeze below, which never costs a game its second disc.
    bool planned = false;
    if (second.on) {
        const std::uint32_t two_disc_room = gc_two_disc_fst_room(fst_max, second.boot.data());
        planned = plan_mem1(two_disc_room);
        if (planned) fst_max = two_disc_room;
        else drop_second("its FST leaves the game no room at the top of MEM1");
    }
    if (!planned) planned = plan_mem1(fst_max);
    if (bottom_mem1 && !planned) {
        error = "RiftWii's code and data do not fit safely above the game's arena start in MEM1";
        return false;
    }
    // The room above the FST that lowers the arena's top by at least the
    // squeeze, against this same layout (a two-disc game's too) without it:
    // a gap RiftWii's pieces fill can swallow a small one. One that leaves
    // no room, or needs 128 KiB more than asked, is left out and said so:
    // the test then runs as a release build would, with the layout above.
    if (squeeze != 0) {
        const std::uint32_t base_arena = arena_hi;
        bool reached = false;
        for (squeeze_room = squeeze; squeeze_room <= squeeze + 0x20000; squeeze_room += 0x400) {
            if (!plan_mem1(fst_max)) break;
            if (base_arena - arena_hi >= squeeze) {
                reached = true;
                break;
            }
        }
        if (reached) {
            logf("GameCube: TEST BUILD: game_mem1_kib = %u: the arena's top 0x%08x, %u bytes under 0x%08x without it "
                 "(FST 0x%08x; test_limits.txt)\n", static_cast<unsigned>(squeeze >> 10),
                 static_cast<unsigned>(arena_hi), static_cast<unsigned>(base_arena - arena_hi),
                 static_cast<unsigned>(base_arena), static_cast<unsigned>(fst_addr));
        } else {
            logf("GameCube: TEST BUILD: game_mem1_kib = %u left out: it would take the arena under the loader "
                 "or the game's own floor\n", static_cast<unsigned>(squeeze >> 10));
            squeeze = 0;
            squeeze_room = 0;
            plan_mem1(fst_max);
        }
    }
    const std::uint32_t blob_addr = mem1_pieces[kPieceBlob].address;
    const std::uint32_t card_addr = mem1_pieces[kPieceCard].address;
    const std::uint32_t moved_addr = mem1_pieces[kPieceMoved].address;
    const std::uint32_t leave_addr = mem1_pieces[kPieceLeave].address;
    const std::uint32_t stubs_addr = mem1_pieces[kPieceStubs].address;
    const std::uint32_t di_slots_addr = di_slots_bytes != 0 ? mem1_pieces[kPieceDiSlots].address : 0;
    const std::uint32_t di_regs = mem1.di_regs;
    const std::uint32_t bi2_addr = mem1.bi2;
    const std::uint32_t top_reserved = bottom_mem1 && bi2_arg_offset == 0 ? fst_addr : bi2_addr;
    if (arena_hi < kLoaderCeiling) {
        error = "the game's FST is too large";
        return false;
    }
    // Built here, zeroed, and moved into MEM2 just before the jump with
    // the card's image: the loader's own heap may be where it goes.
    std::vector<std::uint8_t> mem2_stage;
    if (!try_resize(mem2_stage, body_bytes + mem2_bytes)) {
        error = "There is not enough memory to stage the GameCube runtime.";
        return false;
    }
    auto staged = [&mem2_stage, &mem2](std::uint32_t mem2_address) {
        return static_cast<void*>(mem2_stage.data() + (mem2_address - mem2.body));
    };

    // The layout in the log, and a game whose stack or ArenaLo is above
    // the arena's top even with disc 1's room stopped here.
    {
        char stack_text[48] = "not found";
        char arena_text[16] = "not found";
        if (stack.address != 0)
            std::snprintf(stack_text, sizeof(stack_text), "0x%08x (set at 0x%08x)", static_cast<unsigned>(stack.address),
                          static_cast<unsigned>(stack.set_at));
        if (arena_lo != 0) std::snprintf(arena_text, sizeof(arena_text), "0x%08x", static_cast<unsigned>(arena_lo));
        logf("GameCube: the game's stack top %s, its ArenaLo %s\n", stack_text, arena_text);
        if (bottom_mem1)
            logf("GameCube: %s is on the list of games that use the top of MEM1. RiftWii put its code and data "
                 "at the bottom from 0x%08x, and the game's arena now starts at 0x%08x.\n",
                 game_id.c_str(), mem1.bottom_start, mem1.arena_lo);
        logf("GameCube: The body runs in MEM2 at 0x%08x (%u bytes), with its context at 0x%08x.\n",
             mem2.body, h.size, context_addr);
        logf("GameCube: MEM1, arena top 0x%08x: BI2 0x%08x, DI stand-in 0x%08x, front 0x%08x (%u bytes), "
             "memory card 0x%08x (%u bytes), way back 0x%08x, code at IOS's counter 0x%08x, ARAM stubs "
             "0x%08x, FST 0x%08x (%u bytes)\n",
             arena_hi, bi2_addr, di_regs, blob_addr, h.front_bytes,
             card_addr, static_cast<unsigned>(sizeof(gc_card)), leave_addr, moved_addr, stubs_addr, fst_addr,
             static_cast<unsigned>(fst_max));
        if (di_slots_bytes != 0)
            logf("GameCube: the libogc DI start slots at 0x%08x (%u bytes, %u site(s))\n", di_slots_addr,
                 static_cast<unsigned>(di_slots_bytes), static_cast<unsigned>(di_starts.size()));
        logf("GameCube: MEM2 0x%08x (%u bytes): bounce 0x%08x, stream 0x%08x (ring 0x%08x), trace 0x%08x, blob "
             "state 0x%08x (%u bytes), Wii Remotes 0x%08x, crash screen 0x%08x (strip 0x%08x), %u run(s) 0x%08x, "
             "memory card pieces 0x%08x (%u pieces, %u bytes)\n",
             kGcMem2Data, static_cast<unsigned>(mem2_bytes), bounce_addr, stream_addr, adp_addr, trace_addr,
             cold_addr, static_cast<unsigned>(sizeof(gc_rt_cold)), bt_addr,
             crash_addr, crash_addr + GC_CRASH_CARD_BYTES, static_cast<unsigned>(placed.size()), runs_addr,
             card_runs_addr, static_cast<unsigned>(card_runs.size()), card_runs_bytes);
        if (rvz)
            logf("GameCube: RVZ reader 0x%08x (%u bytes); buffers 0x%08x (%u bytes): decoder 0x%08x, stored group "
                 "0x%08x (%u bytes), the game's group 0x%08x and the stream's 0x%08x (%u bytes each)\n",
                 rvz_addr, static_cast<unsigned>(rvz_state_bytes), kGcRvzCache,
                 static_cast<unsigned>(rvz_next - kGcRvzCache), rvz_dctx_addr, rvz_stored_addr,
                 static_cast<unsigned>(rvz_sizes.stored), rvz_slot_addr[0], rvz_slot_addr[1],
                 static_cast<unsigned>(rvz_sizes.group));
        if (game_floor > arena_hi) {
            logf("GameCube: the game's stack or arena starts at 0x%08x, above the arena's top 0x%08x: the FST and "
                 "RiftWii's part leave it no room\n",
                 game_floor, arena_hi);
            error = rvz ? "the game keeps its stack where RiftWii's part has to be (top of MEM1), which is larger for "
                          "an RVZ: use an ISO of it"
                        : "the game keeps its stack where RiftWii's part has to be (top of MEM1)";
            return false;
        }
    }

    // Keep the linker's offsets, including the header, in the staged body.
    std::memcpy(mem2_stage.data(), blob_bytes, h.size);
    // The RVZ build's references to Zstandard's tables, for where it now is.
    if (rvz && !apply_resident_relocs(mem2_stage.data(), h.size, riftwii_gc_rvz_rel,
                                      riftwii_gc_rvz_rel_size, mem2.body, error)) {
        error = "the GameCube RVZ blob: " + error;
        return false;
    }
    if (!install_gc_front(h, blob_addr, mem2.body, mem2_stage.data())) {
        error = "The GameCube runtime's jump table is damaged.";
        return false;
    }
    // The stage can grow for ELF programs and move again for the card.
    // Keep the live context aligned and stable through the last SD calls.
    gc_rt_context launch_context;
    std::memcpy(&launch_context, staged(context_addr), sizeof(launch_context));
    auto* ctx = &launch_context;
    ctx->aram_scratch = blob_addr + scratch_offset;
    ctx->io_stack = io_stack_addr;
    ctx->cold = cold_addr;
    static_cast<gc_rt_cold*>(staged(cold_addr))->crash_top_reserved = top_reserved - 0x80000000u;
    if (bottom_mem1) {
        auto* cold = static_cast<gc_rt_cold*>(staged(cold_addr));
        cold->crash_resident_start = mem1.bottom_start - 0x80000000u;
        cold->crash_resident_end = mem1.arena_lo - 0x80000000u;
        // The game owns MEM1 up to its end (that is why it is on the
        // list), so its picture may sit above the FST: a crash may draw up
        // to the end, as the FST and BI2 need not survive it (DeepSeek on
        // #665). RiftWii's own part below stays excluded.
        cold->crash_top_reserved = kMem1Top - 0x80000000u;
    }
#if GC_BBA
    if (bba_addr != 0) std::memset(staged(bba_addr), 0, sizeof(gc_bba));
#endif
    if (bba_net_addr != 0) {
        auto* net = static_cast<gc_bbanet_state*>(staged(bba_net_addr));
        std::memset(net, 0, sizeof(*net));
        net->peers.next_seq = 1u;
        net->bundle_hold_ms = GC_BBA_NET_BUNDLE_HOLD_MS;
        net->last_poll_ticks = GC_BBA_NET_POLL_TICKS;
        net->socket = extras.bba_socket;
        net->net_fd = extras.bba_net_fd;
        net->stale_kd = -1;
        net->local_ip = extras.bba_ip;
        net->broadcast_ip = extras.bba_broadcast_ip;
        net->peer_port = extras.bba_peer_port;
#if GC_NETPLAY
        if (play_addr) {
            net->netplay = play_addr;
            static_cast<gc_rt_cold*>(staged(cold_addr))->bba_net = bba_net_addr;
            auto* play = static_cast<gc_netplay*>(staged(play_addr));
            std::memset(play, 0, sizeof(*play));
            // Derive the starting clock from the host's shared card header.
            play->seed = be32(card_image.data()) ^ be32(card_image.data() + 4);
            play->role = extras.netplay_role;
            play->first = options[GC_NET_FIRST];
            play->seats = options[GC_NET_SEATS];
            play->total = options[GC_NET_TOTAL];
            play->links = options[GC_NET_LINKS];
            for (unsigned index = 0; index < play->links; ++index) {
                auto& peer = play->peers[index];
                const auto* keys = reinterpret_cast<const uint8_t*>(options + GC_NET_KEYS);
                std::memcpy(&peer.protection, keys + index * sizeof(net_link), sizeof(net_link));
                const auto* fields = options + GC_NET_PEERS + index * 5;
                peer.ip = fields[0];
                peer.port = fields[1];
                peer.first = fields[2];
                peer.seats = fields[3];
                peer.session = fields[4];
            }
            play->latency = options[GC_NET_TRAVEL];
            play->delay = gc_net_delay(play->latency, options[GC_NET_SLACK]);
            static_assert(sizeof(gc_net_report) == 4096);
            // The stalled player's number follows these (gc_net_missing_player).
            std::strcpy(play->waiting_text, "waiting for player ");
            std::strcpy(play->timeout_text, "timed out waiting for player ");
            std::strcpy(play->waiting_all_text, "waiting for the other Wiis");
            std::strcpy(play->timeout_all_text, "no answer from the other Wiis");
            std::strcpy(play->mismatch_text, "out of step at frame ");
            mkdir("sd:/riftwii/netplay", 0777);
            const char* report_path = "sd:/riftwii/netplay/desync.bin";
            std::vector<std::uint8_t> blank(4096);
            Fat32File layout;
            std::string why;
            if (!write_sd_capture(report_path, blank, layout, why) || layout.fragments.front().sector_count < 8) {
                error = "Could not reserve the RiftPlay report on SD.";
                return false;
            }
            play->sector = layout.fragments.front().sector;
#ifdef RT_TEST_BUILD
            play->fault = options[GC_NET_FAULT];
            play->fault_frame = options[GC_NET_AT];
            play->outage_ms = options[GC_NET_OUTAGE];
            play->lose_every = options[GC_NET_LOSS];
            play->lag_ticks = options[GC_NET_LAG];
            play->jitter = extras.netplay_jitter;
#endif
            play->local_files = gc_net_local_files(game_id);
            if (play->local_files & GC_NET_LOCAL_AFS)
                logf("GameCube: Netplay lets each console read this game's .afs files (its music and movies) on its own.\n");
            if (play->local_files & GC_NET_LOCAL_DAT)
                logf("GameCube: Netplay lets each console read this game's .dat files on its own.\n");
            logf("GameCube: controller sync uses state at %08x and socket data at %08x.\n", play_addr, bba_net_addr);
        }
#endif
        std::memcpy(net->mac, extras.bba_mac.data(), sizeof(net->mac));
        net->mode = extras.bba_mode == RWP_GC_LAN_HOST ? GC_BBA_NET_MODE_HOST
                  : extras.bba_mode == RWP_GC_LAN_JOIN ? GC_BBA_NET_MODE_JOIN
                                                       : GC_BBA_NET_MODE_LAN;
        net->host_ip = extras.bba_host_ip;
        net->local_port = extras.bba_local_port;
        std::memcpy(net->game_id, boot.data(), sizeof(net->game_id));
        net->disc_rev = boot[7];
        net->link_state = GC_BBA_NET_STATE_UP;
    }
    ctx->io_buffer = io_buffer_addr;
    fill_gc_runs(static_cast<gc_rt_run*>(staged(runs_addr)), placed, fst_copy_addr != 0 ? fst_copy_addr : fst_addr);
    if (fst_copy_addr != 0) std::memcpy(staged(fst_copy_addr), fst.data(), fst.size());
    if (second.on) fill_gc_runs(static_cast<gc_rt_run*>(staged(runs2_addr)), second.placed, 0);
    std::memcpy(reinterpret_cast<void*>(fst_addr), fst.data(), fst.size());
    std::memcpy(reinterpret_cast<void*>(bi2_addr), bi2.data(), bi2.size());
    // Developer arguments left in bi2.bin move the game's ArenaHi (see the
    // layout above): worth a line, as a disc with them clears up to there.
    // What else of bi2.bin the game's start-up reads: the debug flag (2 or
    // 3 has __start start the MetroTRK debugger), the simulated memory
    // size and the controllers' spec, which a disc left with developer
    // settings may hold too.
    logf("GameCube: bi2 simulated memory 0x%08x, argument offset 0x%x, debug flag %u, pad spec %u\n",
         static_cast<unsigned>(be32(&bi2[4])), static_cast<unsigned>(bi2_arg_offset),
         static_cast<unsigned>(be32(&bi2[0xC])), static_cast<unsigned>(be32(&bi2[0x24])));
    if (bi2_arg_offset != 0)
        logf("GameCube: bi2 argument offset 0x%x: the game's __start sets ArenaHi to 0x%08x\n",
             static_cast<unsigned>(bi2_arg_offset), static_cast<unsigned>((bi2_addr + bi2_arg_offset + 4) & ~31u));
    // A simulated memory size above a retail console's 24 MB (a development
    // kit's 48 MB left in bi2.bin) is brought down to 24 MB, as Swiss does
    // for a disc that has one: a game that sizes its memory from it writes
    // past MEM1's end.
    if (be32(&bi2[4]) > 0x01800000) {
        store32(bi2_addr + 4, 0x01800000);
        logf("GameCube: bi2's simulated memory size lowered to a GameCube's 24 MB\n");
    }

    // What holding HOME goes to.
    prepare_leave(ctx, leave_addr, test_leave, extras);
    // prepare_leave may have opened /dev/es for the game. A launch refused
    // from here on (a LAN refusal, a hook that can't go in, the SD card's
    // handover) returns to the menu, which would otherwise keep that fd
    // open for good, one more for each refused try (CodeRabbit on #797).
    // Released just before libogc shuts down for the game, which keeps it.
    struct LeaveFdGuard {
        gc_rt_context* ctx;
        bool armed = true;
        ~LeaveFdGuard() {
            if (!armed || ctx->leave_fd == 0xFFFFFFFFu) return;
            const rwp_host& host = plugin::host();
            if (RWP_HOST_HAS(&host, ios_close) && host.ios_close != nullptr)
                host.ios_close(static_cast<std::int32_t>(ctx->leave_fd));
            ctx->leave_fd = 0xFFFFFFFFu;
            ctx->leave_buf = 0;
        }
    } leave_fd_guard{ctx};
    ctx->crash_card = 0;
    // A hint promising that HOME or A goes back is left out (with the
    // dump) when there is no way back after all (/dev/es did not open): a
    // plain blue screen beats a promise the buttons cannot keep.
    const bool broken_promise = extras.crash_screen_way_back && ctx->leave_buf == 0;
    if (broken_promise && extras.crash_screen != nullptr)
        logf("GameCube: the crash screen's dump and hint are left out, as the hint promises a way back there is not\n");
    if (extras.crash_screen != nullptr && extras.crash_screen_bytes == GC_CRASH_SCREEN_BYTES && !broken_promise) {
        std::memcpy(staged(crash_addr), extras.crash_screen, GC_CRASH_SCREEN_BYTES);
        ctx->crash_card = crash_addr;
    }
    ctx->runs = runs_addr;
    ctx->run_count = static_cast<std::uint32_t>(placed.size());
    GcRvzBuffers rvz_buffers;
    rvz_buffers.dctx = rvz_dctx_addr;
    rvz_buffers.stored = rvz_stored_addr;
    rvz_buffers.stored_bytes = rvz_sizes.stored;
    rvz_buffers.slot[0] = rvz_slot_addr[0];
    rvz_buffers.slot[1] = rvz_slot_addr[1];
    rvz_buffers.group_bytes = rvz_sizes.group;
    if (rvz) {
        // The RVZ's reader (gc_rvz.h), staged with the rest of MEM2's data;
        // its buffers need nothing in them.
        fill_gc_rvz_reader(static_cast<gc_rvz*>(staged(rvz_addr)), rvz_setup, rvz_buffers, on_usb);
        ctx->rvz = rvz_addr;
    }
    if (second.on) {
        // A two-disc game (gc_disc.h): disc 1 in, disc 2 ready, the cover
        // closing about 2 s after the game stops the motor (the reference
        // loaders' wait), then looked at every quarter second for a game
        // not yet waiting on it.
        if (second.rvz) fill_gc_rvz_reader(static_cast<gc_rvz*>(staged(rvz2_addr)), second.rvz_setup, rvz_buffers,
                                           second.on_usb);
        auto* change = static_cast<gc_disc_change*>(staged(disc_change_addr));
        change->magic = GC_DISC_MAGIC;
        change->discs[0] = {runs_addr, static_cast<std::uint32_t>(placed.size()), rvz ? rvz_addr : 0};
        change->discs[1] = {runs2_addr, static_cast<std::uint32_t>(second.placed.size()), rvz2_addr};
        change->cover_ticks = 2 * 60750000u;
        change->look_ticks = 60750000u / 4;
        ctx->disc_change = disc_change_addr;
        if (test_disc_change) ctx->flags |= GC_FLAG_DISC_TEST;
        logf("GameCube: disc 2 %s (%s, %u run(s) at 0x%08x%s), changed to when the game stops the disc's motor; "
             "state 0x%08x%s; FST room %u bytes\n",
             second.path.c_str(), second.rvz ? "an RVZ" : "an ISO", static_cast<unsigned>(second.placed.size()),
             runs2_addr, second.on_usb ? ", on the USB drive" : "", disc_change_addr,
             fst_copy_addr ? ", disc 1's packed FST kept in MEM2 too" : "", static_cast<unsigned>(fst_max));
    }
    ctx->alarm_entry = mem2.body + h.alarm_entry;
    ctx->bounce = bounce_addr;
    ctx->bounce_bytes = kBounceBytes;
    ctx->delay_ticks = 2000;  // about 30 microseconds
    // Reads take a GameCube drive's time (gc_drive_ticks) unless the game's
    // Loading speed option says Fast.
    ctx->drive_timing = image.drive_timing ? 1 : 0;
    ctx->beat_ticks = 30375000;  // half a second of the bus clock / 4
    // A game or a pack on the USB drive: d2x's /dev/usb2, kept open across
    // the hand-over like the card's handle, and a keep-alive read of the
    // first sector the game reads there after 30 s without one, so a hard
    // drive that spins down when idle does not make the game's next read
    // take seconds (some games call a slow read a disc error).
    ctx->usb_fd = image.usb_fd >= 0 ? static_cast<std::uint32_t>(image.usb_fd) : 0xFFFFFFFFu;
    if (image.usb_fd >= 0) {
        for (std::size_t i = 0; i < placed.size(); ++i) {
            if (placed[i].kind != GcRun::Kind::Usb) continue;
            ctx->usb_keep_sector = static_cast<std::uint32_t>(placed[i].sector);
            ctx->usb_keep_ticks = 60 * 30375000u;  // 30 s
            break;
        }
    }
    ctx->di_regs = di_regs;
    std::memset(reinterpret_cast<void*>(di_regs), 0, 0x40);
    auto* stream = static_cast<gc_rt_stream*>(staged(stream_addr));
    stream->buf = adp_addr;
    stream->buf_bytes = kStreamBytes;
    stream->sample = 28;
    ctx->stream = stream_addr;
    ctx->trace_sector = trace_sector;
    ctx->trace_count = trace_count;
    ctx->trace_buf = trace_addr;
    if (test_trace) ctx->flags |= GC_FLAG_TRACE_GAMEPLAY;
    if (test_sd_slow) {
        ctx->flags |= GC_FLAG_SD_SLOW;
        logf("GameCube: the SD timing test is on, so each SD request takes at least 1.5 ms plus 0.12 ms per KB.\n");
    }
    if (test_no_ar_hold) {
        ctx->flags |= GC_FLAG_NO_AR_HOLD;
        logf("GameCube: ARAM interrupt hold-back is off, as sd:/riftwii/gc/test/noarhold asks.\n");
    }
    // The Wii Remotes' state (gc_bt.h), zeroed in MEM2's stage: the blob
    // opens the Bluetooth controller at the game's first PADRead. After
    // start-up, idle discovery is serviced by the heartbeat.
    if (test_no_bt) {
        logf("GameCube: Wii Remote Bluetooth polling is off, as sd:/riftwii/gc/test/nobt asks.\n");
    } else {
        ctx->bt = bt_addr;
        static_cast<gc_bt*>(staged(bt_addr))->map = controls;
    }
#if GC_TRIFORCE
    // A Triforce game's boards: what they answer with, then the hooks below.
    if (tri_addr != 0) {
        gc_tri_identity(*static_cast<gc_tri*>(staged(tri_addr)), game_id.size() > 3 ? game_id[3] : 'E');
        ctx->tri = tri_addr;
    }
#endif
    // The GameCube adapter for Wii U: its driver runs from the game's
    // PADRead on the handle the menu opened (gc_gcad.h); its controllers
    // take their ports before the Wii Remotes.
    if (gcad_addr != 0) {
        auto* ad = static_cast<gc_gcad*>(staged(gcad_addr));
        if (extras.hid_catalog != nullptr) {
            std::memcpy(&ad->catalog, extras.hid_catalog, sizeof(ad->catalog));
        }
        ad->fd = extras.adapter_fd;
        ad->ven_fd = extras.ven_fd;
        ad->version = extras.adapter_version;
        ad->known_dev = extras.adapter_dev;
        ad->ticks_per_ms = 60750;  // the timebase, the bus clock / 4 in Wii mode
        ad->rumble = extras.adapter_rumble ? 1 : 0;
        ad->cal = reinterpret_cast<const rtpadcal_table*>(pad_cal_addr);
        for (std::uint8_t& port : ad->port_of) port = GC_PORT_NONE;
        ctx->gcad = gcad_addr;
        logf("GameCube: USB controller driver on (/dev/usb/hid v%u fd %d, adapter device %d, rumble %s), state 0x%08x\n",
             static_cast<unsigned>(extras.adapter_version), static_cast<int>(extras.adapter_fd),
             static_cast<int>(extras.adapter_dev), extras.adapter_rumble ? "on" : "off", gcad_addr);
        if (extras.ven_fd >= 0) {
            logf("GameCube: Xbox 360 pads through /dev/usb/ven fd %d; their setup results go in the SD trace.\n",
                 static_cast<int>(extras.ven_fd));
        }
        // The layouts back to back, each `size` long (the plugin has no rthid.c).
        std::uint32_t at = 0;
        for (unsigned i = 0; i < ad->catalog.count && i < RTHID_CONFIG_MAX; ++i) {
            const auto* mapping = reinterpret_cast<const rthid_layout*>(
                reinterpret_cast<const std::uint8_t*>(ad->catalog.layouts) + at);
            if (at + sizeof(rthid_layout) > ad->catalog.layout_bytes || mapping->size < sizeof(rthid_layout)) break;
            at += mapping->size;
            logf("USB controller %04x:%04x: layout sent to the game (%u report bytes); setup results go in the SD trace.\n",
                 static_cast<unsigned>(mapping->vid), static_cast<unsigned>(mapping->pid),
                 static_cast<unsigned>(mapping->report_bytes));
        }
    }
    // GameCube controllers calibrated in Settings > Controllers: the Wii's
    // own ports take theirs at each PADRead (gc_on_pad_read), the adapter's
    // and the USB pads' in its driver (above).
    if (pad_cal_addr != 0) {
        std::memcpy(staged(pad_cal_addr), extras.pad_calibration, sizeof(rtpadcal_table));
        ctx->pad_cal = pad_cal_addr;
        logf("GameCube: controller calibrations at 0x%08x (%u bytes)\n", pad_cal_addr,
             static_cast<unsigned>(sizeof(rtpadcal_table)));
    }
    auto* memcard = reinterpret_cast<gc_card*>(card_addr);
    std::memset(memcard, 0, sizeof(*memcard));
    // Its landing words (gc_card.h), with the card on or off: a jump to the
    // struct's start shows the crash screen with the jumper's LR and CTR.
    memcard->landing[0] = 0x7C0802A6;  // mflr r0
    memcard->landing[1] = branch(card_addr + 4, blob_addr + h.stray_entry) | 1;  // bl gc_stray_entry
    // Every program shares the same card. Patching a program only sets
    // the hooks and EXI block address it needs to reach this state.
    if (!card_image.empty()) {
        memcard->image = GC_CARD_IMAGE;
        memcard->dirty = reinterpret_cast<std::uint8_t*>(dirty_addr);
        memcard->bytes = card_bytes;
        memcard->on_usb = image.card_on_usb ? 1 : 0;
        memcard->run_count = static_cast<std::uint32_t>(card_runs.size());
        memcard->runs = reinterpret_cast<const gc_card_run*>(card_runs_addr);
        memcard->real_slot_b = image.real_card_b_as_a ? 1 : 0;
    }

    gc_progress("Getting the game ready", 45);
    // What follows patches one program: the disc's own, then each program
    // the game loads itself from the disc (riftwii/gcprograms.hpp), which
    // has its own copy of the SDK. RiftWii's part of MEM1 is set up above
    // for all of them; what a program's patches write there (its hooks'
    // replay slots, the context's function addresses, the ARAM stubs) is
    // that program's, and main_program says whether it is the disc's own,
    // which alone has Reset's restart and the switches through RiftWii.
    // What the jump needs of the disc's own program: Reset's restart table
    // (in MEM2's window, copied there at the jump) and the clocks the game
    // is told.
#if GC_SAVE_STATES
    std::uint32_t state_extra = 0;
    std::uint32_t state_extra_bytes = 0;
#endif
    gc_restart_region restart_table[GC_RESTART_REGIONS] = {};
    std::uint32_t restart_count = 0;
    GcClocks clocks = kWiiClocks;
    // A bonus disc's menu that uses no memory card itself: the game it starts
    // comes back through RiftWii and gets the card then. Never set when this
    // start can bring up a game of its own: a packed one (tgc_offset),
    // another program of the disc (image.exec) or one of its ELF files.
    bool menu_without_card = false;
    auto patch_program = [&](Dol& dol, Code& code, const DvdLow& low, bool ogc, std::uint32_t ogc_di_handler,
                             std::uint32_t ogc_create_alarm, const std::vector<std::uint32_t>& di_starts,
                             bool main_program, std::string& error) -> bool {
        // Hooks into the blob, in the staged code.
        auto hook = [&](std::uint32_t fn, std::uint32_t entry) {
            if (fn != 0) code.put(fn, branch(fn, blob_addr + entry));
        };
        // A hook that runs the original afterwards: its first word to the
        // replay slot, then the jump to its second.
        auto replay_hook = [&](std::uint32_t fn, std::uint32_t entry, std::uint32_t replay, std::uint32_t back) {
            store32(blob_addr + replay, code.at(fn));
            store32(blob_addr + back, 0x3D800000 | ((fn + 4) >> 16));
            store32(blob_addr + back + 4, 0x618C0000 | ((fn + 4) & 0xFFFF));
            hook(fn, entry);
        };
        // The game's picture and language options, while the log still
        // reaches the card (testers send it).
        apply_picture_and_language(image, code, [&](std::uint32_t fn, std::uint32_t entry, std::uint32_t replay,
                                                    std::uint32_t back) {
            // The replay slot runs the first word elsewhere: not a relative branch.
            const unsigned first = opcode(code.at(fn));
            if (first == 16 || first == 18) return false;
            replay_hook(fn, entry, replay, back);
            return true;
        }, h, ctx, test_no_widen, test_no_vi_hook);
        if (image.line240) apply_240p(dol);

        // A Japanese game picks its IPL font (Shift-JIS or ANSI) from the
        // Japanese console strap, VI DTV bit 0x2, which a Western Wii or Wii U
        // leaves clear: Giftpia's and Kururin Squash's system text came out as
        // gaps and stray letters. Every recognized decision, inlined copies
        // too, is told the strap is set (riftwii/gcfont.hpp). The 480p patch
        // above matches only reads of the low two bits, never this bit test,
        // and once the load is replaced nothing later can match it either.
        // Region follows the outer disc, as the card selection does. A
        // localized disc can reuse a TGC with a Japanese header: D43E01's
        // Ocarina of Time / Master Quest program says D43J01. Treating it
        // as Japanese made CARDInit expect Shift-JIS and reject its ANSI
        // card with -13 (encoding), including when asked to format it.
        if (image.id.size() > 3 && image.id[3] == 'J') {
            std::vector<GcFontRead> unclassified;
            const std::vector<GcFontPatch> fonts = find_gc_font_patches(code.ranges(), image.id, &unclassified);
            for (const GcFontPatch& font : fonts) code.put(font.address, font.instruction);
            if (!fonts.empty()) {
                logf("GameCube: %u font choice(s) (OSGetFontEncode, first at 0x%08x) see a Japanese console, so the "
                     "game's system text uses the Shift-JIS font\n",
                     static_cast<unsigned>(fonts.size()), fonts.front().address);
            } else if (unclassified.empty()) {
                logf("GameCube: no font choice (OSGetFontEncode) found: on a Western console this Japanese game's "
                     "system text may come out garbled\n");
            }
            for (const GcFontRead& read : unclassified) {
                // One complete line per uncertain read makes a problem report
                // useful even when a different SDK layout has not been seen yet.
                char words[5 * 9 + 1] = {};
                for (unsigned index = 0; index < read.word_count; ++index) {
                    std::snprintf(words + index * 9, sizeof(words) - index * 9, "%08x ",
                                  static_cast<unsigned>(read.words[index]));
                }
                logf("GameCube: DTV read at 0x%08x was left unchanged because a font-only bit test was not confirmed; "
                     "the load and following instruction words are %s\n", read.address, words);
            }
        }

        // Luigi's Mansion: buffers use the queued heap, callbacks escape only
        // temporary heaps so a scene-queued archive can still live persistently.
        const LmLoader lm = find_lm_loader(game_id, code);
        if (lm.heap_offset != 0) {
            const GcLoadHeaps heaps = find_gc_load_heaps(code.ranges(), lm.group,
                                                       static_cast<std::int32_t>(lm.heap_offset));
            ctx->load_post = lm.post;
            ctx->load_group = lm.group;
            ctx->load_alloc = lm.alloc;
            ctx->load_heap_offset = lm.heap_offset;
            for (std::uint32_t site : lm.post_sites) code.put(site, branch(site, blob_addr + h.hook_load_queued) | 1);  // bl
            code.put(lm.alloc_site, branch(lm.alloc_site, blob_addr + h.hook_load_alloc) | 1);
            logf("GameCube: the file loader's buffers use the heap each load was queued from (post 0x%08x "
                 "from %u place(s), alloc 0x%08x, current heap at r13%+d)\n",
                 static_cast<unsigned>(lm.post), static_cast<unsigned>(lm.post_sites.size()),
                 static_cast<unsigned>(lm.alloc), static_cast<int>(static_cast<std::int32_t>(lm.heap_offset)));
            if (heaps.found) {
                for (unsigned i = 0; i < heaps.offsets.size(); ++i) {
                    ctx->load_root_heap_offsets[i] = static_cast<std::uint32_t>(heaps.offsets[i]);
                }
                code.put(lm.callbacks_site, branch(lm.callbacks_site, blob_addr + h.hook_load_callbacks) | 1);
                code.put(lm.callbacks_done_site, branch(lm.callbacks_done_site, blob_addr + h.hook_load_callbacks_done) | 1);
                logf("GameCube: the file loader's callbacks keep the current heap when it is one of the game's main "
                     "heaps at r13%+d and r13%+d or JKRHeap's system and root heaps at r13%+d and r13%+d; "
                     "otherwise they use the queued heap to avoid a temporary heap\n",
                     static_cast<int>(heaps.offsets[0]), static_cast<int>(heaps.offsets[1]),
                     static_cast<int>(heaps.offsets[2]), static_cast<int>(heaps.offsets[3]));
            } else {
                logf("GameCube: the file loader's callback heaps were not identified; callbacks keep the game's "
                     "current heap, so only read buffers are protected from temporary heaps\n");
            }
        } else if (gc_loads_use_queued_heap(game_id)) {
            logf("GameCube: Luigi's Mansion's file loader was not found; it allocates from whichever heap is current\n");
        }

        ctx->set_alarm = low.set_alarm;
        // The hooks, in the staged code. A libogc game's DI command starts jump
        // to the slots instead (gc_rt.h, "libogc"): the store, a frame for r0
        // and LR, gc_di_common, and back.
        if (ogc) {
            ctx->ogc_create_alarm = ogc_create_alarm;
            ctx->ogc_alarm_entry = mem2.body + h.alarm_entry_ogc;
            ctx->di_handler = ogc_di_handler;
            for (std::size_t i = 0; i < di_starts.size(); ++i) {
                const std::uint32_t site = di_starts[i];
                const std::uint32_t slot = di_slots_addr + static_cast<std::uint32_t>(i) * GC_DI_SLOT_WORDS * 4;
                const std::uint32_t words[GC_DI_SLOT_WORDS] = {
                    code.at(site),
                    0x9421FFF0,  // stwu r1,-16(r1)
                    0x90010008,  // stw r0,8(r1)
                    0x7C0802A6,  // mflr r0
                    0x9001000C,  // stw r0,12(r1)
                    branch(slot + 20, blob_addr + h.di_common) | 1,  // bl gc_di_common
                    0x8001000C,  // lwz r0,12(r1)
                    0x7C0803A6,  // mtlr r0
                    0x80010008,  // lwz r0,8(r1)
                    0x38210010,  // addi r1,r1,16
                    branch(slot + 40, site + 4),  // b back
                };
                for (unsigned k = 0; k < GC_DI_SLOT_WORDS; ++k) store32(slot + 4 * k, words[k]);
                code.put(site, branch(site, slot));
            }
        } else {
            hook(low.read, h.hook_read);
            hook(low.seek, h.hook_seek);
            hook(low.disk_id, h.hook_disk_id);
            hook(low.inquiry, h.hook_inquiry);
            // With a second disc the stop of the motor changes discs
            // (gc_on_stop_motor); otherwise it is only answered, as before.
            hook(low.stop_motor, ctx->disc_change != 0 ? h.hook_stop_motor : h.hook_cb_r3);
            hook(low.request_error, h.hook_cb_r3);
            if (ctx->disc_change != 0 && low.stop_motor == 0)
                logf("GameCube: DVDLowStopMotor was not found: the game cannot ask for disc 2\n");
            hook(low.audio_status, h.hook_audio_status);
            hook(low.audio_config, h.hook_cb_r5);
            hook(low.audio_stream, h.hook_audio_stream);
        }
#if GC_TRIFORCE
        // A Triforce game: its arcade SDK's board functions to the blob
        // (gc_tri.h). SITransfer runs the original for ports 2-4. The
        // addresses were found in the disc's own program, so a program the
        // game loads itself never gets them.
        if (main_program && low.triforce && !triforce_on) {
            logf("GameCube: Triforce game, but these arcade functions were not found, so its boards are not "
                 "answered and it stops at its start: %s\n",
                 triforce.missing.c_str());
        } else if (main_program && triforce_on) {
            const std::uint32_t table = blob_addr + h.tri_hooks;
            for (unsigned i = 0; i < GC_TRI_HOOKS; ++i) {
                const std::uint32_t fn = triforce.hooks[i];
                const std::uint32_t entry = load32(table + 12 * i);
                if (i == GC_TRI_SI_TRANSFER)
                    replay_hook(fn, entry, load32(table + 12 * i + 4), load32(table + 12 * i + 8));
                else
                    hook(fn, entry);
            }
            logf("GameCube: Triforce boards answered by RiftWii (state 0x%08x): SITransfer 0x%08x, baseboard EXI "
                 "0x%08x-0x%08x, media board write 0x%08x, inquiry 0x%08x, command 0x%08x; the controller in port 1 "
                 "is the cabinet (Start, A coin, B item, X cancel, stick wheel, R accelerator, L brake)\n",
                 tri_addr, triforce.hooks[GC_TRI_SI_TRANSFER], triforce.hooks[GC_TRI_EXI_CONNECT],
                 triforce.hooks[GC_TRI_EXI_WRITE_LANCNT], triforce.hooks[GC_TRI_DI_WRITE],
                 triforce.hooks[GC_TRI_DI_INQUIRY], triforce.hooks[GC_TRI_DI_EXECUTE]);
        }
#endif
        // The main program's patching takes most of a launch (seconds on a
        // Wii): the bar moves through it, step by step.
        if (main_program) gc_progress("Getting the game ready", 52);
        const unsigned di_patches = redirect_di_registers(code, di_regs);
        unsigned wii_mixed = 0;
        const unsigned wii_blocks = redirect_wii_blocks(code, wii_mixed);
        logf("GameCube: %u SI/EXI/AI register base(s) moved to 0xCD00 (%u also used elsewhere, left)\n", wii_blocks,
             wii_mixed);
        const std::uint32_t ai_dma = find_dsp_stores(code, {0xCC005030, 0xCC005032, 0xCC005036});
        if (ai_dma != 0) {
            const std::uint32_t first = code.at(ai_dma);
            if ((first >> 26) == 18 || (first >> 26) == 16) {
                error = "AIInitDMA starts with a branch (not handled yet)";
                return false;
            }
            replay_hook(ai_dma, h.hook_ai_dma, h.replay_ai_dma, h.continue_ai_dma);
        }
        // Volume boost: every buffer AIInitDMA hands the AI is scaled in
        // its hook (gc_volume.h). The AI's own volume register would
        // change only the disc's streamed music.
        if (image.volume_boost_db != 0 && ai_dma != 0) {
            ctx->volume_gain = gc_volume_gain(image.volume_boost_db);
            logf("GameCube: Volume boost +%u dB: each sound buffer AIInitDMA 0x%08x plays is scaled by %u/256, "
                 "clamped\n",
                 image.volume_boost_db, ai_dma, ctx->volume_gain);
        } else if (image.volume_boost_db != 0) {
            logf("GameCube: Volume boost +%u dB not applied: AIInitDMA was not found\n", image.volume_boost_db);
        }
        // PADRead: the Wii Remotes are polled from it, and the test presses
        // go in there.
        std::uint32_t pad_read = find_pad_read(code);
        if (pad_read == 0) pad_read = find_pad_read_gcc(code);
        const std::int32_t pad_enabled_offset = find_gc_pad_enabled_offset(code.ranges(), pad_read);
#if GC_NETPLAY
        std::uint32_t net_text_end = 0;
        std::vector<std::uint32_t> net_sdk_anchors;
        if (main_program && play_addr) {
            auto* play = static_cast<gc_netplay*>(staged(play_addr));
            auto update = find_net_update(code, pad_read, *play);
            std::uint32_t disable_irq = 0, restore_irq = 0;
            if (!pad_read || !h.hook_net_frame ||
                !hook_net_sdk(code, *play, blob_addr, h, disable_irq, restore_irq, net_text_end, net_sdk_anchors)) {
                error = "No verified RiftPlay frame hook for this disc.";
                return false;
            }
            std::uint32_t callback_setter = 0;
            bool mt_random = false;
            const auto find_random_state = [&] {
                const GcMersenneTwister mt = find_gc_mersenne_twister(code.ranges());
                if (mt.mti != 0) {
                    play->random_word[0] = mt.mti;
                    if (mt.mt != 0) play->random_word[1] = mt.mt;
                    mt_random = true;
                } else if (mt.mt != 0) {
                    play->random_word[0] = mt.mt;
                    mt_random = true;
                }
            };
            const auto log_random_state = [&] {
                if (mt_random) {
                    logf("GameCube: Netplay checks the Mersenne Twister random state (%08x%s).\n",
                         play->random_word[0], play->random_word[1] ? " and table start" : "");
                } else if (!play->random_word[0] && !play->random_word[1] && !play->random_word[2]) {
                    logf("GameCube: Netplay did not find a random generator, so random values are not checked "
                         "between consoles.\n");
                }
            };
            if (!update) {
                // A rejected manager can leave its metadata behind; only a
                // fallback that finds its own seed may set it again.
                for (auto& word : play->random_word) word = 0;
                play->direct_stream = 0;
                const std::uint32_t pad_sampling = find_gc_pad_sampling(code.ranges());
                const GcNetCallbackMatch cb =
                    find_gc_pad_callback(code.ranges(), pad_read, disable_irq, restore_irq, pad_sampling);
                if (cb.callback != 0 && !cb.registrations.empty()) {
                    for (std::uint32_t site : cb.registrations) code.put(site, 0x38600000);
                    play->callback = cb.callback;
                    play->retrace_gate = 1;
                    update = play->retrace;
                    callback_setter = cb.setter;
                    find_random_state();
                }
            }
            bool periodic_found = false;
            if (!update && ctx->set_alarm && h.hook_net_periodic_pad && h.hook_net_periodic_read &&
                h.hook_net_periodic_push) {
                const std::uint32_t periodic_alarm =
                    find_gc_os_set_periodic_alarm(code.ranges(), ctx->set_alarm, disable_irq, restore_irq);
                if (periodic_alarm != 0) {
                    net_sdk_anchors.push_back(periodic_alarm);
                    const GcPeriodicPadMatch pad =
                        find_gc_periodic_pad(code.ranges(), pad_read, periodic_alarm);
                    if (pad.callback != 0 && pad.registration != 0 && pad.read_site != 0) {
                        // The real alarm keeps running its handler; note the
                        // registration (its thread) when the original runs.
                        code.put(pad.registration, branch(pad.registration, blob_addr + h.hook_net_periodic_pad) | 1);
                        // Gate the handler's pad read; a separate raw-queue
                        // push runs only on ticks that admitted an update.
                        code.put(pad.read_site, branch(pad.read_site, blob_addr + h.hook_net_periodic_read) | 1);
                        if (!pad.combined && pad.push_site != 0) {
                            code.put(pad.push_site, branch(pad.push_site, blob_addr + h.hook_net_periodic_push) | 1);
                        }
                        play->periodic = 1;
                        play->periodic_combined = pad.combined ? 1 : 0;
                        play->periodic_handler = pad.callback;
                        play->periodic_sampled_for = 0xFFFFFFFFu;
                        play->retrace_gate = 1;
                        update = play->retrace;
                        play->retrace = blob_addr + h.replay_net_frame;
                        callback_setter = pad.registration;
                        const std::uint32_t queue_count =
                            find_gc_pad_queue_count(code.ranges(), disable_irq, restore_irq);
                        if (queue_count != 0 && h.hook_net_periodic_queue != 0) {
                            replay_hook(queue_count, h.hook_net_periodic_queue, h.replay_net_periodic_queue,
                                        h.continue_net_periodic_queue);
                            play->periodic_paced = 1;
                        } else if (queue_count == 0) {
                            logf("GameCube: Netplay did not find HSD_PadGetRawQueueCount, so the periodic handler's updates are not paced by the game consuming its queued pad sample.\n");
                        }
                        gc_far_jump(static_cast<std::uint32_t*>(staged(mem2.body + h.replay_net_periodic_registration)),
                                    periodic_alarm);
                        gc_far_jump(static_cast<std::uint32_t*>(staged(mem2.body + h.replay_net_periodic_read)),
                                    pad.read_fn);
                        if (!pad.combined && pad.push_fn != 0) {
                            gc_far_jump(static_cast<std::uint32_t*>(staged(mem2.body + h.replay_net_periodic_push)),
                                        pad.push_fn);
                        }
                        periodic_found = true;
                        find_random_state();
                        if (pad.combined) {
                            logf("GameCube: Netplay gates the periodic controller handler %08x: its pad read and queue push at %08x admit one update when the agreed input is ready.\n",
                                 pad.callback, pad.read_site);
                        } else {
                            logf("GameCube: Netplay gates the periodic controller handler %08x: its pad read at %08x admits one update when the agreed input is ready, and its queue push at %08x is skipped otherwise.\n",
                                 pad.callback, pad.read_site, pad.push_site);
                        }
                    } else {
                        logf("GameCube: Netplay found OSSetPeriodicAlarm at %08x, but not a unique controller pad read and queue push in its handler.\n",
                             periodic_alarm);
                    }
                }
            }
            if (!periodic_found && !update) {
                // A partial manager match is not evidence that any of its
                // small-data words belong to this game's simulation.
                for (auto& word : play->random_word) word = 0;
                play->logic_word = 0;
                play->direct_stream = 0;
                play->sdk_input = 1;
                update = play->retrace;
                // A game that counts video fields in its own VI retrace callback
                // (F-Zero GX) would advance that count on fields that fall during
                // a shared-input wait. Run each callback once per agreed update.
                {
                    const GcRetraceCallbacks retrace = find_gc_retrace_callbacks(code.ranges(), update);
                    for (unsigned index = 0; index < retrace.count && index < 2; ++index) {
                        const std::uint32_t hook =
                            blob_addr + (index == 0 ? h.hook_net_retrace : h.hook_net_retrace2);
                        code.put(retrace.site[index], branch(retrace.site[index], hook) | 1);
                        code.put(retrace.site[index] + 4, 0x60000000);  // blrl replaced by the stub's return
                        play->retrace_slot[index] = retrace.slot[index];
                    }
                    if (retrace.count)
                        logf("GameCube: Netplay runs the game's video retrace callbacks (%u) once per agreed update.\n",
                             retrace.count);
                }
                // A late field must not skip a simulation step (Mario Power Tennis).
                // Keep the real wait for pacing, but save the agreed update in r29
                // instead of the local count. The wait preserves r29 across the call.
                if (const auto site = find_gc_retrace_update(code.ranges(), update)) {
                    const std::uint32_t frame = play_addr + offsetof(gc_netplay, frame);
                    code.put(site, 0x3FA00000 | ((frame + 0x8000) >> 16));  // lis r29,frame@ha
                    code.put(site + 4, branch(site + 4, site + 20));
                    code.put(site + 24, 0x83BD0000 | (frame & 0xFFFF));  // lwz r29,frame@l(r29)
                    logf("GameCube: Netplay saves the shared update as the video count at %08x.\n", site);
                }
                // Wait inside the gate without entering our own hook again.
                play->retrace = blob_addr + h.replay_net_frame;
                logf("GameCube: Netplay uses SDK controller reads at %08x or video waits at %08x for interrupt sampling.\n",
                     pad_read, update);
            } else if (periodic_found) {
                log_random_state();
            } else if (play->callback) {
                if (update == play->retrace) {
                    play->retrace = blob_addr + h.replay_net_frame;
                    logf("GameCube: Netplay gates at video wait %08x and runs controller callback %08x on the game thread (turned off registration through %08x).\n",
                         update, play->callback, callback_setter);
                } else {
                    logf("GameCube: Netplay uses the game's update at %08x and controller callback at %08x.\n",
                         update, play->callback);
                }
                log_random_state();
            } else if (play->direct_stream) {
                logf("GameCube: Netplay uses the direct controller manager at %08x.\n", update);
            } else {
                logf("GameCube: Netplay uses the global controller manager at %08x.\n", update);
            }
            replay_hook(update, h.hook_net_frame, h.replay_net_frame, h.continue_net_frame);
            // VIGetNextField answers from where the TV's beam is at that
            // moment, which no two consoles share. Mario Party 5 and 6 ask
            // it once at start-up and wait one more frame on one answer, so
            // about every other launch one console stayed an update behind
            // the other and the session stopped at its first check. In
            // netplay the answer is the parity of the shared update count:
            // the same on every console, changing once per update. A game
            // that polled it until it changed, within one update, would
            // wait forever; the games seen ask once and wait for the TV
            // with VIWaitForRetrace, which is the update itself.
            if (const std::uint32_t pad_reset =
                    find_gc_pad_reset(code.ranges(), pad_read, pad_enabled_offset, disable_irq, restore_irq)) {
                play->pad_reset = pad_reset;
                net_sdk_anchors.push_back(pad_reset);
                logf("GameCube: Netplay can enable local controller ports through PADReset %08x.\n", pad_reset);
            }
            if (const std::uint32_t next_field = find_vi_next_field(code)) {
                net_sdk_anchors.push_back(next_field);
                const std::uint32_t frame = play_addr + offsetof(gc_netplay, frame);
                code.put(next_field, 0x3C600000 | ((frame + 0x8000) >> 16));  // lis r3,frame@ha
                code.put(next_field + 4, 0x80630000 | (frame & 0xFFFF));      // lwz r3,frame@l(r3)
                code.put(next_field + 8, 0x546307FE);                          // clrlwi r3,r3,31
                code.put(next_field + 12, 0x4E800020);                         // blr
                logf("GameCube: Netplay answers the TV field from the update count at %08x.\n", next_field);
            }
            // Soulcalibur II stirs its random generators in a loop until a
            // video retrace callback moves a flag: about 8,800 rand() calls
            // an update, and as many more as each console waits for the
            // other, so the two sets of random numbers parted before the
            // first fight (a different sound bank loaded on each). Even one
            // stir per pass parts them: at start-up the loop doesn't run
            // exactly once per update (one console skipped two passes in
            // its first four updates). So the loop only waits; the random
            // numbers move when the game's own logic draws them, from the
            // seed the shared clock gave both consoles.
            // The wait itself could hang: netplay runs the callback once an
            // update, and when it ran during the frame, before the loop
            // noted the flag, the loop waited for a second one that only
            // the next update brings (the host stopped at character
            // select). With the callbacks run once an update, the loop
            // waits until this update's have run (retrace_done).
            if (const GcRandomStir stir = find_gc_random_stir(code.ranges()); stir.branch) {
                const std::uint32_t loop = stir.wait - 4;
                if (play->sdk_input && play->retrace_slot[0] && stir.branch - loop >= 20) {
                    const std::uint32_t frame = play_addr + offsetof(gc_netplay, frame);
                    const std::uint32_t done = play_addr + offsetof(gc_netplay, retrace_done);
                    code.put(loop, 0x3D800000 | ((frame + 0x8000) >> 16));      // lis r12,frame@ha
                    code.put(loop + 4, 0x800C0000 | (frame & 0xFFFF));          // lwz r0,frame@l(r12)
                    code.put(loop + 8, 0x3D800000 | ((done + 0x8000) >> 16));   // lis r12,done@ha
                    code.put(loop + 12, 0x818C0000 | (done & 0xFFFF));          // lwz r12,done@l(r12)
                    code.put(loop + 16, 0x7C006000);                            // cmpw r0,r12
                    code.put(loop + 20, 0x4082FFEC);                            // bne loop
                    for (std::uint32_t at = loop + 24; at <= stir.branch; at += 4) code.put(at, 0x60000000);
                    logf("GameCube: Netplay turns off the game's stirring of its random numbers while it waits for the TV (loop at %08x), which no two consoles would do alike, and the loop waits for this update's video callback.\n",
                         loop);
                } else {
                    code.put(loop, 0x60000000);                                                    // nop: no stir
                    code.put(stir.branch, 0x41820000u | ((stir.wait - stir.branch) & 0xFFFCu));  // beq wait
                    logf("GameCube: Netplay turns off the game's stirring of its random numbers while it waits for the TV (loop at %08x), which no two consoles would do alike.\n",
                         loop);
                }
                if (!play->random_word[0] && !play->random_word[1] && !play->random_word[2])
                    play->random_word[0] = stir.rand_word;
            }
        }
#endif
        const std::uint32_t si_types = find_gc_si_type_cache(code.ranges(), pad_read);
        // A structural match must name a complete array in the game's own
        // data/BSS. Never follow an inferred pointer into code or free memory.
        bool si_types_in_data = dol.bss_size >= 16 && si_types >= dol.bss &&
                                si_types - dol.bss <= dol.bss_size - 16;
        for (const Section& section : dol.data) {
            if (section.bytes.size() >= 16 && si_types >= section.address &&
                si_types - section.address <= section.bytes.size() - 16) si_types_in_data = true;
        }
        ctx->si_type_cache = si_types_in_data ? si_types : 0;
        ctx->pad_enabled_offset = pad_enabled_offset;
        // Each program's own, or none: never the value of the program patched before.
        ctx->pad_sampling = 0;
        std::uint32_t motor = 0;
        if (pad_read != 0) {
            replay_hook(pad_read, h.hook_pad_read, h.replay_pad_read, h.continue_pad_read);
            if (test_presses) ctx->flags |= GC_FLAG_PRESS;
            if (test_fake_remote || test_fake_pro) ctx->flags |= GC_FLAG_FAKE_REMOTE;
            if (test_fake_pro) ctx->flags |= GC_FLAG_FAKE_PRO;
            if (test_leave) ctx->flags |= GC_FLAG_LEAVE;
            if (test_state) ctx->flags |= GC_FLAG_STATE_TEST;
            if (test_crash || test_crash_black) ctx->flags |= GC_FLAG_CRASH;
            if (test_crash_black) ctx->flags |= GC_FLAG_CRASH_BLACK;
            // SIProbe: a game that reads only the ports SIProbe calls a
            // controller (Mario Kart: Double Dash!!) hears one on a Wii
            // Remote's port where no GameCube port answers, as on a Wii U.
            const std::uint32_t si_probe = find_gc_si_probe(code.ranges(), pad_read);
            if (si_probe != 0) {
                replay_hook(si_probe, h.hook_si_probe, h.replay_si_probe, h.continue_si_probe);
                ctx->si_probe = si_probe;
            }
            // The SDK's SamplingHandler: a game that reads its controllers
            // from a sampling callback (007 NightFire's missions) has them
            // read only at the SI's polling interrupt, which a Wii with no
            // GameCube controller plugged in never raises; the blob then
            // calls it once a frame (gc_sample_tick).
            ctx->pad_sampling = find_gc_pad_sampling(code.ranges());
            if (test_no_si_sample && ctx->pad_sampling != 0) ctx->flags |= GC_FLAG_NO_SI_SAMPLE;
            // PADControlMotor: a Wii Remote on the port the game rumbles
            // rumbles too, unless Settings' Wii Remote rumble (or this game's
            // own Rumble) is off, as for Wii games. The game's own function
            // runs first, for a GameCube controller on the port.
            const auto ranges = code.ranges();
            std::string motor_error;
            if (test_no_motor)
                logf("GameCube: PADControlMotor not hooked, as sd:/riftwii/gc/test/nomotor asks: no Wii Remote rumble\n");
            else if (!find_gc_pad_motor(ranges, motor, motor_error))
                logf("GameCube: Wii Remote rumble off: %s\n", motor_error.c_str());
            if (motor != 0) {
                replay_hook(motor, h.hook_pad_motor, h.replay_pad_motor, h.continue_pad_motor);
                if (!extras.rumble_off) ctx->flags |= GC_FLAG_REMOTE_RUMBLE;
                if (test_rumble) {
                    ctx->flags |= GC_FLAG_RUMBLE_TEST;
                    ctx->test_motor = motor;
                }
            }
        }
        if (test_stream_only) ctx->flags |= GC_FLAG_STREAM_ONLY;
        // The game's own code words that need a different value in Wii mode
        // (gc_code_fixes, riftwii/gxpatches.hpp). Each is checked against the
        // word it expects first, so another version of the game is left as it is.
        for (const GcCodeFix& fix : gc_code_fixes(game_id)) {
            if (!code.has(fix.address) || code.at(fix.address) != fix.expected) {
                logf("GameCube: game fix at 0x%08x not applied, the game's code is not what it was made for (%s)\n",
                     static_cast<unsigned>(fix.address), fix.what);
                continue;
            }
            code.put(fix.address, fix.replacement);
            logf("GameCube: game fix at 0x%08x: %s\n", static_cast<unsigned>(fix.address), fix.what);
        }
        if (main_program) gc_progress("Getting the game ready", 58);
        // Reset restarts the game, as on a GameCube (gc_on_hot_reset): the
        // game's OSResetSystem and its reset routine go to the blob, and MEM1's
        // pieces as they are at the jump are kept in MEM2 to be put back, in
        // this order: the zeroed BSS and DI stand-in, then the game's sections,
        // BI2, the FST and low memory (copied there just before the jump).
        const GcResetFunctions reset = find_gc_reset_functions(code.ranges());
        const bool reset_hookable = reset.reset_system != 0 && opcode(code.at(reset.reset_system)) != 16 &&
                                    opcode(code.at(reset.reset_system)) != 18;
        GcRestartPlan restart;
        if (main_program && reset_hookable && gc_restart_known_to_work(game_id)) {
            std::vector<GcRestartPiece> pieces;
            if (dol.bss_size != 0) pieces.push_back({dol.bss, dol.bss_size, true});
            pieces.push_back({di_regs, kGcDiRegsBytes, true});
            for (const Section& s : dol.text)
                pieces.push_back({s.address, static_cast<std::uint32_t>(s.bytes.size()), false});
            for (const Section& s : dol.data)
                pieces.push_back({s.address, static_cast<std::uint32_t>(s.bytes.size()), false});
            pieces.push_back({bi2_addr, static_cast<std::uint32_t>(bi2.size()), false});
            if (!fst.empty()) pieces.push_back({fst_addr, static_cast<std::uint32_t>(fst.size()), false});
            pieces.push_back({0x80000000, kGameFloor - 0x80000000, false});
            restart = plan_gc_restart(pieces, kGcRestartWindow, kGcRestartWindowBytes - kGcRestartStackBytes,
                                      GC_RESTART_REGIONS);
        }
        // The table, kept out here (the plan's own vector may be in MEM2's
        // window). Only the disc's own program plans one.
        if (main_program) restart_count = static_cast<std::uint32_t>(restart.regions.size());
        // Hooked for every game: the ones without a restart go back to RiftWii
        // on Reset (gc_on_reset_system), rather than stop the console.
        if (reset_hookable) {
            replay_hook(reset.reset_system, h.hook_reset_system, h.replay_reset_system, h.continue_reset_system);
            hook(reset.hardware_reset, h.hook_hot_reset);
            ctx->reset_system = reset.reset_system;
            if (test_reset) ctx->flags |= GC_FLAG_RESET_TEST;
        }
        if (main_program && restart_count != 0) {
            for (std::uint32_t i = 0; i < restart_count; ++i)
                restart_table[i] = {restart.regions[i].address, restart.regions[i].length, restart.regions[i].source};
            ctx->entry = dol.entry;
            ctx->restart_regions = restart.table;
            ctx->restart_count = restart_count;
            ctx->restart_stack = kGcRestartWindow + kGcRestartWindowBytes - 16;  // a frame's back chain and LR above it
            logf("GameCube: Reset restarts the game: OSResetSystem 0x%08x, reset routine 0x%08x, MEM1 kept in %u "
                 "piece(s), 0x%08x-0x%08x%s\n",
                 reset.reset_system, reset.hardware_reset, static_cast<unsigned>(restart_count), restart.table,
                 restart.end, pad_read != 0 ? "" : " (PADRead not found: only the game's own Reset)");
        } else if (main_program && reset_hookable && gc_restart_known_to_work(game_id)) {
            logf("GameCube: Reset goes back to RiftWii: the game's memory does not fit in the restart's %u MB\n",
                 static_cast<unsigned>(kGcRestartWindowBytes >> 20));
        } else if (reset_hookable) {
            logf("GameCube: Reset goes back to RiftWii, as holding HOME (OSResetSystem 0x%08x): this game's restart is "
                 "not known to work yet\n",
                 reset.reset_system);
        } else {
            logf("GameCube: Reset goes back to RiftWii, as holding HOME: OSResetSystem and the reset routine were not "
                 "found\n");
        }
        // The disc's own program alone: a program the game loads itself is
        // not one exec.txt can name.
        if (main_program) {
            // A switch to another program on the disc (OSExec, or a restart into a
            // named program) goes back through RiftWii, which starts the image
            // again with that program (gc_on_boot_dol): sd:/riftwii/gc/exec.txt,
            // "--idle--" and the image, is the launch the blob fills in. For an
            // image on the SD card or the USB drive, whose headless launch
            // RiftWii carries out at its next start, and with a way back to
            // leave by. The file is on the SD card either way: the blob writes
            // it there as it does a USB game's memory card.
            // A bonus disc's menu (the Zelda Ocarina of Time / Master Quest disc,
            // the Wind Waker demo disc) starts its games another way: each is a
            // whole disc packed in a TGC image, whose program the menu reads with
            // its own loader and jumps to, unpatched. Its read of a TGC's header
            // or of its program goes back through RiftWii the same way
            // (gc_on_tgc_read, runtime/gc/gc_tgc.h).
            // Not with packs, which move the disc's files.
#if GC_PROGRAMS
            const std::vector<GcTgc> tgcs = pack == nullptr ? find_gc_tgc_starts(f, fst) : std::vector<GcTgc>();
            // A game from a TGC image reads its own disc ID, the packed header's.
            if (tgc_offset != 0) ctx->disc_id_offset = tgc.boot_at();
            {
                std::vector<CodeRange> data_ranges;
                for (const Section& s : dol.data) data_ranges.push_back(CodeRange{s.address, s.bytes.data(), s.bytes.size()});
                // Or, in an SDK from before it, __OSReboot (find_gc_old_reboot):
                // the blob then takes the program from 0x800030EC.
                std::uint32_t boot_dol = find_gc_boot_dol(code.ranges(), data_ranges);
                const bool old_reboot = boot_dol == 0 && (boot_dol = find_gc_old_reboot(code.ranges())) != 0;
                const char* const boot_dol_name = old_reboot ? "__OSReboot" : "__OSBootDolSimple";
                const unsigned first = boot_dol != 0 ? opcode(code.at(boot_dol)) : 0;
                const bool boot_dol_branch = boot_dol != 0 && (first == 16 || first == 18);
                // A game from a TGC image: exec.txt names programs by their offset
                // on the outer disc and starts them with its boot.bin and FST, not
                // the TGC's, so its own switches run as made (not seen in a game).
                const bool from_tgc = tgc_offset != 0;
                const bool boot_dol_hookable = boot_dol != 0 && !boot_dol_branch && !from_tgc;
                // The test switch calls the hook with __OSBootDol's arguments,
                // which the old restart hook (__OSReboot) would not read.
                const bool exec_test_on = test_exec && !boot_dol_branch && !old_reboot;
                const char* const boot_dol_off = boot_dol_branch ? "its first word is a branch"
                                                 : from_tgc      ? "the game came from a TGC image, whose programs exec.txt "
                                                                   "cannot name"
                                                                 : nullptr;
                // usb:/ or usb<N>:/ for a partition RiftWii mounted of its own.
                const bool on_sd_or_usb = image.path.compare(0, 4, "sd:/") == 0 || image.path.compare(0, 3, "usb") == 0;
                std::string why_not;
                if (!boot_dol_hookable && !exec_test_on && tgcs.empty())
                    why_not = boot_dol_off != nullptr ? boot_dol_off
                                                      : "the game has no switch to another program (__OSBootDolSimple not found)";
                else if (!on_sd_or_usb) why_not = "only for a game on the SD card or the USB drive";
                else if (ctx->leave_buf == 0) why_not = "there is no way back to RiftWii";
                else if (image.path.size() + image.id.size() > 400) why_not = "the image's path is too long for exec.txt";
                std::uint32_t exec_sector = 0;
                if (why_not.empty()) {
                    static const char kExec[] = "sd:/riftwii/gc/exec.txt";
                    std::vector<std::uint8_t> sector(512, 0);
                    const std::string text = "--idle--\npath=" + image.path + "\ngame=" + image.id + "\n";
                    std::copy(text.begin(), text.end(), sector.begin());
                    Fat32File ef;
                    if (write_sd_capture(kExec, sector, ef, why_not))
                        exec_sector = static_cast<std::uint32_t>(ef.fragments[0].sector);
                    else if (why_not.empty())
                        why_not = "sd:/riftwii/gc/exec.txt could not be made";
                }
                if (exec_sector != 0 && exec_test_on) ctx->flags |= GC_FLAG_EXEC_TEST;
                if (exec_sector != 0 && boot_dol_hookable) {
                    replay_hook(boot_dol, h.hook_boot_dol, h.replay_boot_dol, h.continue_boot_dol);
                    ctx->exec_sector = exec_sector;
                    if (old_reboot) ctx->flags |= GC_FLAG_OLD_REBOOT;
                    logf("GameCube: a switch to another program (%s 0x%08x) goes back through RiftWii, which "
                         "starts the image again with it (sd:/riftwii/gc/exec.txt, sector %u)\n",
                         boot_dol_name, boot_dol, exec_sector);
                } else if (exec_sector != 0 && exec_test_on) {
                    ctx->exec_sector = exec_sector;
                    logf("GameCube: the test of a program switch at the 1500th pad read (sd:/riftwii/gc/exec.txt, sector %u)\n",
                         exec_sector);
                }
                if (boot_dol != 0 && !(exec_sector != 0 && boot_dol_hookable)) {
                    logf("GameCube: a switch to another program (%s 0x%08x) runs as made, unpatched: %s\n", boot_dol_name,
                         boot_dol, boot_dol_off != nullptr ? boot_dol_off : why_not.c_str());
                }
                // The TGC images' programs, whose reads the blob watches. A sector
                // word of their own, so a disc with TGCs alone keeps the restart a
                // game without a program switch has (gc_on_reset_system).
                if (exec_sector != 0 && !tgcs.empty()) {
                    ctx->tgc_sector = exec_sector;
                    ctx->tgc_count = static_cast<std::uint32_t>(tgcs.size());
                    gc_rt_cold* const tgc_cold = static_cast<gc_rt_cold*>(staged(cold_addr));
                    for (std::size_t i = 0; i < tgcs.size(); ++i) {
                        tgc_cold->tgc_offset[i] = tgcs[i].disc_offset;
                        tgc_cold->tgc_dol_start[i] = tgcs[i].dol_at();
                        tgc_cold->tgc_dol_end[i] = tgcs[i].dol_end();
                    }
                    logf("GameCube: the menu's start of a game packed in a TGC image (%u on the disc) goes back through "
                         "RiftWii, which starts that game with the usual patches (sd:/riftwii/gc/exec.txt, sector %u)\n",
                         static_cast<unsigned>(tgcs.size()), exec_sector);
                    // A menu that hands the game it starts an argument list
                    // (the Zelda Ocarina of Time / Master Quest disc: which
                    // ROM, rumble, progressive scan, the memory card): its
                    // start routine is hooked, and the list goes into
                    // exec.txt with the TGC's offset.
                    const GcTgcMenuStart menu = find_gc_tgc_menu_start(code.ranges());
                    // The routine must be in the program's own code (a call
                    // can name any address): else nothing is hooked.
                    const bool menu_in_code = menu.start != 0 && code.has(menu.start);
                    const unsigned menu_first = menu_in_code ? opcode(code.at(menu.start)) : 0;
                    if (menu_in_code && menu_first != 16 && menu_first != 18) {
                        replay_hook(menu.start, h.hook_tgc_start, h.replay_tgc_start, h.continue_tgc_start);
                        static_cast<gc_rt_cold*>(staged(cold_addr))->tgc_start_hooked = 1;
                        logf("GameCube: the menu's start routine 0x%08x is hooked, so the game it starts gets the "
                             "arguments the menu gives it (its list at 0x%08x)\n",
                             static_cast<unsigned>(menu.start), static_cast<unsigned>(menu.args));
                    } else if (menu_in_code) {
                        logf("GameCube: the menu's start routine 0x%08x begins with a branch and is left alone; the "
                             "game it starts gets no arguments\n",
                             static_cast<unsigned>(menu.start));
                    }
                } else if (!tgcs.empty()) {
                    logf("GameCube: the menu's start of a game packed in a TGC image runs as made, unpatched: %s\n",
                         why_not.c_str());
                }
            }
#endif /* GC_PROGRAMS */
        }
        // The memory card: the EXI functions to the blob (gc_card.h).
        if (!card_image.empty()) {
            // The disc's ID tells the finder the few games whose 0x40-byte SDK
            // links no EXIProbeEx (gcexi.cpp's links_no_probe_ex).
            const GcExiFunctions found_exi = find_gc_exi_functions(code.ranges(), game_id);
            const auto& exi = found_exi.hooks;
            const std::uint32_t ecb = found_exi.blocks;
            // All or nothing (riftwii/gcexi.hpp's decide_gc_exi_hooks): a game
            // whose card functions are only partly hooked would reach the Wii's
            // own EXI half way through a card command. Only an EXIProbeEx the
            // finder says the SDK has none of may stay unhooked.
            const GcExiDecision decision = decide_gc_exi_hooks(found_exi, code.ranges());
#if GC_PROGRAMS
            if (main_program && !image.exec && tgc_offset == 0 && ctx->tgc_count != 0 &&
                gc_exi_cannot_mount_card(found_exi))
                menu_without_card = find_gc_fst_files_ending(fst, ".elf", 1).empty();
#endif
            if (decision.verdict == GcExiVerdict::Hook && !test_card_off) {
                for (unsigned i = 0; i < GC_EXI_HOOKS; ++i) {
                    if (exi[i] == 0) continue;  // an EXIProbeEx the game's SDK does not have
                    const std::uint32_t entry = h.exi_hooks + 12 * i;
                    replay_hook(exi[i], load32(blob_addr + entry), load32(blob_addr + entry + 4),
                                load32(blob_addr + entry + 8));
                }
                memcard->ecb = ecb;
                memcard->ecb_stride = found_exi.old_sdk ? 0x38u : 0x40u;
                ctx->card = card_addr;
#if GC_BBA
                if (bba_addr != 0) {
                    auto* cold = static_cast<gc_rt_cold*>(staged(cold_addr));
                    const bool first_bba = cold->bba == 0;
                    cold->bba = bba_addr;
                    std::memcpy(cold->bba_mac, extras.bba_mac.data(),
                                sizeof(cold->bba_mac));
                    cold->bba_net = bba_net_addr;
                    if (first_bba) {
                        logf("GameCube: Broadband Adapter on EXI channel 0, device 2 "
                             "(MAC %02x:%02x:%02x:%02x:%02x:%02x, state 0x%08x, EXI block 0x%x bytes)\n",
                             cold->bba_mac[0], cold->bba_mac[1], cold->bba_mac[2], cold->bba_mac[3],
                             cold->bba_mac[4], cold->bba_mac[5], bba_addr,
                             static_cast<unsigned>(memcard->ecb_stride));
                        if (bba_net_addr != 0) {
                            logf("GameCube: Broadband Adapter LAN transport ready "
                                 "(IP %s, broadcast %s, sending to UDP port %u, state 0x%08x)\n",
                                 meet::log_ip(extras.bba_ip).c_str(), meet::log_ip(extras.bba_broadcast_ip).c_str(),
                                 static_cast<unsigned>(extras.bba_peer_port != 0u ? extras.bba_peer_port
                                                                                  : GC_BBA_NET_PORT),
                                 bba_net_addr);
                        }
                    }
                }
            } else if (bba_addr != 0 && main_program) {
                logf("GameCube: Broadband Adapter off: %s\n",
                     test_card_off ? "the cardoff test switch left the EXI functions unhooked"
                                   : "the memory card's EXI hooks did not go in");
                // As below: a player who chose LAN play gets an error, not
                // a game with no adapter (DeepSeek on #797).
                if (extras.bba_active && !test_bba) {
                    error = "LAN play needs the memory card's EXI hooks, and this game's could not be installed";
                    if (error_code != nullptr) *error_code = RWP_GC_ERROR_LAN_HOOKS;
                    return false;
                }
            }
#else
            }
#endif
            // The names of the hooks a test picks, for the log.
            auto names = [](auto picked) {
                std::string list;
                for (unsigned i = 0; i < GC_EXI_HOOKS; ++i) {
                    if (picked(i)) list += std::string(list.empty() ? "" : ", ") + gc_exi_function_name(i);
                }
                return list;
            };
            // Without the hooks the game talks to the Wii's own EXI, which has no
            // GameCube card: it reports "no card". The first line says why, so a
            // problem report shows the cause.
            if (menu_without_card)
                logf("GameCube: the disc's menu uses no memory card; the game it starts gets the card\n");
            switch (decision.verdict) {
            case GcExiVerdict::Hook:
                if (test_card_off) {
                    logf("GameCube: memory card off: the test switch left the EXI functions unhooked.\n");
                    break;
                }
                logf("GameCube: memory card in slot A (EXI blocks 0x%08x, EXIImm 0x%08x, EXIGetID 0x%08x)%s\n", ecb,
                     exi[GC_EXI_IMM], exi[GC_EXI_GET_ID],
                     image.real_card_b_as_a ? ": the real card in slot B, through EXI channel 1" : "");
#if GC_NETPLAY
                if (main_program && play_addr) {
                    net_sdk_anchors.push_back(exi[GC_EXI_IMM]);
                    net_sdk_anchors.push_back(exi[GC_EXI_GET_ID]);
                }
#endif
                if (found_exi.probe_ex_absent && found_exi.old_sdk) {
                    logf("GameCube: memory card: no EXIProbeEx was found; the 0x38-byte layout is accepted without "
                         "one, so the other ten EXI functions are hooked\n");
                } else if (found_exi.probe_ex_absent) {
                    logf("GameCube: memory card: no EXIProbeEx found; %s is on the list of games whose SDK has none, "
                         "so the other ten EXI functions are hooked\n",
                         game_id.c_str());
                }
                break;
            case GcExiVerdict::NoTables:
                if (menu_without_card) break;
                logf("GameCube: memory card off: no EXI control-block table with more than 7 users was found\n");
                break;
            case GcExiVerdict::NotAllFound:
                if (menu_without_card) break;
                logf("GameCube: memory card off: the EXI functions were not all found (%u table(s) tried)\n",
                     found_exi.tables_tried);
                logf("GameCube: memory card: in the table at 0x%08x, the finder could not place these EXI functions: "
                     "%s\n",
                     found_exi.partial_blocks,
                     names([&](unsigned i) { return found_exi.partial[i] == 0; }).c_str());
                break;
            case GcExiVerdict::Overlapping:
                logf("GameCube: memory card off: %s (0x%08x) and %s (0x%08x) are closer than a hook's %u bytes, so "
                     "hooking both would break one\n",
                     gc_exi_function_name(decision.overlap_first), exi[decision.overlap_first],
                     gc_exi_function_name(decision.overlap_second), exi[decision.overlap_second], kGcExiHookSpan);
                break;
            case GcExiVerdict::SeveralTables:
                // Hooking the wrong table's functions would leave the real card
                // functions on the Wii's own EXI, so the card stays off instead.
                logf("GameCube: memory card off: %u EXI control-block tables each gave a full set of EXI functions "
                     "(the first at 0x%08x), and RiftWii does not guess which one is the SDK's\n",
                     found_exi.resolving_tables, found_exi.partial_blocks);
                break;
            case GcExiVerdict::StartsWithBranch:
                logf("GameCube: memory card off: every EXI function was found (EXI blocks 0x%08x), but these start "
                     "with a branch, which a hook cannot replay: %s\n",
                     ecb, names([&](unsigned i) { return decision.branching[i]; }).c_str());
                break;
            }
#if GC_BBA
        } else if (bba_addr != 0 && main_program) {
            logf("GameCube: Broadband Adapter off: no emulated memory card is active, so the EXI hooks it shares are "
                 "not installed\n");
            // A player who chose LAN play gets an error instead of a game
            // that never finds the other consoles (CodeRabbit on #797).
            if (extras.bba_active && !test_bba) {
                error = "LAN play needs the emulated memory card, and this game's card could not be made";
                if (error_code != nullptr) *error_code = RWP_GC_ERROR_LAN_HOOKS;
                return false;
            }
#endif
        }
        const std::uint32_t ar_dma = find_dsp_stores(code, {0xCC005020, 0xCC005022, 0xCC005024, 0xCC005026,
                                                             0xCC005028, 0xCC00502A});
        if (ar_dma != 0) replay_hook(ar_dma, h.hook_ar_dma, h.replay_ar_dma, h.continue_ar_dma);
        // The sound program reads ARAM from MEM2 (where the blob keeps it) in
        // one of two ways, and a Wii and Dolphin each take only one of them.
        // The DSP's sample reader keeps its addresses in the samples' own units
        // (nibbles for 4-bit samples, words for 16-bit). A Wii picks MEM2 by
        // bit 28 of that register: Nintendont's patched programs set it there,
        // and they play right on a Wii. Dolphin turns the register into a byte
        // address first and looks at bit 28 of that, and its fast HLE audio
        // reads byte addresses itself and stops on a patched program. So:
        //  - on a Wii, the program is patched (patch_dsp_programs), unless
        //    sd:/riftwii/gc/test/nodsppatch asks it not to be. Raising
        //    the game's byte addresses instead (raise_aram_base) put bit 29,
        //    not 28, into a 4-bit sample's register, and Super Mario Eclipse's
        //    music came out garbled on a Wii (clean in Dolphin);
        //  - in Dolphin, and for a program not in Nintendont's list, the game's
        //    ARAM addresses are raised.
        const bool on_wii = !extras.in_dolphin;
        const unsigned dsp_patched = (on_wii && !test_no_dsp_patch) ? patch_dsp_programs(dol) : 0;
        if (on_wii && test_no_dsp_patch) {
            logf("GameCube: DSP sound program left unpatched, as sd:/riftwii/gc/test/nodsppatch asks.\n");
        }
        std::vector<std::uint32_t> stub_words;
        // A game whose own checks need the SDK's ARAM addresses keeps them
        // (gxpatches.hpp's gc_keeps_aram_addresses).
        if (main_program) gc_progress("Getting the game ready", 66);
        const bool keep_aram = gc_keeps_aram_addresses(game_id) || test_keep_aram;
        // Read before ARGetBaseAddress is raised, which changes its shape.
        const std::vector<std::uint32_t> aram_ends_after_base = find_gc_aram_ends_after_base(code.ranges());
        const unsigned aram_raised =
            dsp_patched || keep_aram ? 0 : raise_aram_base(code, find_aram_check(code), stubs_addr, stub_words);
        const unsigned aram_limits = aram_raised ? raise_aram_limits(code, aram_ends_after_base) : 0;
        for (std::size_t i = 0; i < stub_words.size(); ++i) store32(stubs_addr + 4 * i, stub_words[i]);
        ICInvalidateRange(reinterpret_cast<void*>(stubs_addr), kStubBytes);
        if (dsp_patched)
            logf("GameCube: %u sound program(s) patched to read ARAM from MEM2 (a Wii)\n", dsp_patched);
        else if (keep_aram && !gc_keeps_aram_addresses(game_id))
            logf("GameCube: ARAM addresses left as the SDK gives them, as sd:/riftwii/gc/test/keeparam asks (the sound "
                 "may play wrong)\n");
        else if (keep_aram)
            logf("GameCube: ARAM addresses left as the SDK gives them: %s breaks when they are raised (see "
                 "gc_keeps_aram_addresses; its sound may play wrong)\n", game_id.c_str());
        else
            logf("GameCube: ARAM addresses from 0x10004000 (%u place(s), %u sound heap limit(s) raised with them) for the "
                 "sound program to read MEM2 (%s)\n",
                 aram_raised, aram_limits, !on_wii ? "Dolphin"
                 : test_no_dsp_patch ? "a Wii, the program patch turned off by sd:/riftwii/gc/test/nodsppatch"
                 : "a Wii, the program not one Nintendont's list knows");
        const auto heap = find_gc_aram_heap(code.ranges());
        if (heap.init_call) {
            // No page faults are needed: the Wii can address the backing
            // bytes directly. Leave the game's normal heap setup intact.
            const auto base = kGcAramBase + heap.backing_offset;
            code.put(heap.init_call, 0x60000000);
            code.put(heap.map_call, 0x60000000);
            code.put(heap.heap_load, 0x3C800000 | (base >> 16));
            // The game's nlFree and the inlined copies in operator delete
            // tell the virtual heap from the main one by bit 31 (0x7e000000
            // virtual, 0x80xxxxxx main). Both are set at 0x9xxxxxxx, so make
            // each test bit 28 (0x90000000-0x90ffffff) and branch to the
            // main heap when that bit is clear.
            for (unsigned i = 0; i < heap.free_test_count; ++i) {
                const auto& free = heap.free_tests[i];
                const std::uint32_t test = code.at(free.test);
                code.put(free.test, 0x546000C7u | (test & 0x001F0000u));
                code.put(free.branch, code.at(free.branch) ^ 0x01000000u);
            }
            logf("GameCube: The game uses its paged heap directly in MEM2 at %08x, and its %u virtual memory pointer test(s) "
                 "follow the heap there.\n",
                 base, heap.free_test_count);
        }
        const bool aram_check_skipped = skip_aram_size_check(code);
        const unsigned ai_waits = skip_ai_stream_waits(code);
        logf("GameCube: %u wait(s) for the AI stream counter skipped\n", ai_waits);
        const auto fifo_fixes = find_gc_fifo_fixes(code.ranges());
        for (const GcFifoFix& fix : fifo_fixes) code.put(fix.address, fix.word);
        if (!fifo_fixes.empty()) {
            logf("GameCube: Changed %u graphics buffer read(s) to use the Wii's wrap flag so an empty buffer "
                 "does not look full.\n", static_cast<unsigned>(fifo_fixes.size()));
        }

        // Colour-indexed textures (C4/C8/C14X2) get their palettes through
        // GXInitTlutObj, whose older SDK builds the load word from the old
        // word's top bits and whose newer one keeps its low bits instead
        // (riftwii/gcvideo.hpp): harmless on a GameCube, which ignores
        // addresses past its 24 MB, but in Wii mode the GPU is sent to MEM2
        // or nowhere and Mario Party 4 comes out in the wrong colours, Sonic
        // Gems Collection without its capitals.
        const GcTlutSites tlut = find_gc_tlut_sites(code.ranges());
        for (std::uint32_t at : tlut.stale) code.put(at, gc_tlut_li_for(code.at(at)));
        if (!tlut.stale.empty()) {
            const std::uint32_t first_fn = function_start(code, tlut.stale.front());
            const std::uint32_t where = first_fn != 0 ? first_fn : tlut.stale.front();
            if (tlut.stale.size() == 1) {
                logf("GameCube: GXInitTlutObj 0x%08x builds its palette address from the new pointer alone (it kept "
                     "stale bits that, in Wii mode, point the GPU at the wrong memory: wrong colours on paletted "
                     "textures)\n",
                     static_cast<unsigned>(where));
            } else {
                logf("GameCube: %u GXInitTlutObj site(s), first at 0x%08x, build their palette addresses from the new "
                     "pointer alone (they kept stale bits that, in Wii mode, point the GPU at the wrong memory: wrong "
                     "colours on paletted textures)\n",
                     static_cast<unsigned>(tlut.stale.size()), static_cast<unsigned>(where));
            }
        } else if (!tlut.clean.empty()) {
            logf("GameCube: GXInitTlutObj already builds its palette address from the new pointer alone (%u site(s) "
                 "already clean)\n",
                 static_cast<unsigned>(tlut.clean.size()));
        } else {
            logf("GameCube: no GXInitTlutObj keeping stale palette address bits found (none in this game, or another "
                 "SDK's that the search does not know): its palettes load as the game builds them\n");
        }
        if (main_program) gc_progress("Getting the game ready", 70);
        const GcClocks program_clocks = match_game_to_clocks(code);
        if (main_program) clocks = program_clocks;
        logf("GameCube: ARAM in MEM2 through ARStartDMA 0x%08x, size check %s\n", ar_dma,
             aram_check_skipped ? "skipped" : "not found");
        // A crash shows itself on the screen and in the trace instead of a
        // blank halt.
        const std::uint32_t unhandled = find_unhandled_exception(code, dol);
        // A floating-point exception still reaches the game's own function,
        // which calls the handler the game set (gc_entry.S's gc_hook_fatal),
        // so its first word must run from the replay slot: not a branch.
        const unsigned unhandled_first = unhandled != 0 ? opcode(code.at(unhandled)) : 0;
        if (unhandled != 0 && unhandled_first != 16 && unhandled_first != 18) {
            replay_hook(unhandled, h.hook_fatal, h.replay_fatal, h.continue_fatal);
        } else if (unhandled != 0) {
            // No replay: a floating-point exception is shown as a crash.
            gc_far_jump(reinterpret_cast<std::uint32_t*>(blob_addr + h.replay_fatal), mem2.body + h.fatal_report);
            hook(unhandled, h.hook_fatal);
        }
        std::vector<std::uint32_t> moved;
        const bool moved_out = move_out_of_ios(code, moved_addr, moved);
        for (std::size_t i = 0; i < moved.size(); ++i) store32(moved_addr + 4 * i, moved[i]);
        ICInvalidateRange(reinterpret_cast<void*>(moved_addr), kMovedBytes);
        logf("GameCube: the code at IOS's counter (0x%08x) %s\n", kIosCounter,
             moved_out ? "runs from a copy" : "left where it is");
        // The guard (gc_rt.h): the game's bytes for IOS's globals area, taken
        // after every patch above (the branch to the moved code is one), or the
        // guard would put the unpatched words back.
        for (const Section& s : dol.text)
            if (s.address <= 0x80003100 && s.address + s.bytes.size() >= 0x80003200) {
                ctx->guard_addr = 0x80003100;
                for (std::uint32_t i = 0; i < 64; ++i) ctx->guard_copy[i] = be32(&s.bytes[0x80003100 - s.address + 4 * i]);
            }
        logf("GameCube: __OSUnhandledException 0x%08x\n", unhandled);
        logf("GameCube: PADRead 0x%08x%s%s, ARStartDMA 0x%08x\n", pad_read, test_presses ? " (test presses)" : "",
             test_fake_remote ? " (test remote)" : "", ar_dma);
        logf("GameCube: Wii Remotes %s\n", test_no_bt ? "off (sd:/riftwii/gc/test/nobt asks)"
             : pad_read == 0 ? "off (no PADRead found)" : "on");
        if (pad_read != 0) {
            if (ctx->si_type_cache != 0 && ctx->pad_enabled_offset != 0) {
                logf("GameCube: a port where the game found a GameCube controller stays the controller's, even while the "
                     "game has it switched off, until a read finds it unplugged, so a Wii Remote never takes it over "
                     "(the SDK's controller types at 0x%08x, its enabled ports at r13%+d)\n",
                     ctx->si_type_cache, ctx->pad_enabled_offset);
            } else if (ctx->si_type_cache != 0) {
                logf("GameCube: the game's enabled ports were not found, so a port is kept for a GameCube controller "
                     "only while the SDK's controller types (0x%08x) show one there; a port the game switches off may "
                     "go to a Wii Remote\n",
                     ctx->si_type_cache);
            } else {
                logf("GameCube: the SDK's controller types were not found, so a port is kept for a GameCube controller "
                     "only while the game reads one there\n");
            }
        }
        if (pad_read != 0) {
            if (ctx->si_probe != 0)
                logf("GameCube: SIProbe 0x%08x: a port a Wii Remote or the adapter plays on answers as a GameCube "
                     "controller while no device of its own answers there, for games that ask before they read a port\n",
                     ctx->si_probe);
            else
                logf("GameCube: SIProbe was not found: a game that asks it which ports have a controller sees none "
                     "for a Wii Remote where the console has no GameCube controller\n");
            if (ctx->pad_sampling != 0)
                logf("GameCube: SamplingHandler 0x%08x: if the game reads its controllers from a sampling callback, "
                     "RiftWii runs it once a frame while no GameCube controller's polls do%s\n",
                     ctx->pad_sampling,
                     (ctx->flags & GC_FLAG_NO_SI_SAMPLE) ? " (test: the SI's polling interrupt kept off)" : "");
            else
                logf("GameCube: the SDK's SamplingHandler was not found: a game that reads its controllers from a "
                     "sampling callback gets no Wii Remote input while no GameCube controller is plugged in\n");
        }
        logf("GameCube: PADControlMotor 0x%08x%s\n", motor,
             motor == 0 ? " (not found: a Wii Remote does not rumble)"
             : (ctx->flags & GC_FLAG_REMOTE_RUMBLE) ? ": a Wii Remote rumbles with its port"
                                                    : ": Wii Remote rumble is off in the settings");
        logf("GameCube: %u DI register access(es) sent to 0x%08x; AIInitDMA 0x%08x%s\n", di_patches, di_regs, ai_dma,
             ai_dma ? "" : " (not found: no disc audio streaming)");
        if (low.reset != 0) code.put(low.reset, 0x4E800020);  // blr: the drive is not there to reset
#if GC_NETPLAY
        if (main_program && play_addr) {
            net_sdk_anchors.push_back(low.read);
            net_sdk_anchors.push_back(ai_dma);
            net_sdk_anchors.push_back(ar_dma);
            net_sdk_anchors.push_back(unhandled);
            net_sdk_anchors.push_back(pad_read);
            net_sdk_anchors.push_back(ctx->si_probe);
            net_sdk_anchors.push_back(ctx->pad_sampling);
            net_sdk_anchors.push_back(motor);
            auto* play = static_cast<gc_netplay*>(staged(play_addr));
            play->sdk_end = compute_gc_net_sdk_end(ctx->set_alarm, net_text_end, net_sdk_anchors);
            logf("GameCube: Shared clock keeps real time for SDK callers in %08x-%08x.\n",
                 ctx->set_alarm, play->sdk_end);
        }
#endif

        return true;
    };
#if GC_PROGRAMS
    // A program can change the front and context, never the MEM2 code.
    std::vector<GcResidentPiece> resident_pieces;
    resident_pieces.reserve(6);
    resident_pieces.push_back({blob_addr, h.front_bytes});
    resident_pieces.push_back({context_addr, sizeof(*ctx), ctx});
    resident_pieces.push_back({card_addr, sizeof(gc_card)});
    resident_pieces.push_back({moved_addr, kMovedBytes});
    resident_pieces.push_back({stubs_addr, kStubBytes});
    if (di_slots_bytes != 0) resident_pieces.push_back({di_slots_addr, di_slots_bytes});
    const std::vector<GcResidentRegion> resident_base = read_resident(resident_pieces);
#endif
    if (!patch_program(dol, code, low, ogc, ogc_di_handler, ogc_create_alarm, di_starts, true, error)) return false;

    const bool main_card_hooked = ctx->card != 0;
#if GC_NETPLAY
    if (play_addr && !main_card_hooked) {
        error = "GameCube RiftPlay could not connect the shared memory card to this game.";
        return false;
    }
#endif
    bool card_hooked = main_card_hooked;
#if GC_PROGRAMS
    gc_progress("Getting the game's other programs ready", 75);
    // Programs the game loads itself (riftwii/gcprograms.hpp): its ELF
    // files, each patched as the disc's own program is, from RiftWii's part
    // of MEM1 as it was before any patch; that part is then put back as the
    // disc's own program has it. What a program's patches change in its
    // code and data goes into the reads that bring it (gc_programs_patch),
    // and what they change in RiftWii's part is set when it starts
    // (gc_on_program_start). Not with packs (they move the disc's files),
    // a game from a TGC image, or a second disc (the patches are for disc
    // 1's offsets).
    const std::vector<GcResidentRegion> resident_main = read_resident(resident_pieces);
    std::vector<std::vector<GcResidentRegion>> resident_programs;
    std::vector<GcDiscPatch> program_patches;
    std::uint32_t program_flags = ctx->flags;
    {
        const char* programs_off = pack != nullptr ? "the packs move the disc's files"
                                   : tgc_offset != 0 ? "the game came from a TGC image"
                                   : second.on       ? "the game has a second disc"
                                                     : nullptr;
        const std::vector<GcFstFile> elf_files = find_gc_fst_files_ending(fst, ".elf", GC_PROGRAMS_MAX);
        std::uint32_t park_ceiling = std::min(arena_hi, top_reserved);
        if (bottom_mem1 && mem1.bottom_start >= kLoaderCeiling)
            park_ceiling = std::min(park_ceiling, mem1.bottom_start);
        if (programs_off == nullptr && !elf_files.empty()) park_main_program(dol, park_ceiling);
        if (!elf_files.empty() && programs_off != nullptr)
            logf("GameCube: the disc's %u ELF program(s) run as made, unpatched: %s\n",
                 static_cast<unsigned>(elf_files.size()), programs_off);
        for (std::size_t i = 0; programs_off == nullptr && i < elf_files.size(); ++i) {
            const GcFstFile& file = elf_files[i];
            const auto log_elf_memory = [&](const char* when) {
                const rwp_host& host = plugin::host();
                if (RWP_HOST_HAS(&host, heap_free_bytes))
                    logf("GameCube: the heap has %u KiB free %s the ELF program at disc offset 0x%08x.\n",
                         host.heap_free_bytes() / 1024, when, file.offset);
            };
            log_elf_memory("before reading");
            const unsigned index = static_cast<unsigned>(resident_programs.size());
            GcElfProgram elf;
            Dol program;
            std::string why;
            // A second executable's sections may grow into the reservation
            // made for the main DOL. Only patch programs that fit below it.
            const std::uint32_t program_ceiling = bottom_mem1 ? mem1.bottom_start : arena_hi;
            bool patched = read_elf_program(f, file, program_ceiling, elf, program, why);
            log_elf_memory("after reading");
            // Keep one untouched copy for the changed words and the checks
            // of calls before the entry hook. Code only borrows its sections;
            // copying again here used another whole ELF's worth of memory.
            Dol original = program;
            Code program_code(program.text);
            DvdLow program_low;
            if (patched) patched = find_dvd_low(program_code, program_low, why);
            if (patched) {
                // As for the disc's own program: a stack or arena above the
                // arena's top would run into RiftWii's part once it starts.
                const GcCodeReader read_program = program_code.reader();
                const auto program_text = program_code.text_ranges();
                const GcStackTop program_stack = find_gc_stack_top(read_program, elf.entry);
                const std::uint32_t program_floor =
                    std::max(program_stack.address, find_gc_arena_lo(read_program, program_text));
                if (program_floor > program_ceiling) {
                    char text[96];
                    std::snprintf(text, sizeof(text), "its stack or arena starts at 0x%08x, above its limit 0x%08x",
                                  static_cast<unsigned>(program_floor), static_cast<unsigned>(program_ceiling));
                    why = text;
                    patched = false;
                }
            }
            if (patched) {
                ori_to_addi(program_code);
                if (is_ogc_set_alarm(program_code, program_low.set_alarm)) {
                    why = "it is built on libogc";
                    patched = false;
                }
            }
            if (patched) {
                logf("GameCube: an ELF program the game loads itself, at disc offset 0x%08x (%u bytes, entry "
                     "0x%08x): patched as the disc's own, from here to its last line\n",
                     file.offset, file.size, elf.entry);
                write_resident(resident_pieces, resident_base);
                patched = patch_program(program, program_code, program_low, false, 0, 0, {}, false, why);
            }
            // Its start, to the blob: two words, as patched, run from the
            // replay slot after gc_on_program_start. The entry's, or those
            // after the calls it begins with (gc_program_start).
            std::uint32_t start = elf.entry;
            if (patched) {
                std::uint32_t first[kGcProgramStartLook] = {};
                std::size_t count = 0;
                while (count < kGcProgramStartLook && program_code.has(elf.entry + 4 * count)) {
                    first[count] = program_code.at(elf.entry + 4 * count);
                    ++count;
                }
                start = gc_program_start(elf.entry, first, count);
                if (start != elf.entry)
                    logf("GameCube: the ELF program at disc offset 0x%08x calls %u function(s) first; taken after "
                         "them, at 0x%08x\n",
                         file.offset, static_cast<unsigned>((start - elf.entry) / 4), start);
            }
            // The blob comes back to the third word, so it must be the
            // program's own code too.
            if (patched && !program_code.has(start + 8)) {
                why = "its code ends before the word after its start, where the blob would come back";
                patched = false;
            }
            std::uint32_t entry_words[2] = {};
            if (patched)
                patched = gc_program_entry_words(start, program_code.at(start), program_code.at(start + 4), index,
                                                 blob_addr + h.hook_program, entry_words, why);
            if (patched && gc_code_branches_to(program_code.ranges(), start + 4)) {
                why = "its code branches to its second word, which becomes the jump to the blob";
                patched = false;
            }
            // Past the entry, a branch to the place taken would start the
            // program a second time.
            if (patched && start != elf.entry && gc_code_branches_to(program_code.ranges(), start)) {
                why = "its code branches to the word after its first calls, which becomes the start's jump";
                patched = false;
            }
            // The calls before the place taken run before gc_on_program_start
            // gives the blob this program's addresses: none of them, nor what
            // they call, may reach a word RiftWii patched (a hook would run
            // with the last program's). Agent Under Fire's __init_registers
            // and __init_hardware only set up the registers and the caches.
            if (patched && start != elf.entry) {
                log_elf_memory("before checking the first calls of");
                const Code before(original.text);
                for (std::uint32_t call = elf.entry; call < start && patched; call += 4) {
                    const std::uint32_t target = bl_target(call, program_code.at(call));
                    if (target != 0 && !reaches_patched_code(before, program_code, target, 3)) continue;
                    why = "a call it makes before its start reaches code RiftWii patched, which would run before the "
                          "blob knows the program";
                    patched = false;
                }
            }
            std::vector<GcDiscPatch> patches;
            if (patched) {
                store32(blob_addr + h.replay_program, program_code.at(start));
                store32(blob_addr + h.replay_program + 4, program_code.at(start + 4));
                // The way back to the third word taken: lis r12,hi; ori r12,r12,lo.
                const std::uint32_t third = start + 8;
                store32(blob_addr + h.continue_program, 0x3D800000 | (third >> 16));
                store32(blob_addr + h.continue_program + 4, 0x618C0000 | (third & 0xFFFF));
                program_code.put(start, entry_words[0]);
                program_code.put(start + 4, entry_words[1]);
                std::vector<std::pair<std::uint32_t, std::uint32_t>> changed;
                for (std::size_t s = 0; s < program.text.size(); ++s)
                    gc_changed_words(program.text[s].address, original.text[s].bytes, program.text[s].bytes, changed);
                for (std::size_t s = 0; s < program.data.size(); ++s)
                    gc_changed_words(program.data[s].address, original.data[s].bytes, program.data[s].bytes, changed);
                for (const auto& word : changed) {
                    GcDiscPatch patch;
                    patch.word = word.second;
                    if (!gc_elf_disc_offset(elf, file.offset, word.first, patch.offset)) {
                        why = "a patch is outside the program's bytes on the disc";
                        patched = false;
                        break;
                    }
                    patches.push_back(patch);
                }
            }
            if (patched) {
                resident_programs.push_back(read_resident(resident_pieces));
                program_flags |= ctx->flags;
                card_hooked = card_hooked || ctx->card != 0;
                program_patches.insert(program_patches.end(), patches.begin(), patches.end());
                logf("GameCube: the ELF program at disc offset 0x%08x is program %u: %u word(s) of it patched as "
                     "the game reads it, its start taken at 0x%08x\n",
                     file.offset, index, static_cast<unsigned>(patches.size()), start);
            } else {
                logf("GameCube: the file at disc offset 0x%08x (named .elf) runs as the disc has it, if the game "
                     "loads it: %s\n",
                     file.offset, why.c_str());
                // Its first words as the disc has them, so a problem report
                // shows what a start RiftWii can't take looks like (Harry
                // Potter and the Goblet of Fire's "starts with a branch").
                const Code disc_code(original.text);
                if (disc_code.has(elf.entry) && disc_code.has(elf.entry + 12)) {
                    logf("GameCube: that program's entry 0x%08x begins %08x %08x %08x %08x\n", elf.entry,
                         disc_code.at(elf.entry), disc_code.at(elf.entry + 4), disc_code.at(elf.entry + 8),
                         disc_code.at(elf.entry + 12));
                }
            }
            write_resident(resident_pieces, resident_main);
            log_elf_memory("after patching");
        }
    }
    // Their table in MEM2's stage, after everything else there: the
    // patches, RiftWii's words each program sets and their values, and the
    // stack gc_on_program_start runs on.
    std::string programs_why;
    if (!resident_programs.empty() && !gc_sort_disc_patches(program_patches, programs_why)) {
        logf("GameCube: the ELF programs run as the disc has them: %s\n", programs_why.c_str());
        resident_programs.clear();
    }
    if (!resident_programs.empty()) {
        // The flags are the context's one word the blob also changes as it
        // runs: every program gets them all (each flag only matters where
        // its hook is).
        const std::uint32_t flags_address = context_addr + offsetof(gc_rt_context, flags);
        // The memory card is the game's, whichever program runs: when any
        // program hooks it, it stays on for all of them (its image, its
        // file's pieces), so saves still waiting to be written back are
        // never dropped at a switch. Only the EXI blocks it answers through
        // (card->ecb, 0 for a program without the hooks) are a program's.
        std::vector<std::uint32_t> unswitched = {flags_address};
        if (card_hooked) {
            ctx->card = card_addr;
            unswitched.push_back(context_addr + offsetof(gc_rt_context, card));
        }
        // The disc's own program's changes count too: a program that does
        // not set a word (Reset's restart, the IOS guard) must start with
        // the base value, not the disc's own program's.
        std::vector<std::vector<GcResidentRegion>> compared = resident_programs;
        compared.push_back(resident_main);
        const std::vector<std::uint32_t> words = gc_resident_words(resident_base, compared, unswitched);
        const std::uint32_t program_count = static_cast<std::uint32_t>(resident_programs.size());
        const std::uint32_t word_count = static_cast<std::uint32_t>(words.size());
        const std::uint32_t mem2_before = mem2_next;
        const std::uint32_t table_addr = mem2_take(sizeof(gc_programs));
        const std::uint32_t patches_addr =
            mem2_take(static_cast<std::uint32_t>(program_patches.size() * sizeof(gc_disc_patch)));
        const std::uint32_t addresses_addr = mem2_take(word_count * 4);
        const std::uint32_t values_addr = mem2_take(program_count * word_count * 4);
        const std::uint32_t stack_addr = mem2_take(kGcProgramStackBytes);
        if (mem2_next - kGcMem2Data > kGcMem2DataMax) {
            logf("GameCube: the ELF programs run as the disc has them: their %u patches and %u words of RiftWii's "
                 "do not fit in the %u KB of MEM2 set aside\n",
                 static_cast<unsigned>(program_patches.size()), word_count,
                 static_cast<unsigned>(kGcMem2DataMax / 1024));
            mem2_next = mem2_before;
        } else {
            mem2_bytes = mem2_next - kGcMem2Data;
            if (!try_resize(mem2_stage, body_bytes + mem2_bytes)) {
                error = "There is not enough memory to stage the game's other programs.";
                return false;
            }
            auto* table = static_cast<gc_programs*>(staged(table_addr));
            table->magic = GC_PROGRAMS_MAGIC;
            table->patch_count = static_cast<std::uint32_t>(program_patches.size());
            table->patches = patches_addr;
            table->program_count = program_count;
            table->word_count = word_count;
            table->addresses = addresses_addr;
            table->values = values_addr;
            auto* patches = static_cast<gc_disc_patch*>(staged(patches_addr));
            for (std::size_t i = 0; i < program_patches.size(); ++i)
                patches[i] = {program_patches[i].offset, program_patches[i].word};
            auto* addresses = static_cast<std::uint32_t*>(staged(addresses_addr));
            auto* values = static_cast<std::uint32_t*>(staged(values_addr));
            for (std::uint32_t w = 0; w < word_count; ++w) {
                addresses[w] = words[w];
                for (std::uint32_t p = 0; p < program_count; ++p)
                    values[p * word_count + w] = gc_resident_word(resident_programs[p], words[w]);
            }
            // The stack's top, with a frame's back chain and LR above it.
            auto* stack = static_cast<std::uint32_t*>(staged(mem2.body + h.program_saved + GC_PROGRAM_SAVED_STACK));
            *stack = stack_addr + kGcProgramStackBytes - 16;
            ctx->flags = program_flags;
            ctx->programs = table_addr;
            logf("GameCube: %u ELF program(s) the game loads itself: %u patch(es) put into the reads that bring "
                 "them, %u of RiftWii's words set when each starts; table 0x%08x\n",
                 program_count, table->patch_count, word_count, table_addr);
        }
    }
#endif /* GC_PROGRAMS */
    // What a program's patches left in the code moved from IOS's counter
    // and the ARAM stubs is the disc's own program's again.
    ICInvalidateRange(reinterpret_cast<void*>(moved_addr), kMovedBytes);
    ICInvalidateRange(reinterpret_cast<void*>(stubs_addr), kStubBytes);
    gc_progress("Adding the cheats", 90);
    // The cheats' hook, last: every patch above is in, so none can have
    // taken its word unnoticed.
    if (!cheats.gct.empty()) {
        if (hook_gc_cheats(code, cheats, cheats_off)) {
            logf("Codes: %u cheat(s), %u bytes at 0x%08x, handler at 0x%08x called from %s 0x%08x "
                 "(the handler leaves the FPU alone: float operation codes do nothing)\n",
                 static_cast<unsigned>(extras.cheat_count), static_cast<unsigned>(cheats.gct.size()),
                 kCodeListAddress, kCodeHandlerAddress,
                 cheats.builtin != 0 ? "the game's own branch" : "the retrace handler", cheats.hook);
        } else {
            logf("Codes are off: %s\n", cheats_off.c_str());
            // The game's own branch still needs somewhere to land.
            const std::uint32_t builtin = cheats.builtin;
            cheats = GcCheats{};
            cheats.builtin = builtin;
        }
    }
    // The packs' memory patches, after every change of RiftWii's above
    // and the cheats' choice (their area is not the packs' to write).
    std::vector<GcMemoryWrite> pack_writes;
    if (!extras.pack_memory.empty() &&
        !plan_pack_memory(dol, extras.pack_memory, top_reserved, mem1, cheats, pack_writes, error))
        return false;

    // The SD card goes to the blob only now, after every patch above, so
    // their log lines still reach boot.log (testers send it). The card,
    // opened and selected: IOS lets one owner have the slot, so the file
    // system lets go first, as a Wii game's launch does.
    // What goes to MEM2 at the jump, as one block: the card's image, bitmap
    // and file pieces when hooked, then the blob's other buffers.
    // A program the game loads itself may hook the card where the disc's
    // own does not (EA's loader has no card functions of its own).
#if GC_SAVE_STATES
    if (state_addr != 0 && ctx->card == 0) {
        logf("GameCube: Save states are off for this start: RiftWii does not keep this game's memory card\n");
        state_addr = 0;
    }
    if (state_addr != 0) {
        // The game as it starts, with every change made to it, RiftWii's
        // code in it, and where RiftWii's parts are.
        GcStateStart start;
        for (const auto* sections : {&dol.text, &dol.data}) {
            for (const Section& s : *sections) {
                start.add(s.address);
                start.add(s.data(), s.size());
            }
        }
        start.add(dol.bss);
        start.add(dol.bss_size);
        start.add(mem2_stage.data(), h.size);
        start.add(fst.data(), fst.size());  // the disc's files, and the mods'
        if (second.on) start.add(second.boot.data(), second.boot.size());
        for (const GcDiscPatch& patch : program_patches) {
            start.add(static_cast<std::uint32_t>(patch.offset));
            start.add(patch.word);
        }
        // What only goes into memory at the jump: the cheats, with their
        // handler, and the packs' memory patches.
        start.add(cheats.gct.data(), cheats.gct.size());
        start.add(cheats.handler.data(), cheats.handler.size());
        start.add(cheats.builtin);
        for (const GcMemoryWrite& write : pack_writes) {
            start.add(write.address);
            start.add(write.bytes.data(), write.bytes.size());
        }
        for (const std::uint32_t place : {mem2.body, kGcMem2Data, blob_addr, card_addr, moved_addr, stubs_addr, di_regs,
                                          bi2_addr, fst_addr, static_cast<std::uint32_t>(fst.size()), stream_addr,
                                          adp_addr, cold_addr, disc_change_addr, card_bytes})
            start.add(place);
        // The rest of MEM2 is the game's, if it knows of it: from behind the
        // restart's copy of MEM1, the last thing RiftWii has there. The 4 KB
        // stack that a restart runs on lies in it, unused until then.
        std::uint32_t extra_from = kGcRestartWindow + sizeof(restart_table);
        for (std::uint32_t i = 0; i < restart_count; ++i)
            if (restart_table[i].source != 0)
                extra_from = std::max(extra_from, restart_table[i].source + restart_table[i].length);
        extra_from = (extra_from + GC_STATE_BLOCK_BYTES - 1) & ~(GC_STATE_BLOCK_BYTES - 1);
        std::string in_the_way;
        const std::uint32_t extra_end =
            plugin_clear_of(kGcRestartEnd, GC_STATE_EXTRA_END, in_the_way) ? GC_STATE_EXTRA_END : kGcRestartEnd;
        state_extra_bytes = extra_from < extra_end ? extra_end - extra_from : 0;
        // It is emptied at the jump, from this very stack.
        const auto stack = reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0));
        if (stack >= extra_from && stack < extra_end) {
            state_extra_bytes = 0;
            logf("GameCube: a save state leaves out the Wii's extra memory: RiftWii's stack is there (0x%08x)\n",
                 static_cast<unsigned>(stack));
        }
        state_extra = extra_from;
        start.add(state_extra);
        start.add(state_extra_bytes);
        auto* const state = static_cast<gc_state*>(staged(state_addr));
        state->magic = GC_STATE_MAGIC;
        state->start[0] = start.sums[0];
        state->start[1] = start.sums[1];
        state->work = state_work_addr;
        state->pieces = state_pieces_addr;
        state->piece_count = static_cast<std::uint32_t>(state_file.pieces.size());
        state->file_sectors = state_file.sectors;
        state->extra = state_extra;
        state->extra_bytes = state_extra_bytes;
        std::memcpy(staged(state_pieces_addr), state_file.pieces.data(),
                    state_file.pieces.size() * sizeof(gc_state_piece));
        static_cast<gc_rt_cold*>(staged(cold_addr))->state = state_addr;
        logf("GameCube: Save states are on: L, R, Z and Down save, L, R, Z and Up load (%u MB file in %u piece(s), "
             "start %08x%08x, state 0x%08x; the Wii's extra memory from 0x%08x on, %u KB, is watched)\n",
             static_cast<unsigned>(state->file_sectors / 2048), state->piece_count, state->start[0], state->start[1],
             state_addr, state_extra, static_cast<unsigned>(state_extra_bytes / 1024));
    }
#endif
    const std::uint32_t mem2_card_bytes = card_hooked ? card_reserved : 0;
    const std::uint32_t mem2_from = mem2.body - mem2_card_bytes;
    std::vector<std::uint8_t> mem2_image;
    if (card_hooked) {
        if (!try_resize(card_image, card_reserved + mem2_stage.size())) {
            error = "There is not enough memory to stage the memory card.";
            if (error_code) *error_code = RWP_GC_ERROR_CARD_MEMORY;
            return false;
        }
        if (card_runs_bytes != 0)
            std::memcpy(card_image.data() + (card_runs_addr - GC_CARD_IMAGE), card_runs.data(), card_runs_bytes);
        std::memcpy(card_image.data() + card_reserved, mem2_stage.data(), mem2_stage.size());
        mem2_image.swap(card_image);
    } else {
        mem2_image.swap(mem2_stage);
    }
    // A loader can have no card functions of its own (EA's loader, for
    // example). Count an ELF's hooks only if its table made it into the game.
    const bool card_connected = main_card_hooked || (ctx->programs != 0 && card_hooked);
    // The last line the SD card can take on this: cheats and a pack's memory
    // patches go in later, and the crash record keeps what they leave.
    logf("GameCube: text at 0x%08x and 0x%08x (%s, %s) was %08x %08x on load and %08x %08x with RiftWii's own "
         "changes, before any cheats and pack patches. The IOS guard is %s.\n",
         kIosCounter, line_end, code.has(kIosCounter) ? "present" : "absent", code.has(line_end) ? "present" : "absent",
         loaded_counter, loaded_end, code.at(kIosCounter), code.at(line_end), ctx->guard_addr ? "on" : "off");
    // The console's TV format the game reads (0x800000CC): its own region
    // always, even in PAL 60: the VI it sets up for that is the same, and
    // a game told PAL might pick its 576-line modes or refuse to start.
    const std::uint32_t tv_mode = gc_pal_game(game_id) ? 1 : 0;  // PAL or NTSC
    // The picture the game is handed: the Wii's video encoder in the
    // signal the launch chose (gc_tv_signal: the game's region, or PAL 60
    // or NTSC as Video mode asks; its region setting must suit the game's
    // picture, or a US game on a PAL Wii shows red as blue), and for a game
    // given 480p the VI already in NTSC 480p at 54 MHz, as a GameCube with a component
    // cable has it when a game starts. Handed over in 480i, a game that
    // then went to 480p came out with red and blue swapped, its picture
    // doubled side by side and running slowly (Super Mario Sunshine on a
    // Wii U, a Wii through HDMI): an educated guess that the game's own
    // VI set-up leaves the clock at 27 MHz, or that the switch back and
    // forth loses the TV's or the HDMI adapter's lock. Untested on a Wii.
    std::uint32_t handover = image.tv_signal;
    if (handover != RWP_TV_PAL && handover != RWP_TV_EURGB60) handover = RWP_TV_NTSC;
    const bool handover_480p = handover == RWP_TV_NTSC && (image.progressive || test_handover_480p) && !test_handover_480i;
    if (test_ave_keep) handover = RWP_TV_KEEP;
    else if (handover_480p) handover = RWP_TV_NTSC_480P;
    logf("GameCube: handed over in %s\n", handover == RWP_TV_KEEP          ? "the menu's own video mode (avekeep)"
                                          : handover == RWP_TV_NTSC_480P ? "NTSC 480p"
                                          : handover == RWP_TV_PAL       ? "PAL 576i"
                                          : handover == RWP_TV_EURGB60   ? "PAL 60 Hz (EuRGB60, 480i)"
                                                                         : "NTSC 480i");
    // Last, while the frame on screen is still the launch screen.
    gc_progress("Starting the game", 100);
    // A menu without a card leaves no note: Home would tell the player the
    // game couldn't save and ask for a problem report. It takes one away, as
    // older versions left one here. A game whose card failed writes its note
    // again when the menu starts it, and the player was asked about this one
    // before the menu began.
    if (uses_sd_card || menu_without_card)
        record_card_connection(gc_card_off_path(image.id), card_connected || menu_without_card);
    logf("Releasing the SD card (the log ends here; the rest is on screen)\n");
    LogClose();
    rwp_sd_card card{};
    if (!hand_over_sd_card(card, error)) return false;
    ctx->sdio_fd = static_cast<std::uint32_t>(card.fd);
    ctx->sdhc = card.sdhc ? 1 : 0;
    ctx->card_rca = card.rca;

    logf("GameCube: entry 0x%08x, FST 0x%08x, blob 0x%08x (%u bytes), %u run(s), arena top 0x%08x, card fd %d %s\n",
         dol.entry, fst_addr, mem2.body, static_cast<unsigned>(h.size), static_cast<unsigned>(placed.size()),
         arena_hi, card.fd, card.sdhc ? "SDHC" : "SDSC");
    DCFlushRange(reinterpret_cast<void*>(top_reserved), kMem1Top - top_reserved);
    if (bottom_mem1)
        DCFlushRange(reinterpret_cast<void*>(mem1.bottom_start), mem1.arena_lo - mem1.bottom_start);
    ICInvalidateRange(reinterpret_cast<void*>(blob_addr), h.front_bytes);
    if (di_slots_bytes != 0) ICInvalidateRange(reinterpret_cast<void*>(di_slots_addr), di_slots_bytes);
    ICInvalidateRange(memcard->landing, sizeof(memcard->landing));

    // The frame stays on screen until the jump, where the blob blanks the
    // screen until the game's first picture (gc_vi_blank_now); a crash
    // turns it blue (gc_on_fatal) when the VI's registers give none.
    const std::uint32_t xfb = plugin::host().video_framebuffer();
    const std::uint32_t xfb_bytes = 640 * 480 * 2;
    ctx->xfb = xfb;
    ctx->xfb_bytes = xfb_bytes;
    std::memcpy(mem2_image.data() + (context_addr - mem2_from), ctx, sizeof(*ctx));
    // The picture chosen above, then libogc shut down: RiftWii's
    // shut_down_for_game. The game keeps the way back's fd from here.
    leave_fd_guard.armed = false;
    plugin::host().shut_down_for_game(handover);
    u32 level;
    _CPU_ISR_Disable(level);
    (void)level;

    // Low memory as a GameCube's start-up leaves it for the game.
    std::memset(reinterpret_cast<void*>(0x80000000), 0, kGameFloor - 0x80000000);
    for (const Section& s : dol.text) std::memcpy(reinterpret_cast<void*>(s.address), s.data(), s.size());
    for (const Section& s : dol.data) std::memcpy(reinterpret_cast<void*>(s.address), s.data(), s.size());
    if (dol.bss_size != 0) {
        // Sections may sit inside the BSS range; zero only around them. Code
        // too: a patched Super Mario Sunshine (16:9 and 60 fps) adds a text
        // section there and starts at it (entry 0x803e9700), and zeroed it
        // stopped on its first word before the game's OS was up.
        std::vector<std::pair<std::uint32_t, std::uint32_t>> used;
        for (const Section& s : dol.text) used.emplace_back(s.address, s.address + s.size());
        for (const Section& s : dol.data) used.emplace_back(s.address, s.address + s.size());
        for (std::uint32_t a = dol.bss; a < dol.bss + dol.bss_size; ++a) {
            bool inside = false;
            for (auto& u : used)
                if (a >= u.first && a < u.second) inside = true;
            if (!inside) *reinterpret_cast<volatile std::uint8_t*>(a) = 0;
        }
    }
    std::memcpy(reinterpret_cast<void*>(0x80000000), boot.data(), 0x20);
    store32(0x80000020, 0x0D15EA5E);
    store32(0x80000024, 1);
    store32(0x80000028, 0x01800000);
    store32(0x8000002C, 0x00000003);  // a retail console
    store32(0x80000030, mem1.arena_lo);
    store32(0x80000034, arena_hi);
    store32(0x80000038, fst_addr);
    store32(0x8000003C, fst_max);
    store32(0x800000CC, tv_mode);
    store32(0x800000D0, 0x01000000);  // ARAM
    store32(0x800000EC, kMem1Top);
    store32(0x800000F0, 0x01800000);
    store32(0x800000F4, bi2_addr);
    // A switched-to program's OSInit reads how it was started from the
    // block 0x800030F0 points to (the SDK's OSExecParams): valid, the
    // restart code its OSGetResetCode answers with, the program's offset,
    // no region kept (0, 0: its arena is cleared whole), its arguments in
    // BI2 (argsUseDefault). Kept in BI2's lower half, which the game's
    // arena never reaches.
    if (image.exec) {
        const std::uint32_t params = bi2_addr + kGcExecParamsOffset;
        const std::uint32_t words[7] = {1, image.exec_restart, dol_offset, 0, 0, 1, 0};
        for (std::uint32_t i = 0; i < 7; ++i) store32(params + 4 * i, words[i]);
        DCFlushRange(reinterpret_cast<void*>(params), sizeof(words));
        store32(0x800030F0, params);
    }
    store32(0x800000F8, clocks.bus);
    store32(0x800000FC, clocks.cpu);
    // After the clear above, which would have taken them.
    if (!cheats.gct.empty()) place_gc_cheats(cheats, image.id);
    else if (cheats.builtin != 0) place_gc_handler_return();
    // The packs' memory patches last, so they win over the globals above.
    write_pack_memory(pack_writes);
    // IOS's replies stay polled: no IPC interrupt reaches the game.
    store32(0xCD000004, 0);
    // Nor any other of Hollywood's interrupts: the game's OS knows none of
    // them and could not clear one (HW_PPCIRQMASK, then the flags acked).
    store32(0xCD000034, 0);
    store32(0xCD000030, 0xFFFFFFFF);
    // A first trace record through the blob's own IPC, as the game will
    // use it. The guarded bytes in memory before the checks' IOS requests compare them.
    DCFlushRange(reinterpret_cast<void*>(0x80003100), 0x100);
    // MEM2 now, before the blob's first trace record (its buffer is
    // there): one move of what was put together above. The heap it comes
    // from may be where it goes; memmove copes with one overlapping copy,
    // and nothing reads the heap after.
    std::memmove(reinterpret_cast<void*>(mem2_from), mem2_image.data(), mem2_image.size());
    ctx = reinterpret_cast<gc_rt_context*>(context_addr);
    DCFlushRange(reinterpret_cast<void*>(mem2_from), mem2_image.size());
    ICInvalidateRange(reinterpret_cast<void*>(mem2.body), h.size);
    __asm__ volatile("sync; isync" ::: "memory");
    reinterpret_cast<void (*)(std::uint32_t)>(mem2.body + h.trace_now)(GC_TRACE_JUMP);
    // Until the game's OS installs its own exception handlers, every
    // vector goes to the blob's crash screen (gc_on_fatal), so a crash in
    // the first moments shows instead of hanging on an empty vector. Each
    // stub saves r3, SRR0, SRR1 and its number in SPRG0-3 and rfi's to
    // dsi_entry with translation on.
    {
        const std::uint32_t entry = mem2.body + h.dsi_entry;
        for (std::uint32_t vector = 0x2; vector <= 0xD; ++vector) {
            const std::uint32_t stub[] = {
                0x7C7043A6,                    // mtsprg 0,r3
                0x38600000 | vector,           // li r3,vector
                0x7C7343A6,                    // mtsprg 3,r3
                0x7C7A02A6,                    // mfsrr0 r3
                0x7C7143A6,                    // mtsprg 1,r3
                0x7C7B02A6,                    // mfsrr1 r3
                0x7C7243A6,                    // mtsprg 2,r3
                0x3C600000 | (entry >> 16),    // lis r3,entry@h
                0x60630000 | (entry & 0xFFFF), // ori r3,r3,entry@l
                0x7C7A03A6,                    // mtsrr0 r3
                0x7C6000A6,                    // mfmsr r3
                0x60630030,                    // ori r3,r3,0x30 (IR, DR)
                0x7C7B03A6,                    // mtsrr1 r3
                0x4C000064,                    // rfi
            };
            for (std::size_t i = 0; i < sizeof(stub) / sizeof(stub[0]); ++i)
                store32(0x80000000 + vector * 0x100 + 4 * i, stub[i]);
        }
    }
    // The restart's copy of MEM1 as the game starts, last, once nothing
    // else is written there; what it overwrites in MEM2 (the loader's heap)
    // is no longer needed.
    for (std::uint32_t i = 0; i < restart_count; ++i) {
        const gc_restart_region& r = restart_table[i];
        if (r.source == 0) continue;
        std::memcpy(reinterpret_cast<void*>(r.source), reinterpret_cast<const void*>(r.address), r.length);
        DCFlushRange(reinterpret_cast<void*>(r.source), r.length);
    }
    if (restart_count != 0) {
        std::memcpy(reinterpret_cast<void*>(kGcRestartWindow), restart_table, sizeof(restart_table));
        DCFlushRange(reinterpret_cast<void*>(kGcRestartWindow), sizeof(restart_table));
    }
#if GC_SAVE_STATES
    // Emptied, so that a save can tell whether the game uses it. The heap
    // that lay there is not needed any more either.
    if (state_extra_bytes != 0) {
        std::memset(reinterpret_cast<void*>(state_extra), 0, state_extra_bytes);
        DCFlushRange(reinterpret_cast<void*>(state_extra), state_extra_bytes);
    }
#endif
    ICInvalidateRange(reinterpret_cast<void*>(0x80000000), kLoaderStart - 0x80000000);
    // A guard against anything done before the game's OSInit leaving the
    // blob believing an alarm is queued: OSInitAlarm empties the game's
    // queue, so the blob would never set that alarm again. Pikmin 2 showed
    // this when the overwritten RVZ header sent the jump trace to the read
    // hook before OSInit; its first real disc command then waited forever.
    // The same state a restart forgets (gc_rt.c, gc_forget_game).
    ctx->commands = 0;  // the first command after OSInit starts the heartbeat
    ctx->reads = 0;
    ctx->read_bytes = 0;
    ctx->pending_cb = 0;
    ctx->pending_type = 0;
    ctx->read_state = 0;  // GC_READ_NONE (gc_rt.c)
    ctx->alarm_queued = 0;
    // These resets come after the big flush above, so flush the exact
    // ranges they touch: if the game's start-up invalidates the data cache,
    // a dirty line that never reached memory would undo the reset.
    if (ctx->card != 0) {
        auto* card = reinterpret_cast<gc_card*>(ctx->card);
        card->alarm_set = 0;
        DCFlushRange(card, sizeof(*card));
    }
    DCFlushRange(ctx, sizeof(*ctx));
    // The SD log is closed. Keep the same uncached view the crash handler
    // reads, after the section copies, pack writes and last IOS requests.
    auto* const cold = gc_cold(ctx);
    for (unsigned i = 0; i < 8; ++i)
        cold->counter_start[i] = load32((kIosCounter | 0x40000000u) + 4 * i);
    DCFlushRange(cold->counter_start, sizeof(cold->counter_start));
    reinterpret_cast<void (*)()>(dol.entry)();
    return false;
}

}  // namespace riftwii::wii
