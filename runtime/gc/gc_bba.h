/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* GameCube Broadband Adapter (DOL-015) device model (docs/GCNET.md).
 *
 * Platform-free C with no heap, no libc calls and no globals so the
 * model can run both in host tests and inside the GameCube blob's MEM2
 * body. Behaviour follows Dolphin's EXI_DeviceEthernet and libogc's
 * gcif.c (read for behaviour only). */
#ifndef RIFTWII_GC_BBA_H
#define RIFTWII_GC_BBA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* EXI channel/device and hook indices matching gc_card.h's enum gc_exi_fn. */
#define GC_BBA_EXI_CHAN 0u
#define GC_BBA_EXI_DEV 2u
#define GC_BBA_IRQ_CHAN 2u

#define GC_BBA_FN_IMM 0u
#define GC_BBA_FN_DMA 1u
#define GC_BBA_FN_SYNC 2u
#define GC_BBA_FN_SELECT 3u
#define GC_BBA_FN_DESELECT 4u
#define GC_BBA_FN_LOCK 5u
#define GC_BBA_FN_UNLOCK 6u
#define GC_BBA_FN_PROBE 7u
#define GC_BBA_FN_PROBE_EX 8u
#define GC_BBA_FN_ATTACH 9u
#define GC_BBA_FN_GET_ID 10u

/* EXI ID on channel 0, device 2 (Dolphin EXI_DeviceEthernet.h, libogc gcif.c). */
#define GC_BBA_EXI_ID 0x04020200u

/* Transfer directions matching gc_card.c and the GameCube SDK's EXIImm/EXIDma. */
#define GC_BBA_EXI_READ 0u
#define GC_BBA_EXI_WRITE 1u
#define GC_BBA_EXI_READ_WRITE 2u

/* Internal memory: 16 pages of 256 bytes (4 KiB total). Page 0 holds the
 * MAC/chip registers; pages 1..15 form the receive ring buffer. */
#define GC_BBA_PAGE_BYTES 256u
#define GC_BBA_PAGES 16u
#define GC_BBA_MEM_BYTES (GC_BBA_PAGES * GC_BBA_PAGE_BYTES)
#define GC_BBA_MAX_FRAME 1518u

/* EXI-to-MAC bridge registers (command byte 0 bit 7 = 0). */
#define GC_BBA_EXI_REG_ID 0x00u
#define GC_BBA_EXI_REG_REV 0x01u
#define GC_BBA_EXI_REG_IMR 0x02u
#define GC_BBA_EXI_REG_IR 0x03u
#define GC_BBA_EXI_REG_DEVID 0x04u
#define GC_BBA_EXI_REG_ACSTART 0x05u
#define GC_BBA_EXI_REG_HASH_READ 0x08u
#define GC_BBA_EXI_REG_HASH_WRITE 0x09u
#define GC_BBA_EXI_REG_HASH_STATUS 0x0Bu
#define GC_BBA_EXI_REG_RESET 0x0Fu

#define GC_BBA_EXI_INT_CHIP 0x80u /* interrupt asserted by the MAC chip */

/* MAC/controller ("MX") registers inside page 0 (command byte 0 bit 7 = 1). */
#define GC_BBA_REG_NCRA 0x00u
#define GC_BBA_REG_NCRB 0x01u
#define GC_BBA_REG_LTPS 0x04u
#define GC_BBA_REG_LRPS 0x05u
#define GC_BBA_REG_IMR 0x08u
#define GC_BBA_REG_IR 0x09u
#define GC_BBA_REG_BP 0x0Au
#define GC_BBA_REG_TLBP 0x0Cu
#define GC_BBA_REG_TWP 0x0Eu
#define GC_BBA_REG_IOB 0x10u
#define GC_BBA_REG_TRP 0x12u
#define GC_BBA_REG_RXINTT 0x14u
#define GC_BBA_REG_RWP 0x16u
#define GC_BBA_REG_RRP 0x18u
#define GC_BBA_REG_RHBP 0x1Au
#define GC_BBA_REG_PAR0 0x20u
#define GC_BBA_REG_MAR0 0x26u
#define GC_BBA_REG_NWAYC 0x30u
#define GC_BBA_REG_NWAYS 0x31u
#define GC_BBA_REG_GCA 0x32u
#define GC_BBA_REG_MISC1 0x3Du
#define GC_BBA_REG_TXFIFOCNT 0x3Eu
#define GC_BBA_REG_WRTXFIFOD 0x48u
#define GC_BBA_REG_MISC2 0x50u

/* NCRA control bits. */
#define GC_BBA_NCRA_RESET 0x01u
#define GC_BBA_NCRA_ST0 0x02u
#define GC_BBA_NCRA_ST1 0x04u
#define GC_BBA_NCRA_SR 0x08u

/* NCRB receive filter bits. */
#define GC_BBA_NCRB_PR 0x01u
#define GC_BBA_NCRB_CA 0x02u
#define GC_BBA_NCRB_PM 0x04u
#define GC_BBA_NCRB_PB 0x08u
#define GC_BBA_NCRB_AB 0x10u

/* MX IMR / IR interrupt bits. */
#define GC_BBA_INT_FRAG 0x01u
#define GC_BBA_INT_R 0x02u
#define GC_BBA_INT_T 0x04u
#define GC_BBA_INT_R_ERR 0x08u
#define GC_BBA_INT_T_ERR 0x10u
#define GC_BBA_INT_FIFO_ERR 0x20u
#define GC_BBA_INT_BUS_ERR 0x40u
#define GC_BBA_INT_RBF 0x80u

