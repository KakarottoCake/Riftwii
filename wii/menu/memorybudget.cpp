// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "memorybudget.hpp"

#include <cstddef>
#include <string>

#include "fault_hook.h"
#include "gcadapter.hpp"
#include "hidpads.hpp"
#include "i18n.hpp"
#include "loadersettings.hpp"
#include "resident.hpp"
#include "riftwii/gxpatches.hpp"
#include "riftwii/padplace.hpp"
#include "riftwii_fault_bin.h"
#include "riftwii_pad_sizes.h"
#include "riftwii_rt_rvz_zst.h"
#include "riftwii_rt_zst.h"
#include "riftwii_shot_bin.h"
#include "riftwii_vsd_bin.h"
#include "pad_hook.h"
#include "rt_hook.h"
#include "rtfs.h"
#include "rtgcad.h"
#include "rtgcwii.h"
#include "shot_hook.h"
#include "vsd_hook.h"
#include "zstd.h"

namespace riftwii::wii {

bool is_wii_u();  // boot.hpp
namespace {

std::uint32_t align(std::uint64_t n) { return static_cast<std::uint32_t>((n + 31) & ~31ull); }

// A runtime blob's size unpacked, from its zstd frame header.
std::uint32_t frame_bytes(const std::uint8_t* packed, std::size_t size) {
    const unsigned long long bytes = ZSTD_getFrameContentSize(packed, size);
    if (bytes == ZSTD_CONTENTSIZE_UNKNOWN || bytes == ZSTD_CONTENTSIZE_ERROR) return 0;
    return align(bytes);
}

template <typename Header>
std::uint32_t blob_bytes(const std::uint8_t* blob) {
    return align(reinterpret_cast<const Header*>(blob)->size);
}

// The pad code's full build, or with the game's GameCube controllers
// setting on its stand-in's full build (the pads plugin carries the builds;
// the DOL keeps what a game gets of each, Makefile.runtime's
// riftwii_pad_sizes.h, every segment kept (riftwii/padseg.hpp), in
// padhook.cpp's order: the full Classic Controller, Wii Remote + Nunchuk,
// sideways and pointing Wii Remote builds are the seventh, ninth, eleventh
// and thirteenth, Classic Controllers as GameCube controllers' the fifteenth).
std::uint32_t pad_build_bytes(const std::string& gc_controllers) {
    constexpr std::uint32_t kBytes[] = RIFTWII_PAD_GAME_BYTES;
    constexpr std::size_t kClassicFull = 6, kNunchukFull = 8, kSidewaysFull = 10, kPointingFull = 12,
                          kGameCubeFull = 14;
    static_assert(sizeof(kBytes) / sizeof(kBytes[0]) > kGameCubeFull, "the pad builds' sizes miss a stand-in's");
    const std::size_t kind = gc_controllers == "classic"    ? kClassicFull
                             : gc_controllers == "nunchuk"  ? kNunchukFull
                             : gc_controllers == "sideways" ? kSidewaysFull
                             : gc_controllers == "pointing" ? kPointingFull
                             : gc_controllers == "gamecube" ? kGameCubeFull
                                                            : 0;
    return align(kBytes[kind]);
}

// A typical pack's redirect table and payload (a few hundred files).
constexpr std::uint32_t kTypicalTable = 16 * 1024;
// A Zstandard RVZ's buffers, as RiftWii sizes them for a 128 KiB-chunk
// disc (wii/launch/resident.cpp: the group as stored, decoded, the decoder).
constexpr std::uint32_t kTypicalRvzBuffers = 127904 + 135872 + RT_RVZ_DCTX_BYTES + 32;
// Pieces of an RVZ copied onto a card (fragments a card's free space leaves).
constexpr std::uint32_t kTypicalRvzExtents = 16;

bool is_rvz(const FrontendState& state) {
    if (state.use_usb && state.usb_index < state.usb_catalog.games.size())
        return state.usb_catalog.games[state.usb_index].format == UsbImageFormat::Rvz;
    if (state.use_sd && state.sd_index < state.sd_catalog.games.size())
        return state.sd_catalog.games[state.sd_index].format == UsbImageFormat::Rvz;
    return false;
}

}  // namespace

ExtrasBudget EstimateExtras(const FrontendState& state) {
    ExtrasBudget b;
    const LoaderSettings& settings = Settings();
    const std::string& id = state.game_id;
    bool packs = false, code_build = false;
    for (const LaunchPackage& p : state.model.packages) {
        if (!p.enabled) continue;
        packs = true;
        code_build = code_build || p.code_build();
    }
    const bool saves = EffectiveSaveMode(state) != "nand";
    const bool rvz = is_rvz(state);
    const bool protected_game = gx_protected_game(id);
    const bool clears_mem1_top = game_clears_mem1_top(id);
    // Twilight Princess leaves MEM1 alone. Its code stays there, while
    // boot.cpp reserves the data from MEM2's top instead of its bottom.
    const bool keeps_mem2_bottom = game_keeps_mem2_bottom(id);
    const bool whole_mem1 = code_build || clears_mem1_top;

    // The mods' runtime (wii/launch/resident.cpp): its code below the MEM1 arena's
    // top (in MEM2 when the game needs all of MEM1), its data in MEM2. Brawl's
    // code goes to MEM2 too, its jumps into it staying at the MEM1 arena's top.
    const bool runtime = packs || saves || rvz;
    const bool code_to_mem2 = whole_mem1 || (game_needs_runtime_code_in_mem2(id) && !game_runs_no_mem2_code(id));
    if (runtime) {
        const std::uint32_t code = rvz ? frame_bytes(riftwii_rt_rvz_zst, riftwii_rt_rvz_zst_size)
                                       : frame_bytes(riftwii_rt_zst, riftwii_rt_zst_size);
        std::uint32_t data = 0;
        if (packs) data += kTypicalTable + RT_MAX_PENDING * RT_BOUNCE_BYTES;
        if (saves) data += align(sizeof(rt_fs_state)) + 32;
        if (rvz) data += align(rt_rvz_state_bytes(kTypicalRvzExtents, 1)) + kTypicalRvzBuffers;
        const std::uint32_t jumps = code_to_mem2 && !whole_mem1 ? kResidentArenaTopVeneerBytes : 0;
        b.add(rvz ? tr("RVZ and mods") : packs ? tr("mods") : tr("saves on the card"), code_to_mem2 ? jumps : code,
              data + (code_to_mem2 ? code : 0));
    }
    // The game's own SD card passed through beside the runtime (wii/launch/boot.cpp).
    // The extent table costs 12 bytes a piece of the image file, and the piece
    // count is only known at the launch (vsdhook.cpp walks the card's cluster
    // chain then). The menu has no cached count, and a scan here would read
    // the card on the menu thread, so this counts one piece: a scattered image
    // (up to 192 KB of table) loses more than shown. The card passed through
    // is always the SD slot's (VSD_BACKEND_SLOT0), so its bounce buffer is the
    // SD card's size; a code build's image (SD or USB) is not counted here.
    if (runtime && !protected_game && !whole_mem1)
        b.add(tr("SD card for the game"), blob_bytes<vsd_header>(riftwii_vsd_bin), align(vsd_state_bytes(false, 1, vsd_bounce_bytes_for(VSD_BACKEND_SLOT0))));
    GcAdapterView view;
    const bool plugged = GcAdapterMenuLastView(view) && view.open && view.link != GCAD_LINK_NONE;
    // A USB pad as the launch sees one (HidPadsConnected: plugged in with a
    // layout, or an Xbox 360 pad), not only one that reported lately, so the
    // estimate follows the launch's choice (PrepareLaunchExtras,
    // UsbClassicOnDefault) when a pad goes quiet (CodeRabbit).
    const bool usb_pad = settings.usb_input != "off" && HidPadsConnected();
    const bool adapter = settings.gc_adapter == "on" || (settings.gc_adapter == "auto" && plugged) || usb_pad;
    // The game's GameCube controllers setting (Classic Controller, Wii
    // Remote + Nunchuk, Sideways or Pointing Wii Remote) puts the hook in for
    // the Wii's own GameCube ports even with no adapter or USB pads, and
    // takes the chosen stand-in's build and its state.
    // Default with a USB pad seen (and no code build, nor a game that clears
    // MEM1's top): USB controllers play as Classic Controllers, through the
    // Classic Controller stand-in (gameextras.cpp's UsbClassicOnDefault, as
    // the menu's view of the pads tells it).
    const std::string chosen = state.model.effective_gc_controllers();  // a pack's form too
    // (Not for a channel the system's loader starts: the Wii's own NAND, a
    // WFS drive.)
    const bool direct_channel = ChannelStartsWithoutRiftWii(state);
    const bool usb_classic = chosen == "off" && usb_pad && !direct_channel && state.model.code_builds().empty() &&
                             !clears_mem1_top && !game_needs_most_of_mem2(id);
    const std::string gc_controllers = usb_classic ? std::string("classic") : chosen;
    // A Wii U has no GameCube ports of its own: with no adapter the
    // Classic Controller choice's hook doesn't go in (padhook.cpp). The
    // other choices read real Classic Controllers, which need no adapter,
    // so their hook goes in all the same wherever the launch finds what
    // reading them takes (classic_route); the menu doesn't scan the game,
    // so it counts them as it would on a Wii (CodeRabbit on #670).
    const bool reads_classic = gc_controllers == "nunchuk" || gc_controllers == "sideways" ||
                               gc_controllers == "pointing" || gc_controllers == "gamecube";
    const bool standin = reads_classic || (gc_controllers == "classic" && (adapter || !is_wii_u()));
    // Where the pad code goes (riftwii/padplace.hpp, as boot.cpp picks it;
    // settings.txt's debug_off = padmem2 test switch isn't counted).
    PadPlaceInput place_input;
    place_input.code_build = code_build;
    place_input.clears_mem1_top = clears_mem1_top;
    place_input.keeps_mem2_bottom = keeps_mem2_bottom;
    place_input.runs_no_mem2_code = game_runs_no_mem2_code(id);
    const PadPlace pad_place = choose_pad_place(place_input);
    const bool mem2_top_extras = !code_build && clears_mem1_top && !game_runs_no_mem2_code(id);
    if (!protected_game && !whole_mem1) {
        // The stand-in's hook takes the crash recorder's place where its
        // code is in MEM1 (boot.cpp; it stays only for an image whose BCA
        // read it answers, which the menu can't tell, so it isn't counted
        // then either; JackW6809 on #651). With the code in MEM2 it's back.
        // The game page's Crash logs Off leaves it out the same way.
        const bool crash_logs = state.model.game.crash_logs != "off";
        if (crash_logs && (!standin || pad_place != PadPlace::Mem1 || keeps_mem2_bottom))
            b.add(tr("crash recorder"), blob_bytes<rt_fault_header>(riftwii_fault_bin), align(sizeof(rt_fault_state)));
        if (settings.screenshots != "off")
            b.add(tr("screenshots"), blob_bytes<rt_shot_header>(riftwii_shot_bin), align(sizeof(rt_shot_state)));
        // In MEM2 the code goes with its state, only its jumps at the MEM1
        // arena's top (wii/hooks/padhook.cpp); on the MEM1 fallback the code
        // is below that top, as before. The figure assumes MEM2 wherever
        // choose_pad_place picks it: the launch can still fall back to MEM1
        // for a game whose MEM2 set-up isn't in a known shape (none of the 60
        // games scanned) or a pack that patches that set-up, which only the
        // launch's scan of the game's code can tell, and the menu doesn't
        // read the game's code (CodeRabbit on #670).
        const std::uint32_t code = pad_build_bytes(gc_controllers);
        const std::uint32_t state = align(sizeof(gcad_hub)) + (standin ? align(sizeof(rtgcwii)) : 0);
        if ((adapter || standin) && pad_place == PadPlace::Mem2)
            b.add(tr("GameCube adapter"), kPadVeneerRoom, code + state);
        else if (adapter || standin)
            b.add(tr("GameCube adapter"), code, state);
    } else if (!protected_game && mem2_top_extras) {
        // A game that clears MEM1's top and runs code from MEM2 (Resident
        // Evil 4, 007 Quantum of Solace, and Ghostbusters with its MEM2
        // set-ups rewritten): every extra's code and state go to
        // the top of the MEM2 arena, reached through veneers in low memory.
        const bool crash_logs = state.model.game.crash_logs != "off";
        if (crash_logs)
            b.add(tr("crash recorder"), 0,
                  blob_bytes<rt_fault_header>(riftwii_fault_bin) + align(sizeof(rt_fault_state)));
        if (settings.screenshots != "off")
            b.add(tr("screenshots"), 0,
                  blob_bytes<rt_shot_header>(riftwii_shot_bin) + align(sizeof(rt_shot_state)));
        if (adapter || standin) {
            const std::uint32_t code = pad_build_bytes(gc_controllers);
            const std::uint32_t state = align(sizeof(gcad_hub)) + (standin ? align(sizeof(rtgcwii)) : 0);
            b.add(tr("GameCube adapter"), 0, code + state);
        }
    } else if (!protected_game && pad_place == PadPlace::Mem2Top && adapter) {
        // A code build keeps all of MEM1: the adapter's code and state go
        // to MEM2's top through low-memory veneers (wii/hooks/padhook.cpp).
        // A game that clears MEM1's top and runs no code from MEM2 gets no
        // adapter at all (no game now: Ghostbusters was, until #669).
        b.add(tr("GameCube adapter"), 0,
              pad_build_bytes(std::string()) + align(sizeof(gcad_hub)));
    }
    return b;
}

}  // namespace riftwii::wii
