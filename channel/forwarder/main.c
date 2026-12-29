// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The RiftWii channel: a moment of the RiftWii start screen (the rift
// tears open and the name comes out of it), then RiftWii itself from the
// SD card (or the USB drive). The channel holds
// only this program, never RiftWii: RiftWii's own updates replace
// apps/riftwii/boot.dol, and the channel starts whatever is there.
//
// The DOL is read whole into MEM2, then copied into place by the code
// in channel/common/dolboot.c. The channel's boot program
// (channel/loader) reads this one from the channel's content 2 and starts
// it; it is linked at 0x80100000, above that program and below RiftWii
// (0x80a00000 up).
//
// The SD card and the USB drive are read on a thread of their own, started
// before the intro so the card is read while it plays (the intro takes
// about a second; a card that reads boot.dol in less waits for nothing).
// The main thread shows each step under the name once the intro is over
// and gives up on a step that takes too long (issue #228: on some vWii
// consoles the channel stopped for good after the intro, with nothing on
// screen to say where).
//
// For a test build that stops at one step, as such a console does, define
// CHANNEL_TEST_HANG as that step's number (the Step enum below):
//   make -f Makefile.channel CHANNEL_TEST_HANG=1    (stops at mounting the SD card)
// and a plain make -f Makefile.channel builds the normal one again.

#include <gccore.h>
#include <fat.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <ogc/usbstorage.h>
#include <sdcard/wiisd_io.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "dolboot.h"
// The start screen's pictures (tools/make_channel_art.py): the backdrop
// (RGB, drawn twice its size), the name (RGBA) and the rift (alpha).
#include "splash.h"
#include "splash_bg_rgb.h"
#include "splash_rift_a.h"
#include "splash_word_rgba.h"

static const char* const kPaths[] = {
    "sd:/apps/riftwii/boot.dol",
    "usb:/apps/riftwii/boot.dol",
};

static GXRModeObj* g_mode;
static u32* g_front_xfb;
static u32* g_back_xfb;
static u32 g_xfb_size;
// How wide the name and the rift are drawn, in 256ths: 192 on a 16:9 TV,
// where the picture is stretched to the screen's full width (as the
// menu's) and each pixel is wider by 4:3.
static int g_squeeze = 256;

// The screen in the Wii's own pixel format: two pixels share one Cb/Cr.
static u32 yuv_pair(const int* c0, const int* c1) {
    const int y0 = (77 * c0[0] + 150 * c0[1] + 29 * c0[2]) >> 8;
    const int y1 = (77 * c1[0] + 150 * c1[1] + 29 * c1[2]) >> 8;
    const int r = (c0[0] + c1[0]) >> 1, g = (c0[1] + c1[1]) >> 1, b = (c0[2] + c1[2]) >> 1;
    const int cb = 128 + ((-43 * r - 85 * g + 128 * b) >> 8);
    const int cr = 128 + ((128 * r - 107 * g - 21 * b) >> 8);
    return ((u32)y0 << 24) | ((u32)cb << 16) | ((u32)y1 << 8) | (u32)cr;
}

// One frame of the start screen. Levels are 0..256.
typedef struct {
    int sky;    // the backdrop's brightness
    int tear;   // how far the rift has opened (its height)
    int glow;   // the rift's brightness
    int flash;  // white over everything
    int word;   // the name's opacity
    int apart;  // 1/256 art pixels still to move each half away from the rift
} Frame;

enum { kSampleOne = 256 };

typedef struct {
    u16 first;
    u16 second;
    u16 weight;
} Sample;

static u8 g_backdrop[VI_MAX_WIDTH_PAL * VI_MAX_HEIGHT_PAL * 3];
static Sample g_rift_columns[kRiftWidth];
static Sample g_word_columns[kWordWidth];
static int g_word_apart = -1;

// Align pixel centers so the filter has no bias toward the top or left.
static int source_position(int pixel, int source_size, int output_size) {
    return (2 * pixel + 1) * source_size * (kSampleOne / 2) / output_size - kSampleOne / 2;
}

