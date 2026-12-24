// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/shotfile.hpp"

#include <cstdio>
#include <vector>

namespace riftwii {
namespace {

std::uint32_t Be32(const std::uint8_t* p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
}

std::uint8_t Clamp(int v) { return static_cast<std::uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v); }

}  // namespace

bool is_motion_file(const std::uint8_t* bytes, std::size_t size) {
    return size >= kMotionHeaderBytes && Be32(bytes) == kMotionMagic;
}

bool motion_file_text(const std::uint8_t* b, std::size_t size, std::string& text, std::string& game_id,
                      std::string& error) {
    text.clear();
    game_id.clear();
    if (!is_motion_file(b, size)) {
        error = "not a RiftWii motion file";
        return false;
    }
    if (Be32(b + 4) != kMotionVersion) {
        error = "motion file version " + std::to_string(Be32(b + 4));
        return false;
    }
    const std::uint32_t count = Be32(b + 8);
    const std::uint32_t ticks = Be32(b + 12);
    if (count > kMotionMaxSamples || size < kMotionHeaderBytes + std::size_t(count) * kMotionSampleBytes) {
        error = "a motion file cut short";
        return false;
    }
    // The game ID names the exported file: A-Z and 0-9 only, as a
    // screenshot's (CodeRabbit on GitHub, 17 Dec: "../" would leave the folder).
    for (unsigned i = 0; i < 6; ++i) {
        const char c = static_cast<char>(b[16 + i]);
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) break;
        game_id += c;
    }
    const std::uint32_t calibrated = Be32(b + 24);
    char line[96];
    text = "riftwii-motion 1\n";
    text += "# from RiftWii's recording build: the Wii Remotes' last " + std::to_string(count) +
            " accelerometer samples before the screenshot combo, oldest first\n";
    if (!game_id.empty()) text += "game " + game_id + "\n";
    text += "ticks " + std::to_string(ticks) + "\n";
    for (unsigned r = 0; r < kMotionRemotes; ++r) {
        if (!((calibrated >> r) & 1u)) continue;
        // 0x0016: zero x, y, z (high 8 bits), their low 2 bits, then 1 g's the same way.
        const std::uint8_t* c = b + 28 + r * 10;
        const unsigned zero[3] = {unsigned(c[0]) << 2 | ((c[3] >> 4) & 3u), unsigned(c[1]) << 2 | ((c[3] >> 2) & 3u),
                                  unsigned(c[2]) << 2 | (c[3] & 3u)};
        const unsigned one[3] = {unsigned(c[4]) << 2 | ((c[7] >> 4) & 3u), unsigned(c[5]) << 2 | ((c[7] >> 2) & 3u),
                                 unsigned(c[6]) << 2 | (c[7] & 3u)};
        std::snprintf(line, sizeof(line), "calibration %u %u %u %u %u %u %u\n", r, zero[0], zero[1], zero[2], one[0],
                      one[1], one[2]);
        text += line;
    }
    text += "# remote time x y z (time in ticks from the first sample; raw 10-bit counts)\n";
    std::uint32_t first_time = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint8_t* s = b + kMotionHeaderBytes + std::size_t(i) * kMotionSampleBytes;
        const std::uint32_t t = Be32(s);
        if (i == 0) first_time = t;
        const unsigned x = (unsigned(s[4]) << 8) | s[5], y = (unsigned(s[6]) << 8) | s[7], z = (unsigned(s[8]) << 8) | s[9];
        std::snprintf(line, sizeof(line), "%u %lu %u %u %u\n", static_cast<unsigned>(s[10]),
                      static_cast<unsigned long>(t - first_time), x, y, z);
        text += line;
    }
    return true;
}

