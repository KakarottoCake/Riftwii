// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "console.hpp"

#include <gccore.h>
#include <ogc/console.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/pad.h>
#include <ogc/system.h>
#include <ogc/video.h>
#include <wiiuse/wpad.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "gcadapter.hpp"
#include "gecko.hpp"
#include "log.hpp"
#include "skin.hpp"

namespace riftwii::wii {
namespace {

// The GameCube adapter's ports (and mapped USB pads) for a waiting
// screen, read as the Wii's own GameCube ports are: a Wii U has no
// GameCube ports and no RESET button, so with only an adapter the screen
// could not be answered. Started for the screen when the menu's rule
// lets this IOS reach the adapter, stopped on the way out.
// Its lines (the driver's own too, as it finds the adapter and its ports
// while polled) go to the session log only, not under the screen's own
// text: the echo stays off while the screen waits, back on the way out.
// One plugged in after the screen came up is looked for every 2 s, as the
// menu does. Each port counts presses only once it has been seen with
// nothing held, so a button already held (the A that chose Play, a pad
// plugged in with A down) counts only once let go and pressed again, and
// a pad left with a button held doesn't stop the others answering. A port
// that changes controller (a USB pad taking the port an adapter pad left,
// in one poll) starts over the same way.
class AdapterPads {
public:
    explicit AdapterPads(bool wanted) : echo_(LogEchoesToScreen()), wanted_(wanted) {
        LogEchoToScreen(false);
        started_ = wanted && GcAdapterScreenStart();
        tried_ = gettime();
    }
    ~AdapterPads() {
        if (started_) GcAdapterStop();
        LogEchoToScreen(echo_);
    }
    AdapterPads(const AdapterPads&) = delete;
    AdapterPads& operator=(const AdapterPads&) = delete;

