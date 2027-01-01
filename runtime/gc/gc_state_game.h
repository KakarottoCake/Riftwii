/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Save states (gc_state.h), the part that runs inside the game: when a
 * state can be taken, the hardware's registers, the card's file, and the
 * two directions. Included by gc_rt.c after everything it uses. */
#ifndef RIFTWII_GC_STATE_GAME_H
#define RIFTWII_GC_STATE_GAME_H

#include "gc_list.h"

#define GC_STATE_HOLD_TICKS 24300000u      /* 0.4 s: the combo held this long */
/* How long an action looks for the best moment, then for a good one, then
 * for a passable one, before it is given up. */
#define GC_STATE_BEST 2u
#define GC_STATE_GOOD 1u
#define GC_STATE_PASSABLE 0u
#define GC_STATE_BEST_TICKS 91125000u      /* 1.5 s */
#define GC_STATE_GOOD_TICKS 182250000u     /* 3 s */
#define GC_STATE_GIVE_UP_TICKS 243000000u  /* 4 s */
#define GC_STATE_LOOK_TICKS 607500u        /* 10 ms: the wait inside one look */
#define GC_STATE_QUIET_TICKS 60750u        /* 1 ms: how long the sound has to be quiet */
#define GC_STATE_GP_TICKS 121500u          /* 2 ms: the graphics chip taking the last commands */
#define GC_STATE_PIPE_TICKS 60750u         /* 1 ms at most: the pipe's 32 bytes on their way to memory */
#define GC_STATE_RED_TICKS 42525000u       /* 0.7 s: a refusal stays on screen */
#define GC_STATE_TRIES 3u                  /* of each card transfer */
/* What one request to IOS's card driver moves: 32 KB, the most the Wii
 * games' runtime writes at once (rt_hook.h). */
#define GC_STATE_REQUEST_SECTORS 64u

#define GC_STATE_CP_FIFO 0xCC000020u       /* 16 half-words: base, end, marks, distance, write, read, breakpoint */
#define GC_STATE_CP_FIFO_COUNT 16u
/* The 32-bit addresses in there, each two of them. */
#define GC_STATE_LIST_BASE 0u
#define GC_STATE_LIST_END 1u               /* its last 32 bytes */
#define GC_STATE_LIST_WAITING 4u           /* bytes, not an address */
#define GC_STATE_LIST_WRITE 5u
#define GC_STATE_LIST_READ 6u
#define GC_STATE_LIST_BREAK 7u
#define GC_STATE_LIST_TAKEN_MAX 0x10000u   /* what fits struct gc_state_work's stream, with the commands before it */
#define GC_STATE_LIST_TICKS 607500u        /* 10 ms */
#define GC_STATE_CP_DISTANCE 0xCC000030u   /* two half-words: bytes waiting in the list */
#define GC_STATE_PE 0xCC001000u
#define GC_STATE_PE_COUNT 5u
#define GC_STATE_PE_SIGNALS 0xCC00100Au    /* bits 0, 1: token and finish raise an interrupt; 2, 3: they wait to */
#define GC_STATE_PE_TOKEN 0xCC00100Eu
#define GC_STATE_PI_MASK 0xCC003004u
#define GC_STATE_PI_FIFO 0xCC00300Cu       /* three words: base, end, write */
#define GC_STATE_PI_FIFO_WRAP 0x20000000u  /* read back with the write place, not part of it */
#define GC_STATE_AUDIO_START 0xCC005030u
#define GC_STATE_AUDIO_LEFT 0xCC00503Au    /* the audio DMA's 32-byte pieces left */
#define GC_STATE_AUDIO_LENGTH 0x7FFFu      /* ... of these, in its control register */
#define GC_STATE_DSP_MASKS 0x0150u         /* the three interrupts let through, each a bit above its signal */
#define GC_STATE_DSP_SIGNALS (GC_DSP_CSR_AIINT | GC_DSP_CSR_ARINT | GC_DSP_CSR_DSPINT)
#define GC_STATE_SI_OUT 0xCD006400u        /* each port's command, 12 bytes apart */
#define GC_STATE_SI_POLL 0xCD006430u
#define GC_STATE_SI_CONTROL 0xCD006434u    /* bit 0: a transfer is going */
#define GC_STATE_SI_MASKS 0x48000000u
#define GC_STATE_SI_STATUS 0xCD006438u
#define GC_STATE_SI_SEND 0x80000000u       /* the commands go out to the ports */
#define GC_STATE_EXI_CHANNELS 3u
#define GC_STATE_EXI_SIGNALS 0x000Au       /* in a channel's status: the device's interrupt, a transfer done */
#define GC_STATE_GATHER_PIPE 0xCC008000u
#define GC_STATE_HID2_WPE 0x40000000u      /* the gather pipe is on: the game has set up its graphics */
#define GC_STATE_HID2_LCE 0x10000000u      /* half the data cache is locked, as memory at 0xE0000000 */
#define GC_STATE_OS_CONTEXT 0x800000D4u    /* the SDK's current OSContext */
#define GC_STATE_CP_READ 0x0001u           /* in GC_CP_CR: the chip reads its list */
#define GC_STATE_CP_STOPS 0x0002u          /* ... up to the place the game set (GXEnableBreakPt) */
#define GC_STATE_CP_LINK 0x0010u           /* ... and the gather pipe adds to it */
#define GC_STATE_SR_COMMANDS_DONE 0x0008u  /* in GC_CP_SR: nothing taken from the list is left to do */
#define GC_STATE_SR_STOPPED 0x0010u        /* ... and the chip stands at that place */
#define GC_STATE_PHYSICAL 0x1FFFFFFFu

/* The bar's colours, two pixels a word (YUYV). */
#define GC_STATE_BAR_EMPTY 0x30803080u
#define GC_STATE_BAR_FULL 0xEB80EB80u
#define GC_STATE_BAR_DONE 0x903A9036u
#define GC_STATE_BAR_REFUSED 0x515A51F0u
#define GC_STATE_BAR_BLOCKS 16u            /* checked between two looks of the bar */
#define GC_STATE_BAR_LINES 5u              /* of each field */
#define GC_STATE_BAR_BOTTOM 24u            /* lines of each field under it: inside a TV's margin */

static uint32_t gc_crash_frame_limit(const struct gc_rt_context* ctx, uint32_t base);
typedef void (*gc_state_removed_fn)(int32_t chan, uint32_t os_context);

void gc_state_switch(struct gc_state_cpu* now, uint32_t stack_top, struct gc_rt_context* ctx);

static struct gc_state* gc_state_of(const struct gc_rt_context* ctx) {
    struct gc_state* st = (struct gc_state*)(uintptr_t)gc_cold(ctx)->state;
    return st != 0 && st->magic == GC_STATE_MAGIC ? st : 0;
}

static struct gc_state_work* gc_state_work(const struct gc_state* st) {
    return (struct gc_state_work*)(uintptr_t)st->work;
}

static uint32_t gc_state_hid2(void) {
    uint32_t value;
    __asm__ volatile("mfspr %0,920" : "=r"(value));
    return value;
}

/* ---- The moment ----------------------------------------------------- */

/* 1: 32 bytes of the gather pipe are on their way. Fewer than 32, which
 * wait for more, do not show here: the SDK waits for a 0 with some in it. */
static uint32_t gc_state_pipe_sends(void) {
    uint32_t value;
    __asm__ volatile("mfspr %0,921" : "=r"(value));
    return value & 1u;
}

/* One of the graphics chip's list registers as it is now (GC_STATE_LIST_*),
 * the low half-word first. */
static uint32_t gc_state_list_register(uint32_t place) {
    const uint32_t at = GC_STATE_CP_FIFO + 4u * place;
    return (uint32_t)gc_read16(at + 2u) << 16 | gc_read16(at);
}

/* At the end of its list, or at the place in it where the game has the chip
 * stop, with the next picture already behind it (Star Fox Adventures: never
 * at the end). It goes on from there with the kept registers. */
static int gc_state_graphics_idle(void) {
    const uint32_t status = gc_read16(GC_CP_SR);
    const uint32_t stopped = GC_STATE_SR_COMMANDS_DONE | GC_STATE_SR_STOPPED;
    if ((status & GC_CP_SR_IDLE) == GC_CP_SR_IDLE) return 1;
    return (status & stopped) == stopped && (gc_read16(GC_CP_CR) & GC_STATE_CP_STOPS) != 0;
}

/* gc_list_between_pictures for the list as it is now. */
static int gc_state_between_pictures(void) {
    const uint32_t base = gc_state_list_register(GC_STATE_LIST_BASE);
    const uint32_t bytes = gc_state_list_register(GC_STATE_LIST_END) + 32u - base;
    const uint32_t read = gc_state_list_register(GC_STATE_LIST_READ) - base;
    uint32_t back;
    if ((gc_state_hid2() & GC_STATE_HID2_WPE) == 0) return 1;  /* no graphics yet */
    if (base >= GC_STATE_MEM1_BYTES || bytes > GC_STATE_MEM1_BYTES - base || read >= bytes) return 0;
    /* The gather pipe writes past the data cache. The piece looked at may
     * go across the list's end, and a small list is looked at whole. */
    back = read < GC_LIST_BETWEEN_MAX ? read : GC_LIST_BETWEEN_MAX;
    if (bytes <= GC_LIST_BETWEEN_MAX) {
        gc_flush(GC_STATE_MEM1 + base, bytes);
    } else {
        gc_flush(GC_STATE_MEM1 + base + read - back, back);
        gc_flush(GC_STATE_MEM1 + base + bytes - (GC_LIST_BETWEEN_MAX - back), GC_LIST_BETWEEN_MAX - back);
    }
    return gc_list_between_pictures((const uint8_t*)(uintptr_t)(GC_STATE_MEM1 + base), bytes, read);
}

/* The graphics chip has finished what was sent to it. What waits in the
 * gather pipe for 32 bytes to be together goes with the state (gc_state_
 * take_pipe). */
