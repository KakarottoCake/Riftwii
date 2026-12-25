/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The memory card in slot A (gc_card.h). Same rules as the rest of the
 * blob: no globals, no constant data, no library calls. */
#include "gc_card.h"
#include "gc_rt.h"
#if GC_BBA
#include "gc_bba.h"
#include "gc_bbanet.h"

GC_FLAG_CHECK(gc_bba_fn_match,
              GC_BBA_FN_IMM == GC_EXI_IMM &&
              GC_BBA_FN_DMA == GC_EXI_DMA &&
              GC_BBA_FN_SYNC == GC_EXI_SYNC &&
              GC_BBA_FN_SELECT == GC_EXI_SELECT &&
              GC_BBA_FN_DESELECT == GC_EXI_DESELECT &&
              GC_BBA_FN_LOCK == GC_EXI_LOCK &&
              GC_BBA_FN_UNLOCK == GC_EXI_UNLOCK &&
              GC_BBA_FN_PROBE == GC_EXI_PROBE &&
              GC_BBA_FN_PROBE_EX == GC_EXI_PROBE_EX &&
              GC_BBA_FN_ATTACH == GC_EXI_ATTACH &&
              GC_BBA_FN_GET_ID == GC_EXI_GET_ID,
              "gc_bba.h EXI function indices must match gc_card.h");
#endif

#define GC_EXI_READ 0u
#define GC_EXI_WRITE 1u
#define GC_EXI_READ_WRITE 2u

#define GC_CARD_READ 0x52u
#define GC_CARD_ERASE_SECTOR 0xF1u
#define GC_CARD_PROGRAM 0xF2u
#define GC_CARD_ERASE_ALL 0xF4u
#define GC_CARD_STATUS 0x83u
#define GC_CARD_SET_INTERRUPT 0x81u
#define GC_CARD_GET_ID 0x00u  /* two zero bytes, then the 32-bit ID is read */
#define GC_CARD_STATUS_READY_UNLOCKED 0x41u
#define GC_CARD_PAGE 128u

typedef void (*gc_exi_callback_fn)(int32_t chan, uint32_t os_context);

static struct gc_card* card_of(struct gc_rt_context* ctx) { return (struct gc_card*)(uintptr_t)ctx->card; }

/* Every change to the image goes through here, so this is also where the
 * card's activity is counted: the write-back and the way back wait for it
 * to stop changing, and a write to the SD card that a change overlapped
 * keeps its sectors dirty. */
static void card_dirty(struct gc_card* card, uint32_t address, uint32_t length) {
    uint32_t s = address / 512u;
    const uint32_t end = (address + length + 511u) / 512u;
    card->activity++;
    for (; s < end && s < card->bytes / 512u; ++s) {
        uint8_t* bit = &card->dirty[s >> 3];
        const uint8_t mask = (uint8_t)(1u << (s & 7u));
        if (*bit & mask) continue;
        *bit |= mask;
        if (card->dirty_count == 0 || s < card->dirty_start) card->dirty_start = s;
        card->dirty_count++;
    }
}

static void card_alarm(struct gc_rt_context* ctx, struct gc_card* card) {
    if (card->alarm_set) return;  /* one in flight runs whatever is pending */
    card->alarm_set = 1;
    gc_set_alarm(ctx, card->alarm, ctx->delay_ticks);
}

/* The four address bytes after a read or program command. */
static uint32_t card_address(const struct gc_card* card) {
    return ((uint32_t)(card->cmd[1] & 0x7Fu) << 17) | ((uint32_t)card->cmd[2] << 9) |
           ((uint32_t)(card->cmd[3] & 3u) << 7) | (card->cmd[4] & 0x7Fu);
}

static uint8_t* card_byte(const struct gc_card* card, uint32_t address) {
    return (uint8_t*)(uintptr_t)(card->image + (address & (card->bytes - 1u)));
}

static void card_take(struct gc_card* card, uint32_t value) {
    const uint32_t n = card->count++;
    if (n < sizeof(card->cmd)) card->cmd[n] = (uint8_t)value;
    if (n == 0) card->last_cmd = value;
    if (n == 4 && (card->cmd[0] == GC_CARD_READ || card->cmd[0] == GC_CARD_PROGRAM)) card->address = card_address(card);
    if (n == 1 && card->cmd[0] == GC_CARD_SET_INTERRUPT) card->irq_on = value & 1u;
    if (n == 1 && card->cmd[0] == GC_CARD_GET_ID) card->address = 0;  /* the ID's next byte */
    if (n >= 5 && card->cmd[0] == GC_CARD_PROGRAM) {
        /* A page wraps within itself. */
        *card_byte(card, card->address) = (uint8_t)value;
        card_dirty(card, card->address & (card->bytes - 1u), 1);
        card->address = (card->address & ~(GC_CARD_PAGE - 1u)) | ((card->address + 1u) & (GC_CARD_PAGE - 1u));
    }
}

static uint32_t card_give(struct gc_card* card) {
    if (card->cmd[0] == GC_CARD_READ && card->count >= 5) return *card_byte(card, card->address++);
    if (card->cmd[0] == GC_CARD_STATUS) return GC_CARD_STATUS_READY_UNLOCKED;
    /* The ID, most significant byte first. Later SDKs ask through EXIGetID,
     * which the blob answers itself; the 2001 SDK's card library (Luigi's
     * Mansion USA) sends the command on its own, and read 0 as no card. */
    if (card->cmd[0] == GC_CARD_GET_ID && card->count >= 2) {
        const uint32_t i = card->address++;
        return i < 4 ? ((card->bytes >> 17) >> (24u - 8u * i)) & 0xFFu : 0;
    }
    return 0;
}

/* Deselect ends a command: an erase happens now, and a program or erase
 * raises the card's interrupt (the game then reads and clears the status). */
