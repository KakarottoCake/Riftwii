// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "riftwii/pngencode.hpp"

// Screenshots. The Wii's video interface shows an external framebuffer
// (XFB) of YUYV pixels: two pixels share four bytes, Y0 U Y1 V, with
// BT.601 studio-range values. The menu saves its own XFB as a PNG; a game's
// is copied by the in-game screenshot blob (runtime/shot) into a raw file
// on the NAND, which the menu turns into a PNG at its next start.
namespace riftwii {

// The raw file: a 64-byte big-endian header, then `lines` rows of
// `width` * 2 bytes.
constexpr std::uint32_t kShotMagic = 0x52575348u;  // "RWSH"
constexpr std::uint32_t kShotVersion = 1;
constexpr std::size_t kShotHeaderBytes = 64;
constexpr std::uint32_t kShotFlagDoubleLines = 1;  // a field-rendered picture: each line was shown twice
// The console was set to 16:9, so the TV showed the picture a third wider
// than it is stored (a Wii U stretches the vWii's picture across the screen):
// the PNG is widened to match (shot_png_width).
constexpr std::uint32_t kShotFlagWide = 2;
constexpr std::uint32_t kShotMaxWidth = 720;
constexpr std::uint32_t kShotMaxLines = 576;

struct ShotInfo {
    std::uint32_t width = 0;
    std::uint32_t lines = 0;
    std::uint32_t flags = 0;
    std::string game_id;      // up to 6 characters, printable
    std::uint32_t index = 0;  // the capture's number in its game session
};

// Checks the header of a raw file of `file_size` bytes.
bool parse_shot_header(const std::uint8_t* header, std::size_t file_size, ShotInfo& out, std::string& error);

// One row of `width` pixels (even) from YUYV to RGB.
void yuyv_row_to_rgb(const std::uint8_t* yuyv, std::uint32_t width, std::uint8_t* rgb);

// The PNG's width for a picture `width` pixels wide: the same, or when
// `wide` 4/3 of it, rounded to an even number (640 gives 854).
std::uint32_t shot_png_width(std::uint32_t width, bool wide);

// One RGB row of `width` pixels stretched to `out_width` (wider), each
// output pixel blended from the two source pixels nearest its centre.
void stretch_rgb_row(const std::uint8_t* rgb, std::uint32_t width, std::uint8_t* out, std::uint32_t out_width);

// A YUYV picture (`lines` rows, `stride` bytes apart) as a PNG through
// `sink`, each row twice when `double_lines`, widened by shot_png_width
// when `wide`.
bool write_yuyv_png(const std::uint8_t* yuyv, std::uint32_t width, std::uint32_t lines, std::size_t stride,
                    bool double_lines, bool wide, PngWriter::Sink sink, void* user, void* work = nullptr);

// "RMCE01-0007.png" for prefix "RMCE01" (a game ID, or "riftwii" for the
// menu) and number 7. Finding a free number is the caller's.
std::string shot_file_name(const std::string& prefix, unsigned number);

// The recording build's motion file (runtime/rtshot.h's RTSHOT_MOTION_*,
// for recording gestures; never in a release): the Wii Remotes'
// accelerometer samples before the screenshot combo, with each one's
// calibration. Saved by the menu as text for tools/gesture_trim.py:
//
//     riftwii-motion 1
//     game RSPE01
//     ticks 60750000                      # the time base, a second
//     calibration 0 512 512 512 616 616 616   # Wii Remote 0: zero x y z, 1 g x y z (10-bit)
//     # remote time x y z (time in ticks from the first sample; raw 10-bit counts)
//     0 0 512 612 512
constexpr std::uint32_t kMotionMagic = 0x52574D4Fu;  // "RWMO"
constexpr std::uint32_t kMotionVersion = 1;
constexpr std::size_t kMotionHeaderBytes = 96;
constexpr std::size_t kMotionSampleBytes = 12;
constexpr std::uint32_t kMotionMaxSamples = 1024;
constexpr unsigned kMotionRemotes = 4;

// Whether `bytes` starts like a motion file.
bool is_motion_file(const std::uint8_t* bytes, std::size_t size);
// The motion file as that text; false with `error` for one it can't use.
bool motion_file_text(const std::uint8_t* bytes, std::size_t size, std::string& text, std::string& game_id,
                      std::string& error);

}  // namespace riftwii