bool parse_shot_header(const std::uint8_t* h, std::size_t file_size, ShotInfo& out, std::string& error) {
    out = ShotInfo{};
    if (file_size < kShotHeaderBytes || Be32(h) != kShotMagic) {
        error = "not a RiftWii screenshot";
        return false;
    }
    if (Be32(h + 4) != kShotVersion) {
        error = "screenshot version " + std::to_string(Be32(h + 4));
        return false;
    }
    out.width = Be32(h + 8);
    out.lines = Be32(h + 12);
    out.flags = Be32(h + 16);
    out.index = Be32(h + 28);
    if (out.width == 0 || out.width % 2 || out.width > kShotMaxWidth || out.lines == 0 || out.lines > kShotMaxLines) {
        error = "screenshot size " + std::to_string(out.width) + "x" + std::to_string(out.lines);
        return false;
    }
    if (file_size < kShotHeaderBytes + std::size_t(out.width) * 2 * out.lines) {
        error = "screenshot cut short";
        return false;
    }
    for (int i = 0; i < 6; ++i) {
        const char c = static_cast<char>(h[20 + i]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) out.game_id += c;
        else break;
    }
    return true;
}

// BT.601 studio range to full-range RGB, in 8.8 fixed point.
void yuyv_row_to_rgb(const std::uint8_t* p, std::uint32_t width, std::uint8_t* rgb) {
    for (std::uint32_t x = 0; x < width; x += 2, p += 4) {
        const int u = p[1] - 128, v = p[3] - 128;
        const int r = 409 * v + 128, g = -100 * u - 208 * v + 128, b = 516 * u + 128;
        for (int k = 0; k < 2 && x + k < width; ++k) {
            const int y = 298 * (p[k * 2] - 16);
            *rgb++ = Clamp((y + r) >> 8);
            *rgb++ = Clamp((y + g) >> 8);
            *rgb++ = Clamp((y + b) >> 8);
        }
    }
}

std::uint32_t shot_png_width(std::uint32_t width, bool wide) {
    if (!wide) return width;
    // Half of 4/3 of the width, rounded to the nearest whole number, doubled:
    // the nearest even width (PNG rows of whole YUYV pairs, like the picture).
    const std::uint32_t half = (width * 4 + 3) / 6;
    return half * 2;
}

void stretch_rgb_row(const std::uint8_t* rgb, std::uint32_t width, std::uint8_t* out, std::uint32_t out_width) {
    // Output pixel x covers the source from x * width / out_width; its
    // centre sits at (x + 0.5) * width / out_width - 0.5 in source pixels.
    // In 1/256ths of a source pixel, so the blend weights are whole numbers.
    for (std::uint32_t x = 0; x < out_width; ++x) {
        const std::int64_t centre = ((2 * std::int64_t(x) + 1) * width * 256) / (2 * std::int64_t(out_width)) - 128;
        const std::int64_t clamped = centre < 0 ? 0 : centre;
        std::uint32_t left = static_cast<std::uint32_t>(clamped >> 8);
        std::uint32_t weight = static_cast<std::uint32_t>(clamped & 255);  // how much of the right pixel
        if (left >= width - 1) {
            left = width - 1;
            weight = 0;
        }
        const std::uint32_t right = weight ? left + 1 : left;
        for (int channel = 0; channel < 3; ++channel) {
            const std::uint32_t a = rgb[left * 3 + channel], b = rgb[right * 3 + channel];
            *out++ = static_cast<std::uint8_t>((a * (256 - weight) + b * weight + 128) >> 8);
        }
    }
}

bool write_yuyv_png(const std::uint8_t* yuyv, std::uint32_t width, std::uint32_t lines, std::size_t stride,
                    bool double_lines, bool wide, PngWriter::Sink sink, void* user, void* work) {
    const std::uint32_t png_width = shot_png_width(width, wide);
    std::vector<std::uint8_t> row(std::size_t(width) * 3);
    std::vector<std::uint8_t> stretched(png_width == width ? 0 : std::size_t(png_width) * 3);
    PngWriter png(png_width, double_lines ? lines * 2 : lines, sink, user, work);
    for (std::uint32_t y = 0; y < lines; ++y) {
        yuyv_row_to_rgb(yuyv + y * stride, width, row.data());
        const std::uint8_t* out = row.data();
        if (!stretched.empty()) {
            stretch_rgb_row(row.data(), width, stretched.data(), png_width);
            out = stretched.data();
        }
        if (!png.add_row(out)) return false;
        if (double_lines && !png.add_row(out)) return false;
    }
    return png.finish();
}

std::string shot_file_name(const std::string& prefix, unsigned number) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "-%04u.png", number);
    return prefix + buf;
}

}  // namespace riftwii
