/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-FileCopyrightText: 2017 Alex Chadwick (wup-028-bslug) <https://github.com/Chadderz121/wup-028-bslug> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The GameCube adapter blob's C side (pad_hook.h): the game's PAD calls
 * in, the driver's IPC through the game's own IOS functions out. */
#include "pad_hook.h"

#include "rtgcad.h"
#include "rtpadcal.h"
#ifdef RT_PAD_STANDIN
#include "rtgcwii.h"
#include "rtshot.h"
#endif
#include "rthome.h"
#include "rtsiprobe.h"
#include "rtnative.h"

/* Built twice (Makefile.runtime): with the HOME Menu by the controller
 * (#387), for ordinary Wii games; and with RT_PAD_NO_HOME, without it and
 * with the context as small as before it, for code builds and with
 * Settings > Leaving a game on HOME only, which leave every byte to the
 * game. The HOME Menu's fields come last in rt_pad_context, so the smaller
 * context simply ends before them. */
#ifdef RT_PAD_NO_HOME
#include <stddef.h>
typedef char rt_pad_context_without_home[(offsetof(struct rt_pad_context, home_on) <= RT_PAD_CONTEXT_BASE_BYTES) ? 1 : -1];
#endif

/* A droppable segment's code (pad.ld, tools/pad_segments.py): linked
 * after the core, and left out of a launch's copy where the scan found no
 * site for the hook it serves (padseg.cpp closes the copy up). Its only way
 * in is that hook's trampoline (pad_entry.S, in the segment too): a call
 * from outside fails the build. noinline keeps LTO from copying it into a
 * caller outside the segment. */
#define PAD_SEGMENT(name) __attribute__((noinline, section(".seg." #name)))

#define PAD_STATUS_BYTES 12u  /* PADStatus: button, stick x/y, substick x/y, L, R, analog A/B, err, pad */

uint32_t pad_on_read(struct rt_pad_context* c, uint8_t* status, uint32_t motor);
void pad_on_motor(struct rt_pad_context* c, int32_t chan, uint32_t command);
void pad_on_complete(struct rt_pad_context* c, int32_t result, uint32_t tag);
void pad_on_submit(struct rt_pad_context* c, const uint32_t* block);
uint32_t pad_on_sleep(struct rt_pad_context* c);
uint32_t pad_on_suspend(struct rt_pad_context* c, uint32_t thread);
#ifndef GCAD_PADS_ONLY
uint32_t pad_on_restart(struct rt_pad_context* c);
#endif
uint32_t pad_on_si_probe(struct rt_pad_context* c, uint32_t chan, uint32_t type);
#ifndef RT_PAD_NO_HOME
#ifdef RT_PAD_STANDIN
int32_t pad_on_kpad(struct rt_pad_context* c, int32_t chan, uint8_t* status, int32_t result, int32_t* error,
                    int32_t count);
#else
int32_t pad_on_kpad(struct rt_pad_context* c, int32_t chan, uint8_t* status, int32_t result, int32_t* error);
#endif
int32_t pad_on_probe(struct rt_pad_context* c, int32_t chan, uint32_t* type, int32_t result);
/* The game's own WPADProbe (pad_entry.S: its first word, then the rest of it). */
int32_t pad_replay_probe(int32_t chan, uint32_t* type);
#if defined(RT_PAD_STANDIN) && !defined(RT_PAD_NO_HOME)
int32_t pad_replay_kpad(int32_t chan, void* status, uint32_t count, int32_t* err);
#endif
void pad_on_menu(struct rt_pad_context* c);
int32_t pad_on_select(struct rt_pad_context* c, int32_t result);
void pad_on_unified(struct rt_pad_context* c, int32_t chan, uint8_t* status, int32_t count);
#ifdef RT_PAD_STANDIN
int32_t pad_on_menu_result(struct rt_pad_context* c, int32_t result);
int32_t pad_info_first(struct rt_pad_context* c, int32_t chan);
int32_t pad_on_info(struct rt_pad_context* c, int32_t chan, uint8_t* info, uint32_t callback, int32_t result);
uint32_t pad_on_kpad_enter(struct rt_pad_context* c);
#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
uint32_t pad_wread_format(struct rt_pad_context* c, int32_t chan);
void pad_on_wpad_read(struct rt_pad_context* c, int32_t chan, uint8_t* status, uint32_t sized_for);
int32_t pad_on_set_format(struct rt_pad_context* c, int32_t chan, uint32_t format, int32_t result, uint32_t asked);
#endif
#if defined(RT_PAD_FORM_GAMECUBE) || defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || \
    defined(RT_PAD_FORM_POINTING)
uint32_t pad_on_format_ask(struct rt_pad_context* c, int32_t chan, uint32_t format);
#endif
/* The builds that read Classic Controllers (#658): the GameCube controller
 * choice and the Wii Remote choices. */
#if defined(RT_PAD_FORM_GAMECUBE) || defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || \
    defined(RT_PAD_FORM_POINTING)
#define RT_PAD_CLASSIC_SOURCE 1
static void pad_classic_kpad_poll(struct rt_pad_context* c, struct rtgcwii* w);
static void pad_classic_formats(struct rt_pad_context* c, struct rtgcwii* w);
int32_t pad_replay_format(int32_t chan, uint32_t format);
#ifdef RT_PAD_FORM_GAMECUBE
int32_t pad_classic_format_result(struct rt_pad_context* c, int32_t chan, int32_t result, uint32_t asked,
                                  uint32_t game);
#endif
#endif
#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
#define RT_PAD_FORM_REMOTE 1
static void pad_classic_kpad_enter(struct rt_pad_context* c);
int32_t pad_classic_keeps_read(struct rt_pad_context* c, int32_t chan, uint8_t* status, uint32_t sized_for);
#endif
#ifdef RT_PAD_FORM_GAMECUBE
void pad_classic_wread(struct rt_pad_context* c, int32_t chan, uint8_t* status);
#endif
#ifdef RT_PAD_CLASSIC_SOURCE
void pad_replay_wread(int32_t chan, void* status);
static int pad_classic_hidden(const struct rt_pad_context* c, const struct rtgcwii* w, uint32_t chan);
#endif
/* The stand-in's rumble (#658): WPADControlMotor hooked in every stand-in
 * build but the GameCube controller choice's. */
#ifndef RT_PAD_FORM_GAMECUBE
#define RT_PAD_RUMBLE 1
int32_t pad_on_wpad_motor(struct rt_pad_context* c, int32_t chan, uint32_t command);
/* The game's own WPADControlMotor (pad_entry.S: its first word, then the rest of it). */
void pad_replay_wmotor(int32_t chan, uint32_t command);
static void pad_motor_checks(struct rt_pad_context* c, struct rtgcwii* w, uint32_t t);
#endif
#endif
#endif

/* External interrupts off around the driver: PADRead runs on game
 * threads (some from the SI sampling callback), the replies in the IPC
 * interrupt. */
static uint32_t interrupts_off(void) {
    uint32_t msr;
    __asm__ volatile("mfmsr %0" : "=r"(msr));
    __asm__ volatile("mtmsr %0" : : "r"(msr & ~0x8000u) : "memory");
    return msr;
}

static void interrupts_restore(uint32_t msr) { __asm__ volatile("mtmsr %0" : : "r"(msr) : "memory"); }

static uint32_t now(void) {
    uint32_t tb;
    __asm__ volatile("mftb %0" : "=r"(tb) : : "memory");
    return tb;
}

/* The game's IOS_IoctlAsync (fd, ioctl, in, in length, out, out length,
 * callback, user data) and IOS_IoctlvAsync (fd, ioctl, in count, io
 * count, vectors, callback, user data). */
typedef int32_t (*pad_ioctl_fn)(int32_t fd, uint32_t ioctl, void* in, uint32_t in_len, void* out,
                                uint32_t out_len, uint32_t callback, uint32_t tag);
typedef int32_t (*pad_ioctlv_fn)(int32_t fd, uint32_t ioctl, uint32_t in_count, uint32_t io_count, uint32_t* vec,
                                 uint32_t callback, uint32_t tag);
/* The game's screen-dimming reset for its controller ports: clears a
 * flag the video code checks once a frame, returns 1. */
typedef int32_t (*pad_idle_reset_fn)(void);

/* The game's PADRead only sees pads in the console's own ports, so it
 * never tells the video code that an adapter pad is in use: with the
 * Wii's screen burn-in reduction on, adapter-only play dimmed the screen
 * after five minutes (Project+ on a Wii U, 2610-541). Each change an
 * adapter pad makes is passed on the way PADRead passes its own. */
static void keep_screen_lit(const struct rt_pad_context* c) {
    pad_idle_reset_fn reset = (pad_idle_reset_fn)(uintptr_t)c->idle_reset;
    if (reset != 0) reset();
}

int32_t gcad_env_ioctl(gcad* g, uint32_t tag, uint32_t cmd, void* in, uint32_t in_len, void* out, uint32_t out_len) {
    struct rt_pad_context* c = (struct rt_pad_context*)g->env_ctx;
    pad_ioctl_fn fn = (pad_ioctl_fn)(uintptr_t)c->ioctl_async;
    if (fn == 0) return -1;
    /* Each link's own handle: /dev/usb/hid's, or /dev/usb/ven's for an
     * Xbox 360 pad and its list. */
    return fn(g->fd, cmd, in, in_len, out, out_len, c->complete_entry, tag);
}

int32_t gcad_env_ioctlv(gcad* g, uint32_t tag, uint32_t cmd, void* msg, uint32_t msg_len, void* data,
                        uint32_t data_len, int data_in) {
    struct rt_pad_context* c = (struct rt_pad_context*)g->env_ctx;
    pad_ioctlv_fn fn = (pad_ioctlv_fn)(uintptr_t)c->ioctlv_async;
    /* Each slot its own two vectors, in MEM2 with the rest: the SDK
     * turns them into physical addresses in place, so two requests in
     * flight never share them. The slots using ioctlv are 2, 3 and 4. */
    const uint32_t slot = (tag & 15u) - GCAD_TAG_SETUP;
    uint32_t* vec;
    if (fn == 0 || slot > 2) return -1;
    vec = (uint32_t*)(void*)(g->env + slot * 16u);
    vec[0] = (uint32_t)(uintptr_t)msg;
    vec[1] = msg_len;
    vec[2] = (uint32_t)(uintptr_t)data;
    vec[3] = data_len;
    return fn(g->fd, cmd, data_in ? 2u : 1u, data_in ? 0u : 1u, vec, c->complete_entry, tag);
}

uint32_t gcad_env_address(gcad* g, void* p) {
    (void)g;
    return (uint32_t)(uintptr_t)p;  /* v4 takes the virtual address (wiibrew) */
}

void gcad_env_flush(gcad* g, void* p, uint32_t len) {
    uintptr_t line = (uintptr_t)p & ~(uintptr_t)31u;
    const uintptr_t end = (uintptr_t)p + len;
    (void)g;
    for (; line < end; line += 32u) __asm__ volatile("dcbf 0, %0" : : "r"(line) : "memory");
    __asm__ volatile("sync" : : : "memory");
}

void gcad_env_invalidate(gcad* g, void* p, uint32_t len) {
    /* Only ever on whole buffers of whole lines that the CPU did not
     * write since they went to IOS. */
    uintptr_t line = (uintptr_t)p & ~(uintptr_t)31u;
    const uintptr_t end = (uintptr_t)p + len;
    (void)g;
    for (; line < end; line += 32u) __asm__ volatile("dcbi 0, %0" : : "r"(line) : "memory");
    __asm__ volatile("sync" : : : "memory");
}

void gcad_env_event(gcad* g, uint32_t code, uint32_t a, int32_t b) {
    struct rt_pad_context* c = (struct rt_pad_context*)g->env_ctx;
    typedef void (*diagnostic_fn)(const char*, uint32_t, uint32_t, int32_t);
    const rthid_layout* mapping = g->mapping;
#ifndef GCAD_ADAPTER_ONLY /* that blob has no USB pads, and no rthid.c */
    if (code == GCAD_EV_HID_LIST && g->catalog && g->catalog->count) mapping = rthid_layout_at(g->catalog, 0);
#endif
    if ((code == GCAD_EV_HID_DIAG || code == GCAD_EV_HID_LIST) && c->diagnostic_print && mapping) {
        const uint32_t id = (uint32_t)mapping->vid << 16 | mapping->pid;
        ((diagnostic_fn)(uintptr_t)c->diagnostic_print)(c->diagnostic_format, id, a, b);
    }
}

static gcad* state(struct rt_pad_context* c) {
    gcad* g = (gcad*)(uintptr_t)c->state;
    if (!c->inited) {
        /* Set below once the driver is initialized, which zeroes it. */
        const rtpadcal_table* cal = (const rtpadcal_table*)(uintptr_t)c->cal;
#ifndef GCAD_ADAPTER_ONLY
        if (!(c->flags & RT_PAD_FLAG_ADAPTER_ONLY)) {
            uint8_t* base = (uint8_t*)(void*)g;
            const int dormant = (c->flags & RT_PAD_FLAG_HID_DORMANT) != 0;
            gcad_links_init_ex(g, dormant ? GCAD_DORMANT_BYTES : GCAD_OWNER_BYTES(c->version), dormant,
                               (gcad*)(void*)(base + c->links_at), c->link_count, GCAD_LINK_BYTES,
                               (rthid_catalog*)(void*)(base + c->catalog_at), c, c->fd, c->version, c->ticks_per_ms);
            if (c->known_dev != GCAD_NO_DEVICE) gcad_expect(g, c->known_dev);
            if (c->ven_fd >= 0)
                gcad_ven_init_ex(g, (gcad*)(void*)(base + c->ven_at), GCAD_OWNER_BYTES(5),
                                 (gcad_xbox_layout*)(void*)(base + c->xbox_at), c, c->ven_fd, c->ticks_per_ms);
            g->cal = cal;
            c->inited = 1;
            return g;
        }
#endif
        /* No links, catalog or ven list (none could be used): the
         * driver reads null peers as no other USB pad. The adapter-only
         * blob (GCAD_ADAPTER_ONLY) has only this. */
        gcad_init_bytes(g, GCAD_OWNER_BYTES(c->version), c, c->fd, c->version, c->ticks_per_ms);
        if (c->known_dev != GCAD_NO_DEVICE) gcad_expect(g, c->known_dev);
        g->cal = cal;
        c->inited = 1;
    }
    return g;
}

/* ---- The way back (#224): L, R, Z and Start held on a GameCube pad ---- */

/* A physical address the SDK stored in the block, as the CPU reads it
 * (cached), or 0 for none. The SDK stores only the game's own buffers
 * there (MEM1 or MEM2), and rtleave_save_request reads one only for an
 * open or a /dev/fs change, whose argument is always a buffer. */
static const uint8_t* pad_cached(uint32_t physical) {
    return physical != 0 ? (const uint8_t*)(uintptr_t)(physical | 0x80000000u) : 0;
}

/* Every IOS request the game makes passes here (the SDK's submit
 * routine): a save's is noted. The request's first two arguments as
 * addresses, for rtleave_save_request to read where they are paths. */
void pad_on_submit(struct rt_pad_context* c, const uint32_t* block) {
    const uint32_t address = (uint32_t)(uintptr_t)block;
    /* The game's own memory (MEM1 or MEM2, cached): the block's command
     * word is read back from memory (pad_read_memory_word), where IOS writes
     * its reply. The SDK may never drop its cached copy of the block, so a
     * plain cached read could show the command long after the reply (in
     * Dolphin, Brawl's saves stayed pending until the cap). */
    const int in_game_memory = (address >= 0x80000000u && address < 0x81800000u) ||
                               (address >= 0x90000000u && address < 0x94000000u);
    uint32_t msr;
    uint32_t t;
    if (!rtleave_save_request(block, pad_cached(block[3]), pad_cached(block[4]))) return;
    msr = interrupts_off();
    /* Memory holds the command from now on, before the submit routine's
     * own flush: a read from memory can't see what the block held before. */
    if (in_game_memory) {
        __asm__ volatile("dcbst 0, %0" : : "r"(block) : "memory");
        __asm__ volatile("sync" : : : "memory");
    }
    t = now();
    rtleave_note_save(&c->leave, t);
    /* Anywhere else it can't be read back: counted as overflow instead. */
    rtleave_note_pending(&c->leave, t, in_game_memory ? address : 0, block[0]);
    interrupts_restore(msr);
}

/* A word of the game's memory as memory holds it, not as the CPU's cache
 * may remember it: its cache line is dropped first (dcbf), then read
 * through the same cached address the game uses. Not through the uncached
 * view (`address | 0x40000000`): Cars 2 and other games on its engine
 * replace the Wii's memory mappings with their own and leave that view
 * out, so reading it stopped them with a DSI at their first PADRead (a
 * black screen). dcbf never loses data: a line the SDK has written since is
 * written back, which its own flush would do anyway. */
static uint32_t pad_read_memory_word(uint32_t address) {
    volatile const uint32_t* word = (volatile const uint32_t*)(uintptr_t)address;
    __asm__ volatile("dcbf 0, %0\n\tsync" : : "r"(word) : "memory");
    return *word;
}

/* The pending save requests: each still with IOS, or now over (its
 * command word in memory, pad_read_memory_word, no longer the one
 * submitted). Interrupts off, as at its callers. */
static void pad_check_pending(struct rt_pad_context* c, uint32_t t) {
    uint32_t words[RTLEAVE_PENDING_SLOTS + 1];
    uint32_t i;
    for (i = 0; i <= RTLEAVE_PENDING_SLOTS; ++i) {
        const uint32_t entry = i < RTLEAVE_PENDING_SLOTS ? c->leave.pending[i] : c->leave.newest;
        const uint32_t block = RTLEAVE_PENDING_BLOCK(entry);
        words[i] = block != 0 ? pad_read_memory_word(block) : 0;
    }
    rtleave_pending(&c->leave, t, words);
}

/* The resident runtime's last SD save write (rt_fs_state's last_write,
 * then wrote: RTLEAVE_RESIDENT_WITH_IOS while a write's command is with
 * IOS, or while its savegame engine has a request in hand or queued), with
 * saves on the SD card; nothing otherwise. */
static void pad_resident_write(const struct rt_pad_context* c, int* wrote, uint32_t* last_write) {
    *wrote = 0;
    *last_write = 0;
    if (c->resident_last_write != 0) {
        const volatile uint32_t* w = (const volatile uint32_t*)(uintptr_t)c->resident_last_write;
        *last_write = w[0];
        *wrote = rtleave_resident(w[1], *(const volatile uint32_t*)(uintptr_t)c->resident_busy,
                                  *(const volatile uint32_t*)(uintptr_t)c->resident_queued);
    }
}

/* At each PADRead, the pads as the game will see them (the adapter's
 * filled in): the combo held long enough, with no save being written,
 * asks for the way back. Letting go before a sleep has left takes the
 * ask back, and the hold starts over. The ask notes the thread this
 * PADRead runs on, the one a game whose main thread never sleeps leaves
 * from (rtleave_sleep_leaves). */
#ifndef RT_PAD_NO_HOME
static void pad_home_check(struct rt_pad_context* c, const uint8_t* status, uint32_t t);
#endif

static void pad_leave_check(struct rt_pad_context* c, const uint8_t* status, uint32_t t) {
    int resident_wrote;
    uint32_t resident_last_write;
    const int held = rtleave_held(status);
#ifndef RT_PAD_NO_HOME
    if (c->home_on) {
        /* Saves that end while the HOME Menu is up are noted as they end,
         * not at its first PADRead after, which would make the way back
         * wait one more quiet stretch. */
        if (c->return_to_menu != 0) pad_check_pending(c, t);
        pad_home_check(c, status, t);
        return;
    }
#endif
    if (c->return_to_menu == 0) return;
    if (c->leave_asked == RT_PAD_LEAVE_ASKED && !held) {
        c->leave_asked = 0;
        c->leave_thread = 0;
        c->leave_asked_at = 0;
        rtleave_due(&c->leave, 0, t, 0, 0);  /* resets the hold */
        return;
    }
    if (c->leave_asked) return;
    pad_check_pending(c, t);
    pad_resident_write(c, &resident_wrote, &resident_last_write);
    if (rtleave_due(&c->leave, held, t, resident_wrote, resident_last_write)) {
        c->leave_asked = RT_PAD_LEAVE_ASKED;
        c->leave_thread = *(volatile uint32_t*)(uintptr_t)0x800000E4u;
        c->leave_asked_at = t | 1u;
    }
}

/* OSSleepThread: the game's main thread (the OS's default thread, the
 * oldest live one: the head of the OS's thread list at 0x800000DC; running:
 * 0x800000E4) sleeps every frame. Not 0x800000D8: that is the thread whose
 * floating-point registers were last saved, any thread, or 0. Once the way
 * back is asked, the first such sleep leaves through OSReturnToMenu, as
 * the HOME Menu's Wii Menu button does from the same thread. A game
 * whose main thread never sleeps (N64 Virtual Console) leaves from the
 * pad-reading thread's sleep instead, after RT_PAD_LEAVE_FALLBACK_MS
 * with the ask open (rtleave_sleep_leaves). Once only:
 * OSReturnToMenu writes the System Menu's state files with synchronous
 * calls, whose waits sleep the main thread through here again (in
 * Dolphin, Mario Kart Wii opened state.dat twice and stopped). A save
 * begun since the ask (between the PADRead and this sleep) takes the ask
 * back: the combo, still held, asks again once the save has been quiet.
 * The time and the save times are read with interrupts off, as at
 * PADRead, so a save noted in between can't look newer than the time
 * (the unsigned difference would wrap and read as long quiet). */
#if defined(RT_PAD_STANDIN) && !defined(RT_PAD_NO_HOME)
static void pad_gcwii_read_pads(struct rt_pad_context* c);
/* Whether the game has a connect callback the stand-in tells: KPAD's, or
 * WPAD's own (rtgcwii.h). */
static int pad_can_tell(const struct rt_pad_context* c) {
    return c->kpad_connect != 0 ||
           (c->gcwii != 0 && ((const struct rtgcwii*)(uintptr_t)c->gcwii)->wpad_connect_table != 0);
}
/* Whether the game's sleeps read the pads for it (pad_on_sleep): where its
 * callback is KPAD's or the 2006 WPAD's; where it's the later WPAD's, only
 * while the game is quiet (rtgcwii_quiet_due: a game that reads WPAD every
 * frame never is, and LEGO Star Wars: The Complete Saga stopped at start-up
 * when its sleeps read them, Dolphin 22 Nov; Mario Strikers Charged reads
 * nothing until its callback hears of a controller). */
static int pad_reads_at_sleep(struct rt_pad_context* c) {
    struct rtgcwii* w = (struct rtgcwii*)(uintptr_t)c->gcwii;
    uint32_t msr;
    int due;
    if (c->kpad_connect != 0) return 1;
    if (c->gcwii == 0 || !pad_can_tell(c)) return 0;
    if (!w->wpad_connect_later) return 1;
    msr = interrupts_off();
    due = rtgcwii_quiet_due(w, now(), c->ticks_per_ms);
    interrupts_restore(msr);
    return due;
}
/* The game read a Wii controller itself (a hooked KPAD read, WPADProbe or
 * WPADRead): its sleeps needn't (pad_reads_at_sleep). */
static void pad_gcwii_wii_read(struct rt_pad_context* c) {
    uint32_t msr;
    if (!c->gcwii) return;
    msr = interrupts_off();
    rtgcwii_wii_read((struct rtgcwii*)(uintptr_t)c->gcwii, now());
    interrupts_restore(msr);
}
#endif

uint32_t pad_on_sleep(struct rt_pad_context* c) {
    const uint32_t running = *(volatile uint32_t*)(uintptr_t)0x800000E4u;
    const uint32_t main_thread = *(volatile uint32_t*)(uintptr_t)0x800000DCu;
    int resident_wrote, quiet;
    uint32_t resident_last_write, msr, t;
#if defined(RT_PAD_STANDIN) && !defined(RT_PAD_NO_HOME)
    /* A game that reads nothing until its connect callback hears of a
     * controller (Donkey Kong Country Returns: no PADRead, KPAD read or
     * WPADProbe at its title) never gives the stand-in the read that
     * announces it; its sleeps do (the main loop's every frame, waiting
     * for the retrace), through the same throttle as the reads' (at most
     * every 8 ms, and only while the game's own PADRead hasn't run in
     * 50 ms). The main thread's sleeps only: another thread may be going
     * to sleep inside OSLockMutex or OSReceiveMessage, and a connect
     * callback run there that locks or posts to what it waits on could
     * leave it asleep until its next wake-up (JackW6809 on #651). */
    if (c->gcwii != 0 && running == main_thread && pad_reads_at_sleep(c)) pad_gcwii_read_pads(c);
#ifdef RT_PAD_CLASSIC_SOURCE
    /* A Classic Controller the game no longer reads, through KPAD's read
     * (pad_classic_kpad_poll), once a frame from the main loop's sleep. */
    if (c->gcwii != 0 && running == main_thread) {
        pad_classic_kpad_poll(c, (struct rtgcwii*)(uintptr_t)c->gcwii);
        /* And its format asks, for a game that has stopped its KPAD reads
         * and probes (CodeRabbit CLI). */
        pad_classic_formats(c, (struct rtgcwii*)(uintptr_t)c->gcwii);
    }
#endif
#endif
    if (c->leave_asked != RT_PAD_LEAVE_ASKED) return 0;  /* every sleep: the quick way out */
    msr = interrupts_off();
    /* Again with interrupts off: a PADRead in between (another thread's, or
     * the SI callback's) may have taken the ask back, the combo let go. */
    if (c->leave_asked != RT_PAD_LEAVE_ASKED) {
        interrupts_restore(msr);
        return 0;
    }
    t = now();
    if (!rtleave_sleep_leaves(running, main_thread, c->leave_thread, c->leave_asked_at, t,
                              RT_PAD_LEAVE_FALLBACK_MS * c->ticks_per_ms)) {
        interrupts_restore(msr);
        return 0;
    }
    /* A save this very thread is waiting for sleeps it here: its request
     * is still pending, so this sleep doesn't leave. */
    pad_check_pending(c, t);
    pad_resident_write(c, &resident_wrote, &resident_last_write);
    quiet = rtleave_quiet(&c->leave, t, resident_wrote, resident_last_write);
    c->leave_asked = quiet ? RT_PAD_LEAVE_GONE : 0;
    if (!quiet) {
        c->leave_thread = 0;
        c->leave_asked_at = 0;
    }
    interrupts_restore(msr);
    return quiet ? c->return_to_menu : 0;
}

/* OSSuspendThread(thread): the thread that read the pads at the ask,
 * suspending itself, waits there as in a sleep (Cruis'n USA's pad-reading
 * thread, every frame), so it may leave by pad_on_sleep's rules; any other
 * suspend never does. */
uint32_t pad_on_suspend(struct rt_pad_context* c, uint32_t thread) {
    if (c->leave_asked != RT_PAD_LEAVE_ASKED) return 0;
    if (!rtleave_self_suspend(thread, *(volatile uint32_t*)(uintptr_t)0x800000E4u, c->leave_thread)) return 0;
    return pad_on_sleep(c);
}

#if defined(RT_PAD_STANDIN) && !defined(RT_PAD_NO_HOME)
/* The KPAD read, as the game calls it: a game whose main thread never
 * sleeps (Excite Truck waits for each frame in a loop, Dolphin 23 Nov)
 * leaves from here instead, on the thread that read the pads at the ask,
 * once RT_PAD_LEAVE_FALLBACK_MS has passed with no sleep leaving, and only
 * from a call made with interrupts on (rtleave_read_leaves): like a
 * sleep, a call from the game's own code, where OSReturnToMenu can take
 * over. The same quiet-save rule as pad_on_sleep's. */