static int gc_state_graphics_done(uint32_t moment) {
    const uint32_t started = gc_timebase();
    uint32_t signals;
    if ((gc_state_hid2() & GC_STATE_HID2_WPE) == 0) return 1;  /* no graphics yet */
    __asm__ volatile("sync" : : : "memory");
    while (gc_state_pipe_sends())
        if (gc_timebase() - started >= GC_STATE_GP_TICKS) return 0;
    while (!gc_state_graphics_idle())
        if (gc_timebase() - started >= GC_STATE_GP_TICKS) return 0;
    /* A signal of a finished picture on its way to the game would not be
     * in the state, and the loaded game would wait for it for ever. The
     * game takes it as soon as interrupts are back on. */
    signals = gc_read16(GC_STATE_PE_SIGNALS);
    if (((signals >> 2) & signals & 3u) != 0) return 0;
    /* The best moment is between two pictures: the chip's own memory is not
     * in the state. */
    return moment < GC_STATE_BEST || gc_state_between_pictures();
}

/* The DSP mixes the next sound buffer as soon as the one before starts to
 * play, and tells the game when it is done. Both have to be over in the
 * state and in the game it goes into, or the game would wait for a message
 * that came long ago. So: no signal and no mail waiting, and the playing
 * buffer past its middle. With only the first two, the DSP may still be
 * mixing: a load there silenced Mario Kart: Double Dash for good at the
 * next change of scene. Mail that still waits after GC_STATE_GOOD_TICKS is
 * mail the game does not take. */
static int gc_state_sound_done(const struct gc_rt_context* ctx, uint32_t moment) {
    const uint32_t csr = gc_read16(GC_DSP_CSR);
    const uint32_t playing = gc_read16(GC_AI_DMA_CONTROL);
    const uint32_t samples = gc_read32(GC_AI_CR);
    if (gc_cold(ctx)->ar_held || (csr & GC_DSP_CSR_DMA_BUSY) != 0) return 0;
    if ((csr & GC_STATE_DSP_SIGNALS & ((csr & GC_STATE_DSP_MASKS) >> 1)) != 0) return 0;
    if ((samples & GC_AI_INT) != 0 && (samples & GC_AI_INTMSK) != 0) return 0;
    if (moment != GC_STATE_PASSABLE && ((gc_read16(GC_DSP_MAIL_TO_DSP) | gc_read16(GC_DSP_MAIL_FROM_DSP)) & 0x8000u) != 0) return 0;
    return (playing & GC_AI_DMA_ON) == 0 || gc_read16(GC_STATE_AUDIO_LEFT) * 2u <= (playing & GC_STATE_AUDIO_LENGTH);
}

static uint32_t gc_state_exi(uint32_t channel, uint32_t reg) {
    return GC_EXI_REG_BASE + 4u * (5u * channel + reg);
}

static uint32_t gc_state_unready(const struct gc_rt_context* ctx, uint32_t moment) {
    const struct gc_card* card = (const struct gc_card*)(uintptr_t)ctx->card;
    const struct gc_disc_change* dc = (const struct gc_disc_change*)(uintptr_t)ctx->disc_change;
    uint32_t channel;
    if (ctx->io_job != 0 || ctx->io_pending != 0 || ctx->ipc_sending || ctx->storage_busy || ctx->io_running ||
        ctx->io_trace_where != 0 || ctx->io_stream_restart || ctx->read_state != GC_READ_NONE ||
        ctx->pending_cb != 0 || ctx->pending_type != 0 || (dc != 0 && dc->alarm_queued))
        return GC_STATE_BUSY_DISC;
    if (card != 0 && (card->selected || card->locked || card->tc_callback != 0 || card->exi_pending ||
                      !gc_card_quiet(ctx, gc_timebase())))
        return GC_STATE_BUSY_CARD;
    if ((gc_read32(GC_STATE_SI_CONTROL) & 1u) != 0) return GC_STATE_BUSY_CONTROLLERS;
    for (channel = 0; channel < GC_STATE_EXI_CHANNELS; ++channel)
        if ((gc_read32(gc_state_exi(channel, GC_EXI_CR)) & GC_EXI_CR_START) != 0) return GC_STATE_BUSY_CARD;
    if (!gc_state_sound_done(ctx, moment)) return GC_STATE_BUSY_SOUND;
    if (!gc_state_graphics_done(moment)) return GC_STATE_BUSY_GRAPHICS;
    /* The graphics chip may have taken a while. */
    return gc_state_sound_done(ctx, moment) ? GC_STATE_IDLE : GC_STATE_BUSY_SOUND;
}

/* ---- The bar -------------------------------------------------------- */

/* A bar near the bottom of the picture on screen, `part` of 256 filled.
 * It is drawn over the game's frame, which the game draws again. */
static void gc_state_bar(const struct gc_rt_context* ctx, uint32_t part, uint32_t colour) {
    const uint32_t hsw = gc_read16(GC_VI_HSW);
    const uint32_t stride = (hsw & 0xFFu) * 32u;
    const uint32_t words = ((hsw >> 8) & 0x7Fu) * 8u;
    const uint32_t lines = GC_VI_ACTIVE_LINES(gc_read16(GC_VI_VTR));
    const uint32_t from = words / 4u;
    const uint32_t full = from + words / 2u * part / 256u;
    uint32_t field;
    uint32_t line;
    uint32_t w;
    if (stride == 0 || words == 0 || lines < GC_STATE_BAR_BOTTOM + GC_STATE_BAR_LINES) return;
    for (field = 0; field < 2u; ++field) {
        const uint32_t base = gc_vi_fb(field == 0 ? GC_VI_TFBL : GC_VI_BFBL);
        const uint32_t first = base + (lines - GC_STATE_BAR_BOTTOM - GC_STATE_BAR_LINES) * stride;
        if (base == 0 || first + GC_STATE_BAR_LINES * stride > gc_crash_frame_limit(ctx, base)) continue;
        for (line = 0; line < GC_STATE_BAR_LINES; ++line) {
            volatile uint32_t* const row = (volatile uint32_t*)(uintptr_t)((first + line * stride) | 0xC0000000u);
            for (w = from; w < from + words / 2u; ++w) row[w] = w < full ? colour : GC_STATE_BAR_EMPTY;
        }
    }
}

/* ---- The hardware --------------------------------------------------- */

static void gc_state_keep_hardware(struct gc_state_hardware* hw) {
    uint32_t i;
    gc_vi_read_all(hw->vi);
    for (i = 0; i < GC_STATE_CP_FIFO_COUNT; ++i) hw->cp[i] = (uint16_t)gc_read16(GC_STATE_CP_FIFO + 2u * i);
    hw->cp_control = (uint16_t)gc_read16(GC_CP_CR);
    for (i = 0; i < GC_STATE_PE_COUNT; ++i) hw->pe[i] = (uint16_t)gc_read16(GC_STATE_PE + 2u * i);
    hw->pe_signals = gc_read16(GC_STATE_PE_SIGNALS) & 3u;
    hw->pe_token = gc_read16(GC_STATE_PE_TOKEN);
    for (i = 0; i < 3u; ++i) hw->pi_fifo[i] = gc_read32(GC_STATE_PI_FIFO + 4u * i);
    hw->pi_mask = gc_read32(GC_STATE_PI_MASK);
    hw->dsp_masks = gc_read16(GC_DSP_CSR) & GC_STATE_DSP_MASKS;
    hw->audio_start = gc_read16(GC_STATE_AUDIO_START) << 16 | gc_read16(GC_STATE_AUDIO_START + 2u);
    hw->audio_control = gc_read16(GC_AI_DMA_CONTROL);
    hw->ai_control = gc_read32(GC_AI_CR) & ~(GC_AI_INT | GC_AI_SCRESET);
    hw->ai_volume = gc_read32(GC_AI_VR);
    hw->ai_count = gc_read32(GC_AI_IT);
    hw->ai_samples = gc_read32(GC_AI_SC);
    for (i = 0; i < 4u; ++i) hw->si_out[i] = gc_read32(GC_STATE_SI_OUT + 12u * i);
    hw->si_poll = gc_read32(GC_STATE_SI_POLL);
    hw->si_masks = gc_read32(GC_STATE_SI_CONTROL) & GC_STATE_SI_MASKS;
    for (i = 0; i < GC_STATE_EXI_CHANNELS; ++i)
        hw->exi_masks[i] = gc_read32(gc_state_exi(i, GC_EXI_CSR)) & GC_EXI_CSR_MASKS;
    hw->locked_cache = (gc_state_hid2() & GC_STATE_HID2_LCE) != 0;
}

/* The picture's frame buffers and interrupts, and the whole mode only when
 * it is another one: setting it up again makes a TV lose the picture. */
static void gc_state_put_video(const uint32_t* kept) {
    uint32_t now[GC_STATE_VI_WORDS];
    uint32_t r;
    int same = 1;
    gc_vi_read_all(now);
    for (r = 0; r < GC_VI_REGISTERS; ++r) {
        const uint32_t offset = 2u * r;
        const int is_frame = offset >= 0x1Cu && offset < 0x2Cu;
        const int is_interrupt = offset >= 0x30u && offset < 0x40u;
        if (is_frame || is_interrupt || !gc_vi_is_setting(r)) continue;
        if (gc_vi_register(now, r) != gc_vi_register(kept, r)) same = 0;
    }
    if (!same) {
        gc_vi_write_all(kept);
        return;
    }
    for (r = 0x1Cu / 2u; r < 0x40u / 2u; ++r) {
        uint32_t value = gc_vi_register(kept, r);
        const uint32_t offset = 2u * r;
        if (!gc_vi_is_setting(r)) continue;
        if (offset >= 0x30u && (offset & 2u) == 0) value &= ~GC_VI_DI_STATUS;
        gc_write16(GC_VI_BASE + offset, value);
    }
}

static void gc_state_write_pipe(const uint8_t* bytes, uint32_t count) {
    volatile uint8_t* const pipe = (volatile uint8_t*)(uintptr_t)GC_STATE_GATHER_PIPE;
    uint32_t i;
    for (i = 0; i < count; ++i) *pipe = bytes[i];
}

/* The bytes `from` to 32 of a row that counts up, sent into the pipe, and
 * the 32 bytes that go out then, awaited in `line`. */
static int gc_state_fill_pipe(volatile uint8_t* line, uint32_t from) {
    const uint32_t started = gc_timebase();
    uint8_t number;
    line[GC_STATE_PIPE_BYTES - 1u] = 0xFF;
    gc_flush((uint32_t)(uintptr_t)line, GC_STATE_PIPE_BYTES);
    for (number = (uint8_t)from; number < GC_STATE_PIPE_BYTES; ++number) gc_state_write_pipe(&number, 1);
    __asm__ volatile("sync" : : : "memory");
    do {
        gc_invalidate((uint32_t)(uintptr_t)line, GC_STATE_PIPE_BYTES);
        if (line[GC_STATE_PIPE_BYTES - 1u] != 0xFF) return 1;
    } while (gc_timebase() - started < GC_STATE_PIPE_TICKS);
    return 0;
}