/* NWAYC / NWAYS link bits. */
#define GC_BBA_NWAYC_ANE 0x04u
#define GC_BBA_NWAYC_LTE 0x80u
#define GC_BBA_NWAYS_LS10 0x01u
#define GC_BBA_NWAYS_LS100 0x02u
#define GC_BBA_NWAYS_LPNWAY 0x04u
#define GC_BBA_NWAYS_ANCLPT 0x08u
#define GC_BBA_NWAYS_100TXF 0x10u

/* MISC1 / MISC2 bits. */
#define GC_BBA_MISC1_DEFAULTS 0x3Cu
#define GC_BBA_MISC2_AUTORCVR 0x80u

/* Receive descriptor status bits (high byte of the 32-bit LE descriptor). */
#define GC_BBA_RX_BF 0x01u
#define GC_BBA_RX_FO 0x08u
#define GC_BBA_RX_MF 0x20u

struct gc_bba {
    /* Register file (0x00..0xFF) and packet ring memory (0x100..0xFFF). */
    uint8_t mem[GC_BBA_MEM_BYTES];

    /* Transmit FIFO fed through WRTFXFIFOD and latched outgoing frame. */
    uint8_t tx_fifo[GC_BBA_MAX_FRAME];
    uint32_t tx_fifo_len;
    uint32_t tx_overflow;
    uint8_t tx_frame[GC_BBA_MAX_FRAME];
    uint32_t tx_frame_len;
    uint32_t tx_ready;

    /* EXI chip-select and command framing state. */
    uint32_t selected;
    uint8_t cmd[4];
    uint32_t cmd_count;
    uint32_t cmd_len;
    uint32_t cmd_is_mx;
    uint32_t cmd_is_write;
    uint32_t cmd_addr;
    uint32_t data_offset;

    /* EXI bridge registers. */
    uint8_t exi_rev_id;
    uint8_t exi_int_mask;
    uint8_t exi_int;
    uint8_t exi_acstart;
    uint16_t exi_dev_id;

    /* Counters for host tests and runtime diagnostics. */
    uint32_t rx_frames;
    uint32_t rx_dropped_off;
    uint32_t rx_dropped_filter;
    uint32_t rx_dropped_full;
    uint32_t rx_dropped_len;
    uint32_t tx_frames;
    uint32_t tx_dropped;
};

/* Initializes (or hard-resets) the adapter with an optional 6-byte MAC address. */
void gc_bba_reset(struct gc_bba* bba, const uint8_t mac[6]);

/* Device ID returned to EXIGetID(0, 2, &id). */
uint32_t gc_bba_get_id(void);

/* EXI bus operations matching gc_card.h (1 on success, 0 on invalid call). */
int gc_bba_select(struct gc_bba* bba);
int gc_bba_deselect(struct gc_bba* bba);
int gc_bba_imm(struct gc_bba* bba, uint8_t* buf, uint32_t len, uint32_t type);
int gc_bba_dma(struct gc_bba* bba, uint8_t* buf, uint32_t len, uint32_t type);

/* Network side: feeds an incoming Ethernet frame into the receive ring
 * (returns 1 if accepted, 0 if refused or dropped and counted). */
int gc_bba_receive_frame(struct gc_bba* bba, const uint8_t* data, uint32_t len);

/* Network side: takes the pending outgoing frame written by the game
 * (returns its byte length, or 0 if none is waiting or `max` is too small). */
uint32_t gc_bba_take_sent_frame(struct gc_bba* bba, uint8_t* out, uint32_t max);

/* Drops the finished frame without copying it, for a caller with no
 * network to send it on. Returns its length, or 0 when none was waiting. */
uint32_t gc_bba_discard_sent_frame(struct gc_bba* bba);

/* Returns 1 when an enabled and unmasked interrupt is asserted on EXI line 2. */
int gc_bba_interrupt_pending(const struct gc_bba* bba);

/* Returns 1 if an EXI hook call on (chan, arg1) belongs to the adapter
 * rather than the memory card or hardware. */
/* EXILock(0, 2, callback) for the adapter. Channel 0 has one lock, as on
 * the console, shared with the memory card in slot A (other_locked): a
 * second taker is refused, and its callback is kept for when the channel
 * is free, as the SDK's EXILock does. Returns 1 when the lock was taken. */
static inline int gc_bba_try_lock(uint32_t* locked, uint32_t other_locked, uint32_t* waiting,
                                  uint32_t callback) {
    if (*locked != 0u || other_locked != 0u) {
        if (callback != 0u) *waiting = callback;
        return 0;
    }
    *locked = 1u;
    return 1;
}

static inline int gc_bba_handles_exi(uint32_t fn, uint32_t chan, uint32_t arg1,
                                      uint32_t selected, uint32_t locked) {
    if (chan != GC_BBA_EXI_CHAN) {
        return 0;
    }
    if (fn == GC_BBA_FN_SELECT || fn == GC_BBA_FN_LOCK || fn == GC_BBA_FN_GET_ID) {
        return arg1 == GC_BBA_EXI_DEV;
    }
    if (fn == GC_BBA_FN_IMM || fn == GC_BBA_FN_DMA || fn == GC_BBA_FN_SYNC || fn == GC_BBA_FN_DESELECT) {
        return selected != 0u;
    }
    if (fn == GC_BBA_FN_UNLOCK) {
        return locked != 0u;
    }
    return 0;
}

#ifdef __cplusplus
}
#endif

#endif