static uint32_t pad_leave_from_read(struct rt_pad_context* c) {
    int resident_wrote, quiet, from_thread;
    uint32_t resident_last_write, msr, t, running;
    if (c->leave_asked != RT_PAD_LEAVE_ASKED) return 0;  /* every read: the quick way out */
    /* A fresh sample first, when one is due: a combo let go while the game
     * wasn't polling cancels the ask there (pad_leave_check) before this
     * takes it; one still held leaves as before (CodeRabbit on #616). */
    /* Only from a call made with interrupts on (as the leave itself needs,
     * rtleave_read_leaves): the sample may run the game's PADRead, WPADProbe
     * and connect callbacks, which expect them on (CodeRabbit CLI, #616). */
    __asm__ volatile("mfmsr %0" : "=r"(msr));
    if (c->gcwii && (msr & 0x8000u) != 0) pad_gcwii_read_pads(c);
    msr = interrupts_off();
    t = now();
    /* Interrupts off is fine in the thread's own code: Donkey Kong Country
     * Returns reads its Wii Remotes inside OSDisableInterrupts, and its main
     * thread never sleeps, so this is its only way back (console 28 Nov). */
    running = *(volatile uint32_t*)(uintptr_t)0x800000E4u;
    /* With interrupts off no fresh sample was taken above, so only on a
     * recent one (at most RT_PAD_LEAVE_SAMPLE_MS old): a combo let go is
     * seen there and takes the ask back first (CodeRabbit CLI). */
    from_thread = (msr & 0x8000u) != 0 ||
                  (rtleave_own_context(running, *(volatile uint32_t*)(uintptr_t)0x800000D4u) &&
                   rtleave_sample_fresh(t, c->last_pad_read, RT_PAD_LEAVE_SAMPLE_MS * c->ticks_per_ms));
    if (c->leave_asked != RT_PAD_LEAVE_ASKED ||
        !rtleave_read_leaves(running, c->leave_thread, c->leave_asked_at, t, RT_PAD_LEAVE_FALLBACK_MS * c->ticks_per_ms,
                             from_thread)) {
        interrupts_restore(msr);
        return 0;
    }
    pad_check_pending(c, t);
    pad_resident_write(c, &resident_wrote, &resident_last_write);
    quiet = rtleave_quiet(&c->leave, t, resident_wrote, resident_last_write);
    c->leave_asked = quiet ? RT_PAD_LEAVE_GONE : 0;
    if (!quiet) {
        c->leave_thread = 0;
        c->leave_asked_at = 0;
    }
    interrupts_restore(msr);
    return quiet ? c->return_to_menu : 0;
}

/* Before the game's KPAD read runs: where to leave to instead
 * (pad_leave_from_read), 0: the read runs. */
uint32_t pad_on_kpad_enter(struct rt_pad_context* c) {
    const uint32_t leave = pad_leave_from_read(c);
#ifdef RT_PAD_FORM_REMOTE
    if (leave == 0) pad_classic_kpad_enter(c);
#endif
    return leave;
}
#endif

#ifndef GCAD_PADS_ONLY
/* ---- The game's own Reset (#458) ---- */

/* The card goes on programming the sector after its write is accepted, and
 * the launch that follows ends with IOS being reloaded, which would reset
 * the card: 50 ms of the time base (60.75 MHz) is far longer than a
 * sector takes. */
#define PAD_RESTART_SETTLE_TICKS 3037500u

/* The game's IOS_Ioctlv (fd, ioctl, in count, io count, vectors). */
typedef int32_t (*pad_ioctlv_sync_fn)(int32_t fd, uint32_t ioctl, uint32_t in_count, uint32_t io_count,
                                      struct rtrestart_vector* vec);

static void pad_flush(const void* p, uint32_t len) {
    uintptr_t line = (uintptr_t)p & ~(uintptr_t)31u;
    const uintptr_t end = (uintptr_t)p + len;
    for (; line < end; line += 32u) __asm__ volatile("dcbf 0, %0" : : "r"(line) : "memory");
    __asm__ volatile("sync" : : : "memory");
}

/* One sector of the card, from `sector` (a line-aligned 512 bytes of the
 * block), through the game's own synchronous IOS_Ioctlv. */
static int32_t pad_restart_write(struct rtrestart_block* blk, const uint8_t* sector) {
    const struct rtrestart_state* st = &blk->state;
    struct rtrestart_call call;
    rtrestart_prepare_write(blk, st->sdio_mode, st->lba, sector, &call);
    pad_flush(&blk->request, sizeof(blk->request));
    pad_flush(blk->response, sizeof(blk->response));
    pad_flush(blk->vec, sizeof(blk->vec));
    pad_flush(sector, RTRESTART_SECTOR);
    return ((pad_ioctlv_sync_fn)(uintptr_t)st->ioctlv)((int32_t)st->sdio_fd, call.ioctl, call.in_count,
                                                       call.out_count, blk->vec);
}

static void pad_restart_settle(void) {
    const uint32_t start = now();
    while (now() - start < PAD_RESTART_SETTLE_TICKS) {
    }
}

/* OSRestart(resetCode): the request goes on the card, then the game leaves
 * through its own OSReturnToMenu, which Return to RiftWii points at the
 * channel; RiftWii finds the request there and starts the same game again
 * with the adapter and USB pads. Returns that function's address, or 0 to
 * let the game's own restart go on, as it would without RiftWii: nothing to
 * go by (the loader leaves the Reset alone when the card, the channel or
 * the game's IOS call are missing), a thread that cannot wait for IOS (an
 * interrupt handler: interrupts off), or a write IOS refused. */
uint32_t pad_on_restart(struct rt_pad_context* c) {
    struct rtrestart_block* blk = (struct rtrestart_block*)(uintptr_t)c->restart;
    struct rtrestart_state* st;
    uint32_t msr;
    int32_t result;
    if (blk == 0) return 0;
    st = &blk->state;
    ++st->asked;
    if (st->return_to_menu == 0 || st->lba == 0 || st->ioctlv == 0 || st->refused != 0) return 0;
    __asm__ volatile("mfmsr %0" : "=r"(msr));
    if ((msr & 0x8000u) == 0) return 0;
    result = pad_restart_write(blk, blk->armed);
    if (result < 0) {
        st->result = (uint32_t)result;
        ++st->refused;
        /* In case part of it landed: the game's own restart that follows
         * can take the card down while it still programs this sector. */
        if (pad_restart_write(blk, blk->idle) >= 0) pad_restart_settle();
        return 0;
    }
    ++st->written;
    pad_restart_settle();
    return st->return_to_menu;
}
#endif

#ifndef RT_PAD_NO_HOME
/* ---- The HOME Menu (#224 part 1): the same combo, the game's own menu ---- */

/* The game's own memory, where it keeps its KPAD buffers and its answers. */
static int pad_in_ram(const void* p) {
    const uint32_t a = (uint32_t)(uintptr_t)p;
    return (a >= 0x80000000u && a < 0x81800000u) || (a >= 0x90000000u && a < 0x94000000u);
}

/* Whether `p`, a KPAD read's buffer, lies on the running thread's stack.
 * Decided at the read, while the caller's frame is surely live: a stack
 * buffer is a local of that call (Brawl, Mario Kart Wii and NASCAR Kart
 * Racing pass one, 31 Oct), the game reads it only before the call
 * returns, and afterwards its bytes may be another call's. So it is never
 * kept for a later probe to fill; a buffer in the game's data or heap is.
 * The running thread's OSThread is at 0x800000E4, its stack's top at
 * +0x304 and its bottom at +0x308; with no usable bounds, the 64 KB above
 * this stack pointer (the call chain the read runs in) stands in. */
static int pad_on_running_stack(const void* p) {
    const uint32_t a = (uint32_t)(uintptr_t)p;
    const uint32_t thread = *(volatile uint32_t*)(uintptr_t)0x800000E4u;
    if (pad_in_ram((const void*)(uintptr_t)thread)) {
        const uint32_t top = *(volatile uint32_t*)(uintptr_t)(thread + 0x304u);
        const uint32_t bottom = *(volatile uint32_t*)(uintptr_t)(thread + 0x308u);
        if (pad_in_ram((const void*)(uintptr_t)top) && bottom < top && top - bottom <= 0x100000u)
            return a >= bottom && a < top;
    }
    uint32_t sp;
    __asm__ volatile("mr %0, 1" : "=r"(sp));
    return a >= sp && a - sp <= 0x10000u;
}

static void pad_put32(uint8_t* p, uint32_t v) { *(volatile uint32_t*)(void*)p = v; }

/* KPADStatus's fields, laid out alike from the 2007 SDK (132 bytes) to the
 * 2010 one (240): the Wii Remote's buttons, the device type, the error, the
 * pointer's validity, the data format, then the Classic Controller's
 * buttons, sticks and triggers. */
#define PAD_KPAD_HOLD 0x00u
#define PAD_KPAD_TRIG 0x04u
#define PAD_KPAD_RELEASE 0x08u
#define PAD_KPAD_ACC_Y 0x10u       /* acc: x, y, z from 0x0C */
#define PAD_KPAD_ACC_VALUE 0x18u
#define PAD_KPAD_POS_X 0x20u       /* the pointer: x, y */
#define PAD_KPAD_POS_Y 0x24u
#define PAD_KPAD_HORIZON_X 0x34u
#define PAD_KPAD_VERTICAL_Y 0x54u
#define PAD_FLOAT_ONE 0x3F800000u
#define PAD_FLOAT_MINUS_ONE 0xBF800000u
#define PAD_KPAD_DEV_TYPE 0x5Cu
#define PAD_KPAD_WPAD_ERR 0x5Du
#define PAD_KPAD_DPD_VALID 0x5Eu
#define PAD_KPAD_DATA_FORMAT 0x5Fu
#define PAD_KPAD_CL_HOLD 0x60u
#define PAD_KPAD_CL_AXES 0x6Cu  /* left stick x/y, right stick x/y, L, R: six floats */
#define PAD_KPAD_END 0x84u
/* A 192-byte status (Ghostbusters: The Video Game's KPAD) has 16 bytes more
 * before its extension union: an emulated Nunchuk's stick and acceleration
 * at 0x70, not 0x60 (Dolphin, 8 Dec). With the stand-in's at 0x60 the game
 * read the Nunchuk's acceleration (1.0) as its stick held forward, so the
 * player walked on his own whatever the stick did (console, 8 Dec). */
#define PAD_KPAD_192_BYTES 192u
#define PAD_KPAD_192_EX_SHIFT 16u
/* The status as the union's offsets (PAD_KPAD_CL_* and PAD_KPAD_FS_*)
 * take it: itself, or 16 bytes on in a 192-byte status. */
static uint8_t* pad_ex(uint32_t status_bytes, uint8_t* status) {
    return status_bytes == PAD_KPAD_192_BYTES ? status + PAD_KPAD_192_EX_SHIFT : status;
}
#define PAD_DEV_CLASSIC 2u
/* The permanent stand-in's device as WPADProbe reports it: a Classic
 * Controller, with RT_PAD_FORM_NUNCHUK a Wii Remote with a Nunchuk
 * (WPAD_DEV_FREESTYLE), with RT_PAD_FORM_SIDEWAYS a bare Wii Remote
 * (WPAD_DEV_CORE); and its KPAD data format (with acceleration, the pointer
 * shown by dpd_valid). RT_PAD_FORM_REMOTE: either Wii Remote form. The HOME
 * Menu's stand-in is a Classic Controller in every build, but on a channel
 * one of the Wii Remote forms holds. */
#define PAD_DEV_CORE 0u
#define PAD_DEV_FREESTYLE 1u
#define PAD_FORMAT_CORE_ACC 1u
#define PAD_FORMAT_CORE_ACC_DPD 2u
#define PAD_FORMAT_FREESTYLE_ACC 4u
#define PAD_FORMAT_FREESTYLE_ACC_DPD 5u
#if defined(RT_PAD_FORM_NUNCHUK)
#define PAD_DEV_STANDIN PAD_DEV_FREESTYLE
#define PAD_FORMAT_STANDIN PAD_FORMAT_FREESTYLE_ACC
#define PAD_FORMAT_STANDIN_DPD PAD_FORMAT_FREESTYLE_ACC_DPD  /* with the camera on (KPADEnableDPD sets it) */
#elif defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
#define PAD_DEV_STANDIN PAD_DEV_CORE
#define PAD_FORMAT_STANDIN PAD_FORMAT_CORE_ACC
#define PAD_FORMAT_STANDIN_DPD PAD_FORMAT_CORE_ACC_DPD
#else
#define PAD_DEV_STANDIN PAD_DEV_CLASSIC
#endif
/* The format KPAD reports for a Classic Controller: with the pointer (8)
 * while the HOME Menu is open, without (7) otherwise (seen in Naruto, Mario
 * Kart Wii and Brawl, 23 Oct). A game may check it: Ranger Cross waited
 * forever on a stand-in that reported another format than it asked for. */
#define PAD_FORMAT_CLASSIC 7u
#define PAD_FORMAT_CLASSIC_POINTER 8u

/* KPAD's "both of the pointer's points seen". */
#define PAD_DPD_SEEN 2u

#ifndef RT_PAD_STANDIN
/* The stand-in's status into the game's buffer: a Classic Controller on a
 * Wii Remote, no error. The Remote's own buttons carry the same presses
 * (rthome_remote), and while the HOME Menu is open its pointer is on the
 * screen, for games that look only at the Remote (Bomberman Blast).
 * Interrupts off, at its callers. */
static void pad_home_status(struct rt_pad_context* c, uint8_t* status, uint32_t t) {
    uint32_t hold, trig, release, remote_hold, remote_trig, remote_release, i;
    int32_t axes[6], pointer[2];
    const int menu_open = rthome_menu_open(&c->home);
    rthome_classic(&c->home, t, &hold, &trig, &release, axes);
    rthome_remote(&c->home, &remote_hold, &remote_trig, &remote_release, pointer);
    /* Every field the stand-in doesn't set is 0, as for a still Remote: on
     * its channel the real read found no controller and left the buffer
     * as it was, and Brawl, Mario Kart Wii and NASCAR Kart Racing pass a
     * stack buffer, whose old words would read as motion (CodeRabbit). The
     * status's whole size, as the KPAD read takes it (132 to 240 bytes). */
    for (i = 0; i + 4 <= c->kpad_status_bytes; i += 4) pad_put32(status + i, 0);
    pad_put32(status + PAD_KPAD_HOLD, remote_hold);
    pad_put32(status + PAD_KPAD_TRIG, remote_trig);
    pad_put32(status + PAD_KPAD_RELEASE, remote_release);
    /* The pointer as KPAD gives it, -1 to 1 across the screen (float bits
     * take numerators over RTHOME_AXIS_FULL). */
    pad_put32(status + PAD_KPAD_POS_X, rthome_float_bits(pointer[0] * RTHOME_AXIS_FULL / RTHOME_POINTER_FULL));
    pad_put32(status + PAD_KPAD_POS_Y, rthome_float_bits(pointer[1] * RTHOME_AXIS_FULL / RTHOME_POINTER_FULL));
    /* The Wii Remote lying still, as KPAD reports a real one with a Classic
     * Controller (Mario Kart Wii, Dolphin): gravity along -Y, acceleration
     * 1.0, the horizon and the vertical level. */
    pad_put32(status + PAD_KPAD_ACC_Y, PAD_FLOAT_MINUS_ONE);
    pad_put32(status + PAD_KPAD_ACC_VALUE, PAD_FLOAT_ONE);
    pad_put32(status + PAD_KPAD_HORIZON_X, PAD_FLOAT_ONE);
    pad_put32(status + PAD_KPAD_VERTICAL_Y, PAD_FLOAT_ONE);
    status[PAD_KPAD_DEV_TYPE] = PAD_DEV_CLASSIC;
    status[PAD_KPAD_WPAD_ERR] = 0;
    status[PAD_KPAD_DPD_VALID] = (uint8_t)(menu_open ? PAD_DPD_SEEN : 0u);
    status[PAD_KPAD_DATA_FORMAT] = (uint8_t)(menu_open ? PAD_FORMAT_CLASSIC_POINTER : PAD_FORMAT_CLASSIC);
    status = pad_ex(c->kpad_status_bytes, status);
    pad_put32(status + PAD_KPAD_CL_HOLD, hold);
    pad_put32(status + PAD_KPAD_CL_HOLD + 4, trig);
    pad_put32(status + PAD_KPAD_CL_HOLD + 8, release);
    for (i = 0; i < 6; ++i) pad_put32(status + PAD_KPAD_CL_AXES + 4 * i, rthome_float_bits(axes[i]));
    ++c->home_writes;
}
#else
/* The stand-in's status into the game's buffer: a Classic Controller on a
 * Wii Remote, no error. The Remote's own buttons carry the same presses
 * (rthome_remote), and while the HOME Menu is open its pointer is on the
 * screen, for games that look only at the Remote (Bomberman Blast).
 * Interrupts off, at its callers. */
/* A Classic Controller on a still Wii Remote into the game's KPAD status:
 * the Classic's words and axes, the Remote's own words and pointer. */
struct pad_classic {
    uint32_t hold, trig, release;
    uint32_t remote_hold, remote_trig, remote_release;
    int32_t axes[6], pointer[2];
    int menu_open;
};

static void pad_classic_status(const struct rt_pad_context* c, uint8_t* status, const struct pad_classic* p);

/* The KPAD status's device type, error, pointer flag and data format. The
 * 2007 and later KPAD has them as four bytes at 0x5C; the 2006 one (a
 * 136-byte status: Excite Truck, Marvel Ultimate Alliance) has the device
 * type as a whole word at 0x5C, the pointer flag at 0x84, the error at
 * 0x85 (copied from the WPAD status's) and no data format, with everything
 * else where the later ones have it (Twilight Princess's KPAD read stores
 * them so, and the game drops a sample whose error isn't 0). */
#define PAD_KPAD_2006_BYTES 136u
#define PAD_KPAD_2006_DPD_VALID 0x84u
#define PAD_KPAD_2006_WPAD_ERR 0x85u
static void pad_put_device(const struct rt_pad_context* c, uint8_t* status, uint32_t dev, uint32_t dpd_valid,
                           uint32_t format) {
    if (c->kpad_status_bytes == PAD_KPAD_2006_BYTES) {
        pad_put32(status + PAD_KPAD_DEV_TYPE, dev);
        status[PAD_KPAD_2006_WPAD_ERR] = 0;
        status[PAD_KPAD_2006_DPD_VALID] = (uint8_t)dpd_valid;
        return;
    }
    status[PAD_KPAD_DEV_TYPE] = (uint8_t)dev;
    status[PAD_KPAD_WPAD_ERR] = 0;
    status[PAD_KPAD_DPD_VALID] = (uint8_t)dpd_valid;
    status[PAD_KPAD_DATA_FORMAT] = (uint8_t)format;
}

#ifdef RT_PAD_FORM_REMOTE
/* The pointer shown: the flag alone, in the status's own layout (the HOME
 * Menu's stand-in on a Wii Remote form's channel). */
static void pad_put_dpd_valid(const struct rt_pad_context* c, uint8_t* status, uint32_t dpd_valid) {
    status[c->kpad_status_bytes == PAD_KPAD_2006_BYTES ? PAD_KPAD_2006_DPD_VALID : PAD_KPAD_DPD_VALID] =
        (uint8_t)dpd_valid;
}
#endif
#ifdef RT_PAD_FORM_REMOTE
static void pad_gcwii_home_status(struct rt_pad_context* c, uint8_t* status, const struct pad_classic* p);
/* Whether the HOME Menu's stand-in on `chan` keeps this stand-in's shape:
 * as it was when the stand-in took the channel (w->slot.home_shaped), not as
 * the controllers are now, so a GameCube controller plugged into that port
 * while the HOME Menu is open doesn't turn its Classic Controller into a
 * Wii Remote with no disconnect between (Cake's review of #610). */
static int pad_home_keeps_shape(const struct rt_pad_context* c, uint32_t chan) {
    return c->gcwii && rtgcwii_home_keeps_shape((const struct rtgcwii*)(uintptr_t)c->gcwii, chan);
}

/* The channel the game last heard the HOME Menu's stand-in on, by its own
 * record (kpad_connect_info's told byte), or RTHOME_NO_CHANNEL. */
static uint32_t pad_home_told(const struct rt_pad_context* c) {
    const uint32_t told_byte = (c->kpad_connect_info >> 16) & 0xFFu;
    return c->kpad_connect == 0 || told_byte == 0 ? RTHOME_NO_CHANNEL : told_byte - 1u;
}
#endif

static void pad_home_status(struct rt_pad_context* c, uint8_t* status, uint32_t t) {
    struct pad_classic p;
    p.menu_open = rthome_menu_open(&c->home);
    rthome_classic(&c->home, t, &p.hold, &p.trig, &p.release, p.axes);
    rthome_remote(&c->home, &p.remote_hold, &p.remote_trig, &p.remote_release, p.pointer);
#ifdef RT_PAD_FORM_REMOTE
    /* On its own player's channel (rthome_pads_own) the game knows a Wii
     * Remote with a Nunchuk there: the same shape, not a Classic Controller. */
    if (pad_home_keeps_shape(c, c->home.channel)) {
        pad_gcwii_home_status(c, status, &p);
        ++c->home_writes;
        return;
    }
#endif
    pad_classic_status(c, status, &p);
    ++c->home_writes;
}

/* The channels a GameCube controller stands in on as a Classic Controller
 * (no real controller there): the HOME Menu's stand-in starts on its own
 * player's and takes no other player's (rthome_pads_own). */
static uint32_t pad_gcwii_own(const struct rt_pad_context* c) {
    const struct rtgcwii* w = (const struct rtgcwii*)(uintptr_t)c->gcwii;
    return c->gcwii ? rtslot_standin_slots(&w->slot) : 0u;
}

/* At a KPAD read or WPADProbe, at most every 8 ms (about once a frame): the
 * game's PADRead (through its hook, so the adapter fills it) when the game
 * hasn't called it itself within 50 ms, which a game that reads only KPAD
 * never does (Kamen Rider: Dragon Knight, whose pack did the same; its save
 * screens read no channel 0, so any channel and WPADProbe count), and at
 * the game's sleeps (pad_on_sleep). Interrupts as the caller had them: on
 * at a KPAD read or WPADProbe, off at the sleep VIWaitForRetrace makes
 * (PADRead and WPADProbe turn them off themselves anyway). */
/* The Wii's own GameCube ports, read as the SDK's PAD library would, for a
 * game with no PADRead (rtnative.h). The serial interface sits at
 * 0xCD006400 in Wii mode. Each port is asked directly, one transfer at a
 * time as libogc's SI_Transfer sends one (__si_transfer and
 * __si_completetransfer): the channel's old error bits cleared, the read
 * command in the I/O buffer, the channel and lengths (three bytes out,
 * eight back) with the start bit in the communication register, then a
 * wait of well under a millisecond for the start bit to clear, the error
 * bit checked and the eight bytes taken from the I/O buffer. The serial
 * interface's own polling is turned off once, so nothing else talks to the
 * controllers; on a real Wii it lagged and missed presses however it was
 * set up (29 Nov). No interrupt is asked for. On a Wii U the ports are
 * absent and this never runs (native.on stays 0). */
#define PAD_SI_BASE 0xCD006400u
#define PAD_SI_POLL (PAD_SI_BASE + 0x30u)
#define PAD_SI_COMCSR (PAD_SI_BASE + 0x34u)
#define PAD_SI_SR (PAD_SI_BASE + 0x38u)
#define PAD_SI_IOBUF (PAD_SI_BASE + 0x80u)
#define PAD_SI_COMCSR_TCINT 0x80000000u      /* a transfer finished (written back to clear) */
#define PAD_SI_COMCSR_COMERR 0x20000000u     /* the transfer failed */
#define PAD_SI_COMCSR_RDSTINTMSK 0x08000000u /* kept as it is */
#define PAD_SI_COMCSR_TSTART 0x00000001u
#define PAD_SI_COMCSR_READ ((3u << 16) | (8u << 8))  /* three bytes out, eight back */
#define PAD_SI_SR_ERRORS(chan) (0x0F000000u >> (8u * (chan)))
#define PAD_SI_SR_NO_ANSWER(chan) (0x08000000u >> (8u * (chan)))
/* The Wii's own ports' code is a segment (.seg.native and
 * rtnative.o, pad.ld), left out of a copy where it can't run (native.on 0:
 * a Wii U, a game with its own PADRead, a pack that reads the ports): the
 * extra 2.8 KB at the top of MEM1 left New Super Mario Bros. Wii no room for
 * its HOME Menu (29 Nov). Only pad_gcwii_read_pads calls in, after checking
 * native.on: pad_native_read is one of the calls into a segment the build
 * tool allows (tools/pad_segments.py, its guarded entries; the gesture
 * player's three in runtime/rtshape.c are the others). */
#define PAD_NATIVE_CODE __attribute__((noinline, section(".seg.native")))
PAD_NATIVE_CODE static int pad_si_ask(struct rt_pad_context* c, uint32_t chan, uint32_t command, uint32_t* high,
                                      uint32_t* low) {
    volatile uint32_t* const csr = (volatile uint32_t*)(uintptr_t)PAD_SI_COMCSR;
    volatile uint32_t* const sr = (volatile uint32_t*)(uintptr_t)PAD_SI_SR;
    volatile uint32_t* const io = (volatile uint32_t*)(uintptr_t)PAD_SI_IOBUF;
    uint32_t v, begun, msr;
    /* The check and the start with interrupts off, as libogc's
     * __si_transfer does, so nothing else's transfer starts in between
     * (CodeRabbit CLI). A game with native.on has no PADRead and no other
     * serial interface code: the pad code is the only one using it. */
    msr = interrupts_off();
    if (*csr & PAD_SI_COMCSR_TSTART) {  /* one still running (an earlier one late) */
        interrupts_restore(msr);
        return RTNATIVE_NOT_ASKED;
    }
    *sr = *sr & PAD_SI_SR_ERRORS(chan);
    io[0] = command;
    *csr = (*csr & PAD_SI_COMCSR_RDSTINTMSK) | PAD_SI_COMCSR_TCINT | PAD_SI_COMCSR_READ | (chan << 1) | PAD_SI_COMCSR_TSTART;
    interrupts_restore(msr);
    begun = now();
    while (*csr & PAD_SI_COMCSR_TSTART) {
        /* A transfer takes a fraction of a millisecond; one still going
         * after two is left to finish, its answer unused: the next read
         * finds it done (or skips that port while it isn't) and asks
         * again, for the controller as it is by then. */
        if (now() - begun > 2u * c->ticks_per_ms) return RTNATIVE_NOT_ASKED;
    }
    v = *csr;
    *csr = (v & PAD_SI_COMCSR_RDSTINTMSK) | PAD_SI_COMCSR_TCINT;
    if (v & PAD_SI_COMCSR_COMERR) {
        const uint32_t errors = *sr & PAD_SI_SR_ERRORS(chan);
        *sr = errors;
        return (errors & PAD_SI_SR_NO_ANSWER(chan)) ? RTNATIVE_NO_ANSWER : RTNATIVE_NOT_ASKED;
    }
    *high = io[0];
    *low = io[1];
    return RTNATIVE_ANSWERED;
}

PAD_NATIVE_CODE static void pad_native_read(struct rt_pad_context* c, struct rtgcwii* w, uint8_t* status) {
    struct rtnative* n = &w->native;
    uint32_t i;
    int moved = 0;
    const uint32_t t = now();
    if (!n->polling) {
        *(volatile uint32_t*)(uintptr_t)PAD_SI_POLL = RTNATIVE_SIPOLL_OFF;
        n->polling = 1;
    }
    for (i = 0; i < RTNATIVE_PORTS && i < GCAD_PORTS; ++i) {
        uint32_t high = 0, low = 0;
        int result = RTNATIVE_NOT_ASKED;
        /* The read command carries the port's motor (the stand-in's rumble). */
        if (rtnative_ask(n, i, t, c->ticks_per_ms)) result = pad_si_ask(c, i, rtnative_command(n, i), &high, &low);
        uint8_t* const out = status + i * PAD_STATUS_BYTES;
        uint32_t k;
        rtnative_take(n, i, result, high, low, t);
        if (result == RTNATIVE_NOT_ASKED && ((n->has_status >> i) & 1u)) {
            /* Nothing new from this port: its last status again. */
            for (k = 0; k < RTNATIVE_STATUS_BYTES; ++k) out[k] = n->status[i][k];
            continue;
        }
        if (rtnative_port(&n->port[i], n->high[i], n->low[i], t, c->ticks_per_ms, out) & RTNATIVE_MOVED) moved = 1;
        for (k = 0; k < RTNATIVE_STATUS_BYTES; ++k) n->status[i][k] = out[k];
        n->has_status |= 1u << i;
    }
    /* A player on the Wii's own ports keeps the screen lit, as one on the
     * adapter does in pad_on_read. */
    if (moved) keep_screen_lit(c);
}

