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