static Sample clamped_sample(int position, int size) {
    if (position < 0) return (Sample){0, 0, 0};
    const int first = position >> 8;
    if (first >= size - 1) return (Sample){size - 1, size - 1, 0};
    return (Sample){first, first + 1, position & (kSampleOne - 1)};
}

static void map_axis(Sample* samples, int source_size, int output_size) {
    for (int pixel = 0; pixel < output_size; ++pixel) {
        samples[pixel] = clamped_sample(source_position(pixel, source_size, output_size), source_size);
    }
}

static int interpolate(int first, int second, int weight) {
    return first + (((second - first) * weight + kSampleOne / 2) >> 8);
}

// Filter vertically at the art's width first, so each result can be reused
// for all the screen columns that sample it.
static const u8* filter_row(u8* scratch, const u8* art, int stride, Sample sample) {
    const u8* first = art + sample.first * stride;
    if (sample.weight == 0) return first;
    const u8* second = art + sample.second * stride;
    for (int offset = 0; offset < stride; ++offset) {
        scratch[offset] = interpolate(first[offset], second[offset], sample.weight);
    }
    return scratch;
}

// The backdrop never moves. Filter it once at the chosen video size so
// every animation frame only has to apply its brightness and overlays.
static void prepare_backdrop(int width, int height) {
    Sample columns[VI_MAX_WIDTH_PAL];
    u8 scratch[kBgWidth * 3];
    map_axis(columns, kBgWidth, width);
    u8* output = g_backdrop;
    for (int y = 0; y < height; ++y) {
        const Sample row = clamped_sample(source_position(y, kBgHeight, height), kBgHeight);
        const u8* filtered = filter_row(scratch, splash_bg_rgb, kBgWidth * 3, row);
        for (int x = 0; x < width; ++x) {
            const Sample column = columns[x];
            const u8* first = filtered + column.first * 3;
            const u8* second = filtered + column.second * 3;
            output[0] = interpolate(first[0], second[0], column.weight);
            output[1] = interpolate(first[1], second[1], column.weight);
            output[2] = interpolate(first[2], second[2], column.weight);
            output += 3;
        }
    }
}

static int word_sample_index(int index, int start, int end) {
    return index >= start && index < end ? index : kWordWidth;
}

static void map_word_columns(int width, int apart) {
    if (apart == g_word_apart) return;
    g_word_apart = apart;
    for (int pixel = 0; pixel < width; ++pixel) {
        const int position = source_position(pixel, kSampleOne, g_squeeze);
        const bool left = position < kWordSeam * kSampleOne;
        const int shifted = position + (left ? -apart : apart);
        const int first = shifted >> 8;
        const int start = apart && !left ? kWordSeam : 0;
        const int end = apart && left ? kWordSeam : kWordWidth;
        // While they move independently, each half treats taps outside
        // its own range as transparent, not as part of the other half.
        g_word_columns[pixel] = (Sample){word_sample_index(first, start, end),
                                        word_sample_index(first + 1, start, end),
                                        shifted & (kSampleOne - 1)};
    }
}

static void blend(int* c, int r, int g, int b, int a) {
    c[0] += (r - c[0]) * a >> 8;
    c[1] += (g - c[1]) * a >> 8;
    c[2] += (b - c[2]) * a >> 8;
}

static void blend_word(int* color, const u8* row, Sample sample, int opacity) {
    static const u8 transparent[4] = {0};
    const u8* first = sample.first == kWordWidth ? transparent : row + sample.first * 4;
    if (sample.weight == 0) {
        blend(color, first[0], first[1], first[2], first[3] * opacity >> 8);
        return;
    }
    const u8* second = sample.second == kWordWidth ? transparent : row + sample.second * 4;
    // Weight each tap by its own alpha so clear texels cannot darken the glow.
    const int first_alpha = first[3] * (kSampleOne - sample.weight) * opacity >> 8;
    const int second_alpha = second[3] * sample.weight * opacity >> 8;
    for (int channel = 0; channel < 3; ++channel) {
        const int first_delta = (first[channel] - color[channel]) * first_alpha;
        const int second_delta = (second[channel] - color[channel]) * second_alpha;
        color[channel] += (first_delta + second_delta) >> 16;
    }
}