static void pad_gcwii_read_pads(struct rt_pad_context* c) {
    struct rtgcwii* w = (struct rtgcwii*)(uintptr_t)c->gcwii;
    uint32_t msr, i;
    int read;
    /* A real Wii Remote that took a channel is checked now and then with
     * the game's own WPADProbe (its original, through the hook's replay),
     * so one that turned off gives the channel back even in a game that
     * stops reading a channel its library reported gone, whose hooked
     * reads and probes then never come (rtgcwii_real_check_due). At a
     * sleep too, with interrupts off: a game that stops reading controllers
     * altogether leaves only its sleeps (CodeRabbit on #609), and WPADProbe
     * turns interrupts off itself and puts them back as they were, with no
     * wait (the SDK's: OSDisableInterrupts, the channel's state,
     * OSRestoreInterrupts), so it may run with them off. */
    msr = interrupts_off();
    read = rtgcwii_real_check_due(w, now(), c->ticks_per_ms);
    interrupts_restore(msr);
    if (read) {
        for (i = 0; i < RTGCWII_CHANNELS; ++i) {
            uint32_t type = 0;
            int32_t result;
            uint32_t begun;
            msr = interrupts_off();
            if (rtslot_owner(&w->slot, i, RTSLOT_NO_SLOT) != RTSLOT_REAL) {
                interrupts_restore(msr);
                continue;
            }
            begun = rtslot_recheck_begin(&w->slot, i);
            interrupts_restore(msr);
            result = pad_replay_probe((int32_t)i, &type);
            msr = interrupts_off();
#ifdef RT_PAD_CLASSIC_SOURCE
            /* A Wii Remote whose Classic Controller has since turned up,
             * hiding it from the game, is no real Wii Remote of the game's
             * any more: the recheck doesn't keep it one, or it would keep
             * the number from whoever plays as it (CodeRabbit on #670). */
            if (result == 0 && pad_classic_hidden(c, w, i)) result = -1; /* WPAD_ERR_NO_CONTROLLER */
#endif
            rtslot_rechecked(&w->slot, i, result, begun);
            interrupts_restore(msr);
        }
    }
    msr = interrupts_off();
    read = rtgcwii_should_read(w, now(), c->ticks_per_ms);
    if (read) w->reading = 1;
    interrupts_restore(msr);
    if (!read) return;
    if (c->pad_read != 0) {
        ((uint32_t(*)(uint8_t*))(uintptr_t)c->pad_read)(c->pad_scratch);
    } else {
        /* A game with no PADRead at all (#587's question 4: LEGO Star Wars
         * III, Batman): the hook's own side is run as PADRead would be, the
         * Wii's own ports read by the pad code itself (pad_native_read: no
         * controller in any of them on a Wii U), and the adapter fills the
         * ports with none as it would. */
        for (i = 0; i < sizeof(c->pad_scratch); ++i) c->pad_scratch[i] = 0;
        for (i = 0; i < GCAD_PORTS; ++i) c->pad_scratch[i * PAD_STATUS_BYTES + 10] = 0xFF;  /* no controller */
        /* Not in the copy unless it can run (PAD_NATIVE_CODE). */
        if (w->native.on) pad_native_read(c, w, c->pad_scratch);
        (void)pad_on_read(c, c->pad_scratch, 0);
    }
    w->reading = 0;
}

#ifdef RT_PAD_FORM_REMOTE
/* KPADStatus beyond the Classic form's offsets: the Wii Remote's whole
 * acceleration and its speed, the distance, and the Nunchuk's stick and
 * acceleration (WPAD's FS fields, in the union the Classic's use). */
#define PAD_KPAD_ACC_X 0x0Cu
#define PAD_KPAD_ACC_SPEED 0x1Cu
#define PAD_KPAD_DIST 0x48u
#define PAD_KPAD_FS_STICK 0x60u
#define PAD_KPAD_FS_ACC 0x68u
#define PAD_KPAD_FS_ACC_VALUE 0x74u
#define PAD_KPAD_FS_ACC_SPEED 0x78u
#define PAD_DIST_AT_REST 498  /* 1.947 over RTHOME_AXIS_FULL, as Dolphin's emulated Remote gives it */

/* The permanent stand-in's status on `chan`: a Wii Remote with a Nunchuk
 * (rtgcwii_nunchuk), its stick, both accelerometers (still, or the Wii
 * Remote shaking while X is held) and the pointer, shown while the game
 * has the camera on (or has no switch for it) and for a while after the
 * C-stick moves it; or a sideways Wii Remote (rtgcwii_sideways), tilted or
 * shaking, with the camera on its pointer, shown while L's switch has it
 * on or just after the C-stick moved it. Every other field 0, as
 * pad_classic_status. */
/* KPAD's camera switch for `chan`, as the game set it, noted in the
 * stand-in (rtgcwii_camera): before the KPAD status and the raw status
 * alike, so their format doesn't depend on which the game reads first
 * (CodeRabbit on #610). */
static void pad_gcwii_camera_now(struct rt_pad_context* c, uint32_t chan) {
    struct rtgcwii* w = (struct rtgcwii*)(uintptr_t)c->gcwii;
    if (w->kpad_dpd != 0 && chan < RTGCWII_CHANNELS) {
        const uint8_t* wants = (const uint8_t*)(uintptr_t)(w->kpad_dpd + chan * w->kpad_dpd_stride + w->kpad_dpd_offset);
        if (pad_in_ram(wants)) {
            /* On with KPAD's switch or with the camera in the WPAD format the
             * game asked for, the rule rtgcwii_report uses, so a KPAD read
             * and a WPAD report see the same camera (CodeRabbit on #650). */
            rtgcwii_camera(w, chan, *(const volatile uint8_t*)wants || rtdeliver_format_has_camera(w->format[chan]));
            return;
        }
    }
#if defined(RT_PAD_FORM_POINTING) || defined(RT_PAD_FORM_NUNCHUK)
    /* KPAD's camera switch not found, or this channel's isn't in RAM: a
     * pointing game wants its pointer, so the camera counts as on. So does
     * a Wii Remote + Nunchuk game's: the 2006 KPAD has no switch (its
     * camera works whenever the game's data format has it), and Red Steel's
     * fish, Rayman Raving Rabbids' profile list and Trauma Center: Second
     * Opinion's sutures need the pointer to stay where the C-stick left it,
     * not to go 2 s after (the new-games sweep, 26 Nov). The sideways form
     * keeps its tilt. */
    rtgcwii_camera(w, chan, 1u);
#else
    /* No switch to read: the WPAD format the game asked for decides, as in
     * a WPAD report (CodeRabbit on #616). */
    if (chan < RTGCWII_CHANNELS) rtgcwii_camera(w, chan, rtdeliver_format_has_camera(w->format[chan]));
#endif
}

static void pad_gcwii_status(struct rt_pad_context* c, uint32_t chan, uint8_t* status, uint32_t takes) {
    struct rtgcwii* w = (struct rtgcwii*)(uintptr_t)c->gcwii;
    struct rtshape_out f;
    uint32_t i;
    pad_gcwii_camera_now(c, chan);
    rtgcwii_wii_remote(w, chan, now(), &f, takes);
    for (i = 0; i + 4 <= c->kpad_status_bytes; i += 4) pad_put32(status + i, 0);
    pad_put32(status + PAD_KPAD_HOLD, f.hold);
    pad_put32(status + PAD_KPAD_TRIG, f.trig);
    pad_put32(status + PAD_KPAD_RELEASE, f.release);
    for (i = 0; i < 3; ++i) pad_put32(status + PAD_KPAD_ACC_X + 4 * i, rtgcwii_float_bits(f.acc[i]));
    pad_put32(status + PAD_KPAD_ACC_VALUE, rtgcwii_float_bits(f.acc_value));
    pad_put32(status + PAD_KPAD_ACC_SPEED, rtgcwii_float_bits(f.acc_speed));
    pad_put32(status + PAD_KPAD_POS_X, rthome_float_bits(f.pointer[0] * RTHOME_AXIS_FULL / RTHOME_POINTER_FULL));
    pad_put32(status + PAD_KPAD_POS_Y, rthome_float_bits(f.pointer[1] * RTHOME_AXIS_FULL / RTHOME_POINTER_FULL));
#ifdef RT_PAD_FORM_POINTING
    /* The pointing form's horizon turns with its roll (rtshape_pointing). */
    pad_put32(status + PAD_KPAD_HORIZON_X, rthome_float_bits(f.horizon[0]));
    pad_put32(status + PAD_KPAD_HORIZON_X + 4, rthome_float_bits(f.horizon[1]));
#else
    pad_put32(status + PAD_KPAD_HORIZON_X, PAD_FLOAT_ONE);
#endif
    pad_put32(status + PAD_KPAD_DIST, rtgcwii_float_bits(PAD_DIST_AT_REST));
    if (c->kpad_status_bytes == PAD_KPAD_2006_BYTES) {
        /* The 2006 status has no acc_vertical (its games read acc: Excite
         * Truck's steering); its word here stays as before. */
        pad_put32(status + PAD_KPAD_VERTICAL_Y, PAD_FLOAT_ONE);
    } else {
        /* acc_vertical, cos then sin, turning with the tilt (rtshape_vertical):
         * New Super Mario Bros. Wii's tilting platforms read it, not acc. */
        pad_put32(status + PAD_KPAD_VERTICAL_Y, rthome_float_bits(f.vertical[0]));
        pad_put32(status + PAD_KPAD_VERTICAL_Y + 4, rthome_float_bits(f.vertical[1]));
    }
    /* The camera's format only while the stand-in is on there, as the
     * unified report has it (a HOME claim kept after its GameCube controller
     * left; CodeRabbit, fork #23). */
    pad_put_device(c, status, PAD_DEV_STANDIN, f.pointer_shown ? PAD_DPD_SEEN : 0u,
                   rtslot_on(&w->slot, chan) && ((w->shape.camera >> chan) & 1u) ? PAD_FORMAT_STANDIN_DPD
                                                                                  : PAD_FORMAT_STANDIN);
#ifdef RT_PAD_FORM_NUNCHUK
    status = pad_ex(c->kpad_status_bytes, status);
    pad_put32(status + PAD_KPAD_FS_STICK, rthome_float_bits(f.stick[0]));
    pad_put32(status + PAD_KPAD_FS_STICK + 4, rthome_float_bits(f.stick[1]));
    for (i = 0; i < 3; ++i) pad_put32(status + PAD_KPAD_FS_ACC + 4 * i, rtgcwii_float_bits(f.fs_acc[i]));
    pad_put32(status + PAD_KPAD_FS_ACC_VALUE, rtgcwii_float_bits(f.fs_acc_value));
    pad_put32(status + PAD_KPAD_FS_ACC_SPEED, rtgcwii_float_bits(f.fs_acc_speed));
#endif
}

/* The HOME Menu's stand-in on a channel this stand-in holds: the game knows
 * a Wii Remote (with a Nunchuk, or sideways) there, so the status keeps that shape
 * (pad_gcwii_status) and carries the HOME stand-in's Wii Remote words (its
 * HOME press, then the menu's buttons) and, while the menu is open, its
 * pointer; the Nunchuk's stick rests. Interrupts off, at its callers. */
static void pad_gcwii_home_status(struct rt_pad_context* c, uint8_t* status, const struct pad_classic* p) {
    /* The shape only: the controller's own buttons aren't the game's while
     * the HOME stand-in is, so a press under it (L held as the menu
     * closes) is still new at the game's next read. */
    const uint32_t chan = c->home.channel;
    pad_gcwii_status(c, chan, status, RTGCWII_TAKE_STEP);
    pad_put32(status + PAD_KPAD_HOLD, p->remote_hold);
    pad_put32(status + PAD_KPAD_TRIG, p->remote_trig);
    pad_put32(status + PAD_KPAD_RELEASE, p->remote_release);
#ifdef RT_PAD_FORM_NUNCHUK
    pad_put32(pad_ex(c->kpad_status_bytes, status) + PAD_KPAD_FS_STICK, 0);
    pad_put32(pad_ex(c->kpad_status_bytes, status) + PAD_KPAD_FS_STICK + 4, 0);
#endif
    if (p->menu_open) {
        pad_put32(status + PAD_KPAD_POS_X, rthome_float_bits(p->pointer[0] * RTHOME_AXIS_FULL / RTHOME_POINTER_FULL));
        pad_put32(status + PAD_KPAD_POS_Y, rthome_float_bits(p->pointer[1] * RTHOME_AXIS_FULL / RTHOME_POINTER_FULL));
        pad_put_dpd_valid(c, status, PAD_DPD_SEEN);
        /* The HOME Menu's pointer comes in the camera's format, as the raw
         * status gives it (CodeRabbit on #610); the 2006 status has no
         * format byte. */
        if (c->kpad_status_bytes != PAD_KPAD_2006_BYTES) status[PAD_KPAD_DATA_FORMAT] = PAD_FORMAT_STANDIN_DPD;
    }
}
#else
#if GCAD_EXTRAS
/* A USB pad's own HOME (the only HOME this stand-in's Classic Controller
 * gets) as the Wii Remote's HOME too: a game that reads only the Wii Remote
 * still opens its HOME Menu with it, as a player could press both on real
 * ones (Grant, 12 Dec). pad_home_check leaves such a pad out of the combo. */
static uint32_t pad_cl_home_as_remote(uint32_t classic) { return classic & RTHOME_CL_HOME ? RTHOME_WR_HOME : 0u; }
#endif
/* The permanent stand-in's status on `chan` (rtgcwii.h): the Classic
 * Controller alone but for HOME (pad_cl_home_as_remote), the Wii Remote's
 * other buttons and its pointer at rest. */
static void pad_gcwii_status(struct rt_pad_context* c, uint32_t chan, uint8_t* status, uint32_t takes) {
    struct pad_classic p;
    uint32_t i;
    (void)takes;  /* the Classic Controller's KPAD read takes its words; it has no shake */
    rtgcwii_classic((struct rtgcwii*)(uintptr_t)c->gcwii, chan, &p.hold, &p.trig, &p.release, p.axes);
#if GCAD_EXTRAS
    p.remote_hold = pad_cl_home_as_remote(p.hold);
    p.remote_trig = pad_cl_home_as_remote(p.trig);
    p.remote_release = pad_cl_home_as_remote(p.release);
#else
    p.remote_hold = p.remote_trig = p.remote_release = 0;
#endif
    for (i = 0; i < 2; ++i) p.pointer[i] = 0;
    p.menu_open = 0;
    pad_classic_status(c, status, &p);
}
#endif

static void pad_classic_status(const struct rt_pad_context* c, uint8_t* status, const struct pad_classic* p) {
    uint32_t i;
    /* Every field the stand-in doesn't set is 0, as for a still Remote: on
     * its channel the real read found no controller and left the buffer
     * as it was, and Brawl, Mario Kart Wii and NASCAR Kart Racing pass a
     * stack buffer, whose old words would read as motion (CodeRabbit). The
     * status's whole size, as the KPAD read takes it (132 to 240 bytes). */
    for (i = 0; i + 4 <= c->kpad_status_bytes; i += 4) pad_put32(status + i, 0);
    pad_put32(status + PAD_KPAD_HOLD, p->remote_hold);
    pad_put32(status + PAD_KPAD_TRIG, p->remote_trig);
    pad_put32(status + PAD_KPAD_RELEASE, p->remote_release);
    /* The pointer as KPAD gives it, -1 to 1 across the screen (float bits
     * take numerators over RTHOME_AXIS_FULL). */
    pad_put32(status + PAD_KPAD_POS_X, rthome_float_bits(p->pointer[0] * RTHOME_AXIS_FULL / RTHOME_POINTER_FULL));
    pad_put32(status + PAD_KPAD_POS_Y, rthome_float_bits(p->pointer[1] * RTHOME_AXIS_FULL / RTHOME_POINTER_FULL));
    /* The Wii Remote lying still, as KPAD reports a real one with a Classic
     * Controller (Mario Kart Wii, Dolphin): gravity along -Y, acceleration
     * 1.0, the horizon and the vertical level. */
    pad_put32(status + PAD_KPAD_ACC_Y, PAD_FLOAT_MINUS_ONE);
    pad_put32(status + PAD_KPAD_ACC_VALUE, PAD_FLOAT_ONE);
    pad_put32(status + PAD_KPAD_HORIZON_X, PAD_FLOAT_ONE);
    pad_put32(status + PAD_KPAD_VERTICAL_Y, PAD_FLOAT_ONE);
    pad_put_device(c, status, PAD_DEV_CLASSIC, p->menu_open ? PAD_DPD_SEEN : 0u,
                   p->menu_open ? PAD_FORMAT_CLASSIC_POINTER : PAD_FORMAT_CLASSIC);
    status = pad_ex(c->kpad_status_bytes, status);
    pad_put32(status + PAD_KPAD_CL_HOLD, p->hold);
    pad_put32(status + PAD_KPAD_CL_HOLD + 4, p->trig);
    pad_put32(status + PAD_KPAD_CL_HOLD + 8, p->release);
    for (i = 0; i < 6; ++i) pad_put32(status + PAD_KPAD_CL_AXES + 4 * i, rthome_float_bits(p->axes[i]));
}
#endif

#ifdef RT_PAD_STANDIN
/* Channels the combo's stand-in may not take: a real Wii Remote's, and in
 * the GameCube controller choice one a Classic Controller plays from, which
 * the game is shown empty (CodeRabbit CLI: a GameCube controller's combo
 * there had its menu follow the Classic Controller's port). */
static uint32_t pad_home_taken(const struct rt_pad_context* c) {
    const struct rtgcwii* w = (const struct rtgcwii*)(uintptr_t)c->gcwii;
    if (!w) return 0;
#ifdef RT_PAD_FORM_GAMECUBE
    return w->slot.real | w->classic.playing | w->classic.present;
#else
    return w->slot.real;
#endif
}
#endif

/* At each PADRead, in place of the way back: the combo starts the stand-in
 * (rthome_pads). Each stand-in's end is judged (rthome_keep): in a game that
 * can't take one (it never read it, or read it and opened no menu twice in
 * a row) the combo is the way back from then on, where the way back is in,
 * so no game loses the way back it has without part 1. */
/* home_judged: a stand-in the combo started, not judged yet; judged; one a
 * Classic Controller's HOME started (pad_classic_home), not judged yet. */
#define PAD_JUDGE_COMBO 0u
#define PAD_JUDGE_DONE 1u
#define PAD_JUDGE_CLASSIC 2u

/* The stand-in's end judged, once, whichever hook saw it end; nonzero when
 * that turned the HOME Menu by the controller off. */
static int pad_home_judge(struct rt_pad_context* c, const uint8_t* status, uint32_t t) {
    const uint32_t started = c->home_judged;
    const uint32_t port = c->home.port;
    const uint8_t* s = status + (port & (RTLEAVE_PADS - 1u)) * RTLEAVE_STATUS_BYTES;
    if (c->home.phase != RTHOME_DONE || started == PAD_JUDGE_DONE) return 0;
    c->home_judged = PAD_JUDGE_DONE;
    if (rthome_keep(&c->home, c->home_writes != 0) || c->return_to_menu == 0) return 0;
    c->home_on = 0;
    /* The combo that started this stand-in still held now, on its own port
     * and never let go since (rthome keeps the buttons held at the press
     * that haven't been let go, `stale`), with the stand-in's press and the
     * game's time to open its menu over and nothing opened: this same hold
     * is the way back, through rtleave_due's save rules as usual. Let go,
     * it is not; a refusal the game gives only now and then (an intro, a
     * save) never leaves on its own. A combo on another port, or pressed
     * again, is newly pressed and times its own hold; so does any combo
     * after a stand-in a Classic Controller's HOME started, which had none
     * (CodeRabbit on #670). */
    if (started == PAD_JUDGE_COMBO && port < RTLEAVE_PADS && (c->home.stale & RTLEAVE_BUTTONS) == RTLEAVE_BUTTONS &&
        (int8_t)s[10] == 0 && ((((uint32_t)s[0] << 8) | s[1]) & RTLEAVE_BUTTONS) == RTLEAVE_BUTTONS)
        rtleave_held_through(&c->leave, t);
    return 1;
}

static void pad_home_check(struct rt_pad_context* c, const uint8_t* status, uint32_t t) {
    const uint32_t before = c->home.phase;
    (void)rthome_stand_in(&c->home, t);
    if (pad_home_judge(c, status, t)) return;
#ifdef RT_PAD_STANDIN
    {
        const uint32_t own = pad_gcwii_own(c), taken = pad_home_taken(c);
        uint32_t map = RTHOME_PORT_MAP_SAME;
#if RTGCWII_USB_ONLY || (GCAD_EXTRAS && !defined(GCAD_ADAPTER_ONLY))
        const struct rtgcwii* w = (const struct rtgcwii*)(uintptr_t)c->gcwii;
        uint32_t ch;
#endif
#if RTGCWII_USB_ONLY
        /* Default's USB pads play numbers apart from their ports: the combo
         * on a USB pad's port starts the HOME Menu on the number that pad
         * plays, and on any other port (the adapter's controllers) on a free
         * one, never a player's (CodeRabbit). */
        if (w && w->usb_only) {
            map = RTHOME_PORT_MAP_NONE;
            for (ch = 0; ch < RTGCWII_CHANNELS; ++ch) {
                const uint32_t port = rtgcwii_usb_port(w, ch);
                if (port < RTGCWII_CHANNELS) map = (map & ~(0xFu << (port * 4u))) | (ch << (port * 4u));
            }
        }
#endif
#if GCAD_EXTRAS && !defined(GCAD_ADAPTER_ONLY) /* the adapter-only blob has no USB pads */
        /* A USB pad with a HOME button of its own, played by a stand-in:
         * that HOME opens the HOME Menu (as a Classic Controller's, the Wii
         * Remote's too: pad_cl_home_as_remote, so in a game that reads only
         * the Wii Remote as well), so the combo on its port doesn't (Grant,
         * 12 Dec: on a DualSense as a Classic Controller, both did).
         * A port whose pad plays no stand-in keeps it, as a GameCube
         * controller's. */
        for (ch = 0; w && ch < RTGCWII_CHANNELS; ++ch) {
            const uint32_t plays = (map >> (ch * 4u)) & 0xFu;  /* `ch` is a port here */
            if (plays < RTGCWII_CHANNELS && ((own >> plays) & 1u) && (w->extra[ch] & GCAD_EXTRA_HAS_HOME))
                map = (map & ~(0xFu << (ch * 4u))) | (RTHOME_PORT_NO_COMBO << (ch * 4u));
        }
#endif
        rthome_pads_map(&c->home, status, t, own, taken, map);
    }
#else
    rthome_pads(&c->home, status, t);
#endif
    if (c->home.phase == RTHOME_PRESSING && before == RTHOME_IDLE) {
        c->home_writes = 0;
        c->home_buffer = 0;
        c->home_fresh = 0;
        c->home_judged = PAD_JUDGE_COMBO;
#ifdef RT_PAD_FORM_REMOTE
        /* The shape it takes the channel in stays its own until it next
         * takes one (rtgcwii_home_took: the channels the game knows as this
         * stand-in's, rtgcwii_shaped, held now or told of and not yet told gone). */
        if (c->gcwii) rtgcwii_home_took((struct rtgcwii*)(uintptr_t)c->gcwii, c->home.channel);
#endif
    }
}

/* The KPAD read: on the stand-in's channel the newest status is the
 * stand-in's, and there is one. */
#ifndef RT_PAD_STANDIN
int32_t pad_on_kpad(struct rt_pad_context* c, int32_t chan, uint8_t* status, int32_t result, int32_t* error) {
    uint32_t msr, t, stand_in;
    if (!c->home_on) return result;
    msr = interrupts_off();
    t = now();
    stand_in = rthome_stand_in(&c->home, t);
    if (stand_in == RTHOME_NO_CHANNEL || (uint32_t)chan != stand_in || !pad_in_ram(status) ||
        c->kpad_status_bytes < PAD_KPAD_END) {
        interrupts_restore(msr);
        return result;
    }
    pad_home_status(c, status, t);
    c->home_buffer = pad_on_running_stack(status) ? 0u : (uint32_t)(uintptr_t)status;
    c->home_fresh = 1;
    if (c->kpad_takes_error && pad_in_ram(error)) *error = 0;
    interrupts_restore(msr);
    return 1;
}
#else
/* Who holds `chan` at `t`: rtslot's one decision (a real controller, then
 * the HOME Menu's stand-in on its own slot, then the permanent stand-in).
 * In a build with the HOME Menu's stand-in only, its slot or nobody. */
static enum rtslot_owner pad_owner(struct rt_pad_context* c, uint32_t chan, uint32_t t) {
    const uint32_t home = c->home_on ? rthome_stand_in(&c->home, t) : RTHOME_NO_CHANNEL;
    if (c->gcwii) return rtslot_owner(&((const struct rtgcwii*)(uintptr_t)c->gcwii)->slot, chan, home);
    return home != RTHOME_NO_CHANNEL && chan == home ? RTSLOT_HOME : RTSLOT_NOBODY;
}

#ifdef RT_PAD_CLASSIC_SOURCE
/* Classic Controllers in the "Controllers act as" choices (#658), read from
 * WPAD itself (pad_classic_poll). In the Wii Remote choices each one plays
 * as its own Wii Remote in the choice's shape, laid out as a GameCube
 * controller (pad_classic_merge), and the game is shown the stand-in there,
 * not the Classic Controller (pad_classic_hidden).
 *
 * The "GameCube controller" choice (#658): a real Classic Controller
 * plays as the GameCube controller in the first free port (rtsrc.h), fed to
 * the game's PADRead as the adapter's controllers are. The GameCube
 * controllers themselves stay GameCube controllers (none stands in for a
 * Wii controller in this build).
 *
 * Who holds the channel: the game is shown nothing there (Grant, 30 Nov),
 * so each person is one player, the GameCube controller, as a game that
 * takes a Classic Controller shows one player and not the Wii Remote
 * besides (pad_classic_hidden). The Classic Controller's HOME opens the
 * game's HOME Menu through the HOME Menu's stand-in on that channel
 * (pad_classic_home); it has no combo. Where the HOME Menu by the
 * controller isn't in, the Wii Remote stays the game's, with the Classic
 * Controller's part of its status taken away (a game that reads both kinds,
 * Mario Kart Wii or Brawl, doesn't get one player twice) and its HOME given
 * as the Wii Remote's own, so the game's HOME Menu still opens; while that
 * menu runs, the Classic Controller is shown as it is, so its buttons work
 * the menu. */
#define PAD_CLASSIC_GRACE_MS 100u   /* no KPAD sample for this long: the Classic Controller's buttons let go */
#define PAD_CLASSIC_GONE_MS 250u    /* WPAD reporting no Classic Controller for this long: taken off */
#define PAD_WPAD_NO_CONTROLLER (-1) /* WPAD_ERR_NO_CONTROLLER */
#define PAD_DEV_WORKING_OUT 250u    /* WPAD's device types from here up: not a device yet (unknown, not found, ...) */
/* The Classic Controller's data formats (6 to 8: buttons, with acceleration,
 * with the camera too) are the bare Wii Remote's (0 to 2) plus 6. */
#define PAD_FORMAT_CLASSIC_FIRST 6u
#define PAD_FORMAT_CLASSIC_LAST 8u
/* KPADGetUnifiedWpadStatus's raw status (rthome.c's layout): the Wii
 * Remote's buttons at 0, the device at 40, then the Classic Controller's
 * buttons, sticks and triggers from 42 to 53; the data format is the
 * entry's last-but-one byte. */
#define PAD_RAW_DEV 40u
#define PAD_RAW_CL_FIRST 42u
#define PAD_RAW_CL_END 54u

static uint32_t pad_get32(const uint8_t* p) { return *(const volatile uint32_t*)(const void*)p; }