static void card_finish(struct gc_rt_context* ctx, struct gc_card* card) {
    const uint32_t cmd = card->count ? card->cmd[0] : 0;
    if (cmd == GC_CARD_ERASE_SECTOR && card->count >= 3) {
        const uint32_t at = (((uint32_t)(card->cmd[1] & 0x7Fu) << 17) | ((uint32_t)card->cmd[2] << 9)) &
                            (card->bytes - 1u) & ~(GC_CARD_SECTOR - 1u);
        uint32_t i;
        for (i = 0; i < GC_CARD_SECTOR; i += 4) *(uint32_t*)(uintptr_t)(card->image + at + i) = 0xFFFFFFFFu;
        card_dirty(card, at, GC_CARD_SECTOR);
        card->erases++;
    } else if (cmd == GC_CARD_ERASE_ALL) {
        uint32_t i;
        for (i = 0; i < card->bytes; i += 4) *(uint32_t*)(uintptr_t)(card->image + i) = 0xFFFFFFFFu;
        card_dirty(card, 0, card->bytes);
        card->erases++;
    } else if (cmd == GC_CARD_PROGRAM && card->count > 5) {
        card->programs++;
    } else {
        return;
    }
    if (card->irq_on) {
        card->exi_pending = 1;
        card_alarm(ctx, card);
    }
}

static uint32_t card_imm(struct gc_card* card, uint8_t* buf, uint32_t length, uint32_t type) {
    uint32_t i;
    for (i = 0; i < length && i < 4; ++i) {
        if (type != GC_EXI_READ) card_take(card, buf[i]);
        if (type != GC_EXI_WRITE) buf[i] = (uint8_t)card_give(card);
    }
    return 1;
}

static uint32_t card_dma(struct gc_rt_context* ctx, struct gc_card* card, uint32_t buf, uint32_t length, uint32_t type,
                         uint32_t callback) {
    uint8_t* p = (uint8_t*)(uintptr_t)((buf & 0x3FFFFFFFu) | 0x80000000u);
    uint32_t i;
    if (type == GC_EXI_READ) {
        if (card->cmd[0] == GC_CARD_READ) card->reads++;
        for (i = 0; i < length; ++i) p[i] = (uint8_t)card_give(card);
        gc_flush((uint32_t)(uintptr_t)p, length);  /* in memory, as a DMA leaves it: the caller may invalidate */
    } else {
        for (i = 0; i < length; ++i) card_take(card, p[i]);
    }
    if (callback) {
        card->tc_callback = callback;
        card_alarm(ctx, card);
    }
    return 1;
}

#if GC_REAL_CARD
/* --- The real card in slot B, seen as slot A (card->real_slot_b) ---------
 * Each EXI call the game makes for slot A's card is carried out on channel
 * 1's registers at once, the way the SDK's own functions program them, and
 * waited for: a transfer is a few bytes or one 128-byte page or 512-byte
 * block, so the wait is short. Callbacks still run from the card's alarm,
 * with channel 0, so the game's card library finds its slot A state. */

/* Polls of the card's interrupt after a program or erase: every half a
 * millisecond or so, for about a second. The SDK's own timeout says what
 * happened if the card never answers. */
#define GC_CARD_REAL_POLL_TICKS 30000u
#define GC_CARD_REAL_WAIT_POLLS 2000u
/* Turns of a transfer's busy loop before it is given up as failed. */
#define GC_CARD_REAL_SPINS 1000000u

#ifdef GC_CARD_FAKE_EXI
/* Host tests: their own registers (tests/gccardruntime_tests.cpp). */
uint32_t card_exi_read(uint32_t chan, uint32_t reg);
void card_exi_write(uint32_t chan, uint32_t reg, uint32_t value);
#else
static uint32_t card_exi_read(uint32_t chan, uint32_t reg) {
    return *(volatile uint32_t*)(uintptr_t)(GC_EXI_REG_BASE + chan * 0x14u + reg * 4u);
}
static void card_exi_write(uint32_t chan, uint32_t reg, uint32_t value) {
    *(volatile uint32_t*)(uintptr_t)(GC_EXI_REG_BASE + chan * 0x14u + reg * 4u) = value;
}
#endif

static int real_present(void) { return (card_exi_read(GC_CARD_REAL_CHAN, GC_EXI_CSR) & GC_EXI_CSR_EXT) != 0; }

/* Starts a transfer and waits for its end, then clears its status bit
 * (masked on this channel, but left set it would show in every look). */
static int real_transfer(uint32_t control) {
    uint32_t spins = 0;
    card_exi_write(GC_CARD_REAL_CHAN, GC_EXI_CR, control | GC_EXI_CR_START);
    while (card_exi_read(GC_CARD_REAL_CHAN, GC_EXI_CR) & GC_EXI_CR_START) {
        if (++spins > GC_CARD_REAL_SPINS) return 0;
    }
    {
        const uint32_t csr = card_exi_read(GC_CARD_REAL_CHAN, GC_EXI_CSR);
        card_exi_write(GC_CARD_REAL_CHAN, GC_EXI_CSR, (csr & GC_EXI_CSR_SETUP) | GC_EXI_CSR_TCINT);
    }
    return 1;
}

/* The command's first bytes, as the emulated card keeps them: which
 * command it is, and whether the card's interrupt was turned on. */
static void real_note(struct gc_card* card, uint32_t value) {
    const uint32_t n = card->count++;
    if (n < sizeof(card->cmd)) card->cmd[n] = (uint8_t)value;
    if (n == 0) card->last_cmd = value;
    if (n == 1 && card->cmd[0] == GC_CARD_SET_INTERRUPT) card->irq_on = value & 1u;
}

static void real_select(struct gc_card* card, uint32_t freq) {
    const uint32_t csr = card_exi_read(GC_CARD_REAL_CHAN, GC_EXI_CSR);
    card_exi_write(GC_CARD_REAL_CHAN, GC_EXI_CSR,
                   (csr & GC_EXI_CSR_MASKS) | GC_EXI_CSR_CS0 | ((freq & 7u) << 4));
    card->selected = 1;
    card->count = 0;
    card->cmd[0] = 0;
}