// The status line under the name: which step of the start the channel is
// on (show_status), so a console that stops shows where it stopped. In the
// console's own 8x16 font, which fail() links in anyway.
extern u8 console_font_8x16[];
enum { kGlyphWidth = 8, kGlyphHeight = 16 };
static const char* g_status = NULL;
static Frame g_last;  // the frame on screen, to draw a new status line over

static int status_top(void) { return g_mode->xfbHeight - 72; }

// Whether the status text covers screen pixel `px` on glyph row `glyph_y`.
// It is narrowed on a 16:9 TV, as the art is.
static bool status_covers(int px, int glyph_y, int text_x, int length) {
    if (px < text_x) return false;
    const int offset = px - text_x;
    const int column = g_squeeze == 192 ? offset * 4 / 3 : offset;
    const int index = column / kGlyphWidth;
    if (index >= length) return false;
    const u8 bits = console_font_8x16[(u8)g_status[index] * kGlyphHeight + glyph_y];
    return bits & (0x80 >> (column % kGlyphWidth));
}

// Rows y_from..y_to-1 of a frame, into the chosen framebuffer.
static void render_rows(u32* xfb, const Frame* f, int y_from, int y_to) {
    const int w = g_mode->fbWidth, h = g_mode->xfbHeight;
    const int sq = g_squeeze;
    const int word_width = (kWordWidth * sq + 255) / 256;
    const int word_x = (w - kWordWidth * sq / 256) / 2;
    const int word_y = (h - kWordHeight) / 2 - 6;
    const int seam_x = word_x + kWordSeam * sq / 256;  // where the rift is, on screen
    const int rift_width = kRiftWidth * sq / 256;
    const int rift_x = seam_x - rift_width / 2;
    const int cy = h / 2 - 6;
    const int half = kRiftHeight * f->tear / 512;  // the rift's half height now
    const int text_length = g_status ? (int)strlen(g_status) : 0;
    const int text_x = (w - text_length * kGlyphWidth * sq / 256) / 2;
    u8 rift_scratch[kRiftWidth];
    if (f->word > 0) map_word_columns(word_width, f->apart);
    for (int y = y_from; y < y_to; ++y) {
        u32* row = xfb + y * (w / 2);
        const u8* bg = g_backdrop + y * w * 3;
        const int wy = y - word_y;
        const u8* word_row = NULL;
        if (f->word > 0 && wy >= 0 && wy < kWordHeight) {
            word_row = splash_word_rgba + wy * kWordWidth * 4;
        }
        const int ry = y - (cy - half);
        const u8* rift_row = NULL;
        if (f->glow > 0 && ry >= 0 && ry < 2 * half) {
            const Sample sample = clamped_sample(source_position(ry, kRiftHeight, 2 * half), kRiftHeight);
            rift_row = filter_row(rift_scratch, splash_rift_a, kRiftWidth, sample);
        }
        const int glyph_y = y - status_top();
        const bool in_status = text_length > 0 && glyph_y >= 0 && glyph_y < kGlyphHeight;
        for (int x = 0; x < w; x += 2) {
            int c[2][3];
            for (int i = 0; i < 2; ++i) {
                const int px = x + i;
                c[i][0] = bg[0] * f->sky >> 8;
                c[i][1] = bg[1] * f->sky >> 8;
                c[i][2] = bg[2] * f->sky >> 8;
                bg += 3;
                const int rx = px - rift_x;
                if (rift_row && rx >= 0 && rx < rift_width) {
                    const Sample rift = g_rift_columns[rx];
                    const int alpha = interpolate(rift_row[rift.first], rift_row[rift.second], rift.weight);
                    blend(c[i], 205, 238, 255, alpha * f->glow >> 8);
                }
                const int wx = px - word_x;
                if (word_row && wx >= 0 && wx < word_width) {
                    blend_word(c[i], word_row, g_word_columns[wx], f->word);
                }
                // Not quite opaque, so the line stays quieter than the
                // name; it fades out with the name.
                if (in_status && status_covers(px, glyph_y, text_x, text_length)) {
                    blend(c[i], 220, 228, 240, 200 * f->word >> 8);
                }
                if (f->flash) blend(c[i], 255, 255, 255, f->flash);
            }
            row[x / 2] = yuv_pair(c[0], c[1]);
        }
    }
}