/* The game's HOME Menu runs: HBMCalc seen within the HOME Menu's linger
 * (pad_on_menu notes it only where the HOME Menu's hooks went in), and
 * not a frame already seen past it (rthome_stand_in, at each PADRead and
 * probe), so the time base's wrap can't bring the menu back for a moment
 * (KakarottoCake on #725). For the Classic Controllers' checks and the
 * stand-ins' HOME Menu pointer (rtshape.menu) alike. */
static int pad_classic_menu_runs(const struct rt_pad_context* c, uint32_t t) {
    return rthome_menu_runs(&c->home, t, c->home.linger);
}

#ifdef RT_PAD_FORM_GAMECUBE
static uint8_t pad_classic_format(uint8_t format) {
    return (uint8_t)(format >= PAD_FORMAT_CLASSIC_FIRST && format <= PAD_FORMAT_CLASSIC_LAST
                         ? format - PAD_FORMAT_CLASSIC_FIRST
                         : format);
}

/* One KPAD status with a Classic Controller as the bare Wii Remote's: the
 * Classic Controller's HOME (held, newly pressed, let go) as the Wii
 * Remote's, the device a Wii Remote, the data format its own, the Classic
 * Controller's words and axes 0. */
static void pad_classic_hide(uint32_t status_bytes, uint8_t* s) {
    uint8_t* const ex = pad_ex(status_bytes, s);
    uint32_t k;
    for (k = 0; k < 3; ++k) {
        /* hold, trig, release: the Wii Remote's at 0, 4, 8, the Classic
         * Controller's at PAD_KPAD_CL_HOLD and the two words after. */
        if (pad_get32(ex + PAD_KPAD_CL_HOLD + 4u * k) & RTHOME_CL_HOME)
            pad_put32(s + PAD_KPAD_HOLD + 4u * k, pad_get32(s + PAD_KPAD_HOLD + 4u * k) | RTHOME_WR_HOME);
    }
    s[PAD_KPAD_DEV_TYPE] = PAD_DEV_CORE;
    s[PAD_KPAD_DATA_FORMAT] = pad_classic_format(s[PAD_KPAD_DATA_FORMAT]);
    for (k = PAD_KPAD_CL_HOLD; k < PAD_KPAD_END; k += 4) pad_put32(ex + k, 0);
}
#endif

/* How often a Classic Controller's data format may be asked for again on
 * one channel while its reports still come in a bare Wii Remote's (the
 * Wii Remote takes a few reports to switch). */
#define PAD_CLASSIC_FORMAT_MS 100u

/* What WPAD reports for an empty channel: WPAD_DEV_NOT_FOUND, and the raw
 * status's error byte (after its device, PAD_RAW_DEV). */
#define PAD_DEV_NONE 253u
#define PAD_RAW_ERR 41u
/* RiftWii's buffer for a WPADRead of its own: WPAD copies the report in
 * the channel's format as it is at the copy, which may be a later device's
 * the game asked for (the full pointer data's alone is about 90 bytes), so
 * well past the largest of them (CodeRabbit CLI on #670). On the stack of
 * the game thread that reads. */
#define PAD_WPAD_ROOM 256u

/* RiftWii's own KPAD read (pad_classic_kpad_poll) is under way on this
 * thread: a WPADProbe the KPAD read makes inside it gets the real answer
 * (the Classic Controller as it is), another thread's probe meanwhile the
 * game's usual one (CodeRabbit CLI). */
static int pad_classic_own_read(const struct rtgcwii* w) {
    const uint32_t running = *(volatile uint32_t*)(uintptr_t)0x800000E4u;
#ifdef RT_PAD_FORM_REMOTE
    /* Or the game's own read, with the 2006 KPAD: that read asks WPADProbe
     * about its channel each time, and stops taking the channel's reports
     * when told there's no controller. Told the truth, it brings the
     * Classic Controller's samples (pad_classic_take), and what it brought
     * is hidden from the game after (pad_on_kpad). */
    if (running != 0 && w->classic_kpad_game == running) return 1;
#endif
    return running != 0 && w->classic_kpad_busy == running;
}

#ifdef RT_PAD_FORM_REMOTE
/* The game's KPAD read starts on this thread (pad_on_kpad notes its end). */
static void pad_classic_kpad_enter(struct rt_pad_context* c) {
    if (c->gcwii && c->kpad_status_bytes == PAD_KPAD_2006_BYTES)
        ((struct rtgcwii*)(uintptr_t)c->gcwii)->classic_kpad_game = *(volatile uint32_t*)(uintptr_t)0x800000E4u;
}
#endif

/* Whether the game is shown nothing at all on `chan` (Grant, 30 Nov): its
 * Wii Remote has a Classic Controller playing as a GameCube controller, so
 * the player is that GameCube controller only, as a game that takes a
 * Classic Controller shows one player, not the Wii Remote besides (Brawl
 * showed the bare Wii Remote as a player of its own). Only while the HOME
 * Menu by the controller is in (Leaving a game set to HOME only included,
 * the combo off then): its stand-in is how the Classic Controller's HOME
 * opens the game's HOME Menu on this channel (pad_classic_home). And only
 * where the pad code reads the Classic Controller itself (WPADRead found,
 * or the KPAD read), as a game shown nothing there stops reading it.
 * Otherwise (no HOME Menu found, the game refused the stand-in, or neither
 * read) the Wii Remote stays, with its Classic Controller taken off, and
 * its HOME is the Wii Remote's own; the launch log says which.
 * (Only while it plays in a port: one with no port to play in, every port
 * taken by GameCube controllers, is the game's own Classic Controller, so
 * the person still has a controller; CodeRabbit CLI and on #670. In the
 * Wii Remote choices one with no number is hidden all the same, as shown
 * it would take its Wii Remote's number from whoever plays as it.) */
static int pad_classic_hidden(const struct rt_pad_context* c, const struct rtgcwii* w, uint32_t chan) {
    /* Slot ownership decides (rtslot_classic_hidden); the Wii Remote choices
     * hide wherever a Classic Controller is, with a player number
     * (pad_classic_place) or none to take. */
    const int reads = w->classic_wpad_read != 0 || w->classic_kpad != 0;
#ifdef RT_PAD_FORM_GAMECUBE
    return rtslot_classic_hidden(w->classic.playing, w->classic.present, chan, reads, 1, c->home_on);
#else
    (void)c;
    return rtslot_classic_hidden(w->classic.playing, w->classic.present, chan, reads, 0, 0);
#endif
}

/* The HOME Menu's stand-in is up for the Classic Controller on `chan`,
 * started by its HOME (from the press until the stand-in is gone); not one
 * a GameCube controller's combo started there before a Classic Controller
 * came (CodeRabbit CLI). In the GameCube controller choice it is on `chan`
 * itself; in the Wii Remote choices on the number the Classic Controller
 * played as at the press (pad_classic_home), which home_by stands for. */
static int pad_classic_home_up(const struct rt_pad_context* c, const struct rtgcwii* w, uint32_t chan) {
    const uint32_t phase = c->home.phase;
#ifdef RT_PAD_FORM_GAMECUBE
    if (c->home.channel != chan) return 0;
#endif
    return c->home_on && phase != RTHOME_IDLE && phase != RTHOME_DONE && ((w->classic.home_by >> chan) & 1u);
}

/* The Classic Controller on `chan`, on a channel the game is shown nothing
 * on, newly pressed HOME: the HOME Menu at once (rthome_ask), carrying the
 * Classic Controller as the GameCube controller it plays as (its port's
 * status). Its stand-in is on this channel in the GameCube controller
 * choice; in the Wii Remote choices on the number it plays as, in that
 * stand-in's shape (rtgcwii_home_took), as a GameCube controller's combo
 * starts it on its own player's (rthome_pads_own), so the HOME Menu runs
 * the same way for both, the pointer on the control stick (the Classic
 * Controller's left stick), not the stand-in's own (Grant, 5 Dec: the
 * sideways form's was on the right stick). HOME, held, plays as Start there
 * (pad_classic_home_port), which the stand-in gives the menu as HOME, so
 * HOME closes the menu too, once let go and pressed again. A Classic
 * Controller with no port yet (none free) has nothing to carry it. */
static void pad_classic_home(struct rt_pad_context* c, struct rtgcwii* w, uint32_t chan, uint32_t t) {
    uint8_t pad[RTSRC_PAD_BYTES];
    uint32_t k;
    const uint32_t port = w->classic.port[chan];
    if (port == 0) return;
#ifdef RT_PAD_FORM_GAMECUBE
    const uint32_t on = chan;  /* (hidden there only with the HOME Menu by the controller in) */
#else
    const uint32_t on = port - 1u;
    /* Hidden here whether or not it is in: without it, HOME is the Wii
     * Remote's own (pad_classic_extras). And hidden with no number too:
     * one that lost its number (all four in use) still holds the saved port
     * of a number since taken, so only one playing now asks (CodeRabbit
     * CLI, as pad_classic_extras). */
    if (!c->home_on || !((w->classic.playing >> chan) & 1u)) return;
#endif
    for (k = 0; k < RTSRC_PAD_BYTES; ++k) pad[k] = w->classic.pad[chan][k];
    pad[0] |= (uint8_t)(RTSRC_START >> 8);
    if (!rthome_ask(&c->home, on, port - 1u, pad, ((uint32_t)pad[0] << 8) | pad[1], t)) return;
    w->classic.home_by = 1u << chan;
    /* As pad_home_check does for the combo's stand-in. */
    c->home_writes = 0;
    c->home_buffer = 0;
    c->home_fresh = 0;
    c->home_judged = PAD_JUDGE_CLASSIC;
#ifdef RT_PAD_FORM_REMOTE
    rtgcwii_home_took(w, on);
#endif
}

/* One channel's Classic Controller as a read found it (`found` as
 * rtsrc_classic_read takes it; `sample` and its buttons as they came,
 * `hold`, with a sample), whichever read: WPAD's (pad_classic_poll) or
 * KPAD's (pad_classic_take, pad_classic_kpad_poll). Interrupts off. */
static void pad_classic_sample(const struct rt_pad_context* c, struct rtgcwii* w, uint32_t chan, int found,
                               struct rtsrc_sample* sample, uint32_t hold, uint32_t t) {
#ifndef RT_PAD_FORM_GAMECUBE
    /* As a Wii Remote, - is the Wii Remote's own - (pad_classic_extras),
     * not Start's +. */
    if (found > 0 && (hold & RTHOME_CL_MINUS) && !(hold & RTHOME_CL_PLUS)) sample->buttons &= ~RTSRC_START;
#endif
    /* WPAD reports no Classic Controller for a frame or two now and then
     * (as HOME is pressed, Dolphin): only one gone for PAD_CLASSIC_GONE_MS
     * since its last report is taken off, so the game's GameCube
     * controller isn't pulled out and put back. */
    if (found < 0 && ((w->classic.present >> chan) & 1u) &&
        t - (w->classic.seen[chan] & ~1u) < PAD_CLASSIC_GONE_MS * c->ticks_per_ms)
        found = 0;
    (void)rtsrc_classic_read(&w->classic, chan, found, found > 0 ? sample : 0, t);
    /* Gone: no buttons held, and a format of RiftWii's there no longer
     * known (rtslot_classic_gone): the next poll gives the game's back, or
     * asks for the Classic Controller's again if it's put back on first
     * (pad_classic_formats). */
    if (found < 0) {
        w->classic.hold[chan] = 0;
        rtslot_classic_gone(&w->classic_wpad, chan);
    }
    if (found <= 0) return;
    /* WPADProbe may have found the Wii Remote before any read found its
     * Classic Controller, so the slot holds it as a real Wii Remote; hidden
     * now, it is none, or it would take the number from whoever already
     * plays as it in a game that doesn't probe that channel again
     * (CodeRabbit on #670). */
    if (((w->slot.real >> chan) & 1u) && pad_classic_hidden(c, w, chan))
        rtslot_probed(&w->slot, chan, PAD_WPAD_NO_CONTROLLER);
    /* HOME newly pressed: the HOME Menu once the ports are filled
     * (pad_classic_homes), so its stand-in carries the port the Classic
     * Controller plays in after this read, not one a GameCube controller
     * has just taken. */
    if (hold & ~w->classic.hold[chan] & RTHOME_CL_HOME) w->classic.home |= 1u << chan;
    w->classic.hold[chan] = hold;
}

/* Whether the pad code reads Classic Controllers in this game at all: the
 * loader leaves classic_set_format 0 where WPAD's hooks didn't all go in
 * (no WPADSetDataFormat hook, or the game's WPADRead found but not hooked),
 * and Classic Controllers are then the game's own, its KPAD statuses and
 * WPADProbe answers as they are (CodeRabbit on fork #27). */
static int pad_classic_on(const struct rtgcwii* w) { return w->classic_set_format != 0; }

/* Whether the Classic Controller on `chan` plays as one of the game's
 * controllers at the last PADRead (a port as a GameCube controller, a
 * number as a Wii Remote). One with nowhere to play (four GameCube
 * controllers take every port or number) is the game's own: the game sees
 * it as it is, in the format the game asked for (Grant, 1 Dec; CodeRabbit
 * on #670). */
static int pad_classic_plays(const struct rtgcwii* w, uint32_t chan) {
    return chan < RTSRC_PORTS && ((w->classic.playing >> chan) & 1u) != 0;
}

/* What a KPAD read on a channel found (`result` statuses, newest first, in
 * `status`, with `err` its error output, RTGCWII_NO_ERROR: none), as
 * rtsrc_classic_read takes it, and with a Classic Controller its sample and
 * buttons. A Classic Controller with an error in its sample (a dropped
 * report) keeps its last sample; a bare Wii Remote or one with a Nunchuk
 * is none (taken off); a device WPAD is still working out (its "unknown"
 * and "not found" types, 250 and up) changes nothing yet. The 2006 KPAD has
 * the device and the error elsewhere (pad_put_device), the Classic
 * Controller's buttons, sticks and triggers where the later ones do. */
static int pad_classic_kpad_found(uint32_t status_bytes, uint8_t* status, int32_t result, int32_t err,
                                  struct rtsrc_sample* sample, uint32_t* hold) {
    uint32_t axes[6], k, dev_at = PAD_KPAD_DEV_TYPE, err_at = PAD_KPAD_WPAD_ERR;
    uint8_t dev;
    int found;
    if (result <= 0) return err == PAD_WPAD_NO_CONTROLLER ? -1 : 0;
#ifdef RT_PAD_FORM_REMOTE
    if (status_bytes == PAD_KPAD_2006_BYTES) {
        dev_at = PAD_KPAD_DEV_TYPE + 3u;  /* a whole word there: its low byte */
        err_at = PAD_KPAD_2006_WPAD_ERR;
    }
#endif
    dev = status[dev_at];
    found = dev == PAD_DEV_CLASSIC ? (status[err_at] == 0 ? 1 : 0) : dev < PAD_DEV_WORKING_OUT ? -1 : 0;
    if (found <= 0) return found;
    status = pad_ex(status_bytes, status);
    for (k = 0; k < 6; ++k) axes[k] = pad_get32(status + PAD_KPAD_CL_AXES + 4u * k);
    *hold = pad_get32(status + PAD_KPAD_CL_HOLD);
    rtsrc_classic_decode(*hold, axes, sample);
    return 1;
}

/* At PADRead, before the ports are filled: each channel's Classic
 * Controller read from WPAD itself (WPADRead, its newest report), so it
 * plays whether or not the game reads its Wii Remotes: a game shown nothing
 * on a channel stops reading it (Brawl and Mario Kart Wii, Dolphin, 30
 * Nov), and others pause their reads between screens. A Classic Controller
 * whose channel's data format isn't one of its own brings no buttons or
 * sticks: its own is asked for from the game's next KPAD read or
 * WPADProbe (pad_classic_formats), where the game's thread runs. Interrupts
 * off. */
static void pad_classic_poll(struct rt_pad_context* c, struct rtgcwii* w, uint32_t t) {
    uint32_t report[PAD_WPAD_ROOM / 4u];
    uint32_t chan, k;
    for (chan = 0; chan < RTSRC_PORTS; ++chan) {
        struct rtsrc_sample sample;
        uint32_t hold = 0;
        int found;
        for (k = 0; k < sizeof(report) / sizeof(report[0]); ++k) report[k] = 0;
        /* WPADRead is hooked (the game gets the stand-in's report there, or
         * in the GameCube controller choice no more than its own format's,
         * pad_classic_wread): the original, through its replay slot. Four
         * calls with interrupts off are safe: the SDK's WPADRead only copies
         * the channel's newest report under its own interrupt lock
         * (OSDisableInterrupts, the copy, OSRestoreInterrupts), with no wait,
         * sleep or callback, so it nests inside ours and is short (the console
         * runs agree; KakarottoCake on #670). */
        pad_replay_wread((int32_t)chan, report);
        found = rtsrc_classic_raw((const uint8_t*)report, &sample, &hold);
        pad_classic_sample(c, w, chan, found, &sample, hold, t);
    }
}

/* At PADRead, once the ports are filled (rtsrc_classic_fill; in the Wii
 * Remote choices pad_classic_place's): the HOME Menu for each Classic
 * Controller that newly pressed HOME (pad_classic_sample), and the
 * stand-in kept on its Classic Controller's port if that has moved (a
 * GameCube controller turned up in it). Interrupts off. */
static void pad_classic_homes(struct rt_pad_context* c, struct rtgcwii* w, const uint8_t* status, uint32_t t) {
    uint32_t chan;
    /* A stand-in another hook saw end is judged first (its refusal
     * counted), as the HOME check would at this PADRead, before a new press
     * starts the next one (CodeRabbit on #680). */
    if (c->home_on) (void)pad_home_judge(c, status, t);
    for (chan = 0; chan < RTSRC_PORTS; ++chan) {
        /* Hidden as the ports now stand (playing this read). */
        if (((w->classic.home >> chan) & 1u) && pad_classic_hidden(c, w, chan)) pad_classic_home(c, w, chan, t);
        if (pad_classic_home_up(c, w, chan) && w->classic.port[chan] != 0) c->home.port = w->classic.port[chan] - 1u;
    }
    w->classic.home = 0;
    if (c->home.phase == RTHOME_IDLE || c->home.phase == RTHOME_DONE) w->classic.home_by = 0;
}

/* Whether the HOME Menu's stand-in of a Classic Controller is up while it
 * plays in no port (a GameCube controller took its, none free). */
static int pad_classic_home_gone(const struct rt_pad_context* c, const struct rtgcwii* w) {
    uint32_t chan;
    for (chan = 0; chan < RTSRC_PORTS; ++chan)
        if (pad_classic_home_up(c, w, chan) && !((w->classic.playing >> chan) & 1u)) return 1;
    return 0;
}

/* After the HOME check (keep_pad): the HOME Menu's stand-in of a Classic
 * Controller that filled no port this read sees nothing pressed. */
static void pad_classic_home_lost(struct rt_pad_context* c, const struct rtgcwii* w) {
    uint32_t chan, k;
    for (chan = 0; chan < RTSRC_PORTS; ++chan)
        if (pad_classic_home_up(c, w, chan) && !((w->classic.playing >> chan) & 1u))
            for (k = 0; k < sizeof(c->home.pad); ++k) c->home.pad[k] = 0;
}

/* The port of a HOME Menu's stand-in a Classic Controller's HOME started
 * (it plays there), RTSRC_PORTS: none; `home` is 1 where that Classic
 * Controller's HOME is held. The stand-in gives the menu a held Start as
 * HOME, so its copy of the port (pad_home_check) is to have Start for HOME
 * and for nothing else: + and -, Start in the game's status, never close
 * the menu, and HOME does with L, R and Z held too (CodeRabbit). The game's
 * PADStatus never has it (CodeRabbit CLI: the game saw Start). */
static uint32_t pad_classic_home_port(const struct rt_pad_context* c, const struct rtgcwii* w, int* home) {
    uint32_t chan;
    *home = 0;
    for (chan = 0; chan < RTSRC_PORTS; ++chan) {
        const uint32_t port = c->home.port;
        if (!pad_classic_home_up(c, w, chan) || !((w->classic.playing >> chan) & 1u)) continue;
        if (port >= RTSRC_PORTS || w->classic.port[chan] != port + 1u) continue;
        /* A HOME from a sample past its grace (reports lost since) isn't
         * held any more. */
        *home = (w->classic.hold[chan] & RTHOME_CL_HOME) != 0 &&
                now() - (w->classic.seen[chan] & ~1u) < PAD_CLASSIC_GRACE_MS * c->ticks_per_ms;
        return port;
    }
    return RTSRC_PORTS;
}

#ifndef RT_PAD_FORM_GAMECUBE
/* The Wii Remote choices, at PADRead: the four ports' statuses as the
 * stand-in takes them (rtgcwii_pads, port N as Wii Remote N), with each
 * Classic Controller placed as the GameCube choice places it
 * (rtsrc_classic_fill): a GameCube controller keeps its port's number, and
 * a Classic Controller plays as the first number nobody else uses, its own
 * Wii Remote's where that is free (Grant, 30 Nov: the port a GameCube
 * controller is plugged into is the player's choice), never one a real Wii
 * Remote plays on. */
static uint32_t pad_classic_place(const struct rt_pad_context* c, struct rtgcwii* w, const uint8_t* status,
                                  uint8_t* merged, uint32_t t) {
    uint32_t k;
    for (k = 0; k < RTSRC_PORTS * RTSRC_PAD_BYTES; ++k) merged[k] = status[k];
    /* (A Classic Controller's own Wii Remote counts as real until it is hidden:
     * never taken from it.) The ports filled: for the screenshot combo
     * (pad_shot_combo). */
    return rtsrc_classic_fill(&w->classic, merged, PAD_CLASSIC_GRACE_MS * c->ticks_per_ms, t, 1,
                              w->slot.real & ~w->classic.present);
}

/* After rtgcwii_pads: a Classic Controller's HOME, - and + as its Wii
 * Remote's own (the GameCube layout has no HOME, and its Start is +), on
 * the number it plays as. HOME only where the HOME Menu by the controller
 * isn't in: where it is, HOME opens the HOME Menu through its stand-in
 * (pad_classic_home), as the combo does, so the pointer is on the left
 * stick, not the stand-in's own (Grant, 5 Dec), and a HOME still held as
 * that menu closes doesn't open the game's again. */
#define PAD_WR_PLUS 0x0010u
#define PAD_WR_MINUS 0x1000u
#define PAD_WR_HOME 0x8000u
static void pad_classic_extras(const struct rt_pad_context* c, struct rtgcwii* w, uint32_t t) {
    uint32_t chan;
    for (chan = 0; chan < RTSRC_PORTS; ++chan) {
        const uint32_t hold = w->classic.hold[chan];
        uint32_t port;
        /* Only where it plays as a number: one hidden with none still holds
         * the saved port of a number since taken (CodeRabbit on #670). */
        if (!pad_classic_plays(w, chan) || !pad_classic_hidden(c, w, chan) || w->classic.port[chan] == 0) continue;
        if (t - (w->classic.seen[chan] & ~1u) >= PAD_CLASSIC_GRACE_MS * c->ticks_per_ms) continue;
        port = w->classic.port[chan] - 1u;
        if ((hold & RTHOME_CL_HOME) && !c->home_on) w->hold[port] |= PAD_WR_HOME;
        if (hold & RTHOME_CL_MINUS) w->hold[port] |= PAD_WR_MINUS;
        if (hold & RTHOME_CL_PLUS) w->hold[port] |= PAD_WR_PLUS;
    }
}

/* The game's WPADRead on `chan`, before it runs: on a channel the stand-in
 * plays on for a Classic Controller, the game gets the stand-in's report
 * alone (pad_on_wpad_read), in the format the game asked for, never the
 * Classic Controller's larger one, which WPAD would copy into a report
 * sized for that format. Returns 1 to leave the original out; the report
 * then starts as an empty channel's, in its first 42 bytes, which every
 * format's report has. Elsewhere the original runs into RiftWii's buffer,
 * and no more than the game's format's size reaches the game: RiftWii may
 * ask for a Classic Controller's format there between this answer and
 * WPAD's copy (CodeRabbit on #670). Only a later device's format the game
 * asked for (which RiftWii never changes) has the original run as it is
 * (returns 0). `sized_for` is the format pad_wread_format took as the call
 * started: no more than its report's size reaches the game, also when
 * another thread's format change for this channel completes in between
 * (CodeRabbit on #680). */
PAD_SEGMENT(wread) int32_t pad_classic_keeps_read(struct rt_pad_context* c, int32_t chan, uint8_t* status, uint32_t sized_for) {
    uint32_t report[PAD_WPAD_ROOM / 4u];
    const struct rtgcwii* w = (const struct rtgcwii*)(uintptr_t)c->gcwii;
    uint8_t* raw = (uint8_t*)report;
    uint32_t k, msr, bytes;
    int hidden;
    /* Where the pad code doesn't read Classic Controllers, it never asks for
     * their format, and the game's formats aren't noted (its
     * WPADSetDataFormat may not be hooked): the original as it is. */
    if (!w || !pad_classic_on(w) || chan < 0 || !pad_in_ram(status) || !pad_in_ram(status + PAD_RAW_ERR)) return 0;
    msr = interrupts_off();
    /* Only a hidden channel reads as no controller. One the game is shown
     * gets its own report, within the game's format's size, also while it
     * still reports in a Classic Controller's larger format RiftWii set
     * (one that lost its number, or taken off: CodeRabbit CLI and on #670).
     * A later device's format the game asked for: the original as it is,
     * into a report sized for it, larger than any Classic Controller's
     * (CodeRabbit CLI on #670). */
    hidden = pad_classic_hidden(c, w, (uint32_t)chan);
    bytes = rtslot_game_bytes(&w->classic_wpad, (uint32_t)chan);
    interrupts_restore(msr);
    if (!hidden && bytes == 0) return 0;
    for (k = 0; k < sizeof(report) / sizeof(report[0]); ++k) report[k] = 0;
    /* The whole report of the format the read started with (the game's
     * buffer is sized for it), zeroed past what the channel sent, also when
     * another thread asks for a shorter format before this look: a real
     * Nunchuk's report then keeps its last 8 bytes (CodeRabbit on #680).
     * Hidden, the empty core and zeros, so a Nunchuk's or Classic
     * Controller's format doesn't keep the last report's extension bytes
     * (KakarottoCake on #670). */
    {
        const uint32_t room = rtslot_report_bytes(sized_for);
        if (room != 0) bytes = room;
        if (bytes < RTGCWII_WPAD_CORE_BYTES) bytes = RTGCWII_WPAD_CORE_BYTES;
    }
    if (hidden) {
        raw[PAD_RAW_DEV] = PAD_DEV_NONE;
        raw[PAD_RAW_ERR] = (uint8_t)PAD_WPAD_NO_CONTROLLER;
    } else {
        pad_replay_wread(chan, report);
    }
    if (!pad_in_ram(status + bytes - 1u)) bytes = RTGCWII_WPAD_CORE_BYTES;
    for (k = 0; k < bytes; ++k) status[k] = raw[k];
    return 1;
}
#endif

/* Whether a Classic Controller's own data format may be asked for on
 * `chan`. In the Wii Remote choices only while the stand-in plays there
 * (its WPADRead keeps the larger report from the game, pad_classic_keeps_read):
 * one with no number to play as (four GameCube controllers) is the game's
 * own, in the format the game asked for (CodeRabbit CLI). */
static int pad_classic_asks(const struct rt_pad_context* c, const struct rtgcwii* w, uint32_t chan) {
#ifdef RT_PAD_FORM_GAMECUBE
    /* Where it plays in a port; one with none is the game's own. */
    (void)c;
    return pad_classic_plays(w, chan);
#else
    /* Where it plays as a number (hidden there); one with none is hidden
     * too, but its format is left to the game until it has one. */
    return pad_classic_plays(w, chan) && pad_classic_hidden(c, w, chan);
#endif
}

/* A Classic Controller's data format asked of WPAD for `chan` (interrupts
 * on): through WPADSetDataFormat's original (its hook's replay slot), not
 * the hooked entry, so the format the game asked for (the stand-in's
 * reports follow it, pad_on_set_format) isn't taken for ours (CodeRabbit
 * CLI: a Nunchuk's 3 became 6). Its result goes to slot ownership
 * (rtslot_own_format_result); one refused is asked again by a later poll. */