/* What waits in the gather pipe for 32 bytes to be together, taken out of
 * it into `bytes`; the count. Nothing tells how much there is. So the pipe
 * is turned away from the graphics chip's list to a buffer in MEM2, and 32
 * numbered bytes follow what it holds: the 32 that go out end with one whose
 * number tells how many came before them. As many numbers stay behind, and
 * are filled up and sent there too. */
static uint32_t gc_state_take_pipe(struct gc_state_work* work, const struct gc_state_hardware* hw, uint8_t* bytes) {
    const uint32_t started = gc_timebase();
    const uint32_t buffer = (uint32_t)(uintptr_t)work->sector;
    uint32_t count = 0;
    uint32_t i;
    if ((gc_state_hid2() & GC_STATE_HID2_WPE) == 0) return 0;
    while (gc_state_pipe_sends() && gc_timebase() - started < GC_STATE_PIPE_TICKS) {
    }
    gc_write16(GC_CP_CR, hw->cp_control & ~GC_STATE_CP_LINK);
    /* Its first line is also its last: the next 32 go to the same place. */
    for (i = 0; i < 3u; ++i) gc_write32(GC_STATE_PI_FIFO + 4u * i, buffer & GC_STATE_PHYSICAL);
    if (gc_state_fill_pipe(work->sector, 0)) {
        count = GC_STATE_PIPE_BYTES - 1u - work->sector[GC_STATE_PIPE_BYTES - 1u];
        if (count >= GC_STATE_PIPE_BYTES) count = 0;
        for (i = 0; i < count; ++i) bytes[i] = work->sector[i];
        if (count != 0) (void)gc_state_fill_pipe(work->sector, count);
    }
    for (i = 0; i < 3u; ++i) gc_write32(GC_STATE_PI_FIFO + 4u * i, hw->pi_fifo[i] & ~GC_STATE_PI_FIFO_WRAP);
    gc_write16(GC_CP_CR, hw->cp_control);
    return count;
}

/* A 32-bit address of the chip's list, in two half-words, the low one first. */
static uint32_t gc_state_list_address(const struct gc_state_hardware* hw, uint32_t place) {
    return hw->cp[2u * place] | (uint32_t)hw->cp[2u * place + 1u] << 16;
}

/* What the chip has taken of a command that is not all there yet, noted in
 * `hw` (gc_list.h). 0: it cannot be told now. */
static int gc_state_note_list(struct gc_state_hardware* hw) {
    const uint32_t memory_bytes = GC_STATE_MEM1_BYTES;
    uint32_t base;
    uint32_t bytes;
    uint32_t read;
    uint32_t write;
    struct gc_list_place place;
    uint32_t i;
    hw->list_taken = 0;
    hw->list_drawing = 0;
    if ((gc_state_hid2() & GC_STATE_HID2_WPE) == 0) return 1;  /* no graphics yet */
    for (i = 0; i < GC_STATE_CP_FIFO_COUNT; ++i) hw->cp[i] = (uint16_t)gc_read16(GC_STATE_CP_FIFO + 2u * i);
    base = gc_state_list_address(hw, GC_STATE_LIST_BASE);
    bytes = gc_state_list_address(hw, GC_STATE_LIST_END) + 32u - base;
    if (base >= memory_bytes || bytes > memory_bytes - base) return 0;
    read = gc_state_list_address(hw, GC_STATE_LIST_READ) - base;
    write = gc_state_list_address(hw, GC_STATE_LIST_WRITE) - base;
    /* A game has the chip stop between two commands, not in one. */
    if ((gc_read16(GC_CP_CR) & GC_STATE_CP_STOPS) != 0 && (gc_read16(GC_CP_SR) & GC_STATE_SR_STOPPED) != 0) return 1;
    /* A list that is full to the last byte looks like one that is empty. */
    if (read == write && gc_state_list_address(hw, GC_STATE_LIST_WAITING) != 0) return 0;
    /* The gather pipe writes past the data cache, which may still have what
     * the last look read. */
    gc_flush(GC_STATE_MEM1 + base, bytes);
    if (!gc_list_find_place((const uint8_t*)(uintptr_t)(GC_STATE_MEM1 + base), bytes,
                            read, write, (const uint8_t*)(uintptr_t)GC_STATE_MEM1, memory_bytes, &place))
        return 0;
    if (place.taken > GC_STATE_LIST_TAKEN_MAX) return 0;
    hw->list_taken = place.taken;
    hw->list_drawing = place.drawing;
    for (i = 0; i < 5u; ++i) hw->list_shape[i] = place.shape[i];
    hw->list_known = place.known;
    return 1;
}

static uint8_t* gc_state_put_word(uint8_t* at, uint32_t word) {
    uint32_t i;
    for (i = 0; i < 4u; ++i) *at++ = (uint8_t)(word >> (24u - 8u * i));
    return at;
}

static uint8_t* gc_state_put_register(uint8_t* at, uint32_t command, uint32_t reg, uint32_t word) {
    *at++ = (uint8_t)command;
    if (command == GC_LIST_CP) *at++ = (uint8_t)reg;
    return gc_state_put_word(at, word);
}

/* The state's list may go on in the middle of a command. A list of RiftWii's
 * own comes before it:
 * - after a reset, what the chip forgets by it and the SDK puts back after
 *   its own (GXAbortFrame): XF registers 0x1000 and 0x1012, BP 0x58. Without
 *   the second, matrices for textures are left out, and what a game projects
 *   lies wrong (Super Mario Sunshine's goop and shadows, on a Wii only);
 * - both halves of the texture cache are emptied (BP register 0x66, as the
 *   SDK's GXInvalidateTexAll): they hold textures of the game before the load;
 * - the state's mark is the last one again (BP register 0x48): a game may wait
 *   for the next one;
 * - what the chip had taken of the command goes to it once more, at the very
 *   end. A drawing's vertices are given as zeros, as the arrays they may be
 *   looked up in are still those of the game before: at worst that drawing
 *   has a wrong corner, in this one picture. */
static uint8_t* gc_state_put_xf(uint8_t* at, uint32_t reg, uint32_t word) {
    at[0] = GC_LIST_XF;
    at[1] = 0;  /* one word */
    at[2] = 0;
    at[3] = (uint8_t)(reg >> 8);
    at[4] = (uint8_t)reg;
    return gc_state_put_word(at + 5, word);
}
#define GC_STATE_AFTER_RESET_BYTES 23u
static uint8_t* gc_state_put_after_reset(uint8_t* at) {
    at = gc_state_put_xf(at, 0x1000u, 0x3Fu);
    at = gc_state_put_xf(at, 0x1012u, 1u);
    return gc_state_put_register(at, GC_LIST_BP, 0, 0x5800000Fu);
}

static void gc_state_prepare_graphics(struct gc_state_work* work, const struct gc_state_hardware* hw, int was_reset) {
    uint8_t* const area = work->stream;  /* the load is through with it */
    const uint32_t list = (uint32_t)(uintptr_t)area;
    const uint32_t commands =
        3u * 5u + (hw->list_drawing ? 5u * 6u : 0u) + (was_reset ? GC_STATE_AFTER_RESET_BYTES : 0u);
    const uint32_t bytes = (commands + hw->list_taken + 31u) & ~31u;
    const uint32_t ring = gc_state_list_address(hw, GC_STATE_LIST_BASE);
    const uint32_t ring_bytes = gc_state_list_address(hw, GC_STATE_LIST_END) + 32u - ring;
    const uint8_t* const commands_from = (const uint8_t*)(uintptr_t)(GC_STATE_MEM1 + ring);
    uint32_t from = gc_state_list_address(hw, GC_STATE_LIST_READ) - ring;
    /* Base, end, high and low mark, waiting, write, read, stop. */
    uint32_t setup[8];
    uint8_t* at = area;
    uint32_t started;
    uint32_t i;
    for (i = 0; i < bytes - commands - hw->list_taken; ++i) *at++ = GC_LIST_NOTHING;
    if (was_reset) at = gc_state_put_after_reset(at);
    at = gc_state_put_register(at, GC_LIST_BP, 0, 0x66001000u);
    at = gc_state_put_register(at, GC_LIST_BP, 0, 0x66001100u);
    at = gc_state_put_register(at, GC_LIST_BP, 0, 0x48000000u | (hw->pe_token & 0xFFFFu));
    from += from < hw->list_taken ? ring_bytes - hw->list_taken : 0u - hw->list_taken;
    if (hw->list_drawing) {
        const uint32_t format = commands_from[from] & 7u;
        at = gc_state_put_register(at, GC_LIST_CP, 0x50u, hw->list_shape[0]);
        at = gc_state_put_register(at, GC_LIST_CP, 0x60u, hw->list_shape[1]);
        /* One the drawing did without may not have been told since the mark:
         * the chip keeps its own, or later drawings would come out wrong. */
        for (i = 0; i < 3u; ++i) {
            if (hw->list_known >> (2u + i) & 1u) {
                at = gc_state_put_register(at, GC_LIST_CP, 0x70u + 0x10u * i + format, hw->list_shape[2u + i]);
            } else {
                uint32_t skipped;
                for (skipped = 0; skipped < 6u; ++skipped) *at++ = GC_LIST_NOTHING;
            }
        }
    }
    for (i = 0; i < hw->list_taken; ++i) {
        *at++ = hw->list_drawing && i >= GC_LIST_DRAW_HEADER ? 0 : commands_from[from];
        if (++from == ring_bytes) from = 0;
    }
    gc_flush(list, bytes);
    setup[0] = list & GC_STATE_PHYSICAL;
    setup[1] = setup[0] + bytes;
    setup[2] = bytes + 32u;
    setup[3] = 0;
    setup[4] = bytes;
    setup[5] = setup[0] + bytes;
    setup[6] = setup[0];
    setup[7] = 0;
    for (i = 0; i < 8u; ++i) {
        gc_write16(GC_STATE_CP_FIFO + 4u * i, setup[i] & 0xFFFFu);
        gc_write16(GC_STATE_CP_FIFO + 4u * i + 2u, setup[i] >> 16);
    }
    __asm__ volatile("sync" : : : "memory");
    started = gc_timebase();
    gc_write16(GC_CP_CR, GC_STATE_CP_READ);
    while ((gc_read16(GC_STATE_CP_DISTANCE) != 0 || gc_read16(GC_STATE_CP_DISTANCE + 2u) != 0 ||
            !gc_state_graphics_idle()) &&
           gc_timebase() - started < GC_STATE_LIST_TICKS) {
    }
    gc_write16(GC_CP_CR, 0);
}