static void present_back(void) {
    DCFlushRange(g_back_xfb, g_xfb_size);
    VIDEO_SetNextFramebuffer(g_back_xfb);
    VIDEO_Flush();
    // With the video mode unchanged, libogc applies the new XFB at the
    // next retrace before waking this wait, including non-interlaced modes.
    VIDEO_WaitVSync();
    u32* old_front = g_front_xfb;
    g_front_xfb = g_back_xfb;
    g_back_xfb = old_front;
}

static void draw(const Frame* f) {
    g_last = *f;
    render_rows(g_back_xfb, f, 0, g_mode->xfbHeight);
    present_back();
}

// A new status line over the frame on screen: only its rows are drawn again.
static void show_status(const char* text) {
    // A draw leaves the older frame in back. Copy the current one first,
    // then copy just the changed rows back after the flip, so both buffers
    // hold g_last and the new status without rendering the full frame again.
    memcpy(g_back_xfb, g_front_xfb, g_xfb_size);
    g_status = text;
    const int top = status_top();
    render_rows(g_back_xfb, &g_last, top, top + kGlyphHeight);
    present_back();
    const int offset = top * (g_mode->fbWidth / 2);
    memcpy(g_back_xfb + offset, g_front_xfb + offset, g_mode->fbWidth * kGlyphHeight * 2);
}

static int ease_out(int t, int span) {  // 0..256 over span frames, slowing down
    if (t <= 0) return 0;
    if (t >= span) return 256;
    const int u = 256 - t * 256 / span;
    return 256 - u * u / 256;
}

// A Wii U shows its Wii side's picture in the shape it was last sent, and a
// game RiftWii started in 4:3 leaves its bars there (wii/core/tvshape.cpp,
// which has the same registers and messages): back to the console's own
// setting before the intro shows. RiftWii sets the menu's own shape later.
static void restore_tv_shape(void) {
    u32 contents = 0;
    const s32 aspect = CONF_GetAspectRatio();
    // Only with hardware access, and only on a Wii U: its Wii side has the
    // BC-NAND title, a Wii has none.
    if (read32(0x0D800064) != 0xFFFFFFFF || (aspect != CONF_ASPECT_16_9 && aspect != CONF_ASPECT_4_3) ||
        ES_GetTitleContentsCount(0x0000000100000200ULL, &contents) < 0 || contents == 0)
        return;
    write32(0x0D8006A0, aspect == CONF_ASPECT_16_9 ? 0x30000004 : 0x30000002);
    mask32(0x0D8006A8, 0, 2);
}