static void real_deselect(struct gc_rt_context* ctx, struct gc_card* card) {
    const uint32_t csr = card_exi_read(GC_CARD_REAL_CHAN, GC_EXI_CSR);
    const uint32_t cmd = card->count ? card->cmd[0] : 0;
    card_exi_write(GC_CARD_REAL_CHAN, GC_EXI_CSR, csr & GC_EXI_CSR_MASKS);
    card->selected = 0;
    if (cmd == GC_CARD_PROGRAM) card->programs++;
    if (cmd == GC_CARD_ERASE_SECTOR || cmd == GC_CARD_ERASE_ALL) card->erases++;
    if (cmd == GC_CARD_PROGRAM || cmd == GC_CARD_ERASE_SECTOR || cmd == GC_CARD_ERASE_ALL) card->activity++;
    /* The card raises its interrupt when the program or erase is done. Its
     * channel's interrupt stays masked (the game's SDK never set up slot
     * B), so the bit is polled from the alarm instead. */
    if (card->irq_on && (cmd == GC_CARD_PROGRAM || cmd == GC_CARD_ERASE_SECTOR || cmd == GC_CARD_ERASE_ALL)) {
        card->real_wait = GC_CARD_REAL_WAIT_POLLS;
        if (!card->alarm_set) {
            card->alarm_set = 1;
            gc_set_alarm(ctx, card->alarm, GC_CARD_REAL_POLL_TICKS);
        }
    }
}

static uint32_t real_imm(struct gc_card* card, uint8_t* buf, uint32_t length, uint32_t type) {
    uint32_t data = 0;
    uint32_t i;
    if (length == 0 || length > 4) return 0;
    if (type != GC_EXI_READ) {
        for (i = 0; i < length; ++i) {
            data |= (uint32_t)buf[i] << (24u - 8u * i);
            real_note(card, buf[i]);
        }
    } else {
        card->count += length;
    }
    card_exi_write(GC_CARD_REAL_CHAN, GC_EXI_DATA, data);
    if (!real_transfer((type << 2) | ((length - 1u) << 4))) return 0;
    if (type != GC_EXI_WRITE) {
        data = card_exi_read(GC_CARD_REAL_CHAN, GC_EXI_DATA);
        for (i = 0; i < length; ++i) buf[i] = (uint8_t)(data >> (24u - 8u * i));
    }
    return 1;
}

static uint32_t real_dma(struct gc_card* card, uint32_t buf, uint32_t length, uint32_t type) {
    card_exi_write(GC_CARD_REAL_CHAN, GC_EXI_MAR, buf & 0x03FFFFE0u);
    card_exi_write(GC_CARD_REAL_CHAN, GC_EXI_LENGTH, length);
    card->count += length;
    if (type == GC_EXI_READ && card->cmd[0] == GC_CARD_READ) card->reads++;
    return (uint32_t)real_transfer(GC_EXI_CR_DMA | (type << 2));
}

/* The card's ID, read as EXIGetID does: two zero bytes out, four in. */
static uint32_t real_id(struct gc_card* card) {
    uint8_t bytes[4] = {0, 0, 0, 0};
    uint32_t ok;
    if (!real_present()) return 0;
    real_select(card, 0);
    ok = real_imm(card, bytes, 2, GC_EXI_WRITE) && real_imm(card, bytes, 4, GC_EXI_READ);
    {
        const uint32_t csr = card_exi_read(GC_CARD_REAL_CHAN, GC_EXI_CSR);
        card_exi_write(GC_CARD_REAL_CHAN, GC_EXI_CSR, csr & GC_EXI_CSR_MASKS);
    }
    card->selected = 0;
    card->count = 0;
    if (!ok) return 0;
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) | ((uint32_t)bytes[2] << 8) | bytes[3];
}
#endif /* GC_REAL_CARD */

#if GC_BBA
static void bba_alarm(struct gc_rt_context* ctx, struct gc_rt_cold* cold);

/* The memory card's side of EXI channel 0 while a Broadband Adapter shares
 * it (device 2), for the emulated card and for a real one standing in as
 * slot A alike. One device selected and one lock per channel, as on the
 * console. A refused EXILock is kept per device, as the SDK keeps one per
 * device, and called once the channel is free (gc_bba_on_alarm). */
static int chan0_bba_selected(const struct gc_rt_cold* cold) {
    return cold->bba != 0u && ((const struct gc_bba*)(uintptr_t)cold->bba)->selected;
}

/* The SDK's own lock on channel 0: bit 0x10 of the flags word at 0x0C in
 * channel 0's control block (libogc lays out its EXI state the same way).
 * Only holders on the real hardware set it (device 1, a real card): the
 * emulated card and adapter never reach the SDK's lock. Device 1's
 * EXIUnlock reaches the SDK only after gc_on_exi returns, so RiftWii's own
 * note is cleared first; until the SDK lets go too, the channel still
 * counts as device 1's (CodeRabbit on #793). */
static int chan0_sdk_locked(const struct gc_card* card) {
    if (card == 0 || card->ecb == 0u) return 0;
    const uint32_t flags = *(const volatile uint32_t*)(uintptr_t)(card->ecb + 0x0Cu);
    return (flags & 0x10u) != 0u;
}

static int chan0_dev1_held(const struct gc_rt_cold* cold, const struct gc_card* card) {
    return cold->chan0_dev1_locked != 0u || chan0_sdk_locked(card);
}

static int chan0_card_lock(struct gc_rt_cold* cold, struct gc_card* card, uint32_t callback) {
    /* With interrupts off, so the adapter's handler can't take the lock
     * between the look and the take (it masks them the same way). */
    const uint32_t msr = gc_irq_off();
    int taken = 1;
    if (cold->bba != 0u && (cold->bba_locked != 0u || chan0_dev1_held(cold, card))) {
        if (callback != 0u) cold->bba_card_waiting = callback;
        taken = 0;
    } else {
        card->locked = 1;
    }
    gc_irq_restore(msr);
    return taken;
}

