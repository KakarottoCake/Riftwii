// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The Ogg player (vendor-libgui/source/oggplayer.c) against a pretend mixer
// and decoder: a song that plays once is heard to its last sample and then
// ends, whatever its length and however it is paused, and a looping song goes
// round. The player's thread runs here as a plain function: its waits move a
// pretend clock on, and the mixer takes its steps on that clock.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

#include <asndlib.h>
#include <ogc/lwp_watchdog.h>
#include <tremor/ivorbisfile.h>

#include "oggplayer.h"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << " (" << g_case << ")" << std::endl; g_failures++; } } while (0)

namespace {

std::string g_case;

// The clock, in microseconds. gettime() gives these as ticks.
std::uint64_t g_now = 0;
std::uint64_t g_next_step = 0;
constexpr std::uint64_t kStepUs = 21333;  // the mixer's step: 1024 samples at 48 kHz
constexpr std::uint64_t kGiveUpUs = 60 * 1000 * 1000;

struct Event {
    std::uint64_t at;
    std::function<void()> run;
};
std::vector<Event> g_events;

// asndlib's voice 0, as its mixer handles it: it plays one block, has room
// for a second, and asks the callback for more on every step while that room
// is free. With a callback it never becomes unused by itself.
struct Block {
    const void* start = nullptr;
    const std::int16_t* samples = nullptr;
    std::size_t count = 0;
};
struct Voice {
    bool used = false;
    bool starting = false;  // set up, but no step taken since: AddVoice is refused
    int channels = 0;
    long rate = 0;
    ASNDVoiceCallback callback = nullptr;
    Block playing, queued;
    std::uint64_t fraction = 0;
} g_voice;
std::vector<std::int16_t> g_heard;
std::uint64_t g_last_sound_at = 0;  // when the last sample of the song was mixed

// The song: samples 1, 2, 3... so a lost, repeated or moved one shows, and
// none of them is silence.
std::vector<std::int16_t> g_song;
std::size_t g_read_at = 0;
vorbis_info g_info;
long g_read_error = 0;  // given instead of the end of the file, when not 0

void* g_source = nullptr;  // the open file and how the player closes it
int (*g_close)(void*) = nullptr;

void* (*g_thread)(void*) = nullptr;
void* g_thread_argument = nullptr;
bool g_signalled = false;

// What had been heard when the player first said that the song has ended.
bool g_end_seen = false;
std::size_t g_heard_at_end = 0;
bool g_voice_free_at_end = false;

// The menu may look at any moment, so this looks whenever the clock moves.
void LookForEnd() {
    if (g_end_seen || StatusOgg() != OGG_STATUS_EOF) return;
    g_end_seen = true;
    g_heard_at_end = g_heard.size();
    g_voice_free_at_end = ASND_StatusVoice(0) == SND_UNUSED;
}

void MixerStep() {
    if (g_voice.used && g_voice.queued.count == 0 && g_voice.callback) g_voice.callback(0);
    g_voice.starting = false;
    if (!g_voice.used) return;
    g_voice.fraction += 1024ull * static_cast<std::uint64_t>(g_voice.rate);
    std::size_t wanted = static_cast<std::size_t>(g_voice.fraction / 48000) * g_voice.channels;
    g_voice.fraction %= 48000;
    while (wanted > 0) {
        if (g_voice.playing.count == 0) {
            g_voice.playing = g_voice.queued;
            g_voice.queued = Block{};
            if (g_voice.playing.count == 0) break;
        }
        const std::size_t taken = std::min(wanted, g_voice.playing.count);
        for (std::size_t i = 0; i < taken; ++i) {
            g_heard.push_back(g_voice.playing.samples[i]);
            if (g_heard.back() != 0) g_last_sound_at = g_now;
        }
        g_voice.playing.samples += taken;
        g_voice.playing.count -= taken;
        wanted -= taken;
    }
    if (!g_voice.callback && g_voice.playing.count == 0 && g_voice.queued.count == 0) g_voice.used = false;
}

void Advance(std::uint64_t microseconds) {
    LookForEnd();
    const std::uint64_t until = g_now + microseconds;
    while (true) {
        std::uint64_t next = g_next_step;
        std::size_t event = g_events.size();
        for (std::size_t i = 0; i < g_events.size(); ++i) {
            if (g_events[i].at <= next) {
                next = g_events[i].at;
                event = i;
            }
        }
        if (next > until) break;
        g_now = std::max(g_now, next);
        if (event < g_events.size()) {
            const std::function<void()> run = g_events[event].run;
            g_events.erase(g_events.begin() + static_cast<std::ptrdiff_t>(event));
            run();
        } else {
            g_next_step += kStepUs;
            MixerStep();
        }
    }
    g_now = until;
    if (g_now > kGiveUpUs) {
        std::cerr << "FAILED: the player never stopped (" << g_case << ")" << std::endl;
        std::exit(1);
    }
}

void NewSong(std::size_t samples, int channels, long rate, std::uint64_t first_step = 7000) {
    StopOgg();
    g_now = 0;
    g_next_step = first_step;
    g_events.clear();
    g_voice = Voice{};
    g_heard.clear();
    g_last_sound_at = 0;
    g_end_seen = false;
    g_heard_at_end = 0;
    g_voice_free_at_end = false;
    g_read_error = 0;
    g_info.channels = channels;
    g_info.rate = rate;
    g_song.resize(samples);
    for (std::size_t i = 0; i < samples; ++i) g_song[i] = static_cast<std::int16_t>(i % 30000 + 1);
    g_case = std::to_string(samples) + " samples, " + std::to_string(channels) + " channel(s), " +
             std::to_string(rate) + " Hz, first step at " + std::to_string(first_step);
}

// Plays the song until the player's thread is through.
void Run(int mode) {
    static char file[] = "OggS";
    EXPECT_TRUE(PlayOgg(file, sizeof file, 0, mode) == 0);
    g_thread(g_thread_argument);
    // What was planned for later still happens, such as the end of a pause
    // that the song must not have ended in.
    while (!g_events.empty()) Advance(1000);
    LookForEnd();
    // The end is never reported before the whole song has been heard.
    if (g_end_seen) {
        EXPECT_TRUE(g_heard_at_end >= g_song.size());
        EXPECT_TRUE(g_voice_free_at_end);
    }
}

bool HeardWholeSongOnce() {
    if (g_heard.size() < g_song.size()) return false;
    if (!std::equal(g_song.begin(), g_song.end(), g_heard.begin())) return false;
    // Only the silence that fills up the last piece may follow.
    return std::all_of(g_heard.begin() + static_cast<std::ptrdiff_t>(g_song.size()), g_heard.end(),
                       [](std::int16_t sample) { return sample == 0; });
}

std::uint64_t SamplesUs(std::size_t samples) {
    return samples * 1000000ull / static_cast<std::uint64_t>(g_info.rate * g_info.channels);
}

void TestSongEnds() {
    // Whole pieces are 4096 samples: lengths on both sides of one and of
    // several, a song shorter than one, and a single frame.
    const std::size_t lengths[] = {2,    100,  2048,  4094,  4096,  4098,  6000,
                                   8190, 8192, 8194,  12288, 50000, 264600};
    for (const long rate : {22050L, 44100L, 48000L}) {
        for (const int channels : {1, 2}) {
            for (const std::size_t length : lengths) {
                for (std::uint64_t first_step = 1; first_step < kStepUs; first_step += 5000) {
                    NewSong(length, channels, rate, first_step);
                    Run(OGG_ONE_TIME);
                    EXPECT_TRUE(StatusOgg() == OGG_STATUS_EOF);
                    EXPECT_TRUE(HeardWholeSongOnce());
                    EXPECT_TRUE(ASND_StatusVoice(0) == SND_UNUSED);
                    // Soon after the last sound: the silence behind it (less
                    // than one piece), the margin and a few mixer steps.
                    EXPECT_TRUE(g_now >= g_last_sound_at);
                    EXPECT_TRUE(g_now - g_last_sound_at < SamplesUs(4096) + 150000);
                }
            }
        }
    }
}

void TestNothingToPlay() {
    // A file with no sound in it ends at once, and nothing is played.
    NewSong(0, 2, 44100);
    Run(OGG_ONE_TIME);
    EXPECT_TRUE(StatusOgg() == OGG_STATUS_EOF);
    EXPECT_TRUE(g_heard.empty());

    // A song that is damaged part way ends after what could be read.
    NewSong(10000, 2, 44100);
    g_read_error = -137;
    Run(OGG_ONE_TIME);
    EXPECT_TRUE(StatusOgg() == OGG_STATUS_EOF);
    EXPECT_TRUE(HeardWholeSongOnce());
}

void TestPauseNearTheEnd() {
    // Paused at every moment from half a second before the end to after it,
    // for a short and a long while.
    const std::size_t samples = 100000;
    for (const int channels : {1, 2}) {
        for (const std::uint64_t pause_us : {3000ull, 60000ull, 700000ull}) {
            NewSong(samples, channels, 44100);
            const std::uint64_t end = SamplesUs(samples);
            for (std::uint64_t at = end - 500000; at < end + 250000; at += 3100) {
                NewSong(samples, channels, 44100);
                g_case += ", paused at " + std::to_string(at) + " for " + std::to_string(pause_us);
                bool ended_before_pause = false;
                g_events.push_back({at, [&] {
                    ended_before_pause = StatusOgg() == OGG_STATUS_EOF;
                    PauseOgg(1);
                }});
                g_events.push_back({at + pause_us, [&] {
                    // A paused song has not ended.
                    if (!ended_before_pause) EXPECT_TRUE(StatusOgg() == OGG_STATUS_PAUSED);
                    PauseOgg(0);
                }});
                Run(OGG_ONE_TIME);
                EXPECT_TRUE(StatusOgg() == OGG_STATUS_EOF);
                EXPECT_TRUE(HeardWholeSongOnce());
            }
        }
    }
}

void TestPauseAtTheStart() {
    // Paused in the song's first moments, before the voice may have started:
    // a song shorter than one piece is near its end from the start.
    for (const std::size_t samples : {500u, 3000u, 20000u}) {
        for (std::uint64_t at = 1; at < 60000; at += 50) {
            NewSong(samples, 2, 44100);
            g_case += ", paused at " + std::to_string(at) + " from the start";
            g_events.push_back({at, [] { PauseOgg(1); }});
            g_events.push_back({at + 300000, [] { PauseOgg(0); }});
            Run(OGG_ONE_TIME);
            EXPECT_TRUE(StatusOgg() == OGG_STATUS_EOF);
            EXPECT_TRUE(HeardWholeSongOnce());
        }
    }
}

void TestStopNearTheEnd() {
    // The menu can stop the music at any moment, also while the last piece
    // plays; that is not the song's end.
    const std::size_t samples = 20000;
    NewSong(samples, 2, 44100);
    const std::uint64_t end = SamplesUs(samples);
    for (std::uint64_t at = 1000; at < end + 50000; at += 1700) {
        NewSong(samples, 2, 44100);
        g_case += ", stopped at " + std::to_string(at);
        g_events.push_back({at, [] { StopOgg(); }});
        Run(OGG_ONE_TIME);
        EXPECT_TRUE(StatusOgg() == OGG_STATUS_ERR);
        EXPECT_TRUE(g_now < at + 50000);
        // Stopped while the thread was about to start the voice, the voice is
        // let go by its callback on the mixer's next step.
        Advance(kStepUs);
        EXPECT_TRUE(ASND_StatusVoice(0) == SND_UNUSED);
    }
}

void TestLoopGoesRound() {
    // A lone song loops without a gap, a lost sample or an end.
    for (const std::size_t samples : {1000u, 4096u, 100000u}) {
        NewSong(samples, 2, 44100);
        bool ended = false;
        g_events.push_back({9900000, [&] { ended = StatusOgg() != OGG_STATUS_RUNNING; }});
        g_events.push_back({10000000, [] { StopOgg(); }});
        Run(OGG_INFINITE_TIME);
        EXPECT_TRUE(!ended);
        EXPECT_TRUE(g_heard.size() > 9 * 2 * 44100u);
        bool in_order = true;
        for (std::size_t i = 0; i < g_heard.size(); ++i) in_order = in_order && g_heard[i] == g_song[i % samples];
        EXPECT_TRUE(in_order);
    }
}

}  // namespace

