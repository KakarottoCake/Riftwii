// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "wiimenusounds.hpp"

#include <asndlib.h>
#include <gccore.h>
#include <malloc.h>
#include <ogc/lwp_watchdog.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "filelist.h"
#include "libwiigui/gui.h"
#include "loadersettings.hpp"
#include "mem1tail.h"
#include "log.hpp"
#include "memlimits.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/nandchannel.hpp"
#include "riftwii/sysfont.hpp"
#include "riftwii/wiisound.hpp"
#include "skin.hpp"
#include "themesounds.hpp"
#include "wiimenucontent.hpp"

namespace riftwii::wii {
namespace {

constexpr std::size_t kMaxContent = 16 * 1024 * 1024;
constexpr std::size_t kMaxArchive = 4 * 1024 * 1024;
constexpr std::size_t kMaxEffects = 1536 * 1024;
// The music's decoded bank, kept in the heap while the menu runs: WiiSoundPlayer
// refuses one past two MiB (src/disc/wiisequence.cpp).
constexpr std::size_t kMaxMusicSamples = 2 * 1024 * 1024;
constexpr std::size_t kStreamFrames = 2048;
constexpr std::size_t kStreamBytes = kStreamFrames * 4;

struct Effect {
    const char* name;
    u8* pcm = nullptr;
    s32 bytes = 0;
};
// Names, never sample indices: regions and modified menus can reorder files.
Effect g_effects[] = {
    {"WIPL_SE_BT_TARGETTING"}, {"WIPL_SE_DECIDE"}, {"WIPL_SE_CH_SELECT"},
    {"WIPL_SE_CANCEL"}, {"WIPL_SE_INFO_WINDOW"}, {"WIPL_SE_FL_PAGE_INC"},
    {"WIPL_SE_FL_PAGE_DEC"}, {"WIPL_SE_WII_START"}, {"HOMESE_HOME_BUTTON"}, {"HOMESE_RETURN_APP"},
};
static_assert(std::size(g_effects) == static_cast<std::size_t>(MenuSoundEvent::Count));

WiiSoundArchive g_archive;
u8* g_archive_data = nullptr;
std::size_t g_archive_bytes = 0;
bool g_archive_tried = false;
bool g_archive_ready = false;
bool g_effects_tried = false;
bool g_music_tried = false;
bool g_music_held_back = false;  // the last look for the music stopped for want of MEM2
bool g_music_held_back_told = false;
std::size_t g_resident_bytes = 0;
WiiSoundPlayer g_music_player;
bool g_music_ready = false;
u8* g_stream = nullptr;
lwp_t g_music_thread = LWP_THREAD_NULL;
std::atomic<bool> g_running{false};
std::atomic<bool> g_paused{false};
std::atomic<bool> g_failed{false};
std::atomic<int> g_volume{110};

bool ReadArchive(std::string& why) {
    WiiMenuContentReader reader("Wii Menu sounds");
    if (!reader.Open(why)) return false;
    const TmdContents& tmd = reader.Metadata();
    std::size_t examined = 0;
    for (const TmdContent& content : tmd.contents) {
        // Keep the metadata filter to avoid opening unrelated contents. A
        // theme's resource replacement is measured and capped by Read itself.
        if (content.index == tmd.boot_index || content.size < 32 || content.size > kMaxContent) continue;
        if (++examined > 16) {
            why = "the System Menu has too many resource contents";
            return false;
        }
        std::size_t size = 0;
        MenuContentBuffer bytes(nullptr, &std::free);
        const auto allocate = [&bytes](std::size_t length, std::string& error) {
            bytes = AllocateMenuContentBuffer(length, error);
            return bytes.get();
        };
        if (!reader.Read(content, allocate, size, why)) continue;
        std::vector<SoundResource> files;
        // list_sound_u8 bounds the header, nodes, names and file ranges
        // against this real size, even when a theme replaced the archive.
        if (!list_sound_u8({bytes.get(), size}, files, why)) continue;
        for (const SoundResource& file : files) {
            const std::size_t slash = file.name.find_last_of('/');
            const std::string name = file.name.substr(slash == std::string::npos ? 0 : slash + 1);
            if (name != "IplSound.brsar") continue;
            WiiSoundArchive checked;
            if (file.bytes.size > kMaxArchive) {
                why = file.name + " exceeds the archive budget of " + std::to_string(kMaxArchive) + " bytes";
                return false;
            }
            if (!checked.load(file.bytes, why)) return false;
            u8* kept = skin::Mem2Alloc(file.bytes.size, skin::Mem2Part::WiiMenuSounds);
            if (!kept) {
                why = "there is no MEM2 for the System Menu sound archive";
                return false;
            }
            std::memcpy(kept, file.bytes.data, file.bytes.size);
            if (!g_archive.load({kept, file.bytes.size}, why)) {
                skin::Mem2Release(kept, file.bytes.size);
                return false;
            }
            g_archive_data = kept;
            g_archive_bytes = file.bytes.size;
            g_resident_bytes += (file.bytes.size + 31) & ~std::size_t(31);
            logf("Wii Menu sounds: read content index %u/%s (%u bytes) into memory only\n",
                 static_cast<unsigned>(content.index), file.name.c_str(),
                 static_cast<unsigned>(file.bytes.size));
            return true;
        }
    }
    why = "the System Menu has no readable IplSound.brsar";
    return false;
}

// At start the sounds and music load before the covers, with MEM2 to spare.
// Turned on later in Settings, the covers may already have taken MEM2 down
// to the share kept for the heap, and what these take from Mem2Alloc never
// comes back. A problem report (2612-602): Wii Menu sounds turned on with
// 138 games on Home left 57 KiB of MEM2, and the next game scan could not
// grow the heap and ran out of memory. So they load only when the most they
// can take (`bytes`) still leaves that share; otherwise at the next start.
bool RoomToLoad(std::size_t bytes) {
    // An archive already found unreadable takes nothing more: the sounds and
    // music then fall back to RiftWii's own whatever MEM2 is left.
    if (g_archive_tried && !g_archive_ready) return true;
    if (!g_archive_tried) bytes += kMaxArchive;
    return skin::Mem2Free() >= bytes + skin::kMem2KeptForHeap;
}

void LogHeldBack(const char* what) {
    logf("%s: held back until the next start: %u KiB of MEM2 are left and the menu keeps %u KiB of it for its heap\n",
         what, static_cast<unsigned>(skin::Mem2Free() >> 10), static_cast<unsigned>(skin::kMem2KeptForHeap >> 10));
}

bool ArchiveReady() {
    if (!g_archive_tried) {
        g_archive_tried = true;
        std::string why;
        g_archive_ready = ReadArchive(why);
        if (!g_archive_ready)
            logf("Wii Menu sounds: %s; RiftWii's own sounds and music are used\n", why.c_str());
    }
    return g_archive_ready;
}

bool DecodeEffect(Effect& effect, std::size_t& total, std::string& why) {
    WiiSoundPlayer player;
    if (!player.prepare(g_archive, effect.name, false, why)) return false;
    std::vector<std::int16_t> pcm;
    std::array<std::int16_t, 2048> block{};
    while (!player.finished() && pcm.size() < WiiSoundPlayer::kRate * 5 * 2) {
        if (!player.render(block.data(), block.size() / 2)) {
            why = player.error();
            return false;
        }
        if (!try_append(pcm, block.begin(), block.end())) {
            why = "no memory to render the sound";
            return false;
        }
    }
    if (!player.finished()) {
        why = "the sound exceeds five seconds";
        return false;
    }
    // Drop the renderer's last silent block tail, keeping stereo frames whole.
    while (pcm.size() >= 2 && pcm[pcm.size() - 1] == 0 && pcm[pcm.size() - 2] == 0) pcm.resize(pcm.size() - 2);
    const std::size_t bytes = (pcm.size() * 2 + 31) & ~std::size_t(31);
    if (bytes == 0 || bytes > kMaxEffects - total) {
        why = "the sound exceeds the decoded effect budget";
        return false;
    }
    u8* data = skin::Mem2Alloc(bytes, skin::Mem2Part::WiiMenuSounds);
    if (!data) {
        why = "there is no MEM2 for the decoded sound";
        return false;
    }
    std::memset(data, 0, bytes);
    std::memcpy(data, pcm.data(), pcm.size() * 2);
    DCFlushRange(data, bytes);
    effect.pcm = data;
    effect.bytes = static_cast<s32>(bytes);
    total += bytes;
    logf("Wii Menu sounds: loaded %s (%u bytes, %u Hz)\n", effect.name,
         static_cast<unsigned>(bytes), WiiSoundPlayer::kRate);
    return true;
}

void StreamCallback(s32) {
    // Keeps the voice in SND_WAITING on an underrun. Rendering and logging
    // belong to the producer thread, never the mixer callback.
}

void* MusicThread(void*) {
    unsigned buffer = 1;
#ifdef RIFTWII_TEST_BUILD
    u64 render_ticks = 0;
    u64 longest_render = 0;
    unsigned rendered_blocks = 0;
#endif
    while (g_running.load(std::memory_order_acquire)) {
        u8* data = g_stream + buffer * kStreamBytes;
        if (g_paused.load() || ASND_TestPointer(0, data) != 0) {
            usleep(2000);
            continue;
        }
#ifdef RIFTWII_TEST_BUILD
        const u64 render_start = gettime();
#endif
        if (!g_music_player.render(reinterpret_cast<std::int16_t*>(data), kStreamFrames)) {
            logf("Wii Menu music: playback stopped because %s; RiftWii's own music is used\n", g_music_player.error().c_str());
            g_failed.store(true, std::memory_order_release);
            g_running.store(false, std::memory_order_release);
            break;
        }
#ifdef RIFTWII_TEST_BUILD
        const u64 elapsed = gettime() - render_start;
        render_ticks += elapsed;
        longest_render = std::max(longest_render, elapsed);
        if (++rendered_blocks == 500) {
            logf("Wii Menu music: rendering 64 ms of audio took %u us on average and %u us at most over 500 buffers\n",
                 static_cast<unsigned>(ticks_to_microsecs(render_ticks) / rendered_blocks),
                 static_cast<unsigned>(ticks_to_microsecs(longest_render)));
            render_ticks = 0;
            longest_render = 0;
            rendered_blocks = 0;
        }
#endif
        DCFlushRange(data, kStreamBytes);
        while (g_running.load() && ASND_TestVoiceBufferReady(0) != 1) usleep(2000);
        if (!g_running.load()) break;
        // ASND can report ready while SetVoice's initial update is still
        // pending. AddVoice then returns INVALID until the next mixer tick.
        // Retain this rendered block and retry; never advance the sequence
        // again for a buffer that has not been accepted.
        unsigned retries = 0;
        while (g_running.load() && ASND_AddVoice(0, data, kStreamBytes) != SND_OK) {
            if (++retries == 250) {
                logf("Wii Menu music: the mixer refused the next buffer for half a second; RiftWii's own music is used\n");
                g_failed.store(true, std::memory_order_release);
                g_running.store(false, std::memory_order_release);
                break;
            }
            usleep(2000);
        }
        buffer ^= 1;
    }
    return nullptr;
}

void StopVoicesUsing(const u8* pcm) {
    if (!pcm) return;
    for (s32 voice = 0; voice < 16; ++voice) {
        if (ASND_TestPointer(voice, const_cast<u8*>(pcm)) != 0) ASND_StopVoice(voice);
    }
}

void MaybeReleaseArchive(std::size_t& released) {
    if (Settings().wii_menu_sounds || g_music_ready || !g_archive_data) return;
    if (!skin::Mem2Release(g_archive_data, g_archive_bytes)) return;
    const std::size_t aligned = (g_archive_bytes + 31) & ~std::size_t(31);
    g_resident_bytes -= std::min(g_resident_bytes, aligned);
    released += g_archive_bytes;
    g_archive = {};
    g_archive_data = nullptr;
    g_archive_bytes = 0;
    g_archive_ready = false;
    g_archive_tried = false;
}

}  // namespace

bool LoadWiiMenuSounds() {
    if (!Settings().wii_menu_sounds || g_effects_tried) return true;
    if (!RoomToLoad(kMaxEffects)) {
        LogHeldBack("Wii Menu sounds");
        return false;
    }
    g_effects_tried = true;
    if (!ArchiveReady()) return true;
    std::size_t kept_total = 0;
    for (const Effect& effect : g_effects) {
        if (effect.pcm) kept_total += static_cast<std::size_t>(effect.bytes);
    }
    std::size_t total = kept_total;
    for (Effect& effect : g_effects) {
        if (effect.pcm) continue;
        std::string why;
        if (!DecodeEffect(effect, total, why))
            logf("Wii Menu sounds: %s was not loaded because %s; RiftWii's own sound is used\n", effect.name, why.c_str());
    }
    g_resident_bytes += total - kept_total;
    logf("Wii Menu sounds: memory budget has %u resident archive, effect and stream bytes (archive at most 4 MiB, effects 1536 KiB)\n",
         static_cast<unsigned>(g_resident_bytes));
    mem::LogUsage("Wii Menu sounds loaded");
    return true;
}

void ReleaseWiiMenuSounds() {
    std::size_t released = 0;
    // Release newest first so blocks also come back when nothing followed them.
    for (std::size_t i = std::size(g_effects); i > 0; --i) {
        Effect& effect = g_effects[i - 1];
        if (!effect.pcm) continue;
        StopVoicesUsing(effect.pcm);
        const std::size_t bytes = static_cast<std::size_t>(effect.bytes);
        if (skin::Mem2Release(effect.pcm, bytes)) {
            g_resident_bytes -= std::min(g_resident_bytes, bytes);
            released += bytes;
            effect.pcm = nullptr;
            effect.bytes = 0;
        }
    }
    g_effects_tried = false;
    MaybeReleaseArchive(released);
    if (released > 0) {
        logf("Wii Menu sounds: gave back %u KiB of MEM2\n", static_cast<unsigned>(released >> 10));
    }
}

void SubstituteWiiMenuSound(const u8*& sound, s32& length, s32& rate) {
    if (!Settings().wii_menu_sounds) return;
    MenuSoundEvent event;
    if (sound == button_over_pcm) event = MenuSoundEvent::Hover;
    else if (sound && sound == button_click_pcm) event = MenuSoundEvent::Click;
    else if (sound && sound == home_open_pcm) event = MenuSoundEvent::HomeOpen;
    else if (sound && sound == home_close_pcm) event = MenuSoundEvent::HomeClose;
    else return;
    const Effect& effect = g_effects[static_cast<unsigned>(event)];
    if (!effect.pcm) return;
    sound = effect.pcm;
    length = effect.bytes;
    rate = WiiSoundPlayer::kRate;
}

void PlayMenuSound(MenuSoundEvent event) {
    if (event >= MenuSoundEvent::Count) return;
    // A pointer prompt can also set its owner's back button to CLICKED on
    // the next menu poll. Those are one action, even across a frame boundary.
    static u64 last_back = 0;
    if (event == MenuSoundEvent::Back) {
        const u64 now = gettime();
        if (last_back && ticks_to_millisecs(now - last_back) < 50) return;
        last_back = now;
    }
    // The theme's click takes priority over extra contextual events too.
    if (Settings().wii_menu_sounds && !ThemeClickSoundFound()) {
        const Effect& effect = g_effects[static_cast<unsigned>(event)];
        // An unavailable contextual cue falls back to RiftWii's PCM itself.
        // Passing its identity through GuiSound would substitute the NAND
        // generic click again, contradicting the per-effect failure log.
        const u8* pcm = effect.pcm ? effect.pcm : button_click_pcm;
        const s32 bytes = effect.pcm ? effect.bytes : button_click_pcm_size;
        const s32 rate = effect.pcm ? WiiSoundPlayer::kRate : 48000;
        if (pcm && bytes > 0 && GuiSound::otherPercent > 0) {
            const s32 voice = ASND_GetFirstUnusedVoice();
            const int volume = 255 * GuiSound::otherPercent / 100;
            if (voice >= 0) {
                ASND_SetVoice(voice, VOICE_STEREO_16BIT, rate, 0,
                              const_cast<u8*>(pcm), bytes, volume, volume, nullptr);
            }
        }
        return;
    }
    GuiSound fallback(button_click_pcm, button_click_pcm_size, SOUND::PCM);
    fallback.Play();
}

unsigned PlayWiiMenuOpeningSound() {
    if (!Settings().wii_menu_sounds || GuiSound::otherPercent <= 0) return 0;
    const Effect& effect = g_effects[static_cast<unsigned>(MenuSoundEvent::Start)];
    if (!effect.pcm || effect.bytes <= 0) return 0;
    const s32 voice = ASND_GetFirstUnusedVoice();
    if (voice < 0) return 0;
    const int volume = 255 * GuiSound::otherPercent / 100;
    if (ASND_SetVoice(voice, VOICE_STEREO_16BIT, WiiSoundPlayer::kRate, 0, effect.pcm, effect.bytes, volume, volume,
                      nullptr) != SND_OK)
        return 0;
    // Stereo 16-bit: four bytes a frame.
    const unsigned frames = static_cast<unsigned>(effect.bytes) / 4;
    return static_cast<unsigned>(static_cast<u64>(frames) * 1000 / WiiSoundPlayer::kRate);
}

std::size_t WiiMenuSoundBytes() { return g_resident_bytes + g_music_player.sample_bytes(); }

bool WiiMenuMusicFound() {
    if (g_music_tried) return g_music_ready;
    // RiftWii's own music plays meanwhile. The menu asks again at each
    // start of its music, so this is told once.
    g_music_held_back = !RoomToLoad(kStreamBytes * 2 + kMaxMusicSamples);
    if (g_music_held_back) {
        if (!g_music_held_back_told) LogHeldBack("Wii Menu music");
        g_music_held_back_told = true;
        return false;
    }
    g_music_tried = true;
    if (!ArchiveReady()) return false;
    std::string why;
    if (!g_music_player.prepare(g_archive, "WIPL_BGM_MENU", true, why)) {
        logf("Wii Menu music: %s; RiftWii's own music is used\n", why.c_str());
        g_music_player = {};
        return false;
    }
    if (!g_stream) {
        g_stream = skin::Mem2Alloc(kStreamBytes * 2, skin::Mem2Part::WiiMenuSounds);
        if (!g_stream) {
            logf("Wii Menu music: there is no MEM2 for the stream buffers; RiftWii's own music is used\n");
            g_music_player = {};
            return false;
        }
        g_resident_bytes += kStreamBytes * 2;
    }
    g_music_ready = true;
    logf("Wii Menu music: loaded WIPL_BGM_MENU (%u decoded sample bytes, %u stream bytes, %u Hz)\n",
         static_cast<unsigned>(g_music_player.sample_bytes()), static_cast<unsigned>(kStreamBytes * 2), WiiSoundPlayer::kRate);
    logf("Wii Menu music: memory budget has %u resident archive, sample, effect and stream bytes; the producer stack is %u bytes\n",
         static_cast<unsigned>(WiiMenuSoundBytes()), static_cast<unsigned>(sizeof riftwii_music_stack));
    mem::LogUsage("Wii Menu music loaded");
    return true;
}

bool WiiMenuMusicHeldBack() { return g_music_held_back; }

void WiiMenuMusicForgetHeldBack() { g_music_held_back = false; }

bool WiiMenuMusicStart() {
    if (!WiiMenuMusicFound()) return false;
    WiiMenuMusicStop();
    if (!g_music_player.render(reinterpret_cast<std::int16_t*>(g_stream), kStreamFrames)) {
        logf("Wii Menu music: %s; RiftWii's own music is used\n", g_music_player.error().c_str());
        g_music_ready = false;
        return false;
    }
    DCFlushRange(g_stream, kStreamBytes);
    g_failed.store(false);
    g_running.store(true, std::memory_order_release);
    g_paused.store(false);
    const int volume = g_volume.load();
    if (ASND_SetVoice(0, VOICE_STEREO_16BIT, WiiSoundPlayer::kRate, 0, g_stream, kStreamBytes,
                      volume, volume, StreamCallback) != SND_OK ||
        LWP_CreateThread(&g_music_thread, MusicThread, nullptr, riftwii_music_stack, sizeof riftwii_music_stack, 60) < 0) {
        g_running.store(false);
        ASND_StopVoice(0);
        logf("Wii Menu music: the audio thread could not start; RiftWii's own music is used\n");
        return false;
    }
    return true;
}

bool WiiMenuMusicFailed() {
    if (!g_failed.exchange(false, std::memory_order_acq_rel)) return false;
    g_music_ready = false;
    return true;
}

void WiiMenuMusicStop() {
    g_running.store(false, std::memory_order_release);
    if (g_music_thread != LWP_THREAD_NULL) {
        LWP_JoinThread(g_music_thread, nullptr);
        g_music_thread = LWP_THREAD_NULL;
        ASND_StopVoice(0);
    }
}

void ReleaseWiiMenuMusic() {
    WiiMenuMusicStop();
    g_music_player = {};
    g_music_ready = false;
    g_music_tried = false;
    std::size_t released = 0;
    if (g_stream && skin::Mem2Release(g_stream, kStreamBytes * 2)) {
        g_resident_bytes -= std::min(g_resident_bytes, kStreamBytes * 2);
        released += kStreamBytes * 2;
        g_stream = nullptr;
    }
    MaybeReleaseArchive(released);
    if (released > 0) {
        logf("Wii Menu music: gave back %u KiB of MEM2\n", static_cast<unsigned>(released >> 10));
    }
}

void WiiMenuMusicPause(bool pause) {
    g_paused.store(pause);
    if (g_music_thread != LWP_THREAD_NULL) ASND_PauseVoice(0, pause ? 1 : 0);
}

void WiiMenuMusicVolume(int volume) {
    g_volume.store(volume);
    if (g_music_thread != LWP_THREAD_NULL) ASND_ChangeVolumeVoice(0, volume, volume);
}

}  // namespace riftwii::wii