/* The graphics chip stopped, given the state's list at its place in it,
 * and started again as the game had it. */
static void gc_state_put_graphics(struct gc_state_work* work, const struct gc_state_hardware* hw, int reset) {
    const int graphics_on = (gc_state_hid2() & GC_STATE_HID2_WPE) != 0;
    uint32_t i;
    /* A chip that stands between two commands is idle and takes another
     * list as it is, with all its settings. */
    if (reset) gc_gp_abort();
    gc_write16(GC_CP_CR, 0);
    gc_write16(GC_CP_CLEAR, 3);
    if (graphics_on) gc_state_prepare_graphics(work, hw, reset);
    for (i = 0; i < GC_STATE_CP_FIFO_COUNT; ++i) gc_write16(GC_STATE_CP_FIFO + 2u * i, hw->cp[i]);
    for (i = 0; i < 3u; ++i) gc_write32(GC_STATE_PI_FIFO + 4u * i, hw->pi_fifo[i] & ~GC_STATE_PI_FIFO_WRAP);
    for (i = 0; i < GC_STATE_PE_COUNT; ++i) gc_write16(GC_STATE_PE + 2u * i, hw->pe[i]);
    /* Bits 2 and 3 written as 1 take back a signal of the game before. */
    gc_write16(GC_STATE_PE_SIGNALS, hw->pe_signals | 0xCu);
    __asm__ volatile("sync" : : : "memory");
    gc_write16(GC_CP_CR, hw->cp_control);
    if (graphics_on && hw->pipe_bytes < GC_STATE_PIPE_BYTES) gc_state_write_pipe(hw->pipe, hw->pipe_bytes);
}

static void gc_state_put_sound(const struct gc_state_hardware* hw) {
    const uint32_t kept_bits = ~(GC_STATE_DSP_SIGNALS | GC_STATE_DSP_MASKS) & 0xFFFFu;
    /* The signals, here and below, written as 1 take back what the game
     * before the load had waiting: the state let none of them through. */
    gc_write16(GC_DSP_CSR, (gc_read16(GC_DSP_CSR) & kept_bits) | hw->dsp_masks | GC_STATE_DSP_SIGNALS);
    gc_write32(GC_AI_VR, hw->ai_volume);
    /* As many samples ahead as in the state. */
    gc_write32(GC_AI_IT, gc_read32(GC_AI_SC) + (hw->ai_count - hw->ai_samples));
    gc_write32(GC_AI_CR, hw->ai_control | GC_AI_INT);
    gc_write16(GC_STATE_AUDIO_START, hw->audio_start >> 16);
    gc_write16(GC_STATE_AUDIO_START + 2u, hw->audio_start);
    gc_write16(GC_AI_DMA_CONTROL, hw->audio_control);
}

static void gc_state_put_hardware(struct gc_state_work* work, const struct gc_state_hardware* hw, int reset_chip) {
    uint32_t i;
    gc_state_put_graphics(work, hw, reset_chip);
    gc_state_put_video(hw->vi);
    gc_state_put_sound(hw);
    for (i = 0; i < 4u; ++i) gc_write32(GC_STATE_SI_OUT + 12u * i, hw->si_out[i]);
    gc_write32(GC_STATE_SI_POLL, hw->si_poll);
    gc_write32(GC_STATE_SI_CONTROL, hw->si_masks);
    gc_write32(GC_STATE_SI_STATUS, GC_STATE_SI_SEND);
    for (i = 0; i < GC_STATE_EXI_CHANNELS; ++i) {
        const uint32_t csr = gc_state_exi(i, GC_EXI_CSR);
        gc_write32(csr, (gc_read32(csr) & GC_EXI_CSR_SETUP & ~GC_EXI_CSR_MASKS) | hw->exi_masks[i] |
                            GC_STATE_EXI_SIGNALS);
    }
    gc_write32(GC_STATE_PI_MASK, hw->pi_mask);
}

static void gc_state_copy_words(uint32_t to, uint32_t from, uint32_t bytes) { gc_copy_region(to, from, bytes); }

/* Half of the data cache locked as memory of its own, or not, as in the
 * state. What the half held must not be lost: 32 KB of clean lines (the
 * game's memory, just written out) push everything else out of the cache
 * first, as the SDK's LCEnable does. */
#define GC_STATE_CACHE_BYTES 0x8000u
static void gc_state_lock_cache(int on) {
    const uint32_t hid2 = gc_state_hid2();
    uint32_t line;
    if (((hid2 & GC_STATE_HID2_LCE) != 0) == (on != 0)) return;
    if (!on) {
        for (line = 0; line < GC_STATE_LOCKED_CACHE_BYTES; line += 32u)
            __asm__ volatile("dcbi 0,%0" : : "r"(GC_STATE_LOCKED_CACHE + line) : "memory");
        __asm__ volatile("sync\n\tmtspr 920,%0\n\tisync" : : "r"(hid2 & ~GC_STATE_HID2_LCE) : "memory");
        return;
    }
    for (line = GC_STATE_MEM1; line < GC_STATE_MEM1 + GC_STATE_CACHE_BYTES; line += 32u) {
        (void)gc_read32(line);
        __asm__ volatile("dcbst 0,%0" : : "r"(line) : "memory");
    }
    __asm__ volatile("sync\n\tmtspr 920,%0\n\tisync" : : "r"(hid2 | GC_STATE_HID2_LCE) : "memory");
    /* dcbz_l 0,line: the locked lines get their addresses. */
    for (line = 0; line < GC_STATE_LOCKED_CACHE_BYTES; line += 32u)
        __asm__ volatile("mr 11,%0\n\t.long 0x10005FEC" : : "r"(GC_STATE_LOCKED_CACHE + line) : "r11", "memory");
}

/* ---- RiftWii's own part --------------------------------------------- */

/* The `index`th piece of RiftWii's state that belongs to the game, in
 * words; 0: no more. The alarms are links of the game's own alarm queue,
 * which is in MEM1, so they go wherever it goes, with the notes of which
 * are in it. A new alarm of the game's belongs here too. */
GC_FLAG_CHECK(gc_state_rumble_is_a_word,
              sizeof(((struct gc_bt*)0)->rumble_want) == 4u && __builtin_offsetof(struct gc_bt, rumble_want) % 4u == 0,
              "gc_bt.rumble_want must be one aligned word");
/* What the game asked the Wii Remotes' motors for. */
static uint32_t* gc_state_rumble(const struct gc_rt_context* ctx) {
    struct gc_bt* const bt = (struct gc_bt*)(uintptr_t)ctx->bt;
    return bt != 0 ? (uint32_t*)(void*)bt->rumble_want : 0;
}

static uint32_t gc_state_own_piece(struct gc_rt_context* ctx, uint32_t index, uint32_t** at) {
    struct gc_rt_cold* const cold = gc_cold(ctx);
    struct gc_card* const card = (struct gc_card*)(uintptr_t)ctx->card;
    struct gc_disc_change* const dc = (struct gc_disc_change*)(uintptr_t)ctx->disc_change;
    *at = 0;
    if (index == 0) *at = &ctx->last_read_end;
    if (index == 1) *at = &ctx->alarm_queued;
    if (index == 2) *at = &ctx->io_queued;
    if (index == 3) *at = &ctx->volume_last;
    if (index <= 3) return 1;
    if (index == 4) {
        *at = &ctx->sample_quiet;  /* and sample_queued */
        return 2;
    }
    if (index == 5) {
        *at = &ctx->load_saved_heap;  /* load_next, load_request, load_heap */
        return 2u + 2u * GC_LOAD_SLOTS;
    }
    if (index == 6) *at = (uint32_t*)(void*)ctx->alarm;
    if (index == 7) *at = (uint32_t*)(void*)ctx->beat_alarm;
    if (index == 8) *at = (uint32_t*)(void*)ctx->io_alarm;
    if (index == 9) *at = (uint32_t*)(void*)ctx->sample_alarm;
    if (index == 10) *at = (uint32_t*)(void*)cold->ar_alarm;
    if (index <= 10) return GC_ALARM_BYTES / 4u;
    if (index == 11) {
        *at = &cold->ar_alarm_queued;  /* ar_held, ar_release_at */
        return 3;
    }
    if (index == 12) {
        *at = (uint32_t*)(uintptr_t)ctx->stream;
        return ctx->stream != 0 ? sizeof(struct gc_rt_stream) / 4u : 1u;
    }
    if (index == 13) {
        *at = card != 0 ? &card->irq_on : 0;  /* cmd, count, address, tc_callback, exi_pending, alarm_set */
        return 8;
    }
    if (index == 14) {
        *at = card != 0 ? (uint32_t*)(void*)card->alarm : 0;
        return GC_ALARM_BYTES / 4u;
    }
    if (index == 15) {
        *at = card != 0 ? &card->ext_callback : 0;
        return 1;
    }
    if (index == 16) {
        *at = dc != 0 ? &dc->state : 0;  /* due, looks, alarm_queued */
        return 4;
    }
    if (index == 17) {
        *at = dc != 0 ? (uint32_t*)(void*)dc->alarm : 0;
        return GC_DISC_ALARM_BYTES / 4u;
    }
    if (index == 18) *at = &ctx->commands;  /* the first one sets the heartbeat's alarm */
    if (index == 19) *at = gc_state_rumble(ctx);
    if (index <= 19) return 1;
    return 0;
}

static void gc_state_own(struct gc_rt_context* ctx, struct gc_state_kept* kept, int put_back) {
    uint32_t index;
    uint32_t used = 0;
    uint32_t words;
    uint32_t* at;
    uint32_t i;
    for (index = 0; (words = gc_state_own_piece(ctx, index, &at)) != 0; ++index) {
        if (at == 0) continue;
        if (words > GC_STATE_OWN_WORDS - used) break;
        for (i = 0; i < words; ++i) {
            if (put_back) at[i] = kept->own[used + i];
            else kept->own[used + i] = at[i];
        }
        used += words;
    }
    if (!put_back) kept->own_count = used;
}