extern "C" {

s32 LWP_CreateThread(lwp_t* thread, void* entry, void* argument, void*, u32, u8) {
    g_thread = reinterpret_cast<void* (*)(void*)>(entry);
    g_thread_argument = argument;
    *thread = 1;
    return 0;
}
s32 LWP_JoinThread(lwp_t, void**) { return 0; }
s32 LWP_InitQueue(lwpq_t* queue) { *queue = 1; return 0; }
void LWP_CloseQueue(lwpq_t) {}
s32 LWP_ThreadSleep(lwpq_t) {
    g_signalled = false;
    while (!g_signalled) Advance(100);
    return 0;
}
void LWP_ThreadSignal(lwpq_t) { g_signalled = true; }
u64 gettime(void) { return g_now; }
u64 millisecs_to_ticks(u64 milliseconds) { return milliseconds * 1000; }
int mock_usleep(unsigned microseconds) {
    Advance(microseconds);
    return 0;
}

void ASND_Pause(s32) {}
s32 ASND_SetVoice(s32, s32 format, s32 rate, s32, void* sound, s32 bytes, s32, s32, ASNDVoiceCallback callback) {
    if (!sound || bytes <= 0) return SND_INVALID;
    g_voice = Voice{};
    g_voice.used = g_voice.starting = true;
    g_voice.channels = format == VOICE_STEREO_16BIT ? 2 : 1;
    g_voice.rate = rate;
    g_voice.callback = callback;
    g_voice.playing = {sound, static_cast<const std::int16_t*>(sound), static_cast<std::size_t>(bytes) / 2};
    return SND_OK;
}
s32 ASND_AddVoice(s32, void* sound, s32 bytes) {
    if (!sound || bytes <= 0 || !g_voice.used || g_voice.starting || g_voice.queued.count != 0) return SND_INVALID;
    g_voice.queued = {sound, static_cast<const std::int16_t*>(sound), static_cast<std::size_t>(bytes) / 2};
    return SND_OK;
}
s32 ASND_StopVoice(s32) {
    g_voice = Voice{};
    return SND_OK;
}
s32 ASND_StatusVoice(s32) { return g_voice.used ? SND_WORKING : SND_UNUSED; }
s32 ASND_TestPointer(s32, void* sound) {
    const auto is_block = [&](const Block& block) { return block.count != 0 && block.start == sound; };
    return is_block(g_voice.playing) || is_block(g_voice.queued) ? 1 : 0;
}
s32 ASND_TestVoiceBufferReady(s32) { return g_voice.playing.count != 0 && g_voice.queued.count != 0 ? 0 : 1; }
s32 ASND_ChangeVolumeVoice(s32, s32, s32) { return SND_OK; }

int ov_open_callbacks(void* source, OggVorbis_File*, const char*, long, ov_callbacks callbacks) {
    g_source = source;
    g_close = callbacks.close_func;
    g_read_at = 0;
    return 0;
}
vorbis_info* ov_info(OggVorbis_File*, int) { return &g_info; }
long ov_read(OggVorbis_File*, void* out, int bytes, int*) {
    // Pieces of varying size, as a decoder gives them.
    static unsigned call = 0;
    const std::size_t sizes[] = {2048, 1152, 256, 1800};
    std::size_t count = std::min<std::size_t>(sizes[++call % 4], static_cast<std::size_t>(bytes) / 2);
    count = std::min(count, g_song.size() - g_read_at);
    if (count == 0) return g_read_error;
    std::memcpy(out, g_song.data() + g_read_at, count * 2);
    g_read_at += count;
    return static_cast<long>(count * 2);
}
int ov_time_seek(OggVorbis_File*, ogg_int64_t milliseconds) {
    g_read_at = std::min(g_song.size(), static_cast<std::size_t>(milliseconds * g_info.rate / 1000) * g_info.channels);
    return 0;
}
ogg_int64_t ov_time_tell(OggVorbis_File*) { return 0; }
int ov_clear(OggVorbis_File*) {
    // Closes the file, as Tremor does: the player has room for four.
    return g_close(g_source);
}

}  // extern "C"

int main() {
    TestSongEnds();
    TestNothingToPlay();
    TestPauseNearTheEnd();
    TestPauseAtTheStart();
    TestStopNearTheEnd();
    TestLoopGoesRound();
    if (g_failures == 0) std::cout << "oggplayer: all tests passed" << std::endl;
    return g_failures == 0 ? 0 : 1;
}