static void chan0_card_unlocked(struct gc_rt_context* ctx, struct gc_rt_cold* cold) {
    if (cold->bba != 0u &&
        (cold->bba_unlock_callback != 0u || cold->bba_card_waiting != 0u || cold->bba_dev1_waiting != 0u)) {
        bba_alarm(ctx, cold);
    }
}
#else
static int chan0_bba_selected(const struct gc_rt_cold* cold) {
    (void)cold;
    return 0;
}
static int chan0_card_lock(struct gc_rt_cold* cold, struct gc_card* card, uint32_t callback) {
    (void)cold;
    (void)callback;
    card->locked = 1;
    return 1;
}
static void chan0_card_unlocked(struct gc_rt_context* ctx, struct gc_rt_cold* cold) {
    (void)ctx;
    (void)cold;
}
#endif

#if GC_NETPLAY
#include "gc_bbanet.h"
#include "gc_netplay.h"
static struct gc_netplay* card_netplay(const struct gc_rt_context* ctx) {
    const struct gc_bbanet_state* net = (const struct gc_bbanet_state*)(uintptr_t)gc_cold(ctx)->bba_net;
    return net != 0 ? (struct gc_netplay*)(uintptr_t)net->netplay : 0;
}
#define GC_CARD_NET_TICKS 60750u /* a millisecond until the next look */
static uint32_t card_timebase(void) {
    uint32_t now;
    __asm__ volatile("mftb %0" : "=r"(now) : : "memory");
    return now;
}
#endif

#if GC_REAL_CARD || GC_NETPLAY
/* A call on slot B, which the game finds empty. */
static uint32_t empty_slot_b(uint32_t fn, uint32_t a1, uint32_t a2, uint32_t* pass) {
    if ((fn == GC_EXI_SELECT || fn == GC_EXI_LOCK || fn == GC_EXI_GET_ID) && a1 != 0) return 0;
    if (fn == GC_EXI_SELECT || fn == GC_EXI_LOCK || fn == GC_EXI_GET_ID || fn == GC_EXI_PROBE ||
        fn == GC_EXI_PROBE_EX || fn == GC_EXI_ATTACH) {
        *pass = 0;
        if (fn == GC_EXI_GET_ID) *(uint32_t*)(uintptr_t)a2 = 0;
        return fn == GC_EXI_PROBE_EX ? 0xFFFFFFFFu : 0;  /* EXIProbeEx: -1, nothing there */
    }
    return 0;  /* the rest only follow a select, which never succeeds */
}
#endif

#if GC_REAL_CARD
static uint32_t real_on_exi(struct gc_rt_context* ctx, struct gc_card* card, uint32_t fn, uint32_t a0, uint32_t a1,
                            uint32_t a2, uint32_t a3, uint32_t a4, uint32_t* pass) {
    const uint32_t chan = a0;
    /* The game's own slot B: empty, since its card is slot A now. */
    if (chan == GC_CARD_REAL_CHAN) return empty_slot_b(fn, a1, a2, pass);
    if (chan != 0) return 0;  /* the serial port: the hardware's */
    if (fn == GC_EXI_SELECT || fn == GC_EXI_LOCK || fn == GC_EXI_GET_ID) {
        if (a1 != 0) return 0;  /* the clock and SRAM (device 1), the rest of channel 0 */
    } else if (fn == GC_EXI_IMM || fn == GC_EXI_DMA || fn == GC_EXI_SYNC || fn == GC_EXI_DESELECT) {
        if (!card->selected) return 0;
    } else if (fn == GC_EXI_UNLOCK) {
        if (!card->locked) return 0;
    }
    *pass = 0;
    if (fn == GC_EXI_SELECT) {
        if (card->selected || chan0_bba_selected(gc_cold(ctx))) return 0;
        real_select(card, a2);
        return 1;
    }
    if (fn == GC_EXI_DESELECT) {
        real_deselect(ctx, card);
        return 1;
    }
    if (fn == GC_EXI_IMM || fn == GC_EXI_DMA) {
        const uint32_t ok = fn == GC_EXI_IMM ? real_imm(card, (uint8_t*)(uintptr_t)a1, a2, a3)
                                             : real_dma(card, a1, a2, a3);
        if (ok && a4) {
            card->tc_callback = a4;
            card_alarm(ctx, card);
        }
        return ok;
    }
    if (fn == GC_EXI_SYNC) return 1;  /* every transfer has finished already */
    if (fn == GC_EXI_LOCK) {
        return (uint32_t)chan0_card_lock(gc_cold(ctx), card, a2);
    }
    if (fn == GC_EXI_UNLOCK) {
        card->locked = 0;
        chan0_card_unlocked(ctx, gc_cold(ctx));
        return 1;
    }
    if (fn == GC_EXI_GET_ID) {
        const uint32_t id = real_id(card);
        *(uint32_t*)(uintptr_t)a2 = id;
        return id != 0;
    }
    if (fn == GC_EXI_PROBE_EX) return real_present() ? 1u : 0xFFFFFFFFu;
    return (uint32_t)real_present();  /* probe and attach */
}
#endif /* GC_REAL_CARD */

#if GC_BBA
static void bba_alarm(struct gc_rt_context* ctx, struct gc_rt_cold* cold) {
    /* The look and the set with interrupts off: some callers run with them
     * on (the card's unlock, the I/O worker's kick), and an interrupt
     * between the two could set the same alarm twice, which breaks the
     * game's alarm queue (DeepSeek on #793). */
    const uint32_t msr = gc_irq_off();
    if (!cold->bba_alarm_set) {
        cold->bba_alarm_set = 1u;
        /* No alarm left: clear the flag so the next unlock or kick tries
         * again rather than wait for a callback that won't come. */
        if (!gc_set_alarm(ctx, cold->bba_alarm, ctx->delay_ticks)) cold->bba_alarm_set = 0u;
    }
    /* else one in flight runs whatever is pending */
    gc_irq_restore(msr);
}