static void video_init(void) {
    VIDEO_Init();
    g_mode = VIDEO_GetPreferredMode(NULL);
    // A 16:9 TV: the picture across the whole screen, as RiftWii's menu
    // has it (a tester saw black bars at the sides), the art narrowed to
    // keep its shape.
    CONF_Init();
    restore_tv_shape();
    if (CONF_GetAspectRatio() == CONF_ASPECT_16_9) {
        g_mode->viWidth = VI_MAX_WIDTH_PAL;
        g_squeeze = 192;
    }
    g_front_xfb = (u32*)MEM_K0_TO_K1(SYS_AllocateFramebuffer(g_mode));
    g_back_xfb = (u32*)MEM_K0_TO_K1(SYS_AllocateFramebuffer(g_mode));
    g_xfb_size = VIDEO_GetFrameBufferSize(g_mode);
    // Match the first animation frame's Y=0, Cb=Cr=128 in both buffers
    // before either can be shown; zero bytes would have a green tint.
    VIDEO_ClearFrameBuffer(g_mode, g_front_xfb, 0x00800080);
    VIDEO_ClearFrameBuffer(g_mode, g_back_xfb, 0x00800080);
    DCFlushRange(g_front_xfb, g_xfb_size);
    DCFlushRange(g_back_xfb, g_xfb_size);
    VIDEO_Configure(g_mode);
    VIDEO_SetNextFramebuffer(g_front_xfb);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (g_mode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
    prepare_backdrop(g_mode->fbWidth, g_mode->xfbHeight);
    map_axis(g_rift_columns, kRiftWidth, kRiftWidth * g_squeeze / 256);
}

static bool loader_done(void);

// About a second: the sky comes up, the rift tears open with a flash,
// and "Rift" and "Wii" come out of it to their places. The loader thread
// reads the card meanwhile; each frame also checks on it (its steps are
// shown only after the intro).
static void intro(void) {
    for (int t = 0; t <= 62; ++t) {
        Frame f;
        f.sky = ease_out(t, 16);
        f.tear = ease_out(t - 6, 16);
        f.glow = 256;
        f.flash = t >= 20 && t < 32 ? (32 - t) * 15 : 0;
        f.word = ease_out(t - 20, 18);
        f.apart = (256 - ease_out(t - 20, 26)) * 60;
        draw(&f);
        (void)loader_done();
    }
}

// Everything fades out once RiftWii is read.
static void outro(void) {
    for (int t = 12; t >= 0; t -= 2) {
        Frame f = {t * 256 / 12, 256, t * 256 / 12, 0, t * 256 / 12, 0};
        draw(&f);
    }
}

// POWER and RESET pressed during the start steps or on the error screen.
// The callbacks run in interrupt context and only set a flag; the main
// thread acts on it (check_buttons). Without them a short POWER press did
// nothing while the channel was stuck: libogc's default ignores it (seen in
// Dolphin, where a stop request is that press).
static volatile bool g_power_pressed;
static volatile bool g_reset_pressed;

static void on_power(void) { g_power_pressed = true; }

static void on_reset(u32 irq, void* ctx) {
    (void)irq;
    (void)ctx;
    g_reset_pressed = true;
}

// Turns the Wii off, or goes back to the Wii Menu, if asked to.
static void check_buttons(void) {
    if (g_power_pressed) SYS_ResetSystem(SYS_POWEROFF, 0, 0);
    if (g_reset_pressed) SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
}

// What fail() advises for each kind of failure.
static const char kCopyAdvice[] =
    "  Copy RiftWii to the SD card (apps/riftwii/boot.dol)\n"
    "  from riftwii.zip, then open this channel again.\n";
static const char kHangAdvice[] =
    "  Take the SD card (or USB drive) out, put it back in and open this\n"
    "  channel again. If it stops at the same step, start RiftWii from the\n"
    "  Homebrew Channel and report what this screen says.\n";
static const char kRetryAdvice[] =
    "  Open this channel again. If this happens again, start RiftWii from\n"
    "  the Homebrew Channel and report what this screen says.\n";

// Nothing to start: a message on the console, then back to the Wii Menu
// after 15 seconds, RESET or a GameCube controller button; POWER turns the
// Wii off. (No Wii Remote
// stack: it would double this program's size, which RiftWii carries.)
// It may run while the loader thread is stuck in a call to IOS that never
// returns, which cannot be cancelled: so it touches neither the SD card
// nor the USB drive, only the screen, the controller ports (SI, not IOS)
// and the return to the Wii Menu.
static void fail(const char* why, const char* advice) {
    CON_Init(g_front_xfb, 20, 20, g_mode->fbWidth, g_mode->xfbHeight, g_mode->fbWidth * VI_DISPLAY_PIX_SZ);
    printf("\x1b[2J\x1b[4;2H");
    printf("RiftWii could not be started.\n\n  %s\n\n", why);
    printf("%s\n", advice);
    printf("  Back to the Wii Menu in 15 seconds.\n");
    printf("  Press RESET for the Wii Menu, POWER to turn the Wii off.\n");
    PAD_Init();
    for (int f = 0; f < 15 * 60; ++f) {
        check_buttons();
        if (SYS_ResetButtonDown()) break;
        if (PAD_ScanPads() && PAD_ButtonsDown(0)) break;
        VIDEO_WaitVSync();
    }
    SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
}

// The steps of finding RiftWii, in order, each with how long it may take
// before the channel gives up on it. A card or drive that works passes
// all of them in well under a second, but reading boot.dol (about 7 MiB)
// from a slow card or drive can take a few seconds.
typedef enum {
    STEP_SD_START,
    STEP_SD_MOUNT,
    STEP_SD_READ,
    STEP_USB_MOUNT,
    STEP_USB_READ,
    STEP_COUNT,
} StepId;

typedef struct {
    const char* status;      // under the name while it runs
    const char* device;      // what did not answer, for fail()
    const char* stopped_at;  // the step, for fail()
    int seconds;
} Step;

static const Step kSteps[STEP_COUNT] = {
    {"Starting the SD card...", "The SD card", "starting the SD card", 10},
    {"Mounting the SD card...", "The SD card", "mounting the SD card", 10},
    {"Reading apps/riftwii/boot.dol...", "The SD card", "reading boot.dol from the SD card", 60},
    // mount_usb's own tries take about 5 seconds when no drive is there
    {"Trying the USB drive...", "The USB drive", "starting the USB drive", 20},
    {"Reading apps/riftwii/boot.dol from the USB drive...", "The USB drive",
     "reading boot.dol from the USB drive", 60},
};

// What the loader thread found, read by the main thread once g_step is
// STEP_COUNT (its last write).
static volatile int g_step = -1;
static volatile bool g_given_up;
static u8* g_dol;
static u32 g_size;
static const char* g_path;
// When main() started the loader thread, set before the thread starts.
static u64 g_loader_start;

// A thread that never goes on (it sleeps, so the main thread keeps running).
static void stay_here(void) {
    for (;;) usleep(1000000);
}

// Held by the loader thread around the log write, and around taking the
// result of a read (g_dol) and the unmount after it; not around the mount or
// the read themselves, which can be stuck in IOS. Taken by the main thread
// to give up: a read that returns late after the error screen is up then
// goes no further, and fail() never runs beside an unmount.
static mutex_t g_device_lock;

// Before such a call: goes on only if the main thread has not given up.
static void device_begin(void) {
    LWP_MutexLock(g_device_lock);
    if (g_given_up) {
        LWP_MutexUnlock(g_device_lock);
        stay_here();
    }
}

static void device_end(void) { LWP_MutexUnlock(g_device_lock); }

// The main thread gives up. An unmount or log write under way gets up to
// 5 seconds to finish first; one stuck in IOS longer is left as it is,
// which fail() does not touch either.
static void give_up(void) {
    bool locked = false;
    for (int f = 0; f < 5 * 60; ++f) {
        if (LWP_MutexTryLock(g_device_lock) == 0) {
            locked = true;
            break;
        }
        VIDEO_WaitVSync();
    }
    // Set even without the lock: the thread stops at its next device_begin
    // or enter_step, and one stuck inside an IOS call never gets there,
    // which is harmless since nothing touches the device after this.
    g_given_up = true;
    if (locked) LWP_MutexUnlock(g_device_lock);
}

static void enter_step(StepId step) {
    // Once the main thread has given up, start nothing more on the way
    // back to the Wii Menu.
    if (g_given_up) stay_here();
    g_step = step;
#ifdef CHANNEL_TEST_HANG
    // The test build: what a console that never comes back from this step
    // looks like.
    if (step == CHANNEL_TEST_HANG) stay_here();
#endif
}

static bool mount_usb(void) {
    for (int tries = 0; tries < 20; ++tries) {  // a USB drive can take a few seconds to spin up
        if (fatMountSimple("usb", &__io_usbstorage)) return true;
        usleep(250000);
    }
    return false;
}

static void unmount(int which) {
    fatUnmount(which == 0 ? "sd:" : "usb:");
    if (which == 0) __io_wiisd.shutdown();
    else __io_usbstorage.shutdown();
}

// Into MEM2, taken off the arena directly: the heap would put part of it
// in MEM1, where the sections are copied to.
static void* mem2(u32 n) {
    const u32 lo = ((u32)SYS_GetArena2Lo() + 31) & ~31u;
    if (lo + n > (u32)SYS_GetArena2Hi()) return NULL;
    SYS_SetArena2Lo((void*)(lo + ((n + 31) & ~31u)));
    return (void*)lo;
}

// The last mem2 block, given back.
static void mem2_release(void* data) { SYS_SetArena2Lo(data); }

// How long reading boot.dol took, and when it was done: done before the
// intro's end (about 1050 ms in at 60 Hz) means the channel waited for
// nothing.
// Both times are taken when the read returned, so neither counts the log's
// own write.
static void log_sd_read(u64 read_begin, u64 read_end) {
    FILE* log = fopen("sd:/riftwii/channel.log", "a");
    if (!log) return;
    fprintf(log, "Channel: boot.dol (%u bytes) was read in %u ms, %u ms after the loader started.\n",
            (unsigned)g_size, (unsigned)diff_msec(read_begin, read_end),
            (unsigned)diff_msec(g_loader_start, read_end));
    fclose(log);
}

static void log_put_back(void) {
    FILE* log = fopen("sd:/riftwii/channel.log", "a");
    if (!log) return;
    fprintf(log, "Channel: boot.dol was missing (an update cut short?), so boot.dol.old was put back in its place.\n");
    fclose(log);
}

static void read_dol(int which) {
    const u64 read_begin = gettime();
    u8* dol = dolboot_read(kPaths[which], &g_size, mem2, mem2_release);
    if (!dol) {
        device_begin();
        const bool put_back = dolboot_put_back_old(kPaths[which]);
        if (put_back && which == 0) log_put_back();
        device_end();
        if (put_back) dol = dolboot_read(kPaths[which], &g_size, mem2, mem2_release);
    }
    const u64 read_end = gettime();
    device_begin();
    if (dol && which == 0) log_sd_read(read_begin, read_end);
    g_dol = dol;
    if (dol) g_path = kPaths[which];
    unmount(which);
    device_end();
}

// That the channel got this far, in the installer's log, and how long the
// card took: the first line is the one earlier channels wrote, which
// reports are searched for.
static void log_sd_start(u32 started_ms, u32 mounted_ms) {
    FILE* log = fopen("sd:/riftwii/channel.log", "a");
    if (!log) return;
    fprintf(log, "Channel started, IOS%d\n", IOS_GetVersion());
    fprintf(log, "Channel: the SD card started in %u ms and mounted in %u ms.\n",
            (unsigned)started_ms, (unsigned)mounted_ms);
    fclose(log);
}

// The loader thread: SD card first, the USB drive when the card has no
// RiftWii. The SD card's start and mount are separate steps, so a console
// that stops in one shows which (__io_wiisd.startup() does nothing the
// second time, inside fatMountSimple).
static void* load_thread(void* unused) {
    (void)unused;
    const u64 sd_begin = gettime();
    enter_step(STEP_SD_START);
    bool sd = __io_wiisd.startup();
    const u32 started_ms = diff_msec(sd_begin, gettime());
    if (sd) {
        enter_step(STEP_SD_MOUNT);
        sd = fatMountSimple("sd", &__io_wiisd);
    }
    if (sd) {
        const u32 mounted_ms = diff_msec(sd_begin, gettime()) - started_ms;
        enter_step(STEP_SD_READ);
        device_begin();
        log_sd_start(started_ms, mounted_ms);
        device_end();
        read_dol(0);
    }
    if (!g_dol) {
        enter_step(STEP_USB_MOUNT);
        if (mount_usb()) {
            enter_step(STEP_USB_READ);
            read_dol(1);
        }
    }
    g_step = STEP_COUNT;
    return NULL;
}

// The loader thread's stack: static, as libogc's thread workspace is small.
static u8 g_loader_stack[32 * 1024] ATTRIBUTE_ALIGN(32);
static lwp_t g_loader;

// The step the main thread last saw the loader thread on, and since when:
// its time limit counts from there, during the intro too.
static int g_seen_step = -1;
static u64 g_seen_since;

// Once a frame, from the intro on: POWER and RESET, and the loader thread's
// time limit. A step past its time ends in fail(): the thread is stuck in
// IOS and cannot be stopped, but the console can still go back to the Wii
// Menu. True once the thread is done.
static bool loader_done(void) {
    check_buttons();
    const int step = g_step;
    if (step == STEP_COUNT) return true;
    if (step >= 0 && step != g_seen_step) {
        g_seen_step = step;
        g_seen_since = gettime();
    }
    if (g_seen_step >= 0 && diff_msec(g_seen_since, gettime()) >= kSteps[g_seen_step].seconds * 1000u) {
        give_up();
        char why[128];
        snprintf(why, sizeof(why), "%s did not answer (stopped at: %s).", kSteps[g_seen_step].device,
                 kSteps[g_seen_step].stopped_at);
        fail(why, kHangAdvice);
    }
    return false;
}

// Before the intro, so the card is read while it plays.
static void start_loader(void) {
    // Above the main thread (64): the intro draws each frame on the CPU, and
    // a loader below it ran only between frames (on a vWii the card then
    // took 0.8 s to start and 67 ms to mount, against 0.1-0.6 s and 7 ms
    // with no intro; 16 Dec 2026). The thread mostly waits on IOS for the
    // card, which leaves the CPU to the intro's frames and its checks; a
    // step that never comes back waits in IOS too, so the time limit still
    // runs. Not covered: a step that loops on the CPU without waiting (a
    // damaged FAT whose cluster chain links back on itself, read from the
    // cache) keeps the main thread out, so its time limit and POWER/RESET
    // checks stop; holding POWER still turns the console off.
    LWP_MutexInit(&g_device_lock, false);
    g_loader_start = gettime();
    // Without the thread no step would ever start, and the intro's last
    // frame would stay up for good.
    if (LWP_CreateThread(&g_loader, load_thread, NULL, g_loader_stack, sizeof(g_loader_stack), 80) != 0) {
        fail("The channel could not start its loader thread.", kRetryAdvice);
    }
}

// After the intro: shows each step the loader thread is still on, until it
// is done. With a card that reads quickly it is done already, and no step
// is shown.
static void wait_for_loader(void) {
    int shown = -1;
    while (!loader_done()) {
        if (g_seen_step >= 0 && g_seen_step != shown) {
            shown = g_seen_step;
            show_status(kSteps[shown].status);
        }
        VIDEO_WaitVSync();
    }
    LWP_JoinThread(g_loader, NULL);
}

int main(void) {
    video_init();
    SYS_SetPowerCallback(on_power);
    SYS_SetResetCallback(on_reset);
    start_loader();
    intro();
    wait_for_loader();

    if (!g_dol) fail("apps/riftwii/boot.dol is not on the SD card or the USB drive.", kCopyAdvice);
    if (!dolboot_valid(g_dol, g_size)) fail("apps/riftwii/boot.dol is damaged or is not a Wii program.", kCopyAdvice);

    show_status("Starting RiftWii...");
    outro();
    VIDEO_SetBlack(TRUE);
    VIDEO_Flush();
    VIDEO_WaitVSync();

    // Keeps the IOS this channel runs under (58, from its TMD), as the
    // Homebrew Channel does.
    dolboot_run(g_dol, g_path);
    return 0;
}