static void gc_state_move_adapter(gcad* g, uint32_t by) {
    uint32_t i;
    g->change_time += by;
    g->link_time += by;
    g->data_time += by;
    for (i = 0; i < g->port_count; ++i) {
        g->port[i].origin_since += by;
        g->port[i].recal_since += by;
    }
}

/* The time base goes back with a state, and to where it was after a save.
 * The adapter's and the USB pads' driver measures its waits with it, so
 * its notes move along, as does the memory card's. */
static void gc_state_move_time(struct gc_rt_context* ctx, uint32_t by) {
    uint32_t i;
    if (ctx->gcad) {
        struct gc_gcad* const ad = (struct gc_gcad*)(uintptr_t)ctx->gcad;
        gc_state_move_adapter(&ad->g, by);
        gc_state_move_adapter(&ad->ven, by);
        for (i = 0; i < GCAD_HID_PADS; ++i) gc_state_move_adapter(&ad->pads[i], by);
    }
    ctx->usb_last_read += by;
    ctx->leave_since = 0;
    if (ctx->leave_card_quiet != 0) ctx->leave_card_quiet = (ctx->leave_card_quiet + by) | 1u;
    ctx->reset_down_since = 0;
    ctx->reset_request_at = 0;
}

/* ---- The file ------------------------------------------------------- */

/* `sectors` of the state's file at file sector `at`, from or to `buffer`
 * (MEM2, 32-byte aligned). Each piece is tried again a few times: a failed
 * read halfway through a load would cost the player the game. */
static uint32_t gc_state_transfer(struct gc_rt_context* ctx, const struct gc_state* st, int write, uint32_t at,
                                  uint32_t sectors, uint32_t buffer) {
    const struct gc_state_piece* pieces = (const struct gc_state_piece*)(uintptr_t)st->pieces;
    while (sectors != 0) {
        uint32_t count = sectors < GC_STATE_REQUEST_SECTORS ? sectors : GC_STATE_REQUEST_SECTORS;
        const uint32_t sector = gc_state_sector(pieces, st->piece_count, at, &count);
        uint32_t tries;
        int ok = 0;
        if (count == 0) return GC_STATE_TOO_BIG;
        for (tries = 0; tries < GC_STATE_TRIES && !ok; ++tries) {
            /* A request that timed out may still be IOS's, with its buffer. */
            if (tries != 0 && !gc_io_drain(ctx, 1)) return GC_STATE_NO_CARD_ACCESS;
            if (write) {
                const int32_t answer = gc_sd_write(ctx, sector, count, buffer);
                ok = answer >= 0;
                if (!ok) ctx->last_error = answer;
            } else {
                ok = gc_sd_read(ctx, sector, count, buffer);
            }
        }
        if (!ok) return GC_STATE_NO_CARD_ACCESS;
        at += count;
        sectors -= count;
        buffer += count * GC_STATE_SECTOR;
    }
    return GC_STATE_OK;
}

/* The state's parts, one after another. Part 0 tells the rest, so it is
 * the first in the file. */
#define GC_STATE_PARTS 6u
#define GC_STATE_PART_MEM1 1u
static uint32_t gc_state_part(const struct gc_rt_context* ctx, struct gc_state* st, uint32_t part, uint32_t* bytes) {
    const struct gc_rt_stream* stream = (const struct gc_rt_stream*)(uintptr_t)ctx->stream;
    *bytes = 0;
    if (part == 0) {
        *bytes = sizeof(st->kept);
        return (uint32_t)(uintptr_t)&st->kept;
    }
    if (part == GC_STATE_PART_MEM1) {
        *bytes = GC_STATE_MEM1_BYTES;
        return GC_STATE_MEM1;
    }
    if (part == 2) {
        *bytes = GC_STATE_ARAM_BYTES;
        return GC_STATE_ARAM;
    }
    if (part == 3 && stream != 0) {
        *bytes = stream->buf_bytes;
        return stream->buf;
    }
    if (part == 4 && st->kept.hardware.locked_cache) {
        *bytes = GC_STATE_LOCKED_CACHE_BYTES;
        return (uint32_t)(uintptr_t)gc_state_work(st)->locked_cache;
    }
    if (part == 5 && st->kept.hardware.extra_bytes == st->extra_bytes) {
        *bytes = st->extra_bytes;
        return st->extra;
    }
    return 0;
}

/* The chunk stream, on the action's own stack. */
struct gc_state_file {
    uint32_t at;       /* the next file sector */
    uint32_t used;     /* bytes in work->stream */
    uint32_t taken;    /* reading: of those, the ones already unpacked */
    uint32_t block;    /* the next block's number */
    uint32_t done;     /* writing: unpacked bytes behind it, for the bar */
};

/* Moves the rest of the stream to its front. Blocks are whole 32-byte
 * lines, so what follows stays aligned for the card. */
static void gc_state_stream_shift(struct gc_state_work* work, struct gc_state_file* file, uint32_t bytes) {
    const uint32_t stream = (uint32_t)(uintptr_t)work->stream;
    gc_state_copy_words(stream, stream + bytes, file->used - bytes);
    file->used -= bytes;
}

static uint32_t gc_state_write_chunk(struct gc_rt_context* ctx, struct gc_state* st, struct gc_state_file* file,
                                     uint32_t sectors) {
    struct gc_state_work* const work = gc_state_work(st);
    uint32_t result;
    if (file->at + sectors > st->file_sectors) return GC_STATE_TOO_BIG;
    result = gc_state_transfer(ctx, st, 1, file->at, sectors, (uint32_t)(uintptr_t)work->stream);
    file->at += sectors;
    return result;
}

static __attribute__((optimize("O2"))) uint32_t gc_state_pack(struct gc_state_work* work, const uint32_t* from,
                                                              uint32_t words, uint32_t* to) {
    return gc_pack_words(from, words, to, words, work->table);
}

static uint32_t gc_state_write_block(struct gc_rt_context* ctx, struct gc_state* st, struct gc_state_file* file,
                                     uint32_t from, uint32_t bytes) {
    struct gc_state_work* const work = gc_state_work(st);
    struct gc_state_block* const block = (struct gc_state_block*)(void*)(work->stream + file->used);
    uint32_t* const data = (uint32_t*)(void*)(block + 1);
    uint32_t stored = gc_state_pack(work, (const uint32_t*)(uintptr_t)from, bytes / 4u, data) * 4u;
    if (stored == 0 || stored >= bytes) {
        gc_state_copy_words((uint32_t)(uintptr_t)data, from, bytes);
        stored = bytes;
    }
    block->number = file->block++;
    block->bytes = bytes;
    block->stored = stored;
    block->sum = gc_state_block_sum(block);
    file->used += ((uint32_t)sizeof(*block) + stored + 31u) & ~31u;
    file->done += bytes;
    /* Twice for the block that fills two chunks to the byte: what is left
     * has to be under a chunk, for the next block to fit behind it. */
    while (file->used >= GC_STATE_CHUNK_BYTES) {
        const uint32_t result = gc_state_write_chunk(ctx, st, file, GC_STATE_CHUNK_SECTORS);
        if (result != GC_STATE_OK) return result;
        gc_state_stream_shift(work, file, GC_STATE_CHUNK_BYTES);
        gc_state_bar(ctx,
                     file->done / ((GC_STATE_MEM1_BYTES + GC_STATE_ARAM_BYTES + st->kept.hardware.extra_bytes) / 256u),
                     GC_STATE_BAR_FULL);
    }
    return GC_STATE_OK;
}

static __attribute__((optimize("O2"))) int gc_state_unpack(const uint32_t* from, uint32_t stored, uint32_t* to,
                                                           uint32_t bytes) {
    if (stored == bytes) {
        uint32_t i;
        for (i = 0; i < bytes / 4u; ++i) to[i] = from[i];
        return 1;
    }
    return gc_unpack_words(from, stored / 4u, to, bytes / 4u);
}

/* At least `bytes` of the stream in memory, from file->taken on. */
static uint32_t gc_state_read_ahead(struct gc_rt_context* ctx, struct gc_state* st, struct gc_state_file* file,
                                    uint32_t bytes) {
    struct gc_state_work* const work = gc_state_work(st);
    uint32_t sectors = GC_STATE_CHUNK_SECTORS;
    uint32_t result;
    if (file->used - file->taken >= bytes) return GC_STATE_OK;
    gc_state_stream_shift(work, file, file->taken);
    file->taken = 0;
    if (sectors > st->file_sectors - file->at) sectors = st->file_sectors - file->at;
    result = gc_state_transfer(ctx, st, 0, file->at, sectors, (uint32_t)(uintptr_t)work->stream + file->used);
    file->at += sectors;
    file->used += sectors * GC_STATE_SECTOR;
    if (result != GC_STATE_OK) return result;
    return file->used >= bytes ? GC_STATE_OK : GC_STATE_DAMAGED;
}

/* The next block, read and checked, in the stream. */
static uint32_t gc_state_next_block(struct gc_rt_context* ctx, struct gc_state* st, struct gc_state_file* file,
                                    const struct gc_state_block** found) {
    struct gc_state_work* const work = gc_state_work(st);
    const struct gc_state_block* block;
    uint32_t stored;
    uint32_t result = gc_state_read_ahead(ctx, st, file, sizeof(*block));
    if (result != GC_STATE_OK) return result;
    block = (const struct gc_state_block*)(const void*)(work->stream + file->taken);
    stored = block->stored;
    if (block->number != file->block || block->bytes > GC_STATE_BLOCK_BYTES || stored == 0 || stored > block->bytes ||
        (stored & 3u) != 0)
        return GC_STATE_DAMAGED;
    result = gc_state_read_ahead(ctx, st, file, (uint32_t)sizeof(*block) + stored);
    if (result != GC_STATE_OK) return result;
    block = (const struct gc_state_block*)(const void*)(work->stream + file->taken);  /* it may have moved */
    if (gc_state_block_sum(block) != block->sum) return GC_STATE_DAMAGED;
    *found = block;
    return GC_STATE_OK;
}

static void gc_state_block_taken(struct gc_state_file* file, uint32_t stored) {
    file->taken += ((uint32_t)sizeof(struct gc_state_block) + stored + 31u) & ~31u;
    file->block++;
}