/* Sends a finished outgoing frame into MEM2's TX queue for the I/O worker
 * (or drops and counts it when full, down, or in stage 2 drop mode). Holds
 * small frames briefly for kind-2 bundling unless full or over ~1400 bytes.
 * Also starts the receive polling alarm once NCRA_SR is set. Runs with
 * interrupts off. */
static void bba_pump_tx(struct gc_rt_context* ctx, struct gc_rt_cold* cold, struct gc_bba* bba) {
    struct gc_bbanet_state* net = (struct gc_bbanet_state*)(uintptr_t)cold->bba_net;
    if (net == 0 || net->net_fd < 0) {
        if (gc_bba_discard_sent_frame(bba) != 0u) {
            cold->bba_tx_dropped++;
        }
        return;
    }
    if (net->link_state != GC_BBA_NET_STATE_UP || net->socket < 0) {
        if (gc_bba_discard_sent_frame(bba) != 0u) {
            net->down_drops++;
            net->tx_dropped++;
            cold->bba_tx_dropped++;
        }
    } else if (bba->tx_ready != 0u) {
        if (net->tx_q.count >= GC_BBA_NET_TX_QUEUE_CAP) {
            if (gc_bba_discard_sent_frame(bba) != 0u) {
                net->tx_dropped++;
                cold->bba_tx_dropped++;
            }
        } else {
            struct gc_bbanet_tx_slot* slot = &net->tx_q.slots[net->tx_q.tail];
            const uint32_t frame_len = gc_bba_take_sent_frame(bba, slot->data, GC_BBA_MAX_FRAME);
            if (frame_len >= GC_BBA_NET_MIN_FRAME) {
                const uint32_t now_ms = gc_bbanet_now_ms();
                slot->len = (uint16_t)frame_len;
                slot->pad = 0u;
                if (net->tx_q.count == 0u) {
                    net->tx_q.first_ms = now_ms;
                }
                net->tx_q.tail = (net->tx_q.tail + 1u) % GC_BBA_NET_TX_QUEUE_CAP;
                net->tx_q.count++;
                if (gc_bbanet_txq_should_flush(&net->tx_q, net->bundle_hold_ms, GC_BBA_NET_BUNDLE_MAX_BYTES,
                                               now_ms)) {
                    net->tx_flush_due = 1u;
                    gc_bbanet_kick_worker(ctx);
                } else if (net->tx_alarm_set == 0u) {
                    uint32_t ticks = net->bundle_hold_ms * GC_BBA_NET_TICKS_PER_MS;
                    if (ticks == 0u) {
                        ticks = GC_BBA_NET_POLL_TICKS;
                    }
                    net->tx_alarm_set = 1u;
                    if (!gc_set_alarm(ctx, net->tx_alarm, ticks)) {
                        /* No alarm to hold the bundle with (a libogc game
                         * out of them): send it now rather than leave the
                         * flag set with nothing to clear it (CodeRabbit on
                         * #797). */
                        net->tx_alarm_set = 0u;
                        net->tx_flush_due = 1u;
                        gc_bbanet_kick_worker(ctx);
                    }
                }
            } else if (frame_len != 0u) {
                net->tx_dropped++;
                cold->bba_tx_dropped++;
            }
        }
    }
    if ((bba->mem[GC_BBA_REG_NCRA] & GC_BBA_NCRA_SR) != 0u &&
        net->link_state != GC_BBA_NET_STATE_FAILED && net->poll_alarm_set == 0u) {
        net->poll_alarm_set = 1u;
        net->last_poll_ticks = GC_BBA_NET_POLL_TICKS;
        if (!gc_set_alarm(ctx, net->poll_alarm, GC_BBA_NET_POLL_TICKS)) net->poll_alarm_set = 0u;
    }
}

void gc_bba_kick_alarm(struct gc_rt_context* ctx) {
    struct gc_rt_cold* cold = gc_cold(ctx);
    if (cold->bba != 0u) {
        cold->bba_irq_pending = 1u;
        bba_alarm(ctx, cold);
    }
}

static uint32_t bba_on_exi(struct gc_rt_context* ctx, struct gc_rt_cold* cold, struct gc_card* card,
                           struct gc_bba* bba, uint32_t fn, uint32_t a1, uint32_t a2, uint32_t a3,
                           uint32_t a4) {
    const uint32_t msr = gc_irq_off();
    uint32_t result = 0u;
    if (fn == GC_EXI_SELECT) {
        if (card != 0 && card->selected) {
            gc_irq_restore(msr);
            return 0u;
        }
        result = (uint32_t)gc_bba_select(bba);
    } else if (fn == GC_EXI_DESELECT) {
        result = (uint32_t)gc_bba_deselect(bba);
    } else if (fn == GC_EXI_IMM) {
        result = (uint32_t)gc_bba_imm(bba, (uint8_t*)(uintptr_t)a1, a2, a3);
        if (result != 0u && a4 != 0u) {
            cold->bba_tc_callback = a4;
            bba_alarm(ctx, cold);
        }
    } else if (fn == GC_EXI_DMA) {
        uint8_t* p = (uint8_t*)(uintptr_t)((a1 & 0x3FFFFFFFu) | 0x80000000u);
        result = (uint32_t)gc_bba_dma(bba, p, a2, a3);
        if (result != 0u && a3 == GC_EXI_READ) {
            gc_flush((uint32_t)(uintptr_t)p, a2);
        }
        if (result != 0u && a4 != 0u) {
            cold->bba_tc_callback = a4;
            bba_alarm(ctx, cold);
        }
    } else if (fn == GC_EXI_SYNC) {
        result = 1u;
    } else if (fn == GC_EXI_LOCK) {
        /* One lock per EXI channel, as on the console, shared with the
         * memory card in slot A. A second taker is refused and, as the
         * SDK's EXILock does, called back once the channel is free. Mario
         * Kart: Double Dash!!'s adapter interrupt handler takes the lock
         * while its sending code holds it: told yes, both drove the
         * adapter at once, its interrupt stayed masked and LAN setup
         * ended in "Linking error" (two Dolphins, 2026-12-14). */
        result = (uint32_t)gc_bba_try_lock(&cold->bba_locked,
                                           (card != 0 && card->locked) || chan0_dev1_held(cold, card),
                                           &cold->bba_unlock_callback, a2);
    } else if (fn == GC_EXI_UNLOCK) {
        cold->bba_locked = 0u;
        if (cold->bba_unlock_callback != 0u || cold->bba_card_waiting != 0u || cold->bba_dev1_waiting != 0u) {
            bba_alarm(ctx, cold);
        }
        result = 1u;
    } else if (fn == GC_EXI_GET_ID) {
        if (a2 != 0u) {
            *(uint32_t*)(uintptr_t)a2 = gc_bba_get_id();
        }
        result = 1u;
    }
    bba_pump_tx(ctx, cold, bba);
    if (gc_bba_interrupt_pending(bba)) {
        cold->bba_irq_pending = 1u;
        bba_alarm(ctx, cold);
    } else {
        cold->bba_irq_pending = 0u;
    }
    gc_irq_restore(msr);
    return result;
}
#endif /* GC_BBA */

