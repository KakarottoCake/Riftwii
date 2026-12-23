// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/symsearch.hpp"

namespace riftwii {

// The Wii Motion Plus part of a game's controller library, for Wii netplay
// (docs/WIINETPLAY.md, section 3), found by the shape of its functions.
// Seen in both releases of Wii Sports Resort (its own disc, RZTE01, and
// the program on the Wii Sports + Wii Sports Resort disc). The library keeps one
// work block a channel, which the game's own calls (center the direction,
// how strongly to correct it) write to and the controller read updates.
struct MotionPlusSites {
    std::uint32_t status = 0;           // WPAD's "which Motion Plus mode is this channel in" function
    std::uint32_t work_pointer = 0;     // the word that points at the work, 0 there until the game sets it up
    std::uint32_t channel_bytes = 0;    // one channel's part of the work
    std::uint32_t ready_offset = 0;     // in it: the byte a finished write to the Remote sets
    std::uint32_t result_offset = 0;    // the rotation's place in the KPAD status
    std::uint32_t kpad_block = 0;       // KPAD's per-channel block
    std::uint32_t kpad_stride = 0;
    std::uint32_t wanted_offset = 0;    // in it: the mode the game asked for
    std::uint32_t enable = 0;           // the calls that write the asked mode: KPAD's switch on
    std::uint32_t disable = 0;          // and off
    std::uint32_t callback_offset = 0;  // in it: the game's "the mode changed" callback
    std::uint32_t set_callback = 0;     // the five instructions that set it: mulli, lis, addi, add, stw
    std::uint32_t set_callback_words[5] = {};
    // The library's zero-point progress, and the call that ends it early;
    // 0 for a game that has neither (Wii Play: Motion).
    std::uint32_t progress = 0;
    std::uint32_t progress_done = 0;    // its own instruction for "not measuring" (lfs f1,D(r2))
    std::uint32_t end_measuring = 0;
    std::uint32_t measuring_offset = 0;  // zero-point measurement flag in each channel's work

    bool found() const { return status != 0; }
};

// `missing` says which part was not found; it stays empty for a game whose
// library has no Motion Plus at all.
MotionPlusSites find_motion_plus(const std::vector<CodeRange>& text, std::uint32_t kpad_read,
                                 std::uint32_t kpad_status_bytes, std::uint32_t wpad_probe,
                                 std::uint32_t small_data_base, std::string& missing);

// Has the game write the asked mode to `asked` (a byte a channel) and its
// callback to `callbacks` (a word a channel), netplay's own memory, instead
// of the library's block: in netplay a channel's Remote can belong to
// another player than the game means, and Wii Sports Resort sets a new
// callback for each step, which that Remote could call before netplay
// looked. Also answers "done" about measuring the zero point, which only
// the Remote's own console does.
struct MotionPlusWord {
    std::uint32_t address = 0;
    std::uint32_t value = 0;
};
constexpr std::size_t kMotionPlusWords = 19;
void motion_plus_netplay_words(const MotionPlusSites& sites, std::uint32_t asked, std::uint32_t callbacks,
                               MotionPlusWord (&words)[kMotionPlusWords]);

// Whether a console has shown the Motion Plus video is one of its own
// settings (SYSCONF's MPLS.MOVIE), and Wii Sports Resort leaves for the
// video's own program where it hasn't, out of the shared game. Makes the
// game's reader of that setting answer yes. Returns how many it changed.
unsigned patch_motion_plus_video_seen(std::uint8_t* bytes, std::size_t size);

}  // namespace riftwii