static void pad_classic_ask_format(struct rtgcwii* w, uint32_t chan, uint32_t ask) {
    const int32_t result = pad_replay_format((int32_t)chan, ask);
    const uint32_t msr = interrupts_off();
    rtslot_own_format_result(&w->classic_wpad, chan, ask, result);
    interrupts_restore(msr);
}

/* Each channel's data format brought to what it should be
 * (rtslot_reconcile): the Classic Controller's where one plays for RiftWii
 * there (pad_classic_asks), the game's own back where a format of RiftWii's
 * is there and none does (taken off, or with nowhere to play: four GameCube
 * controllers took every port or number; CodeRabbit CLI and on #670).
 * Every poll asks again what WPAD refused. Not while the HOME Menu runs:
 * its own format stands then (pad_on_format_ask). Nothing where the pad
 * code doesn't read Classic Controllers (pad_classic_on). */
static void pad_classic_formats(struct rt_pad_context* c, struct rtgcwii* w) {
    uint32_t chan;
    if (!pad_classic_on(w)) return;
    for (chan = 0; chan < RTSRC_PORTS; ++chan) {
        uint32_t ask;
        int classic, hold;
        uint32_t msr = interrupts_off();
        classic = ((w->classic.present >> chan) & 1u) && pad_classic_asks(c, w, chan);
        hold = pad_classic_menu_runs(c, now());
        ask = rtslot_reconcile(&w->classic_wpad, chan, classic, hold, PAD_CLASSIC_FORMAT_MS * c->ticks_per_ms, now());
        interrupts_restore(msr);
        if (ask != RTSLOT_NO_FORMAT) pad_classic_ask_format(w, chan, ask);
    }
}

/* The game's WPADSetDataFormat call on `chan` asked WPAD for `asked`
 * (ours in its place, pad_on_format_ask; the call's own, kept on its
 * stack, so two calls at once each note theirs: CodeRabbit CLI) and came
 * back `result` (`game`: the format the game itself asked for): slot
 * ownership notes it (rtslot_game_format_result). */
static void pad_classic_format_taken(struct rtgcwii* w, int32_t chan, uint32_t game, uint32_t asked, int32_t result) {
    uint32_t msr;
    if (chan < 0 || (uint32_t)chan >= RTSRC_PORTS) return;
    msr = interrupts_off();
    rtslot_game_format_result(&w->classic_wpad, (uint32_t)chan, game, asked, result, now());
    interrupts_restore(msr);
}

/* The data format a KPAD status shows for `chan` noted as the channel's
 * (for the polls' asks; rtslot_format_seen: not a bare one just after a
 * Classic Controller's was taken). Interrupts off. */
static void pad_classic_kpad_format(const struct rt_pad_context* c, struct rtgcwii* w, uint32_t chan,
                                    const uint8_t* status, uint32_t t) {
#ifdef RT_PAD_FORM_REMOTE
    /* The 2006 KPAD's status has none (its device's word is there): it asks
     * WPADSetDataFormat for a Classic Controller's itself when it finds
     * one, which is noted as any ask of the game's. */
    if (c->kpad_status_bytes == PAD_KPAD_2006_BYTES) return;
#endif
    rtslot_format_seen(&w->classic_wpad, chan, status[PAD_KPAD_DATA_FORMAT], PAD_CLASSIC_FORMAT_MS * c->ticks_per_ms,
                       t);
}

#ifdef RT_PAD_FORM_GAMECUBE
/* After the game's WPADSetDataFormat (pad_hook_format): its result noted
 * (pad_classic_format_taken). */
int32_t pad_classic_format_result(struct rt_pad_context* c, int32_t chan, int32_t result, uint32_t asked,
                                  uint32_t game) {
    if (c->gcwii) pad_classic_format_taken((struct rtgcwii*)(uintptr_t)c->gcwii, chan, game, asked, result);
    return result;
}

/* The game's WPADRead on `chan` (pad_hook_wread), with Classic Controllers
 * as GameCube controllers. WPAD copies the report the channel sends, so
 * once RiftWii has it in a Classic Controller's format, a game that asked
 * for a bare Wii Remote's (or a Nunchuk's) and reads WPAD itself would get
 * a report larger than its buffer (CodeRabbit). So there the game gets the
 * report as its own format has it, through RiftWii's buffer: every
 * format's first 42 bytes, the device a Wii Remote (as WPADProbe shows it,
 * pad_classic_probe), the Classic Controller's HOME as the Wii Remote's,
 * the rest of its format's bytes 0. A channel the game is shown nothing on
 * (pad_classic_hidden) reads as empty. Wherever a Classic Controller is,
 * the report goes through RiftWii's buffer, and no more than the game's
 * format's size reaches the game, even when the format the game asked for
 * itself stands: RiftWii may switch it between this look and WPAD's copy
 * (CodeRabbit CLI). A channel with no Classic Controller goes through it
 * too, within its format's size, as RiftWii may ask for a Classic
 * Controller's format there between slot ownership's answer and WPAD's copy
 * (CodeRabbit on #670). Only a later device's format the game asked for
 * (which RiftWii never changes) has the original run as it is. */
PAD_SEGMENT(wread) void pad_classic_wread(struct rt_pad_context* c, int32_t chan, uint8_t* status) {
    uint32_t report[PAD_WPAD_ROOM / 4u];
    const struct rtgcwii* w = (const struct rtgcwii*)(uintptr_t)c->gcwii;
    const uint8_t* raw = (const uint8_t*)report;
    uint32_t k, bytes = RTGCWII_WPAD_CORE_BYTES, msr;
    enum rtslot_read how;
    int empty, present, menu;
    /* Where the pad code doesn't read Classic Controllers, it never asks for
     * their format, and the game's formats aren't noted (its
     * WPADSetDataFormat may not be hooked): the original as it is. */
    if (!w || !pad_classic_on(w) || chan < 0 || (uint32_t)chan >= RTSRC_PORTS || !pad_in_ram(status) ||
        !pad_in_ram(status + RTGCWII_WPAD_CORE_BYTES - 1u)) {
        pad_replay_wread(chan, status);
        return;
    }
    msr = interrupts_off();
    empty = pad_classic_hidden(c, w, (uint32_t)chan) && !pad_classic_own_read(w);
    present = ((w->classic.present >> chan) & 1u) != 0;
    /* Slot ownership says how, and how much at most: the game's format's
     * size, the smaller of the one WPAD last took for it and the one it
     * last asked for (rtslot_game_read). */
    how = rtslot_game_read(&w->classic_wpad, (uint32_t)chan, empty, present, ((w->classic.playing >> chan) & 1u) != 0,
                           &bytes);
    /* While the game's HOME Menu runs it sees the Classic Controller, as at
     * the KPAD read (pad_classic_hide_kpad): the report as it is, within
     * the game's format's size (CodeRabbit on #680). */
    menu = pad_classic_menu_runs(c, now());
    if (how == RTSLOT_READ_AS_REMOTE && menu) how = RTSLOT_READ_COPY;
    /* An empty channel's report is the game's format's whole size, zeroed
     * past the empty core (KakarottoCake on #670). */
    if (how == RTSLOT_READ_EMPTY) bytes = rtslot_game_bytes(&w->classic_wpad, (uint32_t)chan);
    interrupts_restore(msr);
    if (how == RTSLOT_READ_EMPTY) {
        if (bytes < RTGCWII_WPAD_CORE_BYTES || !pad_in_ram(status + bytes - 1u)) bytes = RTGCWII_WPAD_CORE_BYTES;
        for (k = 0; k < bytes; ++k) status[k] = 0;
        status[PAD_RAW_DEV] = PAD_DEV_NONE;
        status[PAD_RAW_ERR] = (uint8_t)PAD_WPAD_NO_CONTROLLER;
        return;
    }
    if (how == RTSLOT_READ_GAMES) {
        pad_replay_wread(chan, status);
        return;
    }
    for (k = 0; k < sizeof(report) / sizeof(report[0]); ++k) report[k] = 0;
    pad_replay_wread(chan, report);
    /* Never past the end of RAM (a buffer there has at least WPAD's
     * smallest report, checked above; CodeRabbit CLI). */
    if (!pad_in_ram(status + bytes - 1u)) bytes = RTGCWII_WPAD_CORE_BYTES;
    /* Only a Classic Controller's report becomes a bare Wii Remote's: any
     * other device's (a real Nunchuk's while the format is unknown) is
     * copied as it is, its extension bytes kept (CodeRabbit on #680). */
    if (how == RTSLOT_READ_COPY || raw[PAD_RAW_DEV] != PAD_DEV_CLASSIC) {
        for (k = 0; k < bytes; ++k) status[k] = raw[k];
        return;
    }
    for (k = 0; k < bytes; ++k) status[k] = k < RTGCWII_WPAD_CORE_BYTES ? raw[k] : 0u;
    status[PAD_RAW_DEV] = PAD_DEV_CORE;
    if (((((uint32_t)raw[PAD_RAW_CL_FIRST] << 8) | raw[PAD_RAW_CL_FIRST + 1]) & RTHOME_CL_HOME) != 0)
        status[0] = (uint8_t)(status[0] | (RTHOME_WR_HOME >> 8));
}
#endif

#ifdef RT_PAD_FORM_GAMECUBE
/* The KPAD read's Classic Controller statuses on `chan` (`result` of them,
 * room for `count`) as a bare Wii Remote's, where its Classic Controller
 * plays in a port as a GameCube controller (one with none is the game's
 * own) and the game's HOME Menu isn't running (it sees the Classic
 * Controller then). Interrupts off. */
static void pad_classic_hide_kpad(const struct rt_pad_context* c, const struct rtgcwii* w, uint32_t chan,
                                  uint8_t* status, int32_t result, int32_t count, uint32_t t) {
    uint32_t k, statuses;
    if (result <= 0 || c->kpad_status_bytes == PAD_KPAD_2006_BYTES || !pad_classic_on(w) ||
        pad_classic_menu_runs(c, t) || !pad_classic_plays(w, chan))
        return;
    statuses = (uint32_t)(result < count ? result : count);
    for (k = 0; k < statuses; ++k) {
        uint8_t* s = status + k * c->kpad_status_bytes;
        if (!pad_in_ram(s + c->kpad_status_bytes - 1u)) break;
        if (s[PAD_KPAD_DEV_TYPE] == PAD_DEV_CLASSIC) pad_classic_hide(c->kpad_status_bytes, s);
    }
}
#endif

/* The game's KPAD read on `chan` brought `result` statuses, newest first,
 * into `status` (room for `count`), with `err` its error output
 * (RTGCWII_NO_ERROR: none): where WPADRead wasn't found
 * (pad_classic_poll), the newest Classic Controller sample is the
 * source's. Interrupts off. The format the newest status shows is noted for
 * the polls (pad_classic_formats), which ask for the one the channel should
 * have. The GameCube controller choice's pad code doesn't read the 2006
 * KPAD's (classic_route).
 * The statuses themselves are left as they are: what the game is given
 * waits for the pad refresh (pad_on_kpad). */
static void pad_classic_take(struct rt_pad_context* c, struct rtgcwii* w, uint32_t chan, uint8_t* status,
                             int32_t result, int32_t err, uint32_t t) {
    struct rtsrc_sample sample;
    uint32_t hold = 0;
    int found;
    if (chan >= RTSRC_PORTS || !pad_classic_on(w)) return;
#ifndef RT_PAD_FORM_REMOTE
    if (c->kpad_status_bytes == PAD_KPAD_2006_BYTES) return;
#endif
    found = pad_classic_kpad_found(c->kpad_status_bytes, status, result, err, &sample, &hold);
    if (w->classic_wpad_read == 0) pad_classic_sample(c, w, chan, found, &sample, hold, t);
    /* What the channel reports in now (a Classic Controller in a bare Wii
     * Remote's format brings no buttons or sticks: the polls ask for its
     * own). */
    if (found >= 0 && result > 0) pad_classic_kpad_format(c, w, chan, status, t);
    /* In every form: the pad code's own read of this channel, begun before
     * this one, doesn't overwrite it (pad_classic_kpad_poll). */
    w->classic_game_kpad[chan] = t | 1u;
}

/* From the game's thread (its main loop's sleep, WPADProbe, a KPAD read),
 * where WPADRead wasn't found (w->classic_kpad): each Classic Controller the
 * game is shown nothing on, which the game then stops reading (Brawl, Mario
 * Kart Wii), read through the game's own KPAD read (its original, through
 * the hook's replay slot): KPAD keeps every report whether or not the game
 * reads. At most every PAD_CLASSIC_KPAD_MS, one status a channel, never
 * from within itself (KPAD's read may probe, which comes back here).
 * And at most every PAD_CLASSIC_DISCOVER_MS, each channel the game hasn't
 * KPAD-read lately with no Classic Controller known on it, so one there is
 * found and gets its port: otherwise only the game's own KPAD read of the
 * channel finds it (pad_classic_take), which a game that leaves a channel
 * alone never does (CodeRabbit on #680). That read only ever adds one: a
 * channel with nothing on it, or a Wii Remote without one, is left as it
 * was.
 * Interrupts as the caller has them; KPAD's read turns them off itself. */
#define PAD_CLASSIC_KPAD_MS 8u
#define PAD_CLASSIC_DISCOVER_MS 250u
static void pad_classic_kpad_poll(struct rt_pad_context* c, struct rtgcwii* w) {
    uint32_t chan, msr, t;
    int discover;
    /* (A status too short for the Classic Controller's last axis is read
     * no further either: classic_route plans no KPAD route then; KakarottoCake
     * on #670.) */
    if (!w->classic_kpad || c->kpad_status_bytes > sizeof(w->classic_kpad_status) ||
        c->kpad_status_bytes < PAD_KPAD_END)
        return;
#ifdef RT_PAD_FORM_REMOTE
    /* With the 2006 KPAD, only between two reads of the game's own. Not
     * while one runs, whose probe may have come here: KPAD's read isn't
     * started inside itself. And not before the first: Excite Truck's main
     * thread sleeps on its files, settings and saves before WPADInit, and
     * its WPADProbe reads through WPAD's channel pointers, still 0 then: a
     * black screen on a console, where Dolphin reads on. */
    if (c->kpad_status_bytes == PAD_KPAD_2006_BYTES && w->classic_kpad_game != RTGCWII_KPAD_READ) return;
#endif
    msr = interrupts_off();
    t = now();
    if (w->classic_kpad_busy ||
        (w->classic_kpad_at != 0 && t - (w->classic_kpad_at & ~1u) < PAD_CLASSIC_KPAD_MS * c->ticks_per_ms)) {
        interrupts_restore(msr);
        return;
    }
    w->classic_kpad_busy = *(volatile uint32_t*)(uintptr_t)0x800000E4u;  /* this thread */
    w->classic_kpad_at = t | 1u;
    discover = w->classic_discover_at == 0 ||
               t - (w->classic_discover_at & ~1u) >= PAD_CLASSIC_DISCOVER_MS * c->ticks_per_ms;
    if (discover) w->classic_discover_at = t | 1u;
    interrupts_restore(msr);
    for (chan = 0; chan < RTSRC_PORTS; ++chan) {
        struct rtsrc_sample sample;
        uint32_t hold = 0;
        int32_t err = RTGCWII_NO_ERROR, result;
        int found, hidden, looking;
        uint32_t game_read, seen;
        msr = interrupts_off();
        t = now();
        hidden = pad_classic_hidden(c, w, chan);
#ifdef RT_PAD_FORM_GAMECUBE
        /* One playing in a port the game is shown its Wii Remote on (the
         * HOME Menu by the controller not in) comes from the game's own
         * KPAD reads; once those stop, while the game reads PADRead, the
         * pad code reads it too, so it plays on (CodeRabbit on #670). Not
         * one with no port: the game's own Classic Controller. */
        if (rtslot_reads_stopped(&w->classic_game_kpad[chan], t, PAD_CLASSIC_GRACE_MS / 2u * c->ticks_per_ms) &&
            !hidden && ((w->classic.playing >> chan) & 1u))
            hidden = 1;
#endif
        /* Looked at for a Classic Controller not yet known: one the game
         * doesn't read itself, so it isn't found by the game's reads. */
        looking = !hidden && discover && !((w->classic.present >> chan) & 1u) &&
                  rtslot_reads_stopped(&w->classic_game_kpad[chan], t, PAD_CLASSIC_GRACE_MS / 2u * c->ticks_per_ms);
        /* The game's last KPAD read of this channel before the pad code's
         * own (pad_classic_take stamps each one), after the check above may
         * have cleared an old one; and the source's last report of it, which
         * a probe finding it gone clears. */
        game_read = w->classic_game_kpad[chan];
        seen = w->classic.seen[chan];
        interrupts_restore(msr);
        if (!hidden && !looking) continue;  /* the game reads it itself (pad_classic_take) */
        result = pad_replay_kpad((int32_t)chan, w->classic_kpad_status, 1u, c->kpad_takes_error ? &err : 0);
        msr = interrupts_off();
        /* The read runs with interrupts on, so another thread's KPAD read
         * of the game's may have come in meanwhile (pad_classic_take): its
         * sample is newer than this one, which then isn't kept (CodeRabbit
         * on #670). Told by the stamp changing, not by comparing times,
         * which the time base's wrap (about 70 s) would fool once the game
         * has stopped reading the channel (CodeRabbit CLI). Nor if the
         * Classic Controller was found gone (or a newer sample came) in the
         * meantime: this older one would put it back, stale buttons and
         * all, until the grace ran out again (CodeRabbit on #670). */
        if (w->classic_game_kpad[chan] != game_read || w->classic.seen[chan] != seen) {
            interrupts_restore(msr);
            continue;
        }
        found = pad_classic_kpad_found(c->kpad_status_bytes, w->classic_kpad_status, result,
                                       c->kpad_takes_error ? err : RTGCWII_NO_ERROR, &sample, &hold);
        if (looking && found <= 0) {
            interrupts_restore(msr);
            continue;
        }
        t = now();
        pad_classic_sample(c, w, chan, found, &sample, hold, t);
        /* The format the report shows, for the polls' asks. */
        if (found >= 0 && result > 0) pad_classic_kpad_format(c, w, chan, w->classic_kpad_status, t);
        interrupts_restore(msr);
    }
    w->classic_kpad_busy = 0;
}

/* WPADSetDataFormat(chan, format), before it runs: where a Classic
 * Controller is attached, a bare Wii Remote's format (0 to 2, which the
 * game asks for as it sees no Classic Controller) becomes the Classic
 * Controller's matching one (6 to 8: the same with its data), so the game
 * and the blob don't take turns switching it (Mario Kart Wii: every other
 * KPAD sample came without the Classic Controller's buttons). While the
 * HOME Menu runs the game's ask stands, as the game sees the Classic
 * Controller then. */
uint32_t pad_on_format_ask(struct rt_pad_context* c, int32_t chan, uint32_t format) {
    const struct rtgcwii* w = (const struct rtgcwii*)(uintptr_t)c->gcwii;
    uint32_t msr;
    int classic;
    if (!c->gcwii || chan < 0 || (uint32_t)chan >= RTSRC_PORTS) return format;
    msr = interrupts_off();
#ifdef RT_PAD_FORM_GAMECUBE
    classic = pad_classic_plays(w, (uint32_t)chan) && !pad_classic_menu_runs(c, now());
#else
    /* The stand-in plays there, the HOME Menu's time included: the Wii
     * Remote keeps the Classic Controller's data (the game's ask, for the
     * stand-in's reports, is noted by pad_on_set_format after). One hidden
     * with no number has its format left to the game (pad_classic_asks). */
    classic = pad_classic_asks(c, w, (uint32_t)chan);
#endif
    /* Only while the pad code reads the Classic Controllers, as every
     * other Classic path checks (CodeRabbit on #670). */
    if (!pad_classic_on(w)) classic = 0;
    /* Slot ownership notes the game's ask and says what WPAD gets
     * (rtslot_game_asks): no ask of RiftWii's goes out there while the
     * call is under way, and the format becomes the channel's only once
     * WPAD takes it (pad_classic_format_taken). */
    format = rtslot_game_asks(&((struct rtgcwii*)(uintptr_t)c->gcwii)->classic_wpad, (uint32_t)chan, format, classic);
    interrupts_restore(msr);
    return format;
}

#ifdef RT_PAD_FORM_GAMECUBE
/* WPADProbe found a Classic Controller on `chan`: a bare Wii Remote, as the
 * KPAD read shows it (but for the HOME Menu's stand-in's channel, whose
 * answer its callers give). */
static void pad_classic_probe(const struct rt_pad_context* c, int32_t chan, uint32_t* type, int32_t result,
                              uint32_t t) {
    if (result != 0 || chan < 0 || (uint32_t)chan >= RTSRC_PORTS || !pad_in_ram(type) ||
        !pad_classic_on((const struct rtgcwii*)(uintptr_t)c->gcwii))
        return;
    /* Not one with no port to play in: the game's own (pad_classic_plays). */
    if (*type == PAD_DEV_CLASSIC && !pad_classic_menu_runs(c, t) &&
        pad_classic_plays((const struct rtgcwii*)(uintptr_t)c->gcwii, (uint32_t)chan))
        *type = PAD_DEV_CORE;
}

/* KPADGetUnifiedWpadStatus's raw statuses with a Classic Controller, as a
 * bare Wii Remote's (Mario Kart Wii takes a Classic Controller's buttons
 * from there); on a channel the game is shown nothing on
 * (pad_classic_hidden), as an empty channel's. */
static void pad_classic_unified(const struct rt_pad_context* c, uint32_t chan, uint8_t* status, int32_t count,
                                uint32_t t) {
    int32_t i;
    uint32_t k;
    if (!pad_classic_on((const struct rtgcwii*)(uintptr_t)c->gcwii)) return;
    if (pad_classic_hidden(c, (const struct rtgcwii*)(uintptr_t)c->gcwii, chan)) {
        for (i = 0; i < count; ++i) {
            uint8_t* entry = status + (uint32_t)i * c->kpad_unified_bytes;
            for (k = 0; k < c->kpad_unified_bytes; ++k) entry[k] = 0;
            entry[PAD_RAW_DEV] = PAD_DEV_NONE;
            entry[PAD_RAW_ERR] = (uint8_t)PAD_WPAD_NO_CONTROLLER;
        }
        return;
    }
    /* One with no port to play in is the game's own (pad_classic_plays). */
    if (pad_classic_menu_runs(c, t) || !pad_classic_plays((const struct rtgcwii*)(uintptr_t)c->gcwii, chan)) return;
    for (i = 0; i < count; ++i) {
        uint8_t* entry = status + (uint32_t)i * c->kpad_unified_bytes;
        uint32_t buttons;
        if (entry[PAD_RAW_DEV] != PAD_DEV_CLASSIC) continue;
        buttons = ((uint32_t)entry[0] << 8) | entry[1];
        if (((((uint32_t)entry[PAD_RAW_CL_FIRST] << 8) | entry[PAD_RAW_CL_FIRST + 1]) & RTHOME_CL_HOME) != 0)
            buttons |= RTHOME_WR_HOME;
        entry[0] = (uint8_t)(buttons >> 8);
        entry[1] = (uint8_t)buttons;
        entry[PAD_RAW_DEV] = PAD_DEV_CORE;
        for (k = PAD_RAW_CL_FIRST; k < PAD_RAW_CL_END; ++k) entry[k] = 0;
        entry[c->kpad_unified_bytes - 2u] = pad_classic_format(entry[c->kpad_unified_bytes - 2u]);
    }
}
#endif
#endif

#if defined(RT_PAD_CLASSIC_SOURCE) && !defined(RT_PAD_FORM_GAMECUBE)
/* KPADGetUnifiedWpadStatus on a channel the game is shown nothing on
 * (pad_classic_hidden) that the stand-in doesn't write (its Classic
 * Controller plays as another number, and no GameCube controller plays
 * as this one): an empty channel's statuses, not the real Wii Remote's
 * with its Classic Controller (CodeRabbit CLI). */
static void pad_classic_unified_empty(const struct rt_pad_context* c, uint32_t chan, uint8_t* status, int32_t count) {
    int32_t i;
    uint32_t k;
    if (!pad_classic_hidden(c, (const struct rtgcwii*)(uintptr_t)c->gcwii, chan)) return;
    for (i = 0; i < count; ++i) {
        uint8_t* entry = status + (uint32_t)i * c->kpad_unified_bytes;
        for (k = 0; k < c->kpad_unified_bytes; ++k) entry[k] = 0;
        entry[PAD_RAW_DEV] = PAD_DEV_NONE;
        entry[PAD_RAW_ERR] = (uint8_t)PAD_WPAD_NO_CONTROLLER;
    }
}
#endif

#ifdef RT_PAD_CLASSIC_SOURCE
/* A KPAD read on a channel the game is shown nothing on (pad_classic_hidden),
 * told it brought no samples: the `brought` statuses the read did write
 * there (room for `count`) read as an empty channel's too, so a game that
 * looks at its buffer whatever the count doesn't find the Classic
 * Controller, or its Wii Remote, there as well. Interrupts off. */
static void pad_classic_kpad_empty(const struct rt_pad_context* c, uint8_t* status, int32_t brought, int32_t count) {
    int32_t left = brought < count ? brought : count;
    uint32_t k;
    for (; left > 0; --left, status += c->kpad_status_bytes) {
        if (!pad_in_ram(status + c->kpad_status_bytes - 1u)) break;
        for (k = 0; k < c->kpad_status_bytes; ++k) status[k] = 0;
        /* In the status's own layout (pad_put_device): a 2006 KPAD game
         * reached through its WPADRead has the device word at 0x5C and
         * the error at 0x85 (CodeRabbit on #670). */
        if (c->kpad_status_bytes == PAD_KPAD_2006_BYTES) {
            pad_put32(status + PAD_KPAD_DEV_TYPE, PAD_DEV_NONE);
            status[PAD_KPAD_2006_WPAD_ERR] = (uint8_t)PAD_WPAD_NO_CONTROLLER;
            continue;
        }
        status[PAD_KPAD_DEV_TYPE] = PAD_DEV_NONE;
        status[PAD_KPAD_WPAD_ERR] = (uint8_t)PAD_WPAD_NO_CONTROLLER;
    }
}
#endif