uint32_t gc_on_exi(struct gc_rt_context* ctx, uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3,
                   uint32_t a4, uint32_t* pass) {
    struct gc_card* card = card_of(ctx);
    struct gc_rt_cold* cold = gc_cold(ctx);
    const uint32_t chan = a0;
    *pass = 1;
#if GC_BBA
    if (cold->bba != 0u) {
        struct gc_bba* bba = (struct gc_bba*)(uintptr_t)cold->bba;
        if (cold->bba_ready == 0u) {
            gc_bba_reset(bba, cold->bba_mac);
            cold->bba_ready = 1u;
        }
        if (cold->bba_irq_pending != 0u && cold->bba_alarm_set == 0u) {
            bba_alarm(ctx, cold);
        }
        if (gc_bba_handles_exi(fn, chan, a1, bba->selected, cold->bba_locked)) {
            *pass = 0;
            return bba_on_exi(ctx, cold, card, bba, fn, a1, a2, a3, a4);
        }
        if (chan == 0 && fn == GC_EXI_LOCK && a1 == 1) {
            /* Device 1 (SRAM and the clock) is the game's own SDK's, on
             * the real channel, but channel 0 has one lock: refused while
             * the adapter or the card holds it (and they are refused while
             * it does), and called back once it is free, as the SDK does. Otherwise the SDK takes it, and RiftWii notes
             * that it did, so the adapter waits and the SDK's unlock goes
             * to the SDK instead of being taken as the adapter's. */
            const uint32_t msr = gc_irq_off();
            if (cold->bba_locked != 0u || (card != 0 && card->locked)) {
                if (a2 != 0u) cold->bba_dev1_waiting = a2;
                gc_irq_restore(msr);
                *pass = 0;
                return 0;
            }
            /* While the SDK still holds the lock (its unlock not done yet)
             * it refuses this call and queues the callback itself; the
             * note is set only for a lock the SDK can grant now. */
            if (!chan0_sdk_locked(card)) cold->chan0_dev1_locked = 1u;
            gc_irq_restore(msr);
            return 0;  /* passed on to the SDK */
        }
        if (chan == 0 && fn == GC_EXI_UNLOCK) {
            /* With interrupts off, as the other lock paths: the look and
             * the change must not be split by an interrupt that takes a
             * lock or sets the alarm (set twice, it breaks the game's alarm
             * queue). */
            const uint32_t msr = gc_irq_off();
            if (chan0_dev1_held(cold, card) && cold->bba_locked == 0u && (card == 0 || !card->locked)) {
                /* Device 1's unlock: the three locks exclude one another,
                 * so with neither the adapter's nor the card's held this
                 * one is device 1's. The SDK lets go; waiters are called. */
                cold->chan0_dev1_locked = 0u;
                cold->chan0_sdk_retries = 0u;
                /* Set even with nobody waiting: until the SDK has let go
                 * too, a card or adapter EXILock is refused and kept, and
                 * only this alarm will call it back (DeepSeek on #793). */
                bba_alarm(ctx, cold);
                gc_irq_restore(msr);
                return 0;  /* passed on to the SDK */
            }
            gc_irq_restore(msr);
        }
    }
#endif
#if GC_REAL_CARD
    if (card != 0 && card->real_slot_b) return real_on_exi(ctx, card, fn, a0, a1, a2, a3, a4, pass);
#endif
#if GC_NETPLAY
    /* Only the shared card in slot A is the same on every console, and a
     * guest's own card in slot B must not be written by the host's game. */
    if (chan == GC_CARD_REAL_CHAN && card_netplay(ctx) != 0) return empty_slot_b(fn, a1, a2, pass);
#endif
    if (card == 0 || chan != 0) return 0;  /* slot B and the serial port: the hardware's */
    if (fn == GC_EXI_SELECT || fn == GC_EXI_LOCK || fn == GC_EXI_GET_ID) {
        if (a1 != 0) return 0;  /* the clock and SRAM (device 1), the rest of channel 0 */
    } else if (fn == GC_EXI_IMM || fn == GC_EXI_DMA || fn == GC_EXI_SYNC || fn == GC_EXI_DESELECT) {
        if (!card->selected) return 0;
    } else if (fn == GC_EXI_UNLOCK) {
        if (!card->locked) return 0;
    }
    *pass = 0;
    /* card->activity counts changes only (card_dirty: programmed bytes and
     * erases), not accesses. Games poll their card all the time: the 2001
     * SDK probes about 30 times a second, and Mario Kart: Double Dash!!
     * (2003) makes about 30 other card calls a second while racing, without
     * reading or writing a byte of save. Counted, those kept the
     * card from ever looking quiet: its file was never written back during
     * play, and HOME or L, R, Z and Start never left the game (a tester's
     * Wii U, 2612-457; Dolphin trace: activity +15 a heartbeat, 0 reads or
     * writes, no leave in 9,900 pad reads with the combo held). */
    if (fn == GC_EXI_SELECT) {
        /* One device selected per EXI channel: not while the Broadband
         * Adapter (channel 0, device 2) is. */
        if (card->selected || chan0_bba_selected(cold)) return 0;
        card->selected = 1;
        card->count = 0;
        card->cmd[0] = 0;
        return 1;
    }
    if (fn == GC_EXI_DESELECT) {
        card->selected = 0;
        card_finish(ctx, card);
        return 1;
    }
    if (fn == GC_EXI_IMM) {
        card_imm(card, (uint8_t*)(uintptr_t)a1, a2, a3);
        if (a4) {
            card->tc_callback = a4;
            card_alarm(ctx, card);
        }
        return 1;
    }
    if (fn == GC_EXI_DMA) return card_dma(ctx, card, a1, a2, a3, a4);
    if (fn == GC_EXI_SYNC) return 1;
    if (fn == GC_EXI_LOCK) {
        return (uint32_t)chan0_card_lock(cold, card, a2);
    }
    if (fn == GC_EXI_UNLOCK) {
        card->locked = 0;
        chan0_card_unlocked(ctx, cold);
        return 1;
    }
    if (fn == GC_EXI_GET_ID) {
        *(uint32_t*)(uintptr_t)a2 = (card->bytes >> 17);
        return 1;
    }
    return 1;  /* probe, probe-ex and attach: a card is there */
}