/* The next block, unpacked to where it belongs. */
static uint32_t gc_state_read_block(struct gc_rt_context* ctx, struct gc_state* st, struct gc_state_file* file,
                                    uint32_t to, uint32_t bytes) {
    const struct gc_state_block* block = 0;
    const uint32_t result = gc_state_next_block(ctx, st, file, &block);
    if (result != GC_STATE_OK) return result;
    if (block->bytes != bytes) return GC_STATE_DAMAGED;
    /* From the first block of the game's memory on there is no way back:
     * this stays set for whatever fails after it, until the next action. */
    if (file->block != 0) st->broken = 1;
    if (!gc_state_unpack((const uint32_t*)(const void*)(block + 1), block->stored, (uint32_t*)(uintptr_t)to, bytes))
        return GC_STATE_DAMAGED;
    gc_state_block_taken(file, block->stored);
    return GC_STATE_OK;
}

/* Every part of the state, a block at a time, in the given direction. */
static void gc_state_file_start(struct gc_state_file* file) {
    file->at = GC_STATE_DATA_SECTOR;
    file->used = 0;
    file->taken = 0;
    file->block = 0;
    file->done = 0;
}

/* Every block of the file, before a load replaces the first byte of the
 * game: a damaged state is refused, and the game goes on. */
static uint32_t gc_state_check_blocks(struct gc_rt_context* ctx, struct gc_state* st, uint32_t blocks) {
    struct gc_state_file file;
    gc_state_file_start(&file);
    while (file.block < blocks) {
        const struct gc_state_block* block = 0;
        const uint32_t result = gc_state_next_block(ctx, st, &file, &block);
        if (result != GC_STATE_OK) return result;
        gc_state_block_taken(&file, block->stored);
        if (file.block % GC_STATE_BAR_BLOCKS == 0) gc_state_bar(ctx, file.block * 256u / blocks, GC_STATE_BAR_FULL);
    }
    return GC_STATE_OK;
}

static uint32_t gc_state_parts(struct gc_rt_context* ctx, struct gc_state* st, struct gc_state_file* file, int write) {
    uint32_t part;
    gc_state_file_start(file);
    for (part = 0; part < GC_STATE_PARTS; ++part) {
        uint32_t bytes;
        uint32_t address = gc_state_part(ctx, st, part, &bytes);
        while (bytes != 0) {
            const uint32_t n = bytes < GC_STATE_BLOCK_BYTES ? bytes : GC_STATE_BLOCK_BYTES;
            const uint32_t result = write ? gc_state_write_block(ctx, st, file, address, n)
                                          : gc_state_read_block(ctx, st, file, address, n);
            if (result != GC_STATE_OK) return result;
            if (!write) {
                /* Out of the CPU's cache: the graphics chip, the DSP and
                 * the ARAM's transfers read memory itself. */
                gc_flush(address, n);
                if (part == GC_STATE_PART_MEM1) gc_icache_invalidate(address, n);  /* code among it */
            }
            address += n;
            bytes -= n;
        }
    }
    return GC_STATE_OK;
}

/* One of the file's first sectors, `words` of it from or to `data`. */
static uint32_t gc_state_sector_words(struct gc_rt_context* ctx, struct gc_state* st, int write, uint32_t sector,
                                      uint32_t* data, uint32_t words) {
    struct gc_state_work* const work = gc_state_work(st);
    uint32_t* const buffer = (uint32_t*)(void*)work->sector;
    uint32_t result;
    uint32_t i;
    if (write) {
        for (i = 0; i < GC_STATE_SECTOR / 4u; ++i) buffer[i] = i < words ? data[i] : 0;
    }
    result = gc_state_transfer(ctx, st, write, sector, 1, (uint32_t)(uintptr_t)buffer);
    if (!write) {
        for (i = 0; i < words; ++i) data[i] = buffer[i];
    }
    return result;
}

/* ---- The two directions --------------------------------------------- */

/* What the game saved is on the SD card before anything else, whichever
 * way the action ends. */
static int gc_state_card_written(struct gc_rt_context* ctx) {
    struct gc_card* const card = (struct gc_card*)(uintptr_t)ctx->card;
    if (card == 0 || card->dirty_count == 0) return 1;
    gc_card_flush(ctx, card, 1);
    return card->dirty_count == 0;
}

/* Whether the game uses a memory card that RiftWii does not keep: its
 * contents cannot be compared, so nothing could tell a loaded game that
 * they changed. A card in slot B counts while the game has it mounted: the
 * SDK's EXI control block then says the channel is attached. The block's
 * callback stays behind when the game lets go of the channel (Sonic
 * Adventure 2 tries slot B at its start), and the slot's own "card is in"
 * signal also reads as set on consoles without one (Dolphin). */
static int gc_state_real_card(const struct gc_rt_context* ctx) {
    const struct gc_card* const card = (const struct gc_card*)(uintptr_t)ctx->card;
    if (card == 0) return 1;  /* slot A is the console's own */
    return card->ecb != 0 && (gc_read32(card->ecb + card->ecb_stride + GC_CARD_ECB_STATE) & GC_CARD_ECB_ATTACHED) != 0;
}

static void gc_state_card_now(const struct gc_rt_context* ctx, uint32_t* sums, uint32_t* bytes) {
    const struct gc_card* const card = (const struct gc_card*)(uintptr_t)ctx->card;
    sums[0] = 0;
    sums[1] = 0;
    *bytes = 0;
    if (card == 0) return;
    *bytes = card->bytes;
    gc_state_card_sum((const uint32_t*)(uintptr_t)card->image, card->bytes / 4u, sums);
}

/* Whether the game has put anything into the Wii's extra memory. */
static int gc_state_extra_used(const struct gc_state* st) {
    const uint32_t* at = (const uint32_t*)(uintptr_t)st->extra;
    const uint32_t* const end = at + st->extra_bytes / 4u;
    for (; at != end; at += 8) {
        if ((at[0] | at[1] | at[2] | at[3] | at[4] | at[5] | at[6] | at[7]) != 0) return 1;
    }
    return 0;
}

static void gc_state_empty_extra(const struct gc_state* st) {
    uint32_t* at = (uint32_t*)(uintptr_t)st->extra;
    uint32_t* const end = at + st->extra_bytes / 4u;
    while (at != end) *at++ = 0;
    gc_flush(st->extra, st->extra_bytes);
}

static uint32_t gc_state_save(struct gc_rt_context* ctx, struct gc_state* st) {
    const struct gc_disc_change* const dc = (const struct gc_disc_change*)(uintptr_t)ctx->disc_change;
    struct gc_state_header header;
    struct gc_state_file file;
    uint32_t result;
    uint32_t i;
    for (i = 0; i < sizeof(header) / 4u; ++i) (&header.magic)[i] = 0;
    gc_flush(st->extra, st->extra_bytes);
    st->kept.hardware.extra_bytes = gc_state_extra_used(st) ? st->extra_bytes : 0;
    if (st->kept.hardware.extra_bytes != 0 && st->file_sectors < GC_STATE_FILE_BYTES_EXTRA / GC_STATE_SECTOR)
        return GC_STATE_NEEDS_ROOM;
    /* The old state is gone from here on. */
    result = gc_state_sector_words(ctx, st, 1, 0, &header.magic, sizeof(header) / 4u);
    if (result != GC_STATE_OK) return result;
    if (st->kept.hardware.locked_cache)
        gc_state_copy_words((uint32_t)(uintptr_t)gc_state_work(st)->locked_cache, GC_STATE_LOCKED_CACHE,
                            GC_STATE_LOCKED_CACHE_BYTES);
    /* What the graphics chip and the DSP wrote is in memory, what the game
     * wrote may be in the cache only: after this, reading sees both. */
    gc_flush(GC_STATE_MEM1, GC_STATE_MEM1_BYTES);
    gc_flush(GC_STATE_ARAM, GC_STATE_ARAM_BYTES);
    result = gc_state_parts(ctx, st, &file, 1);
    if (result != GC_STATE_OK) return result;
    st->data_bytes = (file.at - GC_STATE_DATA_SECTOR) * GC_STATE_SECTOR + file.used;
    result = gc_state_write_chunk(ctx, st, &file, (file.used + GC_STATE_SECTOR - 1u) / GC_STATE_SECTOR);
    if (result != GC_STATE_OK) return result;
    header.magic = GC_STATE_MAGIC;
    header.version = GC_STATE_VERSION;
    header.finished = 1;
    header.start[0] = st->start[0];
    header.start[1] = st->start[1];
    header.program = ctx->program_current;
    header.disc = dc != 0 ? dc->current : 0;
    gc_state_card_now(ctx, header.card_sum, &header.card_bytes);
    header.blocks = file.block;
    header.data_bytes = st->data_bytes;
    header.sum = gc_state_header_sum(&header);
    return gc_state_sector_words(ctx, st, 1, 0, &header.magic, sizeof(header) / 4u);
}

/* RiftWii's records in MEM1, out of a load's way and back: with the
 * state's, a state from an earlier start would have the next save written
 * to where the memory card's file was then. */
GC_FLAG_CHECK(gc_state_card_record_fits, sizeof(struct gc_card) <= GC_STATE_CARD_RECORD_WORDS * 4u,
              "struct gc_card outgrew gc_state_work.card_record");
GC_FLAG_CHECK(gc_state_leave_record_fits, GC_LEAVE_BYTES == GC_STATE_LEAVE_RECORD_WORDS * 4u,
              "GC_STATE_LEAVE_RECORD_WORDS must match GC_LEAVE_BYTES");
static void gc_state_keep_records(const struct gc_rt_context* ctx, struct gc_state_work* work, int put_back) {
    const uint32_t card_copy = (uint32_t)(uintptr_t)work->card_record;
    const uint32_t leave_copy = (uint32_t)(uintptr_t)work->leave_record;
    if (ctx->card != 0)
        gc_state_copy_words(put_back ? ctx->card : card_copy, put_back ? card_copy : ctx->card, sizeof(struct gc_card));
    if (ctx->leave_buf != 0)
        gc_state_copy_words(put_back ? ctx->leave_buf : leave_copy, put_back ? leave_copy : ctx->leave_buf,
                            GC_LEAVE_BYTES);
}