int32_t pad_on_kpad(struct rt_pad_context* c, int32_t chan, uint8_t* status, int32_t result, int32_t* error,
                    int32_t count) {
    uint32_t msr, t;
    enum rtslot_owner owner;
#ifdef RT_PAD_CLASSIC_SOURCE
    int hidden = 0;
    const int32_t brought = result;  /* the statuses the game's own read wrote */
    uint32_t probes = 0;             /* the slot's answers after this read's own */
#endif
#ifdef RT_PAD_FORM_REMOTE
    /* The game's own read is over (pad_classic_kpad_enter). */
    if (c->gcwii) ((struct rtgcwii*)(uintptr_t)c->gcwii)->classic_kpad_game = RTGCWII_KPAD_READ;
#endif
    if (!c->home_on && !c->gcwii) return result;
    if (chan < 0 || !pad_in_ram(status) || c->kpad_status_bytes < PAD_KPAD_END) return result;
    /* A read asking for no samples (`count`, the caller's room for them)
     * gets none written. */
    if (count <= 0) return result;
    if (c->gcwii) {
        /* What the game's own read found says first (a read that brought
         * samples is a real controller; "no controller" gives the channel
         * back), before the blob's PADRead, whose connect callbacks may
         * note something newer. */
        struct rtgcwii* w = (struct rtgcwii*)(uintptr_t)c->gcwii;
        const int32_t err = c->kpad_takes_error && pad_in_ram(error) ? *error : RTGCWII_NO_ERROR;
        msr = interrupts_off();
#ifdef RT_PAD_CLASSIC_SOURCE
        /* The Classic Controller's sample, before the blob's PADRead below
         * (which may give it to the game at once). Where the
         * game is shown nothing on the channel (pad_classic_hidden), the
         * read found no controller for the slots too, so the HOME Menu's
         * stand-in may take the channel. */
        pad_classic_take(c, w, (uint32_t)chan, status, result, err, now());
        /* (The Wii Remote choices: the stand-in, below, where a Classic
         * Controller plays.) What the game itself is given is settled after
         * the refresh below, which may move the Classic Controller
         * (CodeRabbit on #670). */
        hidden = pad_classic_hidden(c, w, (uint32_t)chan);
        const int32_t told = hidden ? 0 : result;
        rtgcwii_kpad_read(w, (uint32_t)chan, told, hidden ? PAD_WPAD_NO_CONTROLLER : err, now());
        probes = rtslot_probe_count(&w->slot, (uint32_t)chan);
#else
        const int32_t told = result;
        rtgcwii_kpad_read(w, (uint32_t)chan, told, err, now());
#endif
#ifdef RT_PAD_FORM_REMOTE
        /* Connected only: a read that brought the pack's samples on a slot
         * the game was told of has heard of it, acknowledged here, before
         * the poll below, which may tell it anew (and clear this again
         * until the next read). */
        if (w->slot.inputless && told > 0 && (uint32_t)chan < RTGCWII_CHANNELS &&
            rtslot_on(&w->slot, (uint32_t)chan) && ((w->slot.told >> chan) & 1u))
            rtgcwii_heard(w, (uint32_t)chan);
#endif
        interrupts_restore(msr);
#ifdef RT_PAD_CLASSIC_SOURCE
        /* The Classic Controllers' data formats, through the game's
         * WPADSetDataFormat (interrupts on, as the game calls it): a
         * Classic Controller's next reports carry its buttons and sticks,
         * which the game, shown a bare Wii Remote, never asks for. */
        pad_classic_formats(c, w);
        pad_classic_kpad_poll(c, w);
#endif
        if ((uint32_t)chan < RTGCWII_CHANNELS) {
            /* A 2006 KPAD game's info request answered for the stand-in
             * (pad_on_info): its callback is told now, after the game noted
             * it was waiting. After this read's own finding, so a WPADProbe
             * the callback makes is the newer word; before the blob's
             * PADRead, so this read's stand-in hears of it. */
            uint32_t callback;
            msr = interrupts_off();
            callback = w->info_callback[chan];
            w->info_callback[chan] = 0;
            interrupts_restore(msr);
            if (callback != 0) ((void (*)(int32_t, int32_t))(uintptr_t)callback)(chan, 0);
        }
        pad_gcwii_wii_read(c);
        pad_gcwii_read_pads(c);
#ifdef RT_PAD_CLASSIC_SOURCE
        /* What the game is given, from where the refresh left the Classic
         * Controller: a channel hidden now (one the refresh just gave a
         * player too) brings nothing, so its own report doesn't go back
         * (CodeRabbit); one that lost its place in that refresh brings
         * its report as it is, and the slots, told above it was empty,
         * hear what the read found, so no stand-in takes the channel; one
         * the refresh just hid is told to them as empty now, as
         * pad_on_probe does, so the stand-in can answer on this read
         * (CodeRabbit on #670). A read that brought nothing is checked
         * too: one that lost its place keeps the game's own answer, not a
         * "no controller" (CodeRabbit on #670). A read that brought nothing
         * waits for no newer word: a WPADProbe in the refresh that has
         * answered for the channel since is newer, so a Wii Remote it found
         * isn't cleared (CodeRabbit on #680). Samples always count, as the
         * game gets them below, even after a probe while it was hidden. */
        if (result >= 0) {
            const int hidden_before = hidden;
            msr = interrupts_off();
            hidden = pad_classic_hidden(c, w, (uint32_t)chan);
            if (hidden_before != hidden &&
                (hidden || result > 0 || rtslot_probe_count(&w->slot, (uint32_t)chan) == probes))
                rtgcwii_kpad_read(w, (uint32_t)chan, hidden ? 0 : result, hidden ? PAD_WPAD_NO_CONTROLLER : err,
                                  now());
#ifdef RT_PAD_FORM_GAMECUBE
            /* Not hidden (the HOME Menu by the controller off) but playing
             * in a port: its statuses as a bare Wii Remote's, so its input
             * reaches the game only through the port; one without a port
             * keeps its own (pad_classic_hide_kpad). */
            if (!hidden) pad_classic_hide_kpad(c, w, (uint32_t)chan, status, result, count, now());
#endif
            interrupts_restore(msr);
            if (hidden) result = 0;
        }
#endif
        /* Samples the game's own read brought are a real controller's: they
         * go back as they are, even if the refresh just saw it leave (the
         * next read finds the new owner; CodeRabbit on #609). Connected
         * only, they are the pack's on the stand-in's own slot (heard
         * above, before the poll). */
        if (result > 0) return result;
    }
    msr = interrupts_off();
    t = now();
    owner = pad_owner(c, (uint32_t)chan, t);
    if (owner != RTSLOT_HOME) {
        /* The permanent stand-in's channel, where no real controller is. */
        if (owner == RTSLOT_STANDIN) {
            pad_gcwii_status(c, (uint32_t)chan, status, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
#ifdef RT_PAD_FORM_REMOTE
            rtgcwii_heard((struct rtgcwii*)(uintptr_t)c->gcwii, (uint32_t)chan);
#endif
            if (c->kpad_takes_error && pad_in_ram(error)) *error = 0;
            interrupts_restore(msr);
            return 1;
        }
#ifdef RT_PAD_CLASSIC_SOURCE
        if (hidden) {
            pad_classic_kpad_empty(c, status, brought, count);
            if (c->kpad_takes_error && pad_in_ram(error)) *error = PAD_WPAD_NO_CONTROLLER;
        }
#endif
        interrupts_restore(msr);
        return result;
    }
    pad_home_status(c, status, t);
    c->home_buffer = pad_on_running_stack(status) ? 0u : (uint32_t)(uintptr_t)status;
    c->home_fresh = 1;
    if (c->kpad_takes_error && pad_in_ram(error)) *error = 0;
    interrupts_restore(msr);
    return 1;
}
#endif

/* WPADProbe: the stand-in's channel has a Classic Controller. The HOME
 * Menu probes every channel each of its frames, and some games stop their
 * own KPAD reads (and their PADRead) while it is up (Kamen Rider: Super
 * Climax Heroes): then the pads are read here, and the stand-in's status
 * goes into the buffer the KPAD read last filled. Only when the KPAD read
 * hasn't written it since the last probe: a second write in one frame
 * would take its newly pressed buttons away before the menu saw them.
 * Other channels' answers say which channels are free. */
#ifndef RT_PAD_STANDIN
int32_t pad_on_probe(struct rt_pad_context* c, int32_t chan, uint32_t* type, int32_t result) {
    uint32_t msr, t, stand_in;
    if (!c->home_on) return result;
    /* Interrupts off for the state, as everywhere (the SI callback's
     * PADRead changes it too), then on again for the game's PADRead. The
     * time is read with them off: read before, a PADRead in the SI callback
     * could note a later one, and the stand-in's elapsed time would wrap. */
    msr = interrupts_off();
    t = now();
    stand_in = rthome_stand_in(&c->home, t);
    interrupts_restore(msr);
    /* Only while a stand-in is up or a HOME Menu runs (rthome_reads_pads),
     * in a game that reads its pads but has stopped: a Virtual Console
     * game's emulator stops while its HOME Menu is open, and the combo, let
     * go there, would never arm again. Never in a game that has not called
     * PADRead at all (it never set the pads up). */
    /* Once a round of probes: on the stand-in's channel, else on channel 0. */
    const uint32_t read_on = stand_in != RTHOME_NO_CHANNEL ? stand_in : 0u;
    /* The time since the game's last PADRead, signed and with the noted
     * time's marker bit cleared (as rthome.c's elapsed): that PADRead may
     * have run in the SI callback after `t` was read, as interrupts came
     * back on, and a plain difference would wrap to "long stopped". */
    if ((uint32_t)chan == read_on && c->pad_read != 0 && c->last_pad_read != 0 &&
        (int32_t)(t - (c->last_pad_read & ~1u)) > (int32_t)(50u * c->ticks_per_ms) &&
        rthome_reads_pads(&c->home, t, 100u * c->ticks_per_ms)) {
        /* The game's PADRead, through the hook, so the adapter fills it and
         * the stand-in keeps up with the pad. Interrupts on, as a game
         * thread calls it. */
        ((uint32_t(*)(uint8_t*))(uintptr_t)c->pad_read)(c->pad_scratch);
    }
    msr = interrupts_off();
    t = now();  /* again: that PADRead may have noted a later time */
    stand_in = rthome_stand_in(&c->home, t);
    if (stand_in == RTHOME_NO_CHANNEL || (uint32_t)chan != stand_in) {
        if (chan >= 0) rthome_probed(&c->home, (uint32_t)chan, result);
        interrupts_restore(msr);
        return result;
    }
    if (pad_in_ram(type)) *type = PAD_DEV_CLASSIC;
    /* The buffer the KPAD read last filled, when the game keeps it (not
     * on a stack, pad_on_running_stack): else nothing is written, and the
     * stand-in waits for the game's next KPAD read. */
    if (!c->home_fresh && pad_in_ram((const void*)(uintptr_t)c->home_buffer))
        pad_home_status(c, (uint8_t*)(uintptr_t)c->home_buffer, t);
    c->home_fresh = 0;
    interrupts_restore(msr);
    return 0;
}
#else
int32_t pad_on_probe(struct rt_pad_context* c, int32_t chan, uint32_t* type, int32_t result) {
    uint32_t msr, t, stand_in;
    enum rtslot_owner owner;
    /* A Classic Controller's channel told as it is to the KPAD read this
     * probe comes from, though it's empty for the game. */
    int told_kpad = 0;
    if (c->gcwii && chan >= 0) {
        struct rtgcwii* w = (struct rtgcwii*)(uintptr_t)c->gcwii;
#ifdef RT_PAD_CLASSIC_SOURCE
        int hidden;
#endif
        msr = interrupts_off();
#ifdef RT_PAD_CLASSIC_SOURCE
        /* A channel the game is shown nothing on (pad_classic_hidden) is
         * empty, for the slots and the HOME Menu's stand-in too, which
         * answers there while it is up (below). */
        /* (Not inside RiftWii's own KPAD read, pad_classic_kpad_poll: KPAD
         * may probe the channel it reads, and must find the Classic
         * Controller there; CodeRabbit CLI.) */
        /* The real answer: nothing on a channel whose Classic Controller is
         * noted takes it off (after PAD_CLASSIC_GONE_MS, as any read's
         * "gone"), freeing its port; a KPAD read without an error output
         * that brings no status never says so (CodeRabbit). */
        if (result == PAD_WPAD_NO_CONTROLLER && (uint32_t)chan < RTSRC_PORTS && ((w->classic.present >> chan) & 1u))
            pad_classic_sample(c, w, (uint32_t)chan, -1, 0, 0, now());
        hidden = pad_classic_hidden(c, w, (uint32_t)chan);
        /* The slots see it empty (inside RiftWii's own KPAD read too);
         * the game's answer waits for the refresh below, which may move
         * the Classic Controller (CodeRabbit on #670). */
        rtslot_probed(&w->slot, (uint32_t)chan, hidden ? PAD_WPAD_NO_CONTROLLER : result);
#else
        rtslot_probed(&w->slot, (uint32_t)chan, result);
#endif
        interrupts_restore(msr);
#ifdef RT_PAD_CLASSIC_SOURCE
        pad_classic_formats(c, w);
        pad_classic_kpad_poll(c, w);
#endif
        pad_gcwii_wii_read(c);
        pad_gcwii_read_pads(c);
#ifdef RT_PAD_CLASSIC_SOURCE
        /* The game's answer, from where the refresh left the Classic
         * Controller, as the KPAD read settles its own: a channel hidden
         * now is empty, so the game isn't told of a Wii Remote there while
         * its Classic Controller plays as another controller, and the HOME
         * Menu's stand-in answers below if it holds the channel (CodeRabbit
         * on #680); one that lost its place in that refresh keeps the
         * probe's own answer, which the slots, told above it was empty,
         * now hear too, so no stand-in takes the channel (CodeRabbit on
         * #670). One the refresh just hid (its first probe) is empty for
         * the slots too, so the real Wii Remote this probe found doesn't
         * keep the channel from the stand-in (CodeRabbit CLI). */
        msr = interrupts_off();
        const int hidden_now = pad_classic_hidden(c, w, (uint32_t)chan);
        if (hidden_now && !hidden && result == 0) rtslot_probed(&w->slot, (uint32_t)chan, PAD_WPAD_NO_CONTROLLER);
        if (hidden && !hidden_now) rtslot_probed(&w->slot, (uint32_t)chan, result);
        if (hidden_now) {
            if (pad_classic_own_read(w)) {
                told_kpad = 1;
            } else {
                result = PAD_WPAD_NO_CONTROLLER;
                if (pad_in_ram(type)) *type = PAD_DEV_NONE;
            }
        }
        interrupts_restore(msr);
#endif
    }
    /* Where the game's own WPADProbe found a real controller, its answer
     * and type stand, even if a recheck in the read above already saw it go
     * (CodeRabbit on #609): the stand-in answers from the next probe. */
    if (!c->home_on) {
        if (chan >= 0 && result != 0 && pad_owner(c, (uint32_t)chan, 0) == RTSLOT_STANDIN) {
            if (pad_in_ram(type)) *type = PAD_DEV_STANDIN;
            return 0;
        }
#ifdef RT_PAD_FORM_GAMECUBE
        if (c->gcwii && !pad_classic_own_read((const struct rtgcwii*)(uintptr_t)c->gcwii))
            pad_classic_probe(c, chan, type, result, now());
#endif
        return result;
    }
    /* Interrupts off for the state, as everywhere (the SI callback's
     * PADRead changes it too), then on again for the game's PADRead. The
     * time is read with them off: read before, a PADRead in the SI callback
     * could note a later one, and the stand-in's elapsed time would wrap. */
    msr = interrupts_off();
    t = now();
    stand_in = rthome_stand_in(&c->home, t);
    interrupts_restore(msr);
    /* Only while a stand-in is up or a HOME Menu runs (rthome_reads_pads),
     * in a game that reads its pads but has stopped: a Virtual Console
     * game's emulator stops while its HOME Menu is open, and the combo, let
     * go there, would never arm again. Never in a game that has not called
     * PADRead at all (it never set the pads up). */
    /* Once a round of probes: on the stand-in's channel, else on channel 0. */
    const uint32_t read_on = stand_in != RTHOME_NO_CHANNEL ? stand_in : 0u;
    /* The time since the game's last PADRead, signed and with the noted
     * time's marker bit cleared (as rthome.c's elapsed): that PADRead may
     * have run in the SI callback after `t` was read, as interrupts came
     * back on, and a plain difference would wrap to "long stopped". */
    if ((uint32_t)chan == read_on && c->pad_read != 0 && c->last_pad_read != 0 &&
        (int32_t)(t - (c->last_pad_read & ~1u)) > (int32_t)(50u * c->ticks_per_ms) &&
        rthome_reads_pads(&c->home, t, 100u * c->ticks_per_ms)) {
        /* The game's PADRead, through the hook, so the adapter fills it and
         * the stand-in keeps up with the pad. Interrupts on, as a game
         * thread calls it. */
        ((uint32_t(*)(uint8_t*))(uintptr_t)c->pad_read)(c->pad_scratch);
    }
    msr = interrupts_off();
    t = now();  /* again: that PADRead may have noted a later time */
    owner = chan >= 0 ? pad_owner(c, (uint32_t)chan, t) : RTSLOT_NOBODY;
    if (owner != RTSLOT_HOME) {
        if (chan >= 0) rthome_probed(&c->home, (uint32_t)chan, told_kpad ? RTSLOT_WPAD_NO_CONTROLLER : result);
        if (owner == RTSLOT_STANDIN && result != 0) {
            if (pad_in_ram(type)) *type = PAD_DEV_STANDIN;
            interrupts_restore(msr);
            return 0;
        }
#ifdef RT_PAD_FORM_GAMECUBE
        if (c->gcwii && !pad_classic_own_read((const struct rtgcwii*)(uintptr_t)c->gcwii))
            pad_classic_probe(c, chan, type, result, t);
#endif
        interrupts_restore(msr);
        return result;
    }
    if (result == 0) {
        /* The game's own WPADProbe found a real controller on the HOME
         * Menu's channel (a recheck in the read above saw the slot's last
         * one go): its answer and type stand, and the HOME Menu's stand-in
         * hears of it as on any other channel (CodeRabbit on #650). Not of
         * one only KPAD's read is told of: the channel stays the stand-in's. */
        if (!told_kpad) rthome_probed(&c->home, (uint32_t)chan, result);
        interrupts_restore(msr);
        return result;
    }

#ifdef RT_PAD_FORM_REMOTE
    /* On a channel the permanent stand-in holds, the HOME Menu's stand-in
     * keeps its shape (pad_home_status). */
    if (pad_in_ram(type)) *type = pad_home_keeps_shape(c, (uint32_t)chan) ? PAD_DEV_STANDIN : PAD_DEV_CLASSIC;
#else
    if (pad_in_ram(type)) *type = PAD_DEV_CLASSIC;
#endif
    /* The buffer the KPAD read last filled, when the game keeps it (not
     * on a stack, pad_on_running_stack): else nothing is written, and the
     * stand-in waits for the game's next KPAD read. */
    if (!c->home_fresh && pad_in_ram((const void*)(uintptr_t)c->home_buffer))
        pad_home_status(c, (uint8_t*)(uintptr_t)c->home_buffer, t);
    c->home_fresh = 0;
    interrupts_restore(msr);
    return 0;
}
#endif

/* HBMCalc: the HOME Menu runs this frame. */
void pad_on_menu(struct rt_pad_context* c) {
    const uint32_t msr = interrupts_off();
    if (c->home_on) rthome_menu_frame(&c->home, now());
    interrupts_restore(msr);
}

#ifdef RT_PAD_STANDIN
/* HBMCalc's answer, passed back as it was: where it's the button the menu
 * ended on (home_calc_selects: no HBMGetSelectBtnNum in the game), noted as
 * that function's would be. Stand-in builds only (pad_hook_menu). */
int32_t pad_on_menu_result(struct rt_pad_context* c, int32_t result) {
    if (c->home_calc_selects) return pad_on_select(c, result);
    return result;
}
#endif

/* HBMGetSelectBtnNum: the game asks which button its menu ended on (-1:
 * none yet), every frame the menu runs. */
int32_t pad_on_select(struct rt_pad_context* c, int32_t result) {
    uint32_t msr;
    if (result == -1) return result;
    msr = interrupts_off();
    if (c->home_on) rthome_selected(&c->home, result);
    interrupts_restore(msr);
    return result;
}

/* KPADGetUnifiedWpadStatus: on the stand-in's channel, every status
 * copied is the stand-in's raw one (rthome_wpad_status), with the same
 * buttons its KPAD status has. The SDK's ring of raw statuses has nothing
 * for a channel no real Remote is on, and Mario Kart Wii reads a Classic
 * Controller's buttons only from there, so its HOME never got through
 * (9 Nov). The SDK copies at most 16. */
#ifndef RT_PAD_STANDIN
void pad_on_unified(struct rt_pad_context* c, int32_t chan, uint8_t* status, int32_t count) {
    uint32_t msr, t, stand_in, hold, trig, release, remote_hold, remote_trig, remote_release;
    int32_t axes[6], pointer[2], i;
    if (!c->home_on || c->kpad_unified_bytes < RTHOME_WPAD_STATUS_BYTES || count <= 0) return;
    if (count > 16) count = 16;
    msr = interrupts_off();
    t = now();
    stand_in = rthome_stand_in(&c->home, t);
    if (stand_in == RTHOME_NO_CHANNEL || (uint32_t)chan != stand_in || !pad_in_ram(status) ||
        !pad_in_ram(status + (uint32_t)count * c->kpad_unified_bytes - 1)) {
        interrupts_restore(msr);
        return;
    }
    rthome_classic(&c->home, t, &hold, &trig, &release, axes);
    rthome_remote(&c->home, &remote_hold, &remote_trig, &remote_release, pointer);
    for (i = 0; i < count; ++i) rthome_wpad_status(status + (uint32_t)i * c->kpad_unified_bytes, remote_hold, hold);
    interrupts_restore(msr);
}
#else
#ifdef RT_PAD_FORM_REMOTE
/* A Wii Remote (with a Nunchuk: WPADFSStatus) as KPADGetUnifiedWpadStatus
 * gives one, in rthome_wpad_status's layout: the Wii Remote's buttons at 0
 * (the Nunchuk's Z and C among them), the device type at 40, the data
 * format at 54; accelerometers and the stick at rest, as the Classic form's
 * raw status carries buttons only. */
static void pad_put_dot(uint8_t* o, int32_t x, int32_t y, uint32_t size, uint32_t trace) {
    o[0] = (uint8_t)((uint32_t)x >> 8);
    o[1] = (uint8_t)x;
    o[2] = (uint8_t)((uint32_t)y >> 8);
    o[3] = (uint8_t)y;
    o[4] = (uint8_t)(size >> 8);
    o[5] = (uint8_t)size;
    o[6] = (uint8_t)trace;
    o[7] = 0;
}

/* The camera's two sensor-bar dots for a pointer (over RTHOME_POINTER_FULL):
 * centred on (512, 384) when it points at the screen's centre, moving
 * against it by up to 384 x 288 at the edge, 137 apart, size 3 (Dolphin's
 * emulated Wii Remote at rest); the other two seen nowhere (size 0). */
/* `horizon`: the line between the dots (RTHOME_AXIS_FULL long), as the
 * KPAD read reports it; 0 for level. The camera sees the screen mirrored on
 * both axes, so the turn is mirrored with the midpoint (CodeRabbit, fork
 * #23: a game that takes the roll from the dots). */
static void pad_put_dots(uint8_t* obj, const int32_t* pointer, const int32_t* horizon) {
    const int32_t mid_x = 512 - pointer[0] * 384 / RTHOME_POINTER_FULL;
    const int32_t mid_y = 384 - pointer[1] * 288 / RTHOME_POINTER_FULL;
    const int32_t hx = horizon ? horizon[0] : RTHOME_AXIS_FULL, hy = horizon ? horizon[1] : 0;
    pad_put_dot(obj, mid_x + (137 / 2 + 1) * hx / RTHOME_AXIS_FULL, mid_y + (137 / 2 + 1) * hy / RTHOME_AXIS_FULL, 3u, 0);
    pad_put_dot(obj + 8, mid_x - (137 / 2) * hx / RTHOME_AXIS_FULL, mid_y - (137 / 2) * hy / RTHOME_AXIS_FULL, 3u, 1);
    pad_put_dot(obj + 16, 0, 767, 0u, 2);
    pad_put_dot(obj + 24, 0, 767, 0u, 3);
}

/* `pointer`: where the KPAD read on this channel points, for the dots (the
 * permanent stand-in's own with the camera on; while the HOME Menu is open
 * on it, the HOME Menu's pointer); 0 for no dots, in the format without the
 * camera's. `horizon`: their line (pad_put_dots), 0 for level. */
PAD_SEGMENT(unified) static void pad_gcwii_wpad_status(uint8_t* entry, uint32_t hold, const int32_t* pointer,
                                                       const int32_t* horizon) {
    uint32_t i;
    for (i = 0; i < RTHOME_WPAD_STATUS_BYTES; ++i) entry[i] = 0;
    entry[0] = (uint8_t)(hold >> 8);
    entry[1] = (uint8_t)hold;
    /* The same data format the KPAD read reports on this channel (with the
     * camera on, its camera format), and with it the dots it promises, the
     * pointer as the KPAD read has it (Cake's review of #610). */
    if (pointer) pad_put_dots(entry + 8, pointer, horizon);
    entry[40] = PAD_DEV_STANDIN;
    /* With dots, the camera's format they come in (the HOME Menu open on a
     * channel whose camera the game left off too: its pointer is seen). */
    entry[54] = (uint8_t)(pointer ? PAD_FORMAT_STANDIN_DPD : PAD_FORMAT_STANDIN);
}
#endif

/* A later KPAD's longer entry (66 bytes: Donkey Kong Country Returns,
 * Batman: The Brave and the Bold) keeps its format in its own last-but-one
 * byte, past the 56-byte layout's that the writers above use. This and the
 * stand-in's pad_on_unified are KPADGetUnifiedWpadStatus's segment (4 of
 * 47 games scanned have that function, 8 Dec), with what only they call. */
PAD_SEGMENT(unified) static void pad_unified_format(const struct rt_pad_context* c, uint8_t* entry) {
    uint32_t k;
    uint8_t format;
    if (c->kpad_unified_bytes <= RTHOME_WPAD_STATUS_BYTES) return;
    format = entry[RTHOME_WPAD_STATUS_BYTES - 2u];
    entry[RTHOME_WPAD_STATUS_BYTES - 2u] = 0;
    for (k = RTHOME_WPAD_STATUS_BYTES; k < c->kpad_unified_bytes; ++k) entry[k] = 0;
    entry[c->kpad_unified_bytes - 2u] = format;
}

PAD_SEGMENT(unified) void pad_on_unified(struct rt_pad_context* c, int32_t chan, uint8_t* status, int32_t count) {
    uint32_t msr, t, hold, trig, release, remote_hold, remote_trig, remote_release;
    int32_t axes[6], pointer[2], i;
    enum rtslot_owner owner;
    if ((!c->home_on && !c->gcwii) || c->kpad_unified_bytes < RTHOME_WPAD_STATUS_BYTES || count <= 0 || chan < 0)
        return;
    if (count > 16) count = 16;
    if (!pad_in_ram(status) || !pad_in_ram(status + (uint32_t)count * c->kpad_unified_bytes - 1)) return;
    msr = interrupts_off();
    t = now();
    owner = pad_owner(c, (uint32_t)chan, t);
    if (owner != RTSLOT_HOME) {
        /* The permanent stand-in's raw status, in its form's shape. */
        /* Connected only: the raw samples there are the pack's, left as they are. */
        if (owner == RTSLOT_STANDIN && !((const struct rtgcwii*)(uintptr_t)c->gcwii)->slot.inputless) {
            hold = rtgcwii_hold((const struct rtgcwii*)(uintptr_t)c->gcwii, (uint32_t)chan);
#ifdef RT_PAD_FORM_REMOTE
            const struct rtgcwii* w = (const struct rtgcwii*)(uintptr_t)c->gcwii;
            pad_gcwii_camera_now(c, (uint32_t)chan);
            const int32_t* own = (uint32_t)chan < RTGCWII_CHANNELS && ((w->shape.camera >> (uint32_t)chan) & 1u)
                                     ? w->shape.pointer[chan]
                                     : 0;
            /* Held sideways, the pointer is off the screen unless the player
             * has it up (L, or a C-stick move): no dots then either, as in
             * KPAD's status, but the camera's format stays, as a Wii Remote
             * with its camera on and nothing in view (CodeRabbit on #651).
             * Looked at, nothing taken. */
            int unseen = 0;
#ifdef RT_PAD_FORM_SIDEWAYS
            if (own) {
                struct rtshape_out look;
                rtgcwii_wii_remote((struct rtgcwii*)(uintptr_t)c->gcwii, (uint32_t)chan, t, &look, 0);
                if (!look.pointer_shown) {
                    own = 0;
                    unseen = 1;
                }
            }
#endif
            /* KPAD's raw samples, each at its own time (a sample every
             * 5 ms, rtgcwii_unified): a shake swings through them as a
             * real Wii Remote's do, which Donkey Kong Country Returns'
             * "shake to start" reads; then the device and format as the
             * KPAD read has them. */
            rtgcwii_unified((struct rtgcwii*)(uintptr_t)c->gcwii, (uint32_t)chan, status, c->kpad_unified_bytes,
                            (uint32_t)count, t, 5u * c->ticks_per_ms, own != 0 || unseen);
            for (i = 0; i < count; ++i) {
                uint8_t* entry = status + (uint32_t)i * c->kpad_unified_bytes;
                uint8_t raw[RTHOME_WPAD_STATUS_BYTES];
                uint32_t k;
                /* The format the sample was written in (rtgcwii_unified:
                 * the one the game asked for, the Nunchuk's by default), so
                 * the byte describes the report (CodeRabbit on #616); the
                 * static writer's, by the camera, only where the game's
                 * choice isn't known. The device from the static writer,
                 * over the sample's buttons, accelerometer and dots. */
                const uint8_t written = entry[c->kpad_unified_bytes - 2u];
                pad_gcwii_wpad_status(raw, hold, own, 0);
                if (unseen) raw[RTHOME_WPAD_STATUS_BYTES - 2u] = PAD_FORMAT_STANDIN_DPD;
                entry[40] = raw[40];
                for (k = RTHOME_WPAD_STATUS_BYTES - 2u; k < c->kpad_unified_bytes; ++k) entry[k] = 0;
                entry[c->kpad_unified_bytes - 2u] = written != 0 ? written : raw[RTHOME_WPAD_STATUS_BYTES - 2u];
            }
#else
#ifndef RT_PAD_FORM_GAMECUBE
            /* The Classic Controller's sticks and triggers too, as the KPAD
             * read has them: Mario Kart Wii reads a Classic Controller's
             * sticks from these raw statuses, so with buttons alone its
             * steering was dead (console, 12 Dec: a DualSense and a Switch
             * Pro Controller as Classic Controllers on Default). */
            rtgcwii_classic_axes((const struct rtgcwii*)(uintptr_t)c->gcwii, (uint32_t)chan, axes);
#endif
            for (i = 0; i < count; ++i) {
                uint8_t* entry = status + (uint32_t)i * c->kpad_unified_bytes;
#if GCAD_EXTRAS
                rthome_wpad_status(entry, pad_cl_home_as_remote(hold), hold);
#else
                rthome_wpad_status(entry, 0, hold);
#endif
#ifndef RT_PAD_FORM_GAMECUBE
                rtsrc_classic_put(entry + RTSRC_RAW_CL, axes);
#endif
                pad_unified_format(c, entry);
            }
#endif
        }
#ifdef RT_PAD_FORM_GAMECUBE
        /* A real Classic Controller's raw statuses, as a bare Wii Remote's. */
        if (c->gcwii) pad_classic_unified(c, (uint32_t)chan, status, count, t);
#elif defined(RT_PAD_CLASSIC_SOURCE)
        if (c->gcwii && owner != RTSLOT_STANDIN) pad_classic_unified_empty(c, (uint32_t)chan, status, count);
#endif
        interrupts_restore(msr);
        return;
    }
    rthome_classic(&c->home, t, &hold, &trig, &release, axes);
    rthome_remote(&c->home, &remote_hold, &remote_trig, &remote_release, pointer);
#ifdef RT_PAD_FORM_REMOTE
    /* The HOME Menu's stand-in on a channel the game knows as this one's
     * keeps its shape (pad_home_status). */
    if (pad_home_keeps_shape(c, (uint32_t)chan)) {
        /* The dots where the KPAD read points (pad_gcwii_home_status): the
         * HOME Menu's pointer while it is open, else the stand-in's own. */
        const struct rtgcwii* w = (const struct rtgcwii*)(uintptr_t)c->gcwii;
        pad_gcwii_camera_now(c, (uint32_t)chan);
        /* Not the stand-in's while it is off there (its GameCube
         * controller gone under the HOME claim): KPAD's status hides the
         * pointer then too (CodeRabbit, fork #23). */
        const int32_t* at =
            rthome_menu_open(&c->home) ? pointer
            : (rtslot_on(&w->slot, (uint32_t)chan) && ((w->shape.camera >> (uint32_t)chan) & 1u)) ? w->shape.pointer[chan]
                                                                                                   : 0;
        /* Outside the open HOME Menu, the sideways pointer's own rule, as
         * in the permanent report: no dots, the camera's format kept
         * (CodeRabbit on #651). */
        int at_unseen = 0;
#ifdef RT_PAD_FORM_SIDEWAYS
        if (at && !rthome_menu_open(&c->home)) {
            struct rtshape_out look;
            rtgcwii_wii_remote((struct rtgcwii*)(uintptr_t)c->gcwii, (uint32_t)chan, t, &look, 0);
            if (!look.pointer_shown) {
                at = 0;
                at_unseen = 1;
            }
        }
#endif
        const int32_t* level = 0;
#ifdef RT_PAD_FORM_POINTING
        /* The pointing form's roll, as the KPAD status under the HOME claim
         * keeps it (pad_gcwii_home_status; looked at, nothing taken), and
         * level once its GameCube controller has left (CodeRabbit on #610). */
        struct rtshape_out turned;
        if (rtslot_on(&w->slot, (uint32_t)chan)) {
            rtgcwii_wii_remote((struct rtgcwii*)(uintptr_t)c->gcwii, (uint32_t)chan, t, &turned, 0);
            level = turned.horizon;
        }
#endif
        for (i = 0; i < count; ++i) {
            pad_gcwii_wpad_status(status + (uint32_t)i * c->kpad_unified_bytes, remote_hold, at, level);
            if (at_unseen) status[(uint32_t)i * c->kpad_unified_bytes + RTHOME_WPAD_STATUS_BYTES - 2u] = PAD_FORMAT_STANDIN_DPD;
            pad_unified_format(c, status + (uint32_t)i * c->kpad_unified_bytes);
        }
        interrupts_restore(msr);
        return;
    }
#endif
    for (i = 0; i < count; ++i) {
        rthome_wpad_status(status + (uint32_t)i * c->kpad_unified_bytes, remote_hold, hold);
        pad_unified_format(c, status + (uint32_t)i * c->kpad_unified_bytes);
    }
    interrupts_restore(msr);
}
#endif

#ifdef RT_PAD_STANDIN
/* WPADGetInfoAsync(chan, info, callback): a 2006 KPAD game (Excite Truck)
 * asks for a Wii Remote's info and uses its samples only once the answer
 * comes. "No controller" (-1) on the stand-in's channel becomes the
 * stand-in's info, given at once: WPADInfo's 24 bytes (the camera, speaker
 * and attachment flags, two battery flags, then the battery level, the LED,
 * the protocol and the firmware), battery full and the player's LED, as
 * Dolphin's emulated Wii Remote answers; the callback is told it worked, a
 * little later, as a real Wii Remote's answer comes. */
#define PAD_INFO_BYTES 24u
#define PAD_INFO_ATTACH 8u        /* the attachment flag's word */
#define PAD_INFO_BATTERY 20u
#define PAD_INFO_LED 21u
#define PAD_INFO_BATTERY_FULL 4u
#define PAD_INFO_BUSY (-2)        /* WPAD_ERR_BUSY */

/* Before the hooked function runs: nonzero is its answer, given instead of
 * running it; 0 runs it. Only a blocking WPADGetInfo with the request built
 * in (RTGCWII_INFO_BLOCKING: Scarface: The World Is Yours) is answered here:
 * with no Wii Remote on the channel it sends nothing and still sleeps for the
 * reply, so on the stand-in's channel it is busy (-2) at once, and the game
 * skips its battery check, as a later game's WPADGetInfo does with
 * WPADGetInfoAsync busy. */
PAD_SEGMENT(info) int32_t pad_info_first(struct rt_pad_context* c, int32_t chan) {
    const struct rtgcwii* w = (const struct rtgcwii*)(uintptr_t)c->gcwii;
    if (!c->gcwii || w->info_answers != RTGCWII_INFO_BLOCKING || chan < 0 || chan >= (int32_t)RTGCWII_CHANNELS)
        return 0;
    return rtslot_on(&w->slot, (uint32_t)chan) ? PAD_INFO_BUSY : 0;
}

PAD_SEGMENT(info) int32_t pad_on_info(struct rt_pad_context* c, int32_t chan, uint8_t* info, uint32_t callback, int32_t result) {
    uint32_t msr, i;
    int on, pending;
    if (!c->gcwii || result != -1 || chan < 0 || chan >= (int32_t)RTGCWII_CHANNELS || !pad_in_ram(info) ||
        !pad_in_ram(info + PAD_INFO_BYTES - 1))
        return result;
    /* The check, the answer and the callback's place taken in one go, so
     * two requests on a channel can't both be taken: one answer at a time,
     * as WPAD has; a request before the last one's callback is told is busy
     * (the game asks again). */
    msr = interrupts_off();
    /* The permanent stand-in's own answer, whether or not the HOME Menu's
     * stand-in has its slot for now. */
    on = rtslot_on(&((const struct rtgcwii*)(uintptr_t)c->gcwii)->slot, (uint32_t)chan);
    pending = ((const struct rtgcwii*)(uintptr_t)c->gcwii)->info_callback[chan] != 0;
    /* A later game: busy, never an answer whose callback would have to wake
     * a WPADGetInfo already asleep (rtgcwii.info_answers). */
    if (((const struct rtgcwii*)(uintptr_t)c->gcwii)->info_answers != RTGCWII_INFO_ANSWER) pending = 1;
    if (!on || pending) {
        interrupts_restore(msr);
        return on ? PAD_INFO_BUSY : result;
    }
    for (i = 0; i < PAD_INFO_BYTES; ++i) info[i] = 0;
    /* An attachment in the forms that have one: the Nunchuk, and the
     * Classic Controller (its status and extension callback say so too;
     * CodeRabbit, fork #24). The sideways and pointing Wii Remotes have none. */
#if defined(RT_PAD_FORM_NUNCHUK) || !defined(RT_PAD_FORM_REMOTE)
    pad_put32(info + PAD_INFO_ATTACH, 1);
#endif
    info[PAD_INFO_BATTERY] = PAD_INFO_BATTERY_FULL;
    info[PAD_INFO_LED] = (uint8_t)(1u << (uint32_t)chan);
    /* Told at the game's next KPAD read (pad_gcwii_info_told): the game
     * notes it is waiting once this call returns. */
    if (callback != 0 && pad_in_ram((const void*)(uintptr_t)callback))
        ((struct rtgcwii*)(uintptr_t)c->gcwii)->info_callback[chan] = callback;
    interrupts_restore(msr);
    return 0;
}

#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
/* WPADRead(chan, status), for a game that reads WPAD itself (Punch-Out!!'s
 * pad manager): on the stand-in's channel the report it copied (none: no
 * Wii Remote there) becomes the stand-in's (rtgcwii_wpad_status), with the
 * pads read first as at a KPAD read, in `sized_for`, the format
 * pad_wread_format took as the call started. The game reading it there has
 * heard of the stand-in (rtgcwii_heard). */
PAD_SEGMENT(wread) void pad_on_wpad_read(struct rt_pad_context* c, int32_t chan, uint8_t* status, uint32_t sized_for) {
    struct rtgcwii* w = (struct rtgcwii*)(uintptr_t)c->gcwii;
    uint32_t msr;
    int camera = 0, real = 0;
    if (!c->gcwii || chan < 0 || chan >= (int32_t)RTGCWII_CHANNELS || !pad_in_ram(status) ||
        !pad_in_ram(status + RTGCWII_WPAD_FS_BYTES - 1))
        return;
    pad_gcwii_wii_read(c);
    /* Connected only: a report with no error is the pack's own, left as it
     * is, never taken for a real Wii Remote. It was read before the poll
     * below, so it acknowledges what was told before; the poll may tell
     * something newer, which then waits for the next read. */
    if (w->slot.inputless && (int8_t)status[RTGCWII_WPAD_ERR] == 0 && rtslot_on(&w->slot, (uint32_t)chan)) {
        /* (Only on the stand-in's own slot: a report on any other slot is a
         * real Wii Remote's, noted as usual below; CodeRabbit CLI.) */
        msr = interrupts_off();
        rtgcwii_heard(w, (uint32_t)chan);
        interrupts_restore(msr);
        pad_gcwii_read_pads(c);
        return;
    }
    /* The report's answer is noted before the pads are polled (as at a KPAD
     * read), so whatever the poll then learns is newer than this report and
     * stands (CodeRabbit on #616). */
    {
        /* What the game's own read says about a real Wii Remote there
         * (rtslot_wpad_read decides, the blank-report rule included). */
        uint32_t i, any = 0;
        for (i = 0; i < RTGCWII_WPAD_ERR; ++i) any |= status[i];
        msr = interrupts_off();
        real = rtslot_wpad_read(&w->slot, (uint32_t)chan, (int8_t)status[RTGCWII_WPAD_ERR], any == 0);
        interrupts_restore(msr);
    }
    /* The pads, whatever the report: a game that reads only WPAD
     * (Punch-Out!!) polls the adapter through here for every channel. */
    pad_gcwii_read_pads(c);
    /* A real Wii Remote's report stays (the stand-in steps aside, as when
     * WPADProbe finds one); otherwise the stand-in's report goes in only
     * if the channel is still its after the poll (rtgcwii_wpad_status). */
    if (real) return;
#if defined(RT_PAD_FORM_POINTING) || defined(RT_PAD_FORM_NUNCHUK)
    /* The pointing and Nunchuk forms with no camera switch found (or not
     * in RAM): the camera counts as on, as at a KPAD read
     * (pad_gcwii_camera_now; CodeRabbit CLI, fork #24). */
    camera = 1;
#endif
    if (w->kpad_dpd != 0) {
        /* KPAD's camera switch for this channel, as at a KPAD read. */
        const uint8_t* wants =
            (const uint8_t*)(uintptr_t)(w->kpad_dpd + (uint32_t)chan * w->kpad_dpd_stride + w->kpad_dpd_offset);
        if (pad_in_ram(wants)) camera = *(const volatile uint8_t*)wants != 0;
    }
    msr = interrupts_off();
    /* The HOME Menu's stand-in holding the channel in another shape (a
     * Classic Controller, on a channel it took free before a GameCube
     * controller came to that port): WPADProbe and the KPAD read answer in
     * its shape, so this form's report isn't given here either, and the
     * game's own report stays (CodeRabbit on #616). */
    const enum rtslot_owner owner = pad_owner(c, (uint32_t)chan, now());
    if (owner == RTSLOT_HOME && !pad_home_keeps_shape(c, (uint32_t)chan)) {
        interrupts_restore(msr);
        return;
    }
    if (rtgcwii_wpad_status(w, (uint32_t)chan, status, now(), camera, sized_for) != 0) {
        rtgcwii_heard(w, (uint32_t)chan);
        if (owner == RTSLOT_HOME) {
            /* Under the HOME Menu's stand-in, its buttons (HOME among
             * them), as the KPAD read gives them (pad_gcwii_home_status):
             * a game that reads its buttons from WPAD itself looks for
             * HOME there (Punch-Out!! refused every press without it,
             * console and Dolphin, 29 Nov). */
            uint32_t hold, trig, release;
            int32_t pointer[2];
            rthome_remote(&c->home, &hold, &trig, &release, pointer);
            status[0] = (uint8_t)(hold >> 8);
            status[1] = (uint8_t)hold;
        }
    }
    interrupts_restore(msr);
}

/* WPADRead(chan, status) is starting (WPAD's own runs next, then
 * pad_on_wpad_read): the data format the game's buffer is sized for, taken
 * before anything in the call can change it. That is the format the game
 * has, or a shorter one it is still asking for (rtgcwii_read_format;
 * CodeRabbit on #680). Taken any later, a format the game asks for meanwhile
 * would count: from the poll in pad_on_wpad_read (the game's connect and
 * extension callbacks, pad_gcwii_tell, in the PADRead it runs), or from
 * another thread once WPAD's own read is back (CodeRabbit CLI), and asking
 * for a Nunchuk format there put 50 bytes into a 42-byte buffer. A new
 * format counts from the game's next read. The hook keeps the answer on its
 * own stack, so reads on other channels or threads don't share it. */
PAD_SEGMENT(wread) uint32_t pad_wread_format(struct rt_pad_context* c, int32_t chan) {
    uint32_t msr, format;
    if (!c->gcwii || chan < 0 || chan >= (int32_t)RTGCWII_CHANNELS) return 0;
    msr = interrupts_off();
    format = rtgcwii_read_format((const struct rtgcwii*)(uintptr_t)c->gcwii, (uint32_t)chan);
    interrupts_restore(msr);
    return format;
}

/* WPADSetDataFormat(chan, format): "no controller" (-1) on the stand-in's
 * channel becomes done (0), the format noted for its reports (a game that
 * asks for the camera's gets the pointer's dots). */
int32_t pad_on_set_format(struct rt_pad_context* c, int32_t chan, uint32_t format, int32_t result, uint32_t asked) {
    struct rtgcwii* w = (struct rtgcwii*)(uintptr_t)c->gcwii;
    uint32_t msr;
    int on = 0;
    if (!c->gcwii || chan < 0 || chan >= (int32_t)RTGCWII_CHANNELS) return result;
    /* One step, interrupts off: no read of the game's sees WPAD's refusal
     * noted without the stand-in's taking it (CodeRabbit CLI on #670). */
    msr = interrupts_off();
#ifdef RT_PAD_CLASSIC_SOURCE
    pad_classic_format_taken(w, chan, format, asked, result);
#else
    (void)asked;
#endif
    /* A real Wii Remote took it: noted all the same, so the stand-in's
     * reports keep the format the game last asked for if it leaves. */
    if (result == 0) w->format[chan] = format;
    else if (result == -1 && (on = rtslot_on(&w->slot, (uint32_t)chan)) != 0) {
        w->format[chan] = format;
#ifdef RT_PAD_CLASSIC_SOURCE
        /* The game takes it as done: its reads there are this format's
         * size (CodeRabbit on #670). */
        rtslot_game_format_shown(&w->classic_wpad, (uint32_t)chan, format);
#endif
    }
    interrupts_restore(msr);
    return on ? 0 : result;
}
#endif
#endif

/* The game's connect callback for channel `chan`, told `reason` (0:
 * connected, -1: no controller, as WPAD reports them). Interrupts as the
 * game's PADRead had them: the game's code runs here. */
#ifndef RT_PAD_STANDIN
static void pad_tell_connect(const struct rt_pad_context* c, uint32_t chan, int32_t reason) {
    const uint32_t stride = c->kpad_connect_info & 0xFFFFu;
    uint32_t callback;
    if (chan >= RTHOME_CHANNELS || c->kpad_connect == 0) return;
    callback = *(const volatile uint32_t*)(uintptr_t)(c->kpad_connect + chan * stride);
    if (callback == 0 || !pad_in_ram((const void*)(uintptr_t)callback)) return;
    ((void (*)(int32_t, int32_t))(uintptr_t)callback)((int32_t)chan, reason);
}
#else
static int pad_tell_connect(const struct rt_pad_context* c, uint32_t chan, int32_t reason) {
    const uint32_t stride = c->kpad_connect_info & 0xFFFFu;
    uint32_t callback;
    if (chan >= RTHOME_CHANNELS) return 0;
    if (c->kpad_connect != 0) {
        callback = *(const volatile uint32_t*)(uintptr_t)(c->kpad_connect + chan * stride);
    } else {
        /* The 2006 WPAD's callback, in the channel's control block. */
        const struct rtgcwii* w = (const struct rtgcwii*)(uintptr_t)c->gcwii;
        uint32_t block;
        if (!c->gcwii || w->wpad_connect_table == 0) return 0;
        block = *(const volatile uint32_t*)(uintptr_t)(w->wpad_connect_table + chan * 4u);
        if (!pad_in_ram((const void*)(uintptr_t)block)) return 0;
        callback = *(const volatile uint32_t*)(uintptr_t)(block + w->wpad_connect_offset);
    }
    if (callback == 0 || !pad_in_ram((const void*)(uintptr_t)callback)) return 0;
    ((void (*)(int32_t, int32_t))(uintptr_t)callback)((int32_t)chan, reason);
    return 1;
}
#endif

#endif

#if defined(RT_PAD_STANDIN) && !defined(RT_PAD_NO_HOME)
/* The attachment the stand-in's form has, as WPAD reports it: a Nunchuk
 * (1), a Classic Controller (2); the sideways Wii Remote has none (-1). */
#if defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
#define PAD_EXTENSION_TYPE (-1)
#elif defined(RT_PAD_FORM_NUNCHUK)
#define PAD_EXTENSION_TYPE 1
#else
#define PAD_EXTENSION_TYPE 2
#endif

/* WPAD's extension callback for channel `chan` (the game's own, set with
 * WPADSetExtensionCallback; its slot is in the channel's control block)
 * told the stand-in's attachment, as WPAD tells it once it has read a Wii
 * Remote's extension. Super Mario Galaxy 2 notes "Nunchuk attached" only
 * from it, and asks for a Nunchuk until it hears. Called after the connect
 * callback, which may be what sets it (Galaxy 2's does), with interrupts
 * as the game's PADRead had them. */
static void pad_tell_extension(const struct rt_pad_context* c, uint32_t chan) {
#if PAD_EXTENSION_TYPE >= 0
    const struct rtgcwii* w = (const struct rtgcwii*)(uintptr_t)c->gcwii;
    uint32_t block, callback;
    if (!c->gcwii || w->wpad_ext_table == 0 || chan >= RTGCWII_CHANNELS) return;
    block = *(const volatile uint32_t*)(uintptr_t)(w->wpad_ext_table + chan * 4u);
    if (!pad_in_ram((const void*)(uintptr_t)block)) return;
    callback = *(const volatile uint32_t*)(uintptr_t)(block + w->wpad_ext_offset);
    if (callback == 0 || !pad_in_ram((const void*)(uintptr_t)callback)) return;
    {
        /* Only while the stand-in still holds the channel and its
         * "connected" still stands: a PADRead in between (an SI callback's,
         * with interrupts back on) may have found a real Wii Remote there.
         * A change after this check and before the callback runs isn't
         * caught; that window is left (CodeRabbit on #650). */
        const uint32_t msr = interrupts_off();
        const int holds = rtslot_on(&w->slot, chan) && ((w->slot.told >> chan) & 1u);
        interrupts_restore(msr);
        if (!holds) return;
    }
    ((void (*)(int32_t, int32_t))(uintptr_t)callback)((int32_t)chan, PAD_EXTENSION_TYPE);
#else
    (void)c;
    (void)chan;
#endif
}

/* The game's connect callback hears of the permanent stand-ins coming and
 * going, one change at a time from what is true now (rtgcwii_next_change),
 * with interrupts on for the game's code. A PADRead nested in this one (an
 * SI callback's) leaves the telling to it, which picks its change up. A
 * game that sets its callback after the first PADRead hears of the
 * controller at the next one. */
static void pad_gcwii_tell(struct rt_pad_context* c) {
    struct rtgcwii* w = (struct rtgcwii*)(uintptr_t)c->gcwii;
    uint32_t msr = interrupts_off(), chan;
    int32_t reason;
    if (rtslot_tell_busy(&w->slot)) {
        interrupts_restore(msr);
        return;
    }
    rtslot_tell_take(&w->slot);
    /* The HOME Menu's stand-in's channel stays connected while it is up
     * (a GameCube controller unplugged with its HOME Menu open); the gone
     * comes once the stand-in has ended. */
    /* Looked at again before each change: a callback (and the PADReads
     * it may make) can start or end the HOME Menu's stand-in. */
    uint32_t home_channel;
    /* A channel whose callback isn't set yet is passed over for the rest
     * of this pass (each channel tried once), not left blocking the others;
     * it is tried again at the next PADRead. */
    uint32_t skip = 0;
#ifdef RT_PAD_FORM_REMOTE
    const int remote_shapes = 1;
#else
    const int remote_shapes = 0;
#endif
    for (;;) {
        enum rtslot_after after;
        int told;
        /* What to tell is rtslot's to decide (the HOME Menu's rule
         * included); the slot is looked at again before each change: a
         * callback (and the PADReads it may make) can start or end the HOME
         * Menu's stand-in. */
        home_channel = c->home_on ? rthome_stand_in(&c->home, now()) : RTHOME_NO_CHANNEL;
#ifdef RT_PAD_FORM_REMOTE
        /* The HOME Menu's stand-in has ended but its "gone" isn't told yet
         * (it ended in a PADRead nested in this telling, which leaves the
         * HOME change to a later read): its record still names the
         * channel, so a "connected" there in another shape waits for that
         * "gone", which then comes first (CodeRabbit, fork #23). */
        if (home_channel == RTHOME_NO_CHANNEL) home_channel = pad_home_told(c);
#endif
        if (!rtslot_next_tell(&w->slot, home_channel, remote_shapes, skip, &chan, &reason)) break;
        interrupts_restore(msr);
        told = pad_tell_connect(c, chan, reason);
        msr = interrupts_off();
        after = rtslot_told(&w->slot, chan, reason, told);
        skip |= 1u << chan;
        if (after == RTSLOT_AFTER_EXTENSION) {
            /* What is plugged into it, as WPAD tells it once it has read the
             * Wii Remote's extension. */
            interrupts_restore(msr);
            pad_tell_extension(c, chan);
            msr = interrupts_off();
        } else if (after == RTSLOT_AFTER_CONNECTED) {
            int corrected;
            interrupts_restore(msr);
            corrected = pad_tell_connect(c, chan, 0);
            msr = interrupts_off();
            /* Not delivered (the game took its callback away): the game's
             * last word is still "gone", so a GameCube controller there
             * later is announced (CodeRabbit, fork #22). */
            if (corrected) rtslot_corrected(&w->slot, chan);
        }
    }
    rtslot_tell_give(&w->slot);
    interrupts_restore(msr);
}
#endif

#if defined(RT_PAD_STANDIN) && !defined(RT_PAD_NO_HOME) && !defined(RT_PAD_FORM_GAMECUBE)
/* The ports (a bit each) whose controller plays as a Wii controller:
 * rtslot_pad_hidden's numbers, which are the ports themselves but for
 * Default's USB pads, which play numbers apart from their ports. Every
 * user of those ports takes them from here (pad_gcwii_hide_ports,
 * pad_shot_combo, pad_on_si_probe). */
static uint32_t pad_gcwii_hidden_ports(const struct rtgcwii* w) {
    uint32_t hidden = rtslot_pad_hidden(&w->slot);
#if RTGCWII_USB_ONLY
    if (w->usb_only) hidden = rtgcwii_usb_ports(w, hidden);
#endif
    return hidden;
}
#endif

#if defined(RT_PAD_STANDIN) && !defined(RT_PAD_NO_HOME) && !defined(RT_PAD_FORM_GAMECUBE)
/* Once the stand-in has the ports (rtgcwii_pads) and the HOME check has
 * seen them: each port whose GameCube controller plays as a Wii controller
 * is shown to the game's PADRead as empty, so a game that reads both kinds
 * (Mario Kart Wii: one GameCube controller as a Wii Remote + Nunchuk was
 * two players) gets one player per person, the rule a Classic Controller's
 * own Wii Remote already follows (pad_classic_hidden). Which ports is
 * rtslot_pad_hidden's to say: not one whose number a real Wii Remote took,
 * nor any with "connected only". The motor bit goes too. SIProbe leaves
 * these ports to the game's own answer (pad_on_si_probe), but overlay_mask
 * keeps them, since the stand-in's rumble goes through it (pad_motor_set). */
static uint32_t pad_gcwii_hide_ports(const struct rtgcwii* w, uint8_t* status, uint32_t motor) {
    const uint32_t hidden = pad_gcwii_hidden_ports(w);
    uint32_t i, k;
    for (i = 0; i < GCAD_PORTS && i < RTGCWII_CHANNELS; ++i) {
        uint8_t* const s = status + i * PAD_STATUS_BYTES;
        if (!((hidden >> i) & 1u)) continue;
        for (k = 0; k < PAD_STATUS_BYTES; ++k) s[k] = 0;
        s[10] = 0xFF; /* PAD_ERR_NO_CONTROLLER */
        motor &= ~(0x80000000u >> i);
    }
    return motor;
}
#endif

#if defined(RT_PAD_STANDIN) && !defined(RT_PAD_NO_HOME) && !defined(RT_PAD_FORM_GAMECUBE)
/* In-game screenshots (L and R held, then Down) on the ports the stand-ins
 * play, in `pads`, the ports as the stand-in reads them: its GameCube
 * controllers and USB controllers (hidden from the game's PADRead, and
 * read by the hook itself in a game with none) and `classic`, the ports
 * the Classic Controllers were placed on (pad_classic_place, in a copy the
 * game never sees). The screenshot blob's PADRead hook sees none of them.
 * Just before the stand-in reads the ports, so the Down that completes it
 * is left out while it is held. */
static void pad_shot_combo(struct rt_pad_context* c, const struct rtgcwii* w, uint8_t* pads, uint32_t classic) {
    if (c->shot_take != 0 &&
        rtshot_pad_combo(c->shot_down, c->shot_masking, pads, pad_gcwii_hidden_ports(w) | classic))
        ((void (*)(void))(uintptr_t)c->shot_take)();
}
#endif

uint32_t pad_on_read(struct rt_pad_context* c, uint8_t* status, uint32_t motor) {
    const uint32_t msr = interrupts_off();
#ifndef RT_PAD_NO_HOME
    uint32_t leave = RTHOME_NO_CHANNEL, join = RTHOME_NO_CHANNEL;
#endif
    const uint32_t t = now();
    gcad* g = state(c);
    uint32_t i, mask = 0;
    gcad_pad usb_pads[GCAD_PORTS];
    uint32_t taken = 0, usb_present;
    const rtpadcal_table* cal = (const rtpadcal_table*)(uintptr_t)c->cal;
#if defined(RT_PAD_FORM_REMOTE) && !defined(RT_PAD_NO_HOME)
    /* The ports with the Classic Controllers placed (pad_classic_place), for
     * the stand-in and for the HOME check's copy of a Classic Controller's
     * HOME Menu port; placed_on: filled this read. */
    uint8_t placed[RTSRC_PORTS * RTSRC_PAD_BYTES];
    int placed_on = 0;
#endif
#if GCAD_EXTRAS && !defined(RT_PAD_NO_HOME)
    /* Each port's USB pad buttons beyond the GameCube status (gcad_pad.extra),
     * for the stand-in (rtgcwii.extra): 0 where none filled the port. */
    uint8_t extra[GCAD_PORTS] = {0, 0, 0, 0};
#endif
#if RTGCWII_USB_ONLY
    /* Each port's USB link (rtgcwii.port_link), for Default's stand-in. */
    uint8_t link[GCAD_PORTS] = {0, 0, 0, 0};
#endif
    for (i = 0; i < GCAD_PORTS; ++i) {
        uint8_t* own = status + i * PAD_STATUS_BYTES;
        if ((int8_t)own[10] != 0) continue;
        taken |= 1u << i;
        /* A controller in the Wii's own port: its calibration, if any, on
         * its analog bytes (from 2: stick x, y, C x, y, L, R). */
        if (cal) rtpadcal_apply(&cal->console[i], own + 2);
    }
    /* The Wii's own ports only (the stand-in, or the HOME Menu's combo on
     * a GameCube controller with no adapter): USB is never asked. */
    if (c->flags & RT_PAD_FLAG_NO_USB) {
        usb_present = 0;
    } else {
        gcad_tick(g, t);
        usb_present = gcad_read_ports(g, taken, usb_pads, t);
    }
    for (i = 0; i < GCAD_PORTS; ++i) {
        uint8_t* s = status + i * PAD_STATUS_BYTES;
        gcad_pad pad;
        /* A pad in the console's own port wins; only ports reporting an
         * error (none plugged, or not ready) take the adapter's. */
        if ((int8_t)s[10] == 0) continue;
        if (c->flags & RT_PAD_FLAG_DEMO) {
            /* A for 6 of every 64 reads (PADRead runs once a frame or so). */
            if (mask != 0) continue;
            pad.buttons = (c->reads & 63u) < 6u ? GCAD_PAD_A : 0u;
            pad.stick_x = pad.stick_y = pad.substick_x = pad.substick_y = 0;
            pad.trigger_l = pad.trigger_r = 0;
            pad.wireless = 1;
#if GCAD_EXTRAS
            pad.extra = 0;
#endif
        } else {
            if (!(usb_present & (1u << i))) continue;
            pad = usb_pads[i];
        }
        s[0] = (uint8_t)(pad.buttons >> 8);
        s[1] = (uint8_t)pad.buttons;
        s[2] = (uint8_t)pad.stick_x;
        s[3] = (uint8_t)pad.stick_y;
        s[4] = (uint8_t)pad.substick_x;
        s[5] = (uint8_t)pad.substick_y;
        s[6] = pad.trigger_l;
        s[7] = pad.trigger_r;
        s[8] = 0;
        s[9] = 0;
        s[10] = 0;
#if GCAD_EXTRAS && !defined(RT_PAD_NO_HOME)
        extra[i] = pad.extra;
#if RTGCWII_USB_ONLY
        /* A USB pad's link, for Default's stand-in (rtgcwii.usb_only). */
        if (!(c->flags & RT_PAD_FLAG_DEMO) && g->port_source[i] >= GCAD_PORTS && g->port_source[i] < 2u * GCAD_PORTS)
            link[i] = (uint8_t)(g->port_source[i] - GCAD_PORTS + 1u);
#endif
#endif
        mask |= 1u << i;
        if (!pad.wireless) motor |= 0x80000000u >> i;  /* PADRead's "has a motor" bits */
        /* Against the pad as it was when it last counted, not the last
         * read: a stick moved slowly, a few steps a read, still counts
         * once it has gone GCAD_ACTIVE_STEP, and a resting stick's wobble
         * never adds up to that. */
        if (gcad_pad_moved(&c->last[i], &pad)) {
            keep_screen_lit(c);
            c->last[i] = pad;
        }
    }
#if defined(RT_PAD_FORM_REMOTE)
    /* The Classic Controllers (#658), read before the stand-in takes the
     * ports (pad_classic_place, below). */
    if (c->gcwii && ((struct rtgcwii*)(uintptr_t)c->gcwii)->classic_wpad_read != 0)
        pad_classic_poll(c, (struct rtgcwii*)(uintptr_t)c->gcwii, t);
#endif
#ifdef RT_PAD_FORM_GAMECUBE
    /* The Classic Controllers (#658), after the console's ports and the
     * adapter's: a GameCube controller in a port comes first. Counted in
     * the mask, so SIProbe answers a controller there too (#510). */
    /* Read from WPAD itself first, where WPADRead was found (pad_classic_poll). */
    if (c->gcwii && ((struct rtgcwii*)(uintptr_t)c->gcwii)->classic_wpad_read != 0)
        pad_classic_poll(c, (struct rtgcwii*)(uintptr_t)c->gcwii, t);
    if (c->gcwii) {
        mask |= rtsrc_classic_fill(&((struct rtgcwii*)(uintptr_t)c->gcwii)->classic, status,
                                   PAD_CLASSIC_GRACE_MS * c->ticks_per_ms, t, 0, 0u);
        pad_classic_homes(c, (struct rtgcwii*)(uintptr_t)c->gcwii, status, t);
    }
#endif
    c->overlay_mask = mask;
    ++c->reads;
#ifndef RT_PAD_NO_HOME
    c->last_pad_read = t | 1u;
#endif
#if defined(RT_PAD_STANDIN) && !defined(RT_PAD_NO_HOME)
    if (c->gcwii) {
        /* Before the HOME Menu's stand-in looks at the combo: a port with a
         * permanent stand-in has its HOME on its own channel. */
        struct rtgcwii* w = (struct rtgcwii*)(uintptr_t)c->gcwii;
        /* The hook's own PADRead fills its scratch status; a game PADRead
         * (one nested in a callback the hook makes, too) fills the game's
         * (CodeRabbit on #609). */
        rtgcwii_read_by(w, t, status == c->pad_scratch);
#if GCAD_EXTRAS
        for (i = 0; i < RTGCWII_CHANNELS; ++i) w->extra[i] = extra[i];
#endif
#if RTGCWII_USB_ONLY
        for (i = 0; i < RTGCWII_CHANNELS; ++i) w->port_link[i] = link[i];
#endif
#ifdef RT_PAD_FORM_REMOTE
        /* The game's camera switch as it is now, before these samples move
         * the pointer (a switch turned on or off since the last KPAD read
         * counts from this sample; CodeRabbit, fork #23). */
        for (i = 0; i < RTGCWII_CHANNELS; ++i) pad_gcwii_camera_now(c, i);
#endif
#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS)
        /* While the game's HOME Menu runs, every stand-in's pointer is on
         * the control stick, as the hand of whoever opened it is
         * (rtshape.menu). */
        w->shape.menu = (uint32_t)pad_classic_menu_runs(c, t);
#endif
#ifndef RT_PAD_FORM_GAMECUBE
        {
            /* The ports as the stand-in reads them, and those of them the
             * Classic Controllers were placed on. (The GameCube controller
             * choice has no GameCube controller stand in for a Wii
             * controller: its ports are left to the game.) */
            uint8_t* pads = status;
            uint32_t classic_ports = 0;
#if defined(RT_PAD_FORM_REMOTE)
            /* With the Classic Controllers among the ports (pad_classic_place),
             * then their HOME, - and + (pad_classic_extras), and the HOME Menu
             * for each that newly pressed HOME (pad_classic_homes), as the
             * GameCube controller choice does once its ports are filled. */
            if (w->classic_wpad_read != 0 || w->classic_kpad != 0) {
                classic_ports = pad_classic_place(c, w, status, placed, t);
                placed_on = 1;
                pads = placed;
            }
#elif RTGCWII_USB_ONLY
            /* Default's USB pads on the lowest free Wii Remote numbers. */
            if (w->usb_only) rtgcwii_usb_place(w);
#endif
            pad_shot_combo(c, w, pads, classic_ports);
            rtgcwii_pads(w, pads, t);
#if defined(RT_PAD_FORM_REMOTE)
            if (placed_on) {
                pad_classic_extras(c, w, t);
                pad_classic_homes(c, w, status, t);
            }
#endif
        }
#endif
#ifdef RT_PAD_FORM_REMOTE
        /* Only the Wii Remote forms hook WPADRead (retell_ticks stays 0 in the others). */
        rtgcwii_retell(w, t);
#endif
#ifdef RT_PAD_RUMBLE
        /* With who holds each slot as it is now: a rumble whose controller
         * no longer plays its slot is turned off. */
        pad_motor_checks(c, w, t);
#endif
    }
#endif
#ifdef RT_PAD_CLASSIC_SOURCE
    {
        /* Start for the HOME Menu's stand-in as its Classic Controller's
         * HOME, and only that (pad_classic_home_port): set for the HOME
         * check, which takes the stand-in's copy of the port, and the game's
         * own buttons put back before the game sees the status. With L, R
         * and Z held too, Z is left out of the copy (the HOME Menu has no
         * use for it), so it never makes the combo. */
        int home = 0;
        const uint32_t start_port =
            c->gcwii ? pad_classic_home_port(c, (const struct rtgcwii*)(uintptr_t)c->gcwii, &home) : RTSRC_PORTS;
        uint8_t* const own = start_port < RTSRC_PORTS ? status + start_port * RTSRC_PAD_BYTES : 0;
#ifndef RT_PAD_FORM_GAMECUBE
        /* The Wii Remote choices place their Classic Controllers in a copy
         * of the ports (pad_classic_place), not the game's status: the HOME
         * check's copy of the port is the Classic Controller as placed, so
         * the HOME Menu gets its buttons and its left stick for the pointer,
         * and the game's own 12 bytes are put back after. */
        uint8_t game_own[RTSRC_PAD_BYTES];
        uint32_t at;
        if (own)
            for (at = 0; at < RTSRC_PAD_BYTES; ++at) {
                game_own[at] = own[at];
                own[at] = placed_on ? placed[start_port * RTSRC_PAD_BYTES + at] : 0u;
            }
#endif
        const uint8_t game_hi = own ? own[0] : 0u, game_lo = own ? own[1] : 0u;
        if (own) {
            uint32_t buttons = (((uint32_t)game_hi << 8) | game_lo) & ~RTSRC_START;
            if (home) buttons |= RTSRC_START;
            if ((buttons & RTSRC_COMBO) == RTSRC_COMBO) buttons &= ~RTSRC_Z;
            own[0] = (uint8_t)(buttons >> 8);
            own[1] = (uint8_t)buttons;
        }
        /* One with no port now: the HOME check sees that port with the
         * buttons still held from the press and nothing else, so a button
         * the GameCube controller there doesn't hold isn't taken as let go
         * (keep_pad), and the Classic Controller's, held all along, never
         * counts as a new press once it is back (CodeRabbit CLI). */
        uint8_t* const gone = !own && c->gcwii && c->home.port < RTSRC_PORTS &&
                                      pad_classic_home_gone(c, (const struct rtgcwii*)(uintptr_t)c->gcwii)
                                  ? status + c->home.port * RTSRC_PAD_BYTES
                                  : 0;
        uint8_t kept[RTSRC_PAD_BYTES];
        uint32_t byte;
        if (gone) {
            for (byte = 0; byte < RTSRC_PAD_BYTES; ++byte) {
                kept[byte] = gone[byte];
                gone[byte] = 0;
            }
            gone[0] = (uint8_t)(c->home.stale >> 8);
            gone[1] = (uint8_t)c->home.stale;
        }
        pad_leave_check(c, status, t);
        /* The game's own buttons back (+ or - is its Start). */
        if (own) {
            own[0] = game_hi;
            own[1] = game_lo;
        }
#ifndef RT_PAD_FORM_GAMECUBE
        if (own)
            for (at = 0; at < RTSRC_PAD_BYTES; ++at) own[at] = game_own[at];
#endif
        if (gone)
            for (byte = 0; byte < RTSRC_PAD_BYTES; ++byte) gone[byte] = kept[byte];
        /* A Classic Controller whose HOME Menu is up but which plays in no
         * port now (a GameCube controller took its, none free): the menu
         * gets nothing pressed, not that GameCube controller's buttons. */
        if (c->gcwii) pad_classic_home_lost(c, (const struct rtgcwii*)(uintptr_t)c->gcwii);
    }
#else
    pad_leave_check(c, status, t);
#endif
#if defined(RT_PAD_STANDIN) && !defined(RT_PAD_NO_HOME) && !defined(RT_PAD_FORM_GAMECUBE)
    /* The game gets no GameCube controller the stand-in plays as a Wii one. */
    if (c->gcwii) motor = pad_gcwii_hide_ports((const struct rtgcwii*)(uintptr_t)c->gcwii, status, motor);
#endif
#ifndef RT_PAD_NO_HOME
    if (c->kpad_connect != 0) {
#ifdef RT_PAD_STANDIN
        /* The stand-in comes and goes as a Wii Remote would, for a game
         * that reads only the channels its connect callback heard of; on a
         * channel the permanent stand-in holds, the game already has it. */
        uint32_t now_channel = c->home_on ? rthome_stand_in(&c->home, t) : RTHOME_NO_CHANNEL;
        /* Where the game hears of it is rtslot's to decide: not on a
         * channel the permanent stand-in holds or has told the game of (the
         * game has it already; the permanent stand-in's telling covers its
         * end), with the Wii Remote forms' rule for a HOME stand-in that
         * keeps its Classic shape (pad_gcwii_tell holds the Wii Remote's
         * "connected" back until it ends). */
#ifdef RT_PAD_FORM_REMOTE
        const int remote_shapes = 1;
#else
        const int remote_shapes = 0;
#endif
        if (c->gcwii && now_channel != RTHOME_NO_CHANNEL)
            now_channel = rtslot_home_announced(&((const struct rtgcwii*)(uintptr_t)c->gcwii)->slot, now_channel,
                                                remote_shapes);
#ifdef RT_PAD_FORM_GAMECUBE
        /* On a channel the game is shown nothing on (pad_classic_hidden),
         * WPAD told the game of the Wii Remote when it came and tells it
         * when it goes: the HOME Menu's stand-in there is told neither
         * connected nor gone. A "gone" after the menu would have a game
         * that reads only connected channels stop reading this one, and
         * the Classic Controller's samples with it. */
        if (c->gcwii && now_channel != RTHOME_NO_CHANNEL &&
            pad_classic_hidden(c, (const struct rtgcwii*)(uintptr_t)c->gcwii, now_channel))
            now_channel = RTHOME_NO_CHANNEL;
#endif
#else
        /* The stand-in comes and goes as a Wii Remote would, for a game
         * that reads only the channels its connect callback heard of. */
        const uint32_t now_channel = c->home_on ? rthome_stand_in(&c->home, t) : RTHOME_NO_CHANNEL;
#endif
        const uint32_t told_byte = (c->kpad_connect_info >> 16) & 0xFFu;
        const uint32_t told = told_byte == 0 ? RTHOME_NO_CHANNEL : told_byte - 1u;
#ifdef RT_PAD_STANDIN
        /* While the permanent stand-in's "connected" or "gone" is being
         * told (a PADRead nested in the game's connect callback), the HOME
         * Menu's change waits for a later read, so its word reaches the game
         * after that one, never before it (CodeRabbit, fork #22). */
        if (!(c->gcwii && rtslot_tell_busy(&((const struct rtgcwii*)(uintptr_t)c->gcwii)->slot))) {
#endif
        const uint32_t next = rthome_connect_change(told, now_channel, &leave, &join);
        c->kpad_connect_info = (c->kpad_connect_info & 0xFFFFu) |
                               ((next == RTHOME_NO_CHANNEL ? 0u : next + 1u) << 16);
#ifdef RT_PAD_STANDIN
        /* A real Wii Remote took the channel the HOME Menu's stand-in held:
         * its record is cleared, but the game isn't told "gone" for a
         * controller that is there (WPAD tells it when that one leaves;
         * CodeRabbit on #610 and fork #22). */
        if (leave != RTHOME_NO_CHANNEL && c->gcwii &&
            !rtslot_home_may_leave(&((const struct rtgcwii*)(uintptr_t)c->gcwii)->slot, leave))
            leave = RTHOME_NO_CHANNEL;
        /* The telling count taken now, with the change, so a PADRead nested
         * in an SI callback as interrupts come back can't tell the
         * permanent stand-in's news before the HOME Menu's (CodeRabbit on
         * #609); given back once both are told, below. */
        if ((leave != RTHOME_NO_CHANNEL || join != RTHOME_NO_CHANNEL) && c->gcwii)
            rtslot_tell_take(&((struct rtgcwii*)(uintptr_t)c->gcwii)->slot);
        }
#endif
    }
#endif
    interrupts_restore(msr);
#ifndef RT_PAD_NO_HOME
#ifdef RT_PAD_STANDIN
    if (leave != RTHOME_NO_CHANNEL || join != RTHOME_NO_CHANNEL) {
        /* While the HOME Menu's stand-in is told gone or connected, a
         * PADRead in the game's callback doesn't tell the permanent
         * stand-in's news (pad_gcwii_tell leaves it while `telling`): a
         * GameCube controller taking the channel the HOME Menu's stand-in
         * held is told connected only once the gone has returned, so the
         * game's disconnect callback can't finish after it and leave the
         * channel marked disconnected (Cake's review). A count, not a
         * flag: with a PADRead on another thread telling at the same time,
         * whichever ends first takes off only its own share. */
        struct rtgcwii* gw = c->gcwii ? (struct rtgcwii*)(uintptr_t)c->gcwii : 0;
        uint32_t flags;
        /* (The count was taken with the change, above.) */
        if (leave != RTHOME_NO_CHANNEL) {
            const int left = pad_tell_connect(c, leave, -1);
            /* Not delivered (the game cleared its callback as the HOME
             * Menu's stand-in ended): its record goes back to this channel,
             * so the "gone" is tried again at a later read and the
             * permanent stand-in's "connected" there keeps waiting for it
             * (pad_home_told), never reaching a game that still knows the
             * channel in the HOME stand-in's shape (CodeRabbit on #610). A
             * move to another channel in the same change waits too (its
             * "connected" comes after this "gone", from the same record at
             * that later read; CodeRabbit CLI). A record a nested read put
             * meanwhile is left as it is. */
            if (!left) {
                uint32_t now_byte;
                flags = interrupts_off();
                now_byte = (c->kpad_connect_info >> 16) & 0xFFu;
                if (now_byte == 0u || (join != RTHOME_NO_CHANNEL && now_byte == join + 1u))
                    c->kpad_connect_info = (c->kpad_connect_info & 0xFFFFu) | ((leave + 1u) << 16);
                interrupts_restore(flags);
                join = RTHOME_NO_CHANNEL;
            }
            /* A real Wii Remote that took the channel while "gone" was on
             * its way (a nested PADRead noted it as interrupts came back):
             * its "connected" may have come first, so the game hears
             * "connected" last, as the permanent stand-in's telling does
             * (CodeRabbit on #609). Checked while the count is held. */
            if (left && gw) {
                int after;
                flags = interrupts_off();
                after = rtslot_told(&gw->slot, leave, -1, 1) == RTSLOT_AFTER_CONNECTED;
                interrupts_restore(flags);
                if (after && pad_tell_connect(c, leave, 0)) {
                    flags = interrupts_off();
                    rtslot_corrected(&gw->slot, leave);
                    interrupts_restore(flags);
                }
            }
        }
        /* A "connected" that wasn't delivered (no callback yet): the record
         * goes back to "not told", so a later read announces it once the
         * game has a callback, instead of the game never hearing of the
         * channel (CodeRabbit on #650). A newer record is left as it is. */
        if (join != RTHOME_NO_CHANNEL && !pad_tell_connect(c, join, 0)) {
            flags = interrupts_off();
            if (((c->kpad_connect_info >> 16) & 0xFFu) == join + 1u) c->kpad_connect_info &= 0xFFFFu;
            interrupts_restore(flags);
        }
        if (gw) {
            flags = interrupts_off();
            rtslot_tell_give(&gw->slot);
            interrupts_restore(flags);
        }
    }
    if (c->gcwii && pad_can_tell(c)) pad_gcwii_tell(c);
#else
    if (leave != RTHOME_NO_CHANNEL) pad_tell_connect(c, leave, -1);
    if (join != RTHOME_NO_CHANNEL) pad_tell_connect(c, join, 0);
#endif
#endif
    return motor;
}

/* SIProbe(chan) has run (pad_hook_si_probe) and found `type`: a port the
 * last PADRead filled answers as a GameCube controller while nothing of
 * the console's own answers there, so a game that reads only the ports
 * SIProbe calls a controller takes the adapter's (#510). Before the first
 * filled read the game's own answer stands. No counter of its calls: the
 * context of the blob without the HOME Menu has no word left (256 bytes). */
uint32_t pad_on_si_probe(struct rt_pad_context* c, uint32_t chan, uint32_t type) {
#if defined(RT_PAD_STANDIN) && !defined(RT_PAD_NO_HOME) && !defined(RT_PAD_FORM_GAMECUBE)
    /* A port the game's PADRead is shown empty (pad_gcwii_hide_ports) is
     * answered as empty too, a Wii's own GameCube port included. */
    if (c->gcwii) {
        const struct rtgcwii* w = (const struct rtgcwii*)(uintptr_t)c->gcwii;
        return rt_si_probe_hidden(chan, type, c->overlay_mask, pad_gcwii_hidden_ports(w));
    }
#endif
    return rt_si_probe(chan, type, c->overlay_mask);
}

void pad_on_motor(struct rt_pad_context* c, int32_t chan, uint32_t command) {
    uint32_t msr;
    if (chan < 0 || chan >= (int32_t)GCAD_PORTS || !c->inited || (c->flags & RT_PAD_FLAG_NO_USB)) return;
    msr = interrupts_off();
    gcad_rumble((gcad*)(uintptr_t)c->state, (uint32_t)chan, (c->overlay_mask >> chan) & 1u ? command : 0u);
    interrupts_restore(msr);
}

#ifdef RT_PAD_RUMBLE
/* The console's rumble setting (WPAD's own word, rtgcwii.rumble_setting):
 * nonzero while rumble is on. The loader hooks WPADControlMotor only where
 * it found that word, so 0 never reaches here in a launch; it reads as on
 * only so a state without it can't fault. */
static int pad_rumble_allowed(const struct rtgcwii* w) {
    return w->rumble_setting == 0 || *(volatile const uint32_t*)(uintptr_t)w->rumble_setting != 0;
}

/* A motor (RTGCWII_MOTOR_*) on or off; callers have interrupts off, so the
 * motor and the slot's motor_to never disagree (the game's PADControlMotor
 * and WPADControlMotor turn them off and back as they were themselves).
 * A port's: the adapter or a USB pad where one plays it (pad_on_motor sends
 * them off otherwise), and the Wii's own port, through the game's
 * PADControlMotor (its hooked entry: the adapter hears it once more, the
 * same) or, in a game with none, the pad code's own polling. Only the
 * controller playing the port rumbles: one in the Wii's own port wins it
 * and the adapter's is told off, and an adapter's port has none in the
 * Wii's own (pad_on_read's merge). */
static void pad_motor_set(struct rt_pad_context* c, struct rtgcwii* w, uint32_t to, uint32_t on) {
    if (RTGCWII_MOTOR_IS_PORT(to)) {
        const uint32_t port = to - RTGCWII_MOTOR_PORT(0);
        pad_on_motor(c, (int32_t)port, on);
        if (w->pad_control_motor != 0) {
            ((void (*)(int32_t, uint32_t))(uintptr_t)w->pad_control_motor)((int32_t)port, on);
        } else if (w->native.on) {
            const uint32_t msr = interrupts_off();
            if (on) w->native.motor |= 1u << port;
            else w->native.motor &= ~(1u << port);
            interrupts_restore(msr);
        }
        return;
    }
    /* A Classic Controller's own Wii Remote (rtgcwii_motor_source's
     * `classic_remote`), through WPADControlMotor's original. */
    if (RTGCWII_MOTOR_IS_REMOTE(to)) pad_replay_wmotor((int32_t)(to - RTGCWII_MOTOR_REMOTE(0)), on);
}

/* The game's WPADControlMotor(chan, command) (pad_hook_wmotor): on a slot
 * the stand-in holds, the rumble goes to the controller playing it
 * (rtgcwii_motor). Returns 1 to leave the original out where no Wii Remote
 * of the game's own is there: the stand-in's slot, the HOME Menu's
 * stand-in's, or a channel whose Wii Remote has a Classic Controller the
 * game is shown nothing of (its rumble would reach that player, not the
 * one the game means). */
int32_t pad_on_wpad_motor(struct rt_pad_context* c, int32_t chan, uint32_t command) {
    struct rtgcwii* const w = (struct rtgcwii*)(uintptr_t)c->gcwii;
    struct rtgcwii_motor_steps m;
    enum rtslot_owner owner;
    int hidden = 0;
    uint32_t msr;
    if (!w || chan < 0 || (uint32_t)chan >= RTGCWII_CHANNELS) return 0;
    msr = interrupts_off();
    owner = pad_owner(c, (uint32_t)chan, now());
#ifdef RT_PAD_CLASSIC_SOURCE
    hidden = pad_classic_hidden(c, w, (uint32_t)chan);
#endif
    m = rtgcwii_motor(w, (uint32_t)chan, command, pad_rumble_allowed(w), owner,
                      rtgcwii_motor_source(w, (uint32_t)chan, 0));
    /* Sent before interrupts are back: a PADRead from the SI interrupt
     * between the record and the motor could stop it (pad_motor_checks)
     * and then see it started again with nothing recorded, left on until
     * the game rumbles that player again (review, #29). */
    if (m.stop) pad_motor_set(c, w, m.stop, 0);
    if (m.start) pad_motor_set(c, w, m.start, 1);
    interrupts_restore(msr);
    return owner == RTSLOT_STANDIN || owner == RTSLOT_HOME || hidden;
}

/* At each PADRead, interrupts off: each slot whose rumble's motor no
 * longer plays it (rtgcwii_motor_check) has that motor turned off there and
 * then, so no WPADControlMotor can come between the record and the motor
 * (the motors' own calls run with interrupts off too, pad_motor_set). */
static void pad_motor_checks(struct rt_pad_context* c, struct rtgcwii* w, uint32_t t) {
    uint32_t slot;
    const int allowed = pad_rumble_allowed(w);
    for (slot = 0; slot < RTGCWII_CHANNELS; ++slot) {
        const uint32_t stop =
            rtgcwii_motor_check(w, slot, pad_owner(c, slot, t), rtgcwii_motor_source(w, slot, 0), allowed);
        if (stop) pad_motor_set(c, w, stop, 0);
    }
}
#endif

void pad_on_complete(struct rt_pad_context* c, int32_t result, uint32_t tag) {
    const uint32_t msr = interrupts_off();
    ++c->replies;
    if (c->inited) gcad_on_reply((gcad*)(uintptr_t)c->state, tag, result, now());
    interrupts_restore(msr);
}