void gc_card_on_alarm(struct gc_rt_context* ctx, struct gc_card* card, uint32_t os_context) {
    const uint32_t tc = card->tc_callback;
#if GC_NETPLAY
    const struct gc_netplay* play = card_netplay(ctx);
    /* OS_THREAD_STATE_WAITING in the game thread's OSThread */
    if (play != 0 && !gc_net_card_due(play, card_timebase(), play->thread != 0 &&
                                      *(const volatile uint16_t*)(uintptr_t)(play->thread + 0x2C8u) == 4u,
                                      ctx->read_state != 0u ||
                                      (play->pending_read && play->finished != play->issued))) {
        gc_set_alarm(ctx, card->alarm, GC_CARD_NET_TICKS); /* still the one in flight */
        return;
    }
    /* A disc read that is over but waits for the next update goes first:
     * whichever drive was faster, the game gets the two in this order. Not
     * one its alarm hasn't counted yet, which can be before the first update. */
    if (play != 0 && play->pending_read && play->finished == play->issued && !play->card_wanted) gc_deliver(ctx);
#endif
    card->alarm_set = 0;
    card->tc_callback = 0;
    if (tc) ((gc_exi_callback_fn)(uintptr_t)tc)(0, os_context);
#if GC_REAL_CARD
    if (card->real_wait) {
        /* The real card in slot B: its program or erase is done when it
         * raises its interrupt; until then, look again shortly. */
        const uint32_t csr = card_exi_read(GC_CARD_REAL_CHAN, GC_EXI_CSR);
        if (csr & GC_EXI_CSR_EXIINT) {
            card_exi_write(GC_CARD_REAL_CHAN, GC_EXI_CSR, (csr & GC_EXI_CSR_SETUP) | GC_EXI_CSR_EXIINT);
            card->real_wait = 0;
            card->exi_pending = 1;
        } else if (--card->real_wait != 0) {
            /* The transfer callback above may have queued the alarm already
             * (its EXIDeselect does): queuing it twice would break the
             * game's alarm queue. One in flight polls as well. */
            if (!card->alarm_set) {
                card->alarm_set = 1;
                gc_set_alarm(ctx, card->alarm, GC_CARD_REAL_POLL_TICKS);
            }
        } else {
            card->real_timeouts++;  /* the game's own timeout reports it */
        }
    }
#endif
    if (card->exi_pending) {
        /* The game's handler, as EXISetExiCallback left it in channel 0's block. */
        const uint32_t exi = card->ecb ? *(const uint32_t*)(uintptr_t)card->ecb : 0;
        card->exi_pending = 0;
        if (exi) ((gc_exi_callback_fn)(uintptr_t)exi)(0, os_context);
    }
    (void)ctx;
}