static uint32_t gc_state_load(struct gc_rt_context* ctx, struct gc_state* st) {
    struct gc_disc_change* const dc = (struct gc_disc_change*)(uintptr_t)ctx->disc_change;
    struct gc_state_header header;
    struct gc_state_file file;
    uint32_t card_sums[2];
    uint32_t card_bytes;
    uint32_t result = gc_state_sector_words(ctx, st, 0, 0, &header.magic, sizeof(header) / 4u);
    if (result != GC_STATE_OK) return result;
    result = gc_state_check(&header, st, ctx->program_current);
    if (result != GC_STATE_OK) return result;
    result = gc_state_check_blocks(ctx, st, header.blocks);
    if (result != GC_STATE_OK) return result;
    /* Full from here on: the load replaces the memory the picture is in,
     * where a bar drawn later could hit the state's data. */
    gc_state_bar(ctx, 256u, GC_STATE_BAR_FULL);
    gc_state_card_now(ctx, card_sums, &card_bytes);
    st->card_removed = gc_state_card_changed(&header, card_sums, card_bytes) != 0;
    st->data_bytes = header.data_bytes;
    gc_state_keep_records(ctx, gc_state_work(st), 0);
    result = gc_state_parts(ctx, st, &file, 0);
    gc_state_keep_records(ctx, gc_state_work(st), 1);
    if (result != GC_STATE_OK) return result;
    /* The state is from before the game used the extra memory. */
    if (st->kept.hardware.extra_bytes == 0 && gc_state_extra_used(st)) gc_state_empty_extra(st);
    gc_guard(ctx);
    gc_state_lock_cache(st->kept.hardware.locked_cache != 0);
    /* No memory has a copy of it: it was a part of the state. */
    if (st->kept.hardware.locked_cache)
        gc_state_copy_words(GC_STATE_LOCKED_CACHE, (uint32_t)(uintptr_t)gc_state_work(st)->locked_cache,
                            GC_STATE_LOCKED_CACHE_BYTES);
    if (dc != 0 && header.disc < GC_DISC_COUNT && dc->current != header.disc) {
        dc->current = header.disc;
        gc_disc_insert(ctx, dc);
    }
    gc_state_own(ctx, &st->kept, 1);
    gc_state_copy_words((uint32_t)(uintptr_t)&st->now, (uint32_t)(uintptr_t)&st->kept.cpu, sizeof(st->now));
    st->broken = 0;
    return GC_STATE_OK;
}

/* ---- The log -------------------------------------------------------- */

/* One of the log's sectors, straight from where it lies. Negative: not
 * written now (the card is in use, or failed it). */
static int32_t gc_state_write_note(struct gc_rt_context* ctx, struct gc_state* st, uint32_t at, uint32_t buffer) {
    uint32_t count = 1;
    const uint32_t sector =
        gc_state_sector((const struct gc_state_piece*)(uintptr_t)st->pieces, st->piece_count, at, &count);
    return count == 0 ? 0 : gc_sd_write(ctx, sector, 1, buffer);
}

/* Struck off first: a heartbeat may ask for it again during the write. */
static void gc_state_write_due(struct gc_rt_context* ctx, struct gc_state* st, uint32_t what, uint32_t at,
                               uint32_t buffer) {
    uint32_t msr = gc_irq_off();
    const uint32_t due = st->watch.due & what;
    st->watch.due &= ~what;
    gc_irq_restore(msr);
    if (due == 0 || gc_state_write_note(ctx, st, at, buffer) >= 0) return;
    msr = gc_irq_off();
    st->watch.due |= what;
    gc_irq_restore(msr);
}

/* From the worker, which may wait for the card while the game runs. */
static void gc_state_write_log(struct gc_rt_context* ctx) {
    struct gc_state* const st = gc_state_of(ctx);
    if (st == 0 || st->watch.due == 0) return;
    gc_state_write_due(ctx, st, GC_STATE_DUE_STILL, GC_STATE_STILL_SECTOR, (uint32_t)(uintptr_t)&st->still);
    gc_state_write_due(ctx, st, GC_STATE_DUE_LOG, GC_STATE_LOG_SECTOR, (uint32_t)(uintptr_t)&st->log);
}

/* The game is being left: without this, the log could not tell that from a
 * console switched off because it froze. */
static void gc_state_log_leave(struct gc_rt_context* ctx) {
    struct gc_state* const st = gc_state_of(ctx);
    if (st == 0 || st->log.actions == 0) return;
    st->log.left = 1;
    (void)gc_state_write_note(ctx, st, GC_STATE_LOG_SECTOR, (uint32_t)(uintptr_t)&st->log);
}

/* The OS's threads: where its list starts, the running one, and what an
 * OSThread holds behind its registers. */
#define GC_STATE_OS_THREADS 0x800000DCu
#define GC_STATE_OS_THREAD 0x800000E4u
#define GC_STATE_CONTEXT_STACK 0x04u
#define GC_STATE_THREAD_STATE 0x2C8u
#define GC_STATE_THREAD_SUSPENDED 0x2CCu
#define GC_STATE_THREAD_QUEUE 0x2DCu
#define GC_STATE_THREAD_NEXT 0x2FCu
#define GC_STATE_THREAD_BYTES 0x310u

/* `bytes` at `address` lie in the game's memory: a frozen game's pointers
 * may be anything. */
static int gc_state_in_mem1(uint32_t address, uint32_t bytes) {
    return (address & 3u) == 0 && address >= GC_STATE_MEM1 && address - GC_STATE_MEM1 <= GC_STATE_MEM1_BYTES - bytes;
}

/* Who called whom, from a stack pointer: each frame starts with the
 * caller's frame, which holds the return address in its second word. */
static void gc_state_callers(uint32_t stack, uint32_t* calls) {
    uint32_t i;
    for (i = 0; i < GC_STATE_CALLS; ++i) calls[i] = 0;
    for (i = 0; i < GC_STATE_CALLS && gc_state_in_mem1(stack, 8); ++i) {
        const uint32_t caller = gc_read32(stack);
        if (caller <= stack || !gc_state_in_mem1(caller, 8)) return;
        calls[i] = gc_read32(caller + 4u);
        stack = caller;
    }
}


/* Where a game stands that no longer goes on. */
static void gc_state_note_still(const struct gc_rt_context* ctx, struct gc_state* st,
                                const struct gc_state_log_entry* entry, uint32_t os_context) {
    struct gc_state_still* const still = &st->still;
    uint32_t thread = gc_read32(GC_STATE_OS_THREADS);
    uint32_t i;
    still->magic = GC_STATE_STILL_MAGIC;
    still->action = st->log.actions;
    still->beats = st->log.beats;
    still->pads_still = entry->pads_still;
    still->drawing_still = entry->drawing_still;
    still->pc = ctx->beat_pc;
    still->lr = ctx->beat_lr;
    still->msr = ctx->beat_msr;
    still->thread = gc_read32(GC_STATE_OS_THREAD);
    gc_state_callers(gc_state_in_mem1(os_context, GC_STATE_CONTEXT_STACK + 4u)
                         ? gc_read32(os_context + GC_STATE_CONTEXT_STACK)
                         : 0,
                     still->calls);
    still->chip = (uint32_t)gc_read16(GC_CP_SR) << 16 | gc_read16(GC_CP_CR);
    still->chip_list[0] = gc_state_list_register(GC_STATE_LIST_READ);
    still->chip_list[1] = gc_state_list_register(GC_STATE_LIST_WRITE);
    still->chip_list[2] = gc_state_list_register(GC_STATE_LIST_WAITING);
    still->chip_list[3] = gc_state_list_register(GC_STATE_LIST_BREAK);
    still->interrupts[0] = gc_read32(GC_PI_INTSR);
    still->interrupts[1] = gc_read32(GC_STATE_PI_MASK);
    still->sound = (uint32_t)gc_read16(GC_DSP_CSR) << 16 | gc_read16(GC_AI_DMA_CONTROL);
    still->disc = ctx->io_job << 16 | ctx->read_state;
    still->error = (uint32_t)ctx->last_error;
    for (i = 0; i < GC_STATE_THREADS; ++i) {
        struct gc_state_thread* const to = &still->threads[i];
        const int there = gc_state_in_mem1(thread, GC_STATE_THREAD_BYTES);
        to->address = there ? thread : 0;
        to->state = there ? (uint32_t)gc_read16(thread + GC_STATE_THREAD_STATE) << 16 |
                                (gc_read32(thread + GC_STATE_THREAD_SUSPENDED) & 0xFFFFu)
                          : 0;
        to->queue = there ? gc_read32(thread + GC_STATE_THREAD_QUEUE) : 0;
        to->pc = there ? gc_read32(thread + GC_OSCONTEXT_SRR0) : 0;
        gc_state_callers(there ? gc_read32(thread + GC_STATE_CONTEXT_STACK) : 0, to->calls);
        thread = there ? gc_read32(thread + GC_STATE_THREAD_NEXT) : 0;
    }
}

/* Every half a second, from the heartbeat's interrupt. */
static void gc_state_beat(struct gc_rt_context* ctx, uint32_t os_context) {
    struct gc_state* const st = gc_state_of(ctx);
    if (st == 0) return;
    if (gc_state_log_beat(&st->log, &st->watch, ctx->pad_reads, gc_state_list_register(GC_STATE_LIST_READ)))
        gc_state_note_still(ctx, st, gc_state_log_last(&st->log), os_context);
}

/* A load resets the graphics chip when it stands inside a command, and for
 * a state from before the game set it up, which needs a fresh one. */
static int gc_state_resets_chip(const struct gc_state* st) {
    return !st->chip_between || (st->now.hid2 & GC_STATE_HID2_WPE) == 0;
}

/* An action's end, in its entry. */
static void gc_state_log_end(struct gc_rt_context* ctx, struct gc_state* st, uint32_t action) {
    struct gc_state_log_entry* const entry = gc_state_log_last(&st->log);
    entry->what = gc_state_log_what(action, st->result, st->unready,
                                    (st->card_removed ? GC_STATE_NOTE_CARD_REMOVED : 0u) |
                                        (st->mid_picture ? GC_STATE_NOTE_MID_PICTURE : 0u) |
                                        (action == GC_STATE_LOAD && gc_state_resets_chip(st) ? GC_STATE_NOTE_CHIP_RESET : 0u));
    entry->data_bytes = st->data_bytes;
    entry->ticks = st->ticks;
    entry->waited = st->waited;
    entry->error = ctx->last_error;
    /* The next heartbeat counts from here, not from the one before. */
    st->watch.pad_reads = ctx->pad_reads;
    /* Not while IOS still has a request that timed out: the worker writes it. */
    if (ctx->ipc_sending || ctx->io_pending != 0 ||
        gc_state_write_note(ctx, st, GC_STATE_LOG_SECTOR, (uint32_t)(uintptr_t)&st->log) < 0)
        st->watch.due |= GC_STATE_DUE_LOG;
}

