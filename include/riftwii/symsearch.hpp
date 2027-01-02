// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/dol.hpp"

// Finds the SDK's IPC entry points in a loaded game without SDK-specific
// byte patterns. The DVD driver issues every disc command as
//     li r4, <DI command>   ...   bl IOS_IoctlAsync
// so the branch target shared by the call sites of several distinct DI
// commands (0x71 DVDLowRead among them) is IOS_IoctlAsync. Likewise the
// open-partition site (`li r4, 0x8B` with `li r5, 3` and `li r6, 2` for
// the vector counts) names IOS_IoctlvAsync. Command numbers are from the
// wiibrew /dev/di table. Verified on Mario Kart Wii (RMCE01).
namespace riftwii {

struct CodeRange {
    std::uint32_t address = 0;     // load address of bytes[0]
    const std::uint8_t* bytes = nullptr;  // big-endian instructions
    std::size_t size = 0;
};

// Only for an already loaded program: the addresses are live pointers, not file offsets.
enum class DolRanges { Text, All };

inline std::vector<CodeRange> loaded_ranges(const DolHeader& dol, DolRanges which) {
    const std::size_t count = which == DolRanges::Text ? kDolTextSections : kDolSections;
    std::vector<CodeRange> ranges;
    for (std::size_t index = 0; index < count; ++index) {
        const DolSection& section = dol.sections[index];
        if (!section.used()) continue;
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(section.address);
        ranges.push_back({section.address, bytes, section.size});
    }
    return ranges;
}

struct StateHooks {
    std::uint32_t buttons = 0;
    std::uint32_t idle = 0;  // call that enables interrupts before polling for a thread
    std::uint32_t reply = 0;
    std::uint32_t submit = 0;
};

StateHooks find_state_hooks(const std::vector<CodeRange>& text, std::string& error);

struct IpcSymbols {
    std::uint32_t ioctl_async = 0;
    unsigned ioctl_async_commands = 0;  // distinct DI commands whose sites agree
    std::uint32_t ioctlv_async = 0;     // 0 when not found (optional)
};

// Needs at least `min_commands` distinct DI commands (default 3), always
// including 0x71, to agree on one target inside the ranges.
bool find_ipc_symbols(const std::vector<CodeRange>& text, IpcSymbols& out, std::string& error,
                      unsigned min_commands = 3);

// The SDK's whole IPC API: the asynchronous and synchronous function per
// IPC command 1..7 (open, close, read, write, seek, ioctl, ioctlv),
// compiled together in one stretch of text around IOS_IoctlAsync. Each
// allocates its request block with the same helper (64 bytes, 32-byte
// aligned), stores its command number into the block (`li rX, N` then
// `stw rX, 0(rY)`) and hands the block to the same submit routine with
// the callback in r4: a register copy in the asynchronous form, `li r4,
// 0` in the synchronous one. Functions the game never calls are not in
// its DOL (the linker drops them) and stay 0 here: nothing calls them,
// so nothing needs hooking. The reboot forms of ioctlv (relaunch set in
// the block) are left out. An SDK built without optimization (LEGO Star
// Wars: The Complete Saga) hands the command to a setup helper instead
// (`li r4, N` then `bl setup`), which allocates the block and stores it;
// the same search finds that form. Section 24.3 of
// docs/CONDUCTOR_REVIEW_2.md; verified on four titles (2007-2009 SDKs)
// with tools/ipcscan.cpp.
enum IpcCommand { kIpcOpen = 1, kIpcClose, kIpcRead, kIpcWrite, kIpcSeek, kIpcIoctlCmd, kIpcIoctlvCmd };

struct IpcApi {
    std::uint32_t async[8] = {};  // indexed by IpcCommand (0 unused); 0 = not in the game
    std::uint32_t sync[8] = {};
    // The submit routine every one of them hands its block to (with the
    // callback in r4): one place that sees each request the game makes.
    std::uint32_t submit = 0;
};

bool find_ipc_api(const std::vector<CodeRange>& text, const IpcSymbols& known, IpcApi& out, std::string& error);

// The SDK's GameCube controller functions, for the adapter hook
// (runtime/pad). Only games that support the controller link them.
//  - PADRead(PADStatus status[4]): for each port that cannot be read it
//    stores the error into the status's `err` byte (offset 10) and clears
//    the 10 bytes before it, `stb rE, 10(rS)` then `mr r3, rS`, `li r4, 0`,
//    `li r5, 10`, `bl memset`: at least 3 such sites, one memset.
//  - PADControlMotor(chan, command): reads the rumble-off flag at
//    0x800030E3 (`lis rX, 0x8000` with `lbz rY, 0x30E3(rX)`) and builds
//    the motor command with `oris rA, rB, 0x40`.
// Each is the function (from its `stwu r1` and `mflr r0`) around them.
// Verified on Super Smash Bros. Brawl and Mario Kart Wii; none of Super
// Mario Galaxy 2, Kirby's Epic Yarn or Wario Land: Shake It! (no
// GameCube controller support) has either.
//  - The screen-dimming reset for the controller ports (__VIResetSIIdle):
//    when a pad's buttons or sticks change, PADRead tells the video code
//    the ports are in use by calling a four-word function that clears a
//    small-data flag and returns 1 (`li r0, 0`, `stw r0, d(r13)` and
//    `li r3, 1` in either order, then `blr`). Its call sits in PADRead
//    itself or, in older SDKs, in the status helper linked right after
//    it, so only calls in the kIdleResetWindow bytes from PADRead's start
//    count, and they must all reach the same function. It must also follow
//    the Wii Remotes' reset, the same four words for the flag 4 bytes
//    above, as the video library lays the two out. Found in Brawl
//    (the helper, PADRead + 0xB14), Mario Kart Wii, Tatsunoko vs. Capcom:
//    Ultimate All-Stars, Naruto: Clash of Ninja Revolution 3 (PADRead +
//    0x410) and Kamen Rider: Super Climax Heroes (+ 0x414).
struct PadSymbols {
    std::uint32_t read = 0;           // 0: the game has no PADRead
    unsigned read_sites = 0;
    std::uint32_t control_motor = 0;  // 0: not found (no rumble)
    std::uint32_t idle_reset = 0;     // 0: not found (adapter pads don't keep the screen lit)
};

// False with `error` when the matches are ambiguous; true with read == 0
// when the game has none.
bool find_pad_symbols(const std::vector<CodeRange>& text, PadSymbols& out, std::string& error);

// find_pad_symbols over the game's code (`text`) and the code a pack's
// <memory> patches will leave (`patched`, from PatchedCode).
// A PADRead in the patches wins over one in the game: a pack that writes
// one means it to be read, and the game's may be an SDK copy it never
// calls. The screen-dimming reset is then looked for beside the pack's
// PADRead (in code_with_patches), and PADControlMotor is the game's own
// (rumble Off writes to it before the patches go in). `from_patch` says
// which PADRead was taken. An unsure PADRead in the patches is an error
// (an unsure PADControlMotor there is not); an unsure search of the game
// is not when the patches have the PADRead.
bool find_pad_symbols_with_patches(const std::vector<CodeRange>& text, const std::vector<CodeRange>& patched,
                                   PadSymbols& out, bool& from_patch, std::string& error);

// Whether the function at `address` has PADRead's shape (as
// find_pad_symbols takes one), whatever else is in `text`: for checking a
// PADRead found earlier, now that the patches are in.
bool is_pad_read(const std::vector<CodeRange>& text, std::uint32_t address);

// The game's code as the patches will leave it: `patched` (in address
// order, not overlapping, as PatchedCode gives it) and the parts of
// `text` no patch writes, in address order, none overlapping. For the
// searches that follow a pack's PADRead into the game's code.
// False (and `out` empty) when there's no memory for it.
bool code_with_patches(const std::vector<CodeRange>& text, const std::vector<CodeRange>& patched,
                       std::vector<CodeRange>& out);

// The Wii Remotes' screen-dimming reset (__VIResetRFIdle), found without a
// PADRead to start from: the one-store reset (a flag cleared, 1 returned,
// the flag r13- or lis-based) that the Wii Remote library calls, from
// within 64 KiB of `wpad_probe`. Clearing it keeps the picture on, as the
// ports' reset does in games that read GameCube controllers. Of the resets
// called from within that reach, the one called there at least twice and
// from nowhere outside it; a reset called there only once (the Reset
// button's, the 2006 KPAD's) is not the library's and is left out. 0 when
// none is, or two are.
std::uint32_t find_wii_remote_idle_reset(const std::vector<CodeRange>& text, std::uint32_t wpad_probe);

// Whether a screen-dimming reset of the kind found is still at `address`:
// the controller ports' (`ports`: find_idle_reset's, with the Wii Remotes'
// one 16 bytes before it for the flag 4 bytes below) or the Wii Remotes'
// (find_wii_remote_idle_reset's one-store shapes).
bool is_idle_reset(const std::vector<CodeRange>& text, std::uint32_t address, bool ports);

// KPADEnableDPD(chan), which sets KPAD's camera switch for a channel, and
// where that switch is: it is `mulli r0,r3,stride; lis r3,hi; li r4,1;
// addi r3,r3,lo; add r3,r3,r0; stb r4,offset(r3); blr`, right after
// KPADDisableDPD (the same with li r4,0), in every KPAD from 2008 to 2010
// dumped (19 of 21 games; 2006's have neither). The switch is the byte at
// base + chan * stride + offset. All 0 when there's no such pair, or two.
struct KpadDpd {
    std::uint32_t enable = 0;  // KPADEnableDPD, or the function found reading the switch: where it was found (0: not)
    std::uint32_t base = 0;    // KPAD's per-channel blocks
    std::uint32_t stride = 0;  // one channel's
    std::uint32_t offset = 0;  // the switch's, in one (signed, as stb takes it: added with wrap-around)
};
KpadDpd find_kpad_enable_dpd(const std::vector<CodeRange>& text);

// The same switch in a game that never links KPADEnableDPD (Super Mario
// Galaxy 2: KPAD sets the switch at its start and nothing changes it),
// found where KPAD reads it: the `lbz rX,offset(rBlock)` within 8 words
// before a call to WPADIsDpdEnabled (the one short function that takes a
// channel's WPAD block from its table and returns the word at +2104, or
// +1912 in late 2006), where rBlock is KPAD's channel block, `base`
// (`lis`/`addi`) plus the channel times `stride` (`mulli`). `enable` is
// that reading function. All 0 unless every such read agrees.
KpadDpd find_kpad_dpd_switch(const std::vector<CodeRange>& text);

// Whether `size` bytes of code (a pack's memory patch, word-aligned) read
// the GameCube controller ports straight from the hardware: `lis rX,0xCD00`
// (or 0xCC00, the same registers as a GameCube sees them) and, within the
// next 8 words, an address formed from rX with an immediate (`addi`,
// `ori`) or a displacement-form load or store through rX, inside the serial
// interface's registers (0x6400 to 0x64FF). A pack that does this handles
// the GameCube controller itself (quatric's GameCube controller patches
// poll the ports this way, as their games link no PAD library). Indexed
// accesses (the offset in a second register) aren't recognised, so false
// doesn't rule out a pack reading the ports (CodeRabbit on #651).
bool reads_gc_ports(const std::uint8_t* bytes, std::size_t size);

// PADControlMotor(chan, command) in a GameCube game's own SDK (the one the
// game was linked with, not the Wii's): after its checks it keeps the
// command's two low bits (`rlwinm rX, rY, 0, 30, 31`), ORs them into the
// analog mode with 0x40 in the top half (`oris rA, rB, 0x40`, the serial
// interface's motor command) and calls SISetCommand and SITransferCommands,
// two `bl` in a row. The function runs from the word after the previous
// `blr`, and is only taken when that word starts like a function (`stwu
// r1,-N(r1)` within three words, else an early return's `blr`
// could put a hook mid-function) and none of its first four words, which
// the hook's replay slot runs from elsewhere, is a relative branch. The
// same in Super Mario Sunshine and Luigi's Mansion. `out` is 0 with `error`
// empty when the game has none, and 0 with `error` set when several
// functions match or the one found is not safe to hook.
bool find_gc_pad_motor(const std::vector<CodeRange>& text, std::uint32_t& out, std::string& error);

// The SDK's four SI type words, found through PADRead's SIGetStatus call:
// it reads SISR, selects the channel byte, and on NOREP writes 8 to the
// channel's cached type unless BUSY is set. Returns 0 for an unsupported
// instruction layout or conflicting tables. The caller must also check
// that all 16 bytes belong to the game's data or BSS before reading them.
std::uint32_t find_gc_si_type_cache(const std::vector<CodeRange>& text, std::uint32_t pad_read);

// PADRead's EnabledBits load relative to r13, followed by its channel-mask
// test and disabled-port err -1/zero-status path. The mask must be formed
// by shifting 0x80000000 right by the channel. Zero means unsupported or
// ambiguous; callers must validate the resulting small-data address.
std::int32_t find_gc_pad_enabled_offset(const std::vector<CodeRange>& text, std::uint32_t pad_read);

// The SDK's SIProbe(chan), which answers SIDecodeType(SIGetType(chan)):
// a small function of a prologue, those two calls in a row and an
// epilogue, where the first is one of PADRead's own calls (SIGetType) and
// the second gives a WaveBird's type, 0x8B100000 (SIDecodeType). Its first
// word is never a branch, so the hook's replay slot can run it. 0 when
// there is no PADRead, no such function or more than one.
std::uint32_t find_gc_si_probe(const std::vector<CodeRange>& text, std::uint32_t pad_read);

// The same with a pack's PADRead (find_pad_symbols_with_patches): the
// game's code read as `patched` (PatchedCode's ranges) leaves it.
std::uint32_t find_gc_si_probe_with_patches(const std::vector<CodeRange>& text, const std::vector<CodeRange>& patched,
                                            std::uint32_t pad_read);

// The SDK's PAD SamplingHandler(interrupt, context), which the SI's polling
// interrupt calls to run the game's PADSetSamplingCallback callback: a
// frame big enough for an OSContext, the callback loaded from small data
// and tested, two calls that each get the frame's context (OSClearContext,
// OSSetCurrentContext), then the callback, loaded again from the same
// word, called through LR or CTR. The same clear/set pair then restores
// the interrupted context saved from r4. Accepts frame setup before or
// after mflr, and signed or unsigned zero comparisons. The SDK takes its address
// to register it, so the address must be built somewhere in the code. 0
// when there is no such function or more than one.
std::uint32_t find_gc_pad_sampling(const std::vector<CodeRange>& text);

// The SDK's __OSUnhandledException(exception, context, dsisr, dar): where
// every exception the game has no handler of its own for ends up, and
// the game's own crash screens (installed with OSSetErrorHandler) are
// called from. It reports "Unhandled Exception %d" or "Non-recoverable
// Exception %d" before it dumps the context: the function whose code
// builds either string's address (`lis` and `addi`/`ori`, directly or as
// an offset from a string pool's base) is the one. `data` is every
// section the strings may be in. 0 with `error` when no or several
// functions match.
bool find_unhandled_exception(const std::vector<CodeRange>& text, const std::vector<CodeRange>& data,
                              std::uint32_t& out, std::string& error);

// The call of PPCHalt at the end of the SDK's OSPanic(file, line, message,
// ...), where a failed check of the game's own ends. It turns interrupts
// off, prints the message and up to 16 return addresses, and stays in
// PPCHalt's loop: no exception, and nothing reads the clock any more, so
// neither of the crash recorder's hooks sees it. With kPanicTrap in the
// call's place it is an exception like any other. PPCHalt has more callers;
// only OSPanic's call follows the loop over the 16 addresses. Found once in
// each of the 26 programs checked. 0 with `error` when it isn't there once.
constexpr std::uint32_t kPanicTrap = 0x0FE05257u;  // twi 31, r0, "RW": always taken
bool find_panic_halt(const std::vector<CodeRange>& text, std::uint32_t& out, std::string& error);

// The SDK's OSReturnToMenu(): the game's own way to the Wii Menu, the one
// the HOME Menu's "Wii Menu" button takes. It shuts the game down as the
// SDK means it to and ends in the System Menu's launch, which
// patch_return_to (riftwii/returnto.hpp) points at the RiftWii channel.
// Release builds keep its panic text (the misspelling is the SDK's): the
// one function whose code builds that string's address, as
// find_unhandled_exception reads them, is OSReturnToMenu. __OSReturnToMenu
// has its own text, which only ends the same way. Found in Super Smash
// Bros. Brawl, Mario Kart Wii, Naruto: Clash of Ninja Revolution 3 and
// Kamen Rider: Super Climax Heroes (SDKs from 2007 to 2010). 0 with
// `error` when no or several functions use it.
inline constexpr const char* kOsReturnToMenuText = "OSReturnToMenu(): Falied to boot system menu.\n";
bool find_os_return_to_menu(const std::vector<CodeRange>& text, const std::vector<CodeRange>& data,
                            std::uint32_t& out, std::string& error);

}  // namespace riftwii