    // PAD_BUTTON_* newly pressed on any port since the last call.
    u32 Down() {
        if (!started_) {
            if (!wanted_ || ticks_to_millisecs(gettime() - tried_) < 2000) return 0;
            tried_ = gettime();
            started_ = GcAdapterScreenStart(false);
            if (!started_) return 0;
        }
        GcAdapterView view;
        GcAdapterPoll(view);
        u32 down = 0;
        for (unsigned p = 0; p < GCAD_PORTS; ++p) {
            const u16 held = view.present[p] ? view.pads[p].buttons : 0;
            if (!view.present[p] || view.sources[p] != source_[p]) armed_[p] = false;
            if (view.present[p] && held == 0) armed_[p] = true;
            if (armed_[p]) down |= held & ~held_[p];
            held_[p] = held;
            source_[p] = view.sources[p];
        }
        return down;
    }

private:
    bool echo_;
    bool wanted_;
    bool started_ = false;
    u64 tried_ = 0;
    u16 held_[GCAD_PORTS] = {};
    bool armed_[GCAD_PORTS] = {};
    std::uint8_t source_[GCAD_PORTS] = {255, 255, 255, 255};
};

}  // namespace

namespace {
void* g_console_xfb = nullptr;
int g_console_width = 0, g_console_height = 0;
}  // namespace

bool ConsoleFramebuffer(void*& xfb, int& fb_width, int& fb_height) {
    xfb = g_console_xfb;
    fb_width = g_console_width;
    fb_height = g_console_height;
    return xfb != nullptr;
}

void ConsoleStart(bool video_initialised) {
    if (!video_initialised) VIDEO_Init();
    GXRModeObj* rmode = VIDEO_GetPreferredMode(nullptr);
    void* xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
    g_console_xfb = xfb;
    g_console_width = rmode->fbWidth;
    g_console_height = rmode->xfbHeight;
    console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight, rmode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(rmode);
    VIDEO_SetNextFramebuffer(xfb);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (rmode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
    // A USB Gecko in slot B gets the console's text. With the USB Gecko log
    // on, it keeps its copy of stdout instead (logf sends its own lines).
    if (GeckoActive()) GeckoRetakeStdout();
    else CON_EnableGecko(1, false);
    LogEchoToScreen(true);
    std::printf("\x1b[2;0H");
}

namespace {
struct DeferredFrame {
    void* xfb = nullptr;
    int fb_width = 0, fb_height = 0, x = 0, y = 0, width = 0, height = 0;
};
DeferredFrame g_deferred;
void (*g_on_reveal)() = nullptr;

void RunOnReveal() {
    void (*const on_reveal)() = g_on_reveal;
    g_on_reveal = nullptr;
    if (on_reveal) on_reveal();
}

void ApplyFrameColors() {
    // Keep the log's rectangular window inside the rounded menu panel.
    // Only its interior is cleared; the frame's corners and shadow stay.
    const GXColor ink = skin::kInk;
    const GXColor card = skin::kCard;
    std::printf("\x1b[38;2;%u;%u;%um\x1b[48;2;%u;%u;%um\x1b[2J\x1b[0;0H",
                static_cast<unsigned>(ink.r), static_cast<unsigned>(ink.g), static_cast<unsigned>(ink.b),
                static_cast<unsigned>(card.r), static_cast<unsigned>(card.g), static_cast<unsigned>(card.b));
}
}  // namespace

void ConsoleStartInFrame(void* xfb, int fb_width, int fb_height, int x, int y, int width, int height) {
    // The log is on screen from here on: nothing is deferred any more.
    g_deferred = DeferredFrame{};
    // CON_Init may blank more than its window: keep a copy of the frame and
    // put back everything around the window afterwards.
    const std::size_t stride = static_cast<std::size_t>(fb_width) * VI_DISPLAY_PIX_SZ;
    const std::size_t bytes = stride * static_cast<std::size_t>(fb_height);
    u8* keep = static_cast<u8*>(std::malloc(bytes));
    if (keep) std::memcpy(keep, xfb, bytes);
    // libogc takes the window's right and bottom edges, not its size.
    CON_Init(xfb, x, y, x + width, y + height, static_cast<int>(stride));
    if (keep) {
        u8* out = static_cast<u8*>(xfb);
        const std::size_t left = static_cast<std::size_t>(x) * VI_DISPLAY_PIX_SZ;
        const std::size_t right = static_cast<std::size_t>(x + width) * VI_DISPLAY_PIX_SZ;
        for (int row = 0; row < fb_height; ++row) {
            u8* dst = out + stride * row;
            const u8* src = keep + stride * row;
            if (row < y || row >= y + height) {
                std::memcpy(dst, src, stride);
            } else {
                std::memcpy(dst, src, left);
                if (right < stride) std::memcpy(dst + right, src + right, stride - right);
            }
        }
        std::free(keep);
    }
    // A USB Gecko in slot B gets the console's text. With the USB Gecko log
    // on, it keeps its copy of stdout instead (logf sends its own lines).
    if (GeckoActive()) GeckoRetakeStdout();
    else CON_EnableGecko(1, false);
    LogEchoToScreen(true);
    ApplyFrameColors();
}

void ConsoleDeferInFrame(void* xfb, int fb_width, int fb_height, int x, int y, int width, int height) {
    g_deferred = DeferredFrame{xfb, fb_width, fb_height, x, y, width, height};
    LogEchoToScreen(false);
}

void ConsoleRevealDeferred() {
    if (!g_deferred.xfb) return;
    const DeferredFrame frame = g_deferred;
    g_deferred = DeferredFrame{};
    // Clears the card, and the box on it, and turns the echo on.
    ConsoleStartInFrame(frame.xfb, frame.fb_width, frame.fb_height, frame.x, frame.y, frame.width, frame.height);
    RunOnReveal();
    LogPrintHeld();
}

void ConsoleRevealForCrash() {
    if (!g_deferred.xfb) return;
    const DeferredFrame frame = g_deferred;
    g_deferred = DeferredFrame{};
    // CON_Init may blank more than its window: no frame copy to put the
    // rest back from here, and on a crash that does not matter.
    CON_Init(frame.xfb, frame.x, frame.y, frame.x + frame.width, frame.y + frame.height,
             frame.fb_width * VI_DISPLAY_PIX_SZ);
    LogEchoToScreen(true);
    ApplyFrameColors();
    RunOnReveal();
}

void ConsoleOnReveal(void (*on_reveal)()) { g_on_reveal = on_reveal; }

bool ConsoleDeferred() { return g_deferred.xfb != nullptr; }

namespace {

// The console's power button, or a Wii Remote's, pressed while one of the
// screens below waits for the player. The menu's own callbacks only leave
// a request for its GUI thread, which no longer runs here, so the buttons
// did nothing: a failed launch's screen kept the Wii on until its two
// minutes were up or the button was held for a hard power-off, which cuts
// the SD card's last writes short. Called from interrupts: only the flag
// is set.
volatile bool g_power_pressed = false;

void PowerPressedWhileWaiting() { g_power_pressed = true; }

void RemotePowerPressedWhileWaiting(s32) { g_power_pressed = true; }

// The power buttons report to the waiting screen from here on. After
// WPAD_Init, as the Wii Remotes' callback belongs to its library.
void WatchPowerButtons() {
    SYS_SetPowerCallback(PowerPressedWhileWaiting);
    WPAD_SetPowerButtonCallback(RemotePowerPressedWhileWaiting);
}

}  // namespace

bool WaitForExit() {
    ConsoleRevealDeferred();
    PAD_Init();
    WPAD_Init();
    WatchPowerButtons();
    AdapterPads adapter(true);
    bool power_off = false;
    for (;;) {
        VIDEO_WaitVSync();
        if (g_power_pressed) {
            power_off = true;
            break;
        }
        if (SYS_ResetButtonDown()) break;
        PAD_ScanPads();
        WPAD_ScanPads();
        bool pressed = (adapter.Down() & PAD_BUTTON_START) != 0;
        for (int i = 0; i < 4; ++i) {
            if (PAD_ButtonsDown(i) & PAD_BUTTON_START) pressed = true;
            if (WPAD_ButtonsDown(i) & (WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME)) pressed = true;
        }
        if (pressed) break;
    }
    WPAD_Shutdown();
    return power_off;
}

ExitChoice WaitForChoice(int timeout_seconds, bool adapter_wanted) {
    ConsoleRevealDeferred();
    PAD_Init();
    WPAD_Init();
    WatchPowerButtons();
    AdapterPads adapter(adapter_wanted);
    const u64 start = gettime();
    ExitChoice choice = ExitChoice::Restart;
    for (;;) {
        VIDEO_WaitVSync();
        if (g_power_pressed) {
            choice = ExitChoice::PowerOff;
            break;
        }
        if (SYS_ResetButtonDown()) break;
        if (timeout_seconds > 0 && ticks_to_secs(gettime() - start) >= static_cast<u64>(timeout_seconds)) break;
        PAD_ScanPads();
        WPAD_ScanPads();
        const u32 adapter_down = adapter.Down();
        bool restart = (adapter_down & PAD_BUTTON_A) != 0, leave = (adapter_down & PAD_BUTTON_START) != 0;
        for (int i = 0; i < 4; ++i) {
            const u32 gc = PAD_ButtonsDown(i);
            const u32 wii = WPAD_ButtonsDown(i);
            if ((gc & PAD_BUTTON_A) || (wii & (WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A))) restart = true;
            if ((gc & PAD_BUTTON_START) || (wii & (WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME))) leave = true;
        }
        if (leave) {
            choice = ExitChoice::Leave;
            break;
        }
        if (restart) break;
    }
    WPAD_Shutdown();
    return choice;
}

}  // namespace riftwii::wii
