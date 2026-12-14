// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "mp3plugin.hpp"

#include <asndlib.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <unistd.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "log.hpp"
#include "mem1tail.h"
#include "plugins.hpp"
#include "riftwii/plugin_mp3.h"
#include "skin.hpp"

namespace riftwii::wii {
namespace {

constexpr const char* kMp3Plugin = "mp3";
// 16 KiB per buffer (~93 ms at 44.1 kHz stereo 16-bit), double-buffered in
// MEM2 so the DOL keeps no fixed MP3 buffers in MEM1.
constexpr std::size_t kStreamBytes = 16384;
// Extra time after the last block's length before the song counts as over,
// for the mixer's own buffering.
constexpr u32 kTailMarginMs = 20;

u8* g_stream = nullptr;
const rwp_plugin* g_plugin = nullptr;
lwp_t g_thread = LWP_THREAD_NULL;
std::atomic<bool> g_running{false};
std::atomic<bool> g_ended{false};
std::atomic<bool> g_paused{false};
std::atomic<int> g_volume{110};
bool g_initial_eof = false;
// Bytes per second of the song's PCM, and the size of the last block given
// to the voice: together they say how long the voice still plays at the end.
u32 g_bytes_per_second = 0;
u32 g_last_block_bytes = 0;
// The song now playing, and the one whose decoder note (a format change part
// way) is already in the log: a lone song repeats, its note is written once.
// Mp3PlayerNewSong clears the mark, since every song of a list is read into
// the same block.
const u8* g_song = nullptr;
const u8* g_noted_song = nullptr;

void StreamCallback(s32) {
    // Keeps voice 0 in SND_WAITING on an underrun instead of releasing it.
}

void CloseDecoder() {
    if (g_plugin == nullptr || g_plugin->launch == nullptr) return;
    rwp_mp3_request req{};
    req.size = sizeof(req);
    req.op = RWP_MP3_OP_CLOSE;
    g_plugin->launch(&req, sizeof(req));
    g_plugin = nullptr;
}

void* Mp3Thread(void*) {
    unsigned buffer = 1;
    bool stream_eof = g_initial_eof;
    u64 tail_deadline = 0;
    while (g_running.load(std::memory_order_acquire)) {
        if (stream_eof) {
            // A voice with a stream callback never finishes on its own: it
            // waits in SND_WAITING with its last block still its current
            // pointer, so the pointers never clear. Once nothing is queued
            // behind the last block, wait for as long as that block plays.
            // A pause starts the wait again (the song ends a little later).
            if (g_paused.load(std::memory_order_acquire) || ASND_TestVoiceBufferReady(0) != 1) {
                tail_deadline = 0;
                usleep(2000);
                continue;
            }
            if (tail_deadline == 0) {
                const u32 tail_ms = g_bytes_per_second == 0 ? 0 : g_last_block_bytes * 1000u / g_bytes_per_second;
                tail_deadline = gettime() + millisecs_to_ticks(tail_ms + kTailMarginMs);
            }
            if (gettime() < tail_deadline) {
                usleep(2000);
                continue;
            }
            ASND_StopVoice(0);
            g_ended.store(true, std::memory_order_release);
            break;
        }
        u8* const data = g_stream + buffer * kStreamBytes;
        if (g_paused.load(std::memory_order_acquire) || ASND_TestPointer(0, data) != 0) {
            usleep(2000);
            continue;
        }
        rwp_mp3_request req{};
        req.size = sizeof(req);
        req.op = RWP_MP3_OP_DECODE;
        req.out = data;
        req.out_capacity = static_cast<uint32_t>(kStreamBytes);
        const int32_t result = g_plugin->launch(&req, sizeof(req));
        if (result != RWP_MP3_OK) {
            stream_eof = true;
            continue;
        }
        if (req.error[0] != '\0' && g_noted_song != g_song) {
            g_noted_song = g_song;
            logf("Menu music: %s\n", req.error);
        }
        if (req.out_bytes > 0) {
            DCFlushRange(data, req.out_bytes);
            while (g_running.load(std::memory_order_acquire) && ASND_TestVoiceBufferReady(0) != 1) usleep(2000);
            if (!g_running.load(std::memory_order_acquire)) break;
            unsigned retries = 0;
            while (g_running.load(std::memory_order_acquire) &&
                   ASND_AddVoice(0, data, static_cast<s32>(req.out_bytes)) != SND_OK) {
                if (++retries == 250) {
                    stream_eof = true;
                    break;
                }
                usleep(2000);
            }
            g_last_block_bytes = req.out_bytes;
            buffer ^= 1;
        }
        if (req.eof != 0 || req.out_bytes == 0) stream_eof = true;
    }
    return nullptr;
}

}  // namespace

// The audio buffers back to MEM2 once nothing plays from them: after a stop,
// and after a start that failed (the fallback plays Wii Menu or Ogg music,
// so no stop would come for them).
namespace {
void ReleaseStream() {
    if (g_stream != nullptr && skin::Mem2Release(g_stream, kStreamBytes * 2)) {
        g_stream = nullptr;
        logf("MP3 music: gave back %u KiB of MEM2\n", static_cast<unsigned>((kStreamBytes * 2) >> 10));
    }
}
}  // namespace

bool Mp3PlayerStart(const u8* data, long bytes, int volume) {
    Mp3PlayerStop();
    if (data == nullptr || bytes <= 0) return false;
    if (g_stream == nullptr) {
        g_stream = skin::Mem2Alloc(kStreamBytes * 2, skin::Mem2Part::MenuMusic);
        if (g_stream == nullptr) {
            logf("Menu music: there is no MEM2 for the MP3 audio buffers\n");
            return false;
        }
    }
    std::string message;
    const rwp_plugin* const table = plugin::Use(kMp3Plugin, &message);
    if (table == nullptr || table->launch == nullptr) {
        logf("Menu music: MP3 music could not play because the mp3 add-on could not be used (%s)\n",
             message.empty() ? "no reason given" : message.c_str());
        ReleaseStream();
        return false;
    }
    rwp_mp3_request req{};
    req.size = sizeof(req);
    req.op = RWP_MP3_OP_OPEN;
    req.input = data;
    req.input_bytes = static_cast<uint32_t>(bytes);
    req.out = g_stream;
    req.out_capacity = static_cast<uint32_t>(kStreamBytes);
    const int32_t result = plugin::Launch(kMp3Plugin, &req, sizeof(req), message);
    g_plugin = table;
    if (result != RWP_MP3_OK || req.out_bytes == 0 || req.sample_rate == 0 || req.channels == 0 || req.channels > 2) {
        logf("Menu music: the mp3 add-on could not decode this file (%s)\n",
             req.error[0] ? req.error : "no audio frames found");
        CloseDecoder();
        ReleaseStream();
        return false;
    }
    // A note from the first block (a format change that early): the thread
    // starts at the song's end and never sees this request, so log it here.
    if (req.error[0] != '\0' && g_noted_song != data) {
        g_noted_song = data;
        logf("Menu music: %s\n", req.error);
    }
    DCFlushRange(g_stream, req.out_bytes);
    g_initial_eof = req.eof != 0;
    g_song = data;
    g_bytes_per_second = req.sample_rate * req.channels * 2;
    g_last_block_bytes = req.out_bytes;
    g_ended.store(false, std::memory_order_release);
    g_paused.store(false, std::memory_order_release);
    g_volume.store(volume, std::memory_order_release);
    g_running.store(true, std::memory_order_release);

    const s32 format = req.channels == 1 ? VOICE_MONO_16BIT : VOICE_STEREO_16BIT;
    ASND_Pause(0);
    // Shares riftwii_music_stack with WiiMenuMusicStart; only one music
    // source ever runs at a time on voice 0.
    if (ASND_SetVoice(0, format, static_cast<s32>(req.sample_rate), 0, g_stream, static_cast<s32>(req.out_bytes),
                      volume, volume, StreamCallback) != SND_OK ||
        LWP_CreateThread(&g_thread, Mp3Thread, nullptr, riftwii_music_stack, sizeof riftwii_music_stack, 60) < 0) {
        g_running.store(false, std::memory_order_release);
        ASND_StopVoice(0);
        CloseDecoder();
        logf("Menu music: the MP3 audio thread could not start\n");
        ReleaseStream();
        return false;
    }
    return true;
}

void Mp3PlayerNewSong() { g_noted_song = nullptr; }

void Mp3PlayerStop() {
    g_running.store(false, std::memory_order_release);
    if (g_thread != LWP_THREAD_NULL) {
        LWP_JoinThread(g_thread, nullptr);
        g_thread = LWP_THREAD_NULL;
        ASND_StopVoice(0);
    }
    CloseDecoder();
    g_ended.store(false, std::memory_order_release);
    g_paused.store(false, std::memory_order_release);
    ReleaseStream();
}

bool Mp3PlayerIsPlaying() {
    return g_running.load(std::memory_order_acquire) && !g_ended.load(std::memory_order_acquire);
}

void Mp3PlayerPause(bool pause) {
    g_paused.store(pause, std::memory_order_release);
    if (g_thread != LWP_THREAD_NULL) ASND_PauseVoice(0, pause ? 1 : 0);
}

void Mp3PlayerVolume(int volume) {
    g_volume.store(volume, std::memory_order_release);
    if (g_thread != LWP_THREAD_NULL) ASND_ChangeVolumeVoice(0, volume, volume);
}

}  // namespace riftwii::wii