#if GC_BBA
void gc_bba_on_alarm(struct gc_rt_context* ctx, uint32_t os_context) {
    struct gc_rt_cold* cold = gc_cold(ctx);
    struct gc_card* card = card_of(ctx);
    struct gc_bba* bba = (struct gc_bba*)(uintptr_t)cold->bba;
    const uint32_t tc = cold->bba_tc_callback;
    cold->bba_alarm_set = 0u;
    cold->bba_tc_callback = 0u;
    if (tc != 0u) {
        ((gc_exi_callback_fn)(uintptr_t)tc)(0, os_context);
    }
    const int channel_free = cold->bba_locked == 0u && (card == 0 || !card->locked);
    if (channel_free && chan0_dev1_held(cold, card)) {
        /* Only the SDK's lock is set: device 1's unlock is still on its
         * way through the SDK, or the SDK granted a lock it had queued.
         * Try again shortly rather than let a waiter in now, also with
         * nobody waiting yet, since a lock refused meanwhile sets no
         * alarm. With RiftWii's note set, device 1's unlock sets it. */
        if (cold->chan0_dev1_locked == 0u && cold->chan0_sdk_retries < 64u) {
            cold->chan0_sdk_retries++;
            bba_alarm(ctx, cold);
        }
    } else if (channel_free) {
        cold->chan0_sdk_retries = 0u;
        /* Callers EXILock refused: channel 0 is free now. Each tries its
         * lock again; one that loses to the other is refused and kept
         * again, as the SDK does. */
        const uint32_t adapter_waiting = cold->bba_unlock_callback;
        const uint32_t card_waiting = cold->bba_card_waiting;
        const uint32_t dev1_waiting = cold->bba_dev1_waiting;
        cold->bba_unlock_callback = 0u;
        cold->bba_card_waiting = 0u;
        cold->bba_dev1_waiting = 0u;
        if (adapter_waiting != 0u) {
            ((gc_exi_callback_fn)(uintptr_t)adapter_waiting)((int32_t)GC_BBA_EXI_CHAN, os_context);
        }
        if (card_waiting != 0u) {
            ((gc_exi_callback_fn)(uintptr_t)card_waiting)((int32_t)GC_BBA_EXI_CHAN, os_context);
        }
        if (dev1_waiting != 0u) {
            ((gc_exi_callback_fn)(uintptr_t)dev1_waiting)((int32_t)GC_BBA_EXI_CHAN, os_context);
        }
    }
    if (bba != 0 && gc_bba_interrupt_pending(bba)) {
        const uint32_t exi =
            (card != 0 && card->ecb != 0u)
                ? *(const uint32_t*)(uintptr_t)(card->ecb + GC_BBA_IRQ_CHAN * card->ecb_stride)
                : 0u;
        /* No handler yet: stays pending, and the next EXI call sets the
         * alarm again (gc_on_exi). */
        cold->bba_irq_pending = 1u;
        if (exi != 0u) {
            cold->bba_irq_pending = 0u;
            ((gc_exi_callback_fn)(uintptr_t)exi)((int32_t)GC_BBA_IRQ_CHAN, os_context);
            if (gc_bba_interrupt_pending(bba)) {
                cold->bba_irq_pending = 1u;
                bba_alarm(ctx, cold);
            }
        }
    } else {
        cold->bba_irq_pending = 0u;
    }
}
#endif /* GC_BBA */

/* Look up only the first sector of an actual write, even when most of the
 * card's pieces are clean. Physical sectors can be in any order. */
static const struct gc_card_run* card_find_run(const struct gc_card* card, uint32_t sector) {
    uint32_t first = 0;
    uint32_t end = card->run_count;
    while (first < end) {
        const uint32_t mid = first + (end - first) / 2;
        const struct gc_card_run* run = &card->runs[mid];
        if (sector < run->card_sector) {
            end = mid;
        } else if (sector - run->card_sector >= run->count) {
            first = mid + 1;
        } else {
            return run;
        }
    }
    return 0;
}

/* The dirty sectors, a run of them per write, once the card has had a
 * heartbeat without a write or erase (a save is many programs in a row;
 * the game's polls of the card don't count). */
GC_EMUTEST_ENTRY void gc_card_flush(struct gc_rt_context* ctx, struct gc_card* card, int force) {
    uint32_t start = card->dirty_start;
    const uint32_t sectors = card->bytes / 512u;
    if (card->dirty_count == 0) return;
    if (!force && card->activity != card->seen_activity) {
        card->seen_activity = card->activity;
        return;
    }
    /* On while anything is counted dirty: a start already at the card's
     * end still reaches the look from sector 0 below (DeepSeek on #667). */
    while (card->dirty_count != 0) {
        uint32_t s = start;
        const struct gc_card_run* run;
        uint32_t offset;
        uint32_t n = 1;
        uint32_t source;
        uint32_t activity;
        uint32_t k;
        int32_t result;
        while (s < sectors) {
            const uint8_t bits = card->dirty[s >> 3];
            if (bits & (1u << (s & 7u))) break;
            s = bits ? s + 1 : (s | 7u) + 1;
        }
        if (s >= sectors) {
            /* A forced flush past a write left dirty for a retry: done. */
            if (start != card->dirty_start) return;
            /* Counted dirty, but nothing from dirty_start on: look once more
             * from the card's start before giving up. */
            if (start != 0) {
                card->dirty_start = 0;
                start = 0;
                continue;
            }
            card->flush_error = GC_CARD_FLUSH_LOST;
            return;
        }
        run = card_find_run(card, s);
        if (run == 0) {
            card->flush_error = GC_CARD_FLUSH_UNMAPPED;
            return;
        }
        offset = s - run->card_sector;
        while (offset + n < run->count && n < 16 && (card->dirty[(s + n) >> 3] & (1u << ((s + n) & 7u)))) ++n;
        activity = card->activity;
        source = card->image + s * 512u;
#ifdef RT_TARGET_PPC
        /* The game can program the RAM card while an async SD write is
         * in flight. Give IOS an immutable snapshot. */
        if (ctx->io_running) {
            uint8_t* dst = (uint8_t*)(uintptr_t)ctx->bounce;
            const uint8_t* src = (const uint8_t*)(uintptr_t)source;
            for (k = 0; k < n * 512u; ++k) dst[k] = src[k];
            source = ctx->bounce;
        }
#endif
        result = card->on_usb ? gc_usb_write(ctx, run->sd_sector + offset, n, source)
                              : gc_sd_write(ctx, run->sd_sector + offset, n, source);
        if (result < 0) {
            card->flush_error = result;
            return;  /* kept dirty: the next heartbeat tries again */
        }
        for (k = 0; k < n && card->activity == activity; ++k) {
            card->dirty[(s + k) >> 3] &= (uint8_t)~(1u << ((s + k) & 7u));
            card->dirty_count--;
        }
        /* A forced flush can finish later writes even if an earlier one
         * overlapped game access. Leave that earlier work for a retry. */
        if (k == n && card->dirty_start == start) card->dirty_start = s + n;
        card->flushes++;
        if (!force) return;
        start = s + n;
    }
}