/* The action, on the save states' own stack in MEM2 (gc_entry.S's
 * gc_state_switch), interrupts off. */
void gc_state_run(struct gc_rt_context* ctx) {
    struct gc_state* const st = gc_state_of(ctx);
    const uint32_t action = st->running;
    const uint32_t started = gc_timebase();
    const int ready = st->result != GC_STATE_NOT_READY;
    uint32_t audio_control;  /* kept here: a load that fails has the state's in st->kept */
    uint32_t ai_control;
    uint8_t pipe[GC_STATE_PIPE_BYTES];
    uint32_t i;
    uint32_t* const rumble = gc_state_rumble(ctx);
    const uint32_t rumble_wanted = rumble != 0 ? *rumble : 0;
    st->card_removed = 0;
    st->broken = 0;
    st->data_bytes = 0;
    (void)gc_state_log_add(&st->log, action, GC_STATE_UNDER_WAY);
    gc_state_keep_hardware(&st->kept.hardware);
    /* An action given up leaves the graphics chip alone: it may be busy. */
    st->pipe_bytes = ready ? gc_state_take_pipe(gc_state_work(st), &st->kept.hardware, pipe) : 0;
    st->kept.hardware.pipe_bytes = st->pipe_bytes;
    for (i = 0; i < GC_STATE_PIPE_BYTES; ++i) st->kept.hardware.pipe[i] = i < st->pipe_bytes ? pipe[i] : 0;
    gc_state_copy_words((uint32_t)(uintptr_t)&st->kept.cpu, (uint32_t)(uintptr_t)&st->now, sizeof(st->now));
    gc_state_own(ctx, &st->kept, 0);
    /* A running DMA would repeat the last sound buffer as a loud buzz. */
    audio_control = st->kept.hardware.audio_control;
    ai_control = st->kept.hardware.ai_control;
    gc_write16(GC_AI_DMA_CONTROL, audio_control & ~GC_AI_DMA_ON);
    if (ai_control & GC_AI_PSTAT) gc_write32(GC_AI_CR, ai_control & ~GC_AI_PSTAT);
    if (ctx->bt && !(ctx->flags & GC_FLAG_FAKE_REMOTE)) gc_bt_stop_rumble(ctx, (struct gc_bt*)(uintptr_t)ctx->bt);
    if (ready) {
        gc_state_bar(ctx, 0u, GC_STATE_BAR_FULL);
        /* A note that timed out is still IOS's, and so is its request. */
        if (gc_state_write_note(ctx, st, GC_STATE_LOG_SECTOR, (uint32_t)(uintptr_t)&st->log) < 0 &&
            !gc_io_drain(ctx, 1)) st->result = GC_STATE_NO_CARD_ACCESS;
        else if (gc_state_real_card(ctx)) st->result = GC_STATE_REAL_CARD;
        else if (!gc_state_card_written(ctx)) st->result = GC_STATE_NO_CARD_ACCESS;
        else st->result = action == GC_STATE_SAVE ? gc_state_save(ctx, st) : gc_state_load(ctx, st);
    }
    st->ticks = gc_timebase() - started;
    if (st->result != GC_STATE_OK) st->failures++;
    else if (action == GC_STATE_SAVE) st->saves++;
    else st->loads++;
    gc_state_log_end(ctx, st, action);
    if (st->broken) {
        /* Half of the game's memory is another moment's: it cannot go on.
         * Its saves are on the card already; back to RiftWii. */
        gc_hot_reset_leave(ctx, gc_io_drain(ctx, 1));
    }
    if (st->result != GC_STATE_OK) {
        gc_state_bar(ctx, 256, GC_STATE_BAR_REFUSED);
        gc_spin_ticks(GC_STATE_RED_TICKS);
    } else if (action == GC_STATE_SAVE) {
        gc_state_bar(ctx, 256, GC_STATE_BAR_DONE);
    }
    if (action == GC_STATE_LOAD && st->result == GC_STATE_OK) {
        /* Last, with nothing left to do: the picture and the sound go on
         * from here. The gather pipe is on as in the state (HID2) and
         * empty: setting its address (WPAR) drops what it holds. */
        __asm__ volatile("mtspr 920,%0\n\tisync\n\tmtspr 921,%1\n\tisync"
                         : : "r"(st->now.hid2), "r"(GC_STATE_GATHER_PIPE & 0x0FFFFFFFu));
        gc_state_put_hardware(gc_state_work(st), &st->kept.hardware, gc_state_resets_chip(st));
    } else {
        gc_state_write_pipe(pipe, st->pipe_bytes);
        if (rumble != 0) *rumble = rumble_wanted;
        if (ai_control & GC_AI_PSTAT) gc_write32(GC_AI_CR, ai_control);
        gc_write16(GC_AI_DMA_CONTROL, audio_control);
    }
    gc_state_move_time(ctx, st->now.tbl - gc_timebase());
}

/* ---- From the pads -------------------------------------------------- */

/* The looks inside one pad read: the sound's quiet part comes round every
 * few milliseconds, more often than the pads are read. It has to stay quiet
 * for a while: a DSP still mixing past the buffer's middle sends its next
 * mail within that time, or is caught reading the game's memory. */
static uint32_t gc_state_wait_for_moment(const struct gc_rt_context* ctx, uint32_t moment) {
    const uint32_t started = gc_timebase();
    uint32_t quiet_since = started;
    uint32_t was = GC_STATE_BUSY_SOUND;
    uint32_t busy;
    uint32_t now;
    do {
        busy = gc_state_unready(ctx, moment);
        now = gc_timebase();
        if (busy == GC_STATE_IDLE) {
            if (was != GC_STATE_IDLE) quiet_since = now;
            if (now - quiet_since >= GC_STATE_QUIET_TICKS) return GC_STATE_IDLE;
        }
        was = busy;
        /* Only the sound goes on by itself with interrupts off. */
    } while ((busy == GC_STATE_BUSY_SOUND || busy == GC_STATE_IDLE) && now - started < GC_STATE_LOOK_TICKS);
    return busy != GC_STATE_IDLE ? busy : GC_STATE_BUSY_SOUND;
}

/* At every pad read, after the ports are filled: the combo looked for and
 * hidden from the game, and an action carried out when its moment comes.
 * `n` is the read's number, for the test. */
static void gc_state_check_pads(struct gc_rt_context* ctx, uint8_t* status, uint32_t n) {
    struct gc_state* const st = gc_state_of(ctx);
    const struct gc_state* done;
    const uint32_t now = gc_timebase();
    uint32_t action;
    uint32_t msr;
    uint32_t busy;
    uint32_t waited;
    if (st == 0 || status == 0) return;
    gc_card_note(ctx, now);  /* since when the memory card has been left alone */
    action = gc_state_look(st, gc_state_buttons(status), now, GC_STATE_HOLD_TICKS);
    gc_state_hide_buttons(status, st->hidden);
    if (GC_TEST_FLAG(ctx, GC_FLAG_STATE_TEST)) {
        if (n == GC_STATE_TEST_SAVE) action = GC_STATE_SAVE;
        if (n >= GC_STATE_TEST_LOAD && (n - GC_STATE_TEST_LOAD) % GC_STATE_TEST_EVERY == 0) action = GC_STATE_LOAD;
    }
    if (action != GC_STATE_NOTHING) {
        st->asked = action;
        st->asked_at = now;
        st->unready = GC_STATE_IDLE;
    }
    if (st->asked == GC_STATE_NOTHING) return;
    msr = gc_irq_off();
    waited = now - st->asked_at;
    busy = gc_state_wait_for_moment(ctx, waited < GC_STATE_BEST_TICKS   ? GC_STATE_BEST
                                         : waited < GC_STATE_GOOD_TICKS ? GC_STATE_GOOD
                                                                        : GC_STATE_PASSABLE);
    /* A state needs to tell what the chip has taken; a later picture may.
     * For a load it is better to find the chip between two commands. */
    if (busy == GC_STATE_IDLE) {
        const int told = gc_state_note_list(&st->kept.hardware);
        const int between = told && st->kept.hardware.list_taken == 0;
        /* Before the game has set the chip up it has no settings to keep. */
        st->chip_between = between && (gc_state_hid2() & GC_STATE_HID2_WPE) != 0;
        if (st->asked == GC_STATE_SAVE ? !told : !between && waited < GC_STATE_BEST_TICKS)
            busy = GC_STATE_BUSY_GRAPHICS;
    }
    if (busy != GC_STATE_IDLE) st->unready = busy;
    if (busy != GC_STATE_IDLE && waited < GC_STATE_GIVE_UP_TICKS) {
        gc_irq_restore(msr);
        return;
    }
    st->waited = waited;
    st->running = st->asked;
    st->asked = GC_STATE_NOTHING;
    st->result = busy != GC_STATE_IDLE ? GC_STATE_NOT_READY : GC_STATE_OK;
    st->mid_picture = !gc_state_between_pictures();
    gc_state_switch(&st->now, (uint32_t)(uintptr_t)gc_state_work(st)->stack + GC_STATE_STACK_BYTES, ctx);
    /* After a load this is the call that saved the state, with everything
     * the compiler kept for it: only MEM2 knows what happened since. That
     * goes for `st` too: it lies behind parts that differ from one start to
     * the next (a controller adapter plugged in, the game's file moved). */
    done = gc_state_of(ctx);
    if (done->running == GC_STATE_LOAD && done->result == GC_STATE_OK && done->card_removed && ctx->card != 0) {
        const struct gc_card* const card = (const struct gc_card*)(uintptr_t)ctx->card;
        const uint32_t flags = card->ecb != 0 ? gc_read32(card->ecb + GC_CARD_ECB_STATE) : 0;
        const uint32_t callback = gc_card_removal_callback(card, flags);
        if (callback != 0) ((gc_state_removed_fn)(uintptr_t)callback)(0, gc_read32(GC_STATE_OS_CONTEXT));
    }
    gc_irq_restore(msr);
    gc_state_hide_buttons(status, gc_state_of(ctx)->hidden);
}

#endif
