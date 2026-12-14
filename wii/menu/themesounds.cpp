// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "themesounds.hpp"

#include <asndlib.h>
#include <gccore.h>

#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#include "filelist.h"
#include "libwiigui/gui.h"
#include "loadersettings.hpp"
#include "log.hpp"
#include "menutheme.hpp"
#include "riftwii/bnrsound.hpp"
#include "skin.hpp"
#include "wiimenusounds.hpp"

namespace riftwii::wii {
namespace {

// A sound effect is short: the file at most 1 MB, the sound at most 5 s.
constexpr long kMaxFileBytes = 1024 * 1024;
constexpr unsigned kMaxSeconds = 5;

struct Slot {
    const char* file;  // in the theme's folder
    const u8* const* builtin;  // RiftWii's own (decoded at start, menusounds.cpp), which GuiSound is given
    const u8* data = nullptr;  // the theme's, stereo 16-bit in MEM2
    s32 bytes = 0;
    s32 rate = 0;
};

// The hover tick is still linked in as it is; the other three are decoded.
const u8* const g_hover_builtin = button_over_pcm;

Slot g_slots[] = {
    {"hover.wav", &g_hover_builtin},
    {"click.wav", &button_click_pcm},
    {"home_open.wav", &home_open_pcm},
    {"home_close.wav", &home_close_pcm},
};

void Substitute(const u8*& sound, s32& length, s32& rate) {
    for (const Slot& s : g_slots) {
        if (sound && sound == *s.builtin && s.data) {
            sound = s.data;
            length = s.bytes;
            rate = s.rate;
            return;
        }
    }
    SubstituteWiiMenuSound(sound, length, rate);
}

bool Load(Slot& slot, const std::string& path, std::string& why) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;  // not there: RiftWii's, nothing to say
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size <= 0 || size > kMaxFileBytes) {
        std::fclose(f);
        why = std::to_string(size) + " bytes, at most " + std::to_string(kMaxFileBytes);
        return false;
    }
    std::vector<std::uint8_t> file(static_cast<std::size_t>(size));
    const bool read = std::fread(file.data(), 1, file.size(), f) == file.size();
    std::fclose(f);
    if (!read) {
        why = "unreadable";
        return false;
    }
    BannerSound s;
    if (!decode_banner_sound(file.data(), file.size(), s, why, 48000 * kMaxSeconds)) return false;
    if (s.frames() > s.rate * kMaxSeconds) s.pcm.resize(std::size_t(s.rate) * kMaxSeconds * 2);
    // The DSP reads it from memory: 32-byte aligned, a whole number of
    // 32-byte blocks, flushed from the cache.
    const std::size_t bytes = (s.pcm.size() * 2 + 31) & ~std::size_t(31);
    u8* buf = skin::Mem2Alloc(bytes, skin::Mem2Part::ThemeSounds);
    if (!buf) {
        why = "no memory for " + std::to_string(bytes) + " bytes";
        return false;
    }
    std::memset(buf, 0, bytes);
    std::memcpy(buf, s.pcm.data(), s.pcm.size() * 2);
    DCFlushRange(buf, bytes);
    slot.data = buf;
    slot.bytes = static_cast<s32>(bytes);
    slot.rate = static_cast<s32>(s.rate);
    return true;
}

bool g_loaded = false;

void StopVoicesUsing(const u8* pcm) {
    if (!pcm) return;
    for (s32 voice = 0; voice < 16; ++voice) {
        if (ASND_TestPointer(voice, const_cast<u8*>(pcm)) != 0) ASND_StopVoice(voice);
    }
}

}  // namespace

void LoadThemeSounds() {
    GuiSound::substitute = Substitute;
    if (g_loaded || Settings().menu_sounds == "off") return;
    g_loaded = true;
    const std::string& dir = MenuThemeDir();
    if (dir.empty()) return;
    unsigned replaced = 0;
    for (Slot& slot : g_slots) {
        if (slot.data) {
            ++replaced;
            continue;
        }
        std::string why;
        if (Load(slot, dir + slot.file, why)) {
            ++replaced;
            logf("Theme: %s, %u ms at %u Hz\n", slot.file,
                 static_cast<unsigned>(slot.bytes / 4 * 1000ull / static_cast<unsigned>(slot.rate)),
                 static_cast<unsigned>(slot.rate));
        } else if (!why.empty()) {
            logf("Theme: %s skipped (%s); the menu's fallback sound plays\n", slot.file, why.c_str());
        }
    }
    if (replaced) GuiSound::substitute = Substitute;
}

void ReleaseThemeSounds() {
    std::size_t released = 0;
    for (std::size_t i = std::size(g_slots); i > 0; --i) {
        Slot& slot = g_slots[i - 1];
        if (!slot.data) continue;
        StopVoicesUsing(slot.data);
        const std::size_t bytes = static_cast<std::size_t>(slot.bytes);
        if (skin::Mem2Release(const_cast<u8*>(slot.data), bytes)) {
            released += bytes;
            slot.data = nullptr;
            slot.bytes = 0;
            slot.rate = 0;
        }
    }
    g_loaded = false;
    if (released > 0) {
        logf("Theme sounds: gave back %u KiB of MEM2\n", static_cast<unsigned>(released >> 10));
    }
}

bool ThemeClickSoundFound() { return g_slots[1].data != nullptr; }

}  // namespace riftwii::wii
