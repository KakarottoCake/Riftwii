/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* GameCube Broadband Adapter (DOL-015) device model (gc_bba.h).
 * No globals, no heap and no libc calls so the same C source builds for
 * both host tests and the GameCube blob's MEM2 body. */
#include "gc_bba.h"

/* Default EXI bridge values reported by hardware and Dolphin's
 * EXI_DeviceEthernet.h. */
#define GC_BBA_DEFAULT_DEVID 0xD107u
#define GC_BBA_DEFAULT_ACSTART 0x4Eu

/* Default NWAYS link status: 100BASE-T full duplex link established
 * (Dolphin EXI_DeviceEthernet.cpp). */
#define GC_BBA_DEFAULT_NWAYS \
    (GC_BBA_NWAYS_LS100 | GC_BBA_NWAYS_LPNWAY | GC_BBA_NWAYS_100TXF | GC_BBA_NWAYS_ANCLPT)

static void bba_zero(uint8_t* dst, uint32_t len) {
    uint32_t i;
    for (i = 0; i < len; ++i) {
        dst[i] = 0u;
    }
}

static void bba_copy(uint8_t* dst, const uint8_t* src, uint32_t len) {
    uint32_t i;
    for (i = 0; i < len; ++i) {
        dst[i] = src[i];
    }
}

static uint16_t bba_read_le12(const struct gc_bba* bba, uint32_t reg) {
    return (uint16_t)(((uint16_t)(bba->mem[reg + 1u] & 0x0Fu) << 8) | bba->mem[reg]);
}

static void bba_write_le16(struct gc_bba* bba, uint32_t reg, uint16_t val) {
    bba->mem[reg] = (uint8_t)(val & 0xFFu);
    bba->mem[reg + 1u] = (uint8_t)((val >> 8) & 0xFFu);
}

/* Clamps RHBP to the 4 KiB buffer's last page (0x0F). libogc's gcif.c
 * sets RHBP = 0x10 as an exclusive bound, so clamping prevents out-of-range
 * page accesses while keeping the ring wrap inside pages 1..15. */
static uint16_t bba_effective_rhbp(const struct gc_bba* bba) {
    const uint16_t rhbp = bba_read_le12(bba, GC_BBA_REG_RHBP);
    if (rhbp >= GC_BBA_PAGES) {
        return (uint16_t)(GC_BBA_PAGES - 1u);
    }
    return rhbp;
}

static int bba_ring_valid(const struct gc_bba* bba, uint16_t* out_bp, uint16_t* out_rhbp,
                          uint16_t* out_rwp, uint16_t* out_rrp) {
    const uint16_t bp = bba_read_le12(bba, GC_BBA_REG_BP);
    const uint16_t rhbp = bba_effective_rhbp(bba);
    const uint16_t rwp = bba_read_le12(bba, GC_BBA_REG_RWP);
    const uint16_t rrp = bba_read_le12(bba, GC_BBA_REG_RRP);
    if (bp < 1u || bp > rhbp || rhbp >= GC_BBA_PAGES) {
        return 0;
    }
    if (rwp < bp || rwp > rhbp || rrp < bp || rrp > rhbp) {
        return 0;
    }
    *out_bp = bp;
    *out_rhbp = rhbp;
    *out_rwp = rwp;
    *out_rrp = rrp;
    return 1;
}

static uint16_t bba_next_page(uint16_t page, uint16_t bp, uint16_t rhbp) {
    if (page >= rhbp) {
        return bp;
    }
    return (uint16_t)(page + 1u);
}

/* Keeps EXI bridge interrupt bit 7 in sync with (MX IR & MX IMR). */
static void bba_sync_interrupts(struct gc_bba* bba) {
    if ((bba->mem[GC_BBA_REG_IR] & bba->mem[GC_BBA_REG_IMR]) != 0u) {
        bba->exi_int |= GC_BBA_EXI_INT_CHIP;
    } else {
        bba->exi_int &= (uint8_t)~GC_BBA_EXI_INT_CHIP;
    }
}

/* Resets the MX controller defaults while keeping the configured MAC
 * address and link status intact, matching gcif.c's reset sequence (which
 * writes NCRA_RESET before reading NAFR_PAR0..5). */
static void bba_soft_reset(struct gc_bba* bba) {
    uint8_t mac[6];
    uint8_t nways;
    bba_copy(mac, &bba->mem[GC_BBA_REG_PAR0], 6u);
    nways = bba->mem[GC_BBA_REG_NWAYS];

    bba_zero(bba->mem, GC_BBA_MEM_BYTES);
    bba_zero(bba->tx_fifo, GC_BBA_MAX_FRAME);
    bba_zero(bba->tx_frame, GC_BBA_MAX_FRAME);
    bba->tx_fifo_len = 0u;
    bba->tx_overflow = 0u;
    bba->tx_frame_len = 0u;
    bba->tx_ready = 0u;

    bba_copy(&bba->mem[GC_BBA_REG_PAR0], mac, 6u);
    bba->mem[GC_BBA_REG_NCRB] = GC_BBA_NCRB_PR;
    bba->mem[GC_BBA_REG_NWAYC] = GC_BBA_NWAYC_LTE | GC_BBA_NWAYC_ANE;
    bba->mem[GC_BBA_REG_NWAYS] = nways;
    bba->mem[GC_BBA_REG_MISC1] = GC_BBA_MISC1_DEFAULTS;
    bba->exi_int &= (uint8_t)~GC_BBA_EXI_INT_CHIP;
}

/* IEEE 802.3 6-bit multicast hash index used by NAFR_MAR0..7 (Dolphin
 * EXI_DeviceEthernet.cpp). */
static uint8_t bba_multicast_hash(const uint8_t mac[6]) {
    uint32_t crc = 0xFFFFFFFFu;
    uint32_t byte_idx;
    uint32_t bit_idx;
    for (byte_idx = 0u; byte_idx < 6u; ++byte_idx) {
        uint8_t cur = mac[byte_idx];
        for (bit_idx = 0u; bit_idx < 8u; ++bit_idx) {
            const uint32_t carry = ((crc >> 31) ^ (uint32_t)(cur & 1u)) & 1u;
            crc <<= 1;
            cur >>= 1;
            if (carry != 0u) {
                crc ^= 0x04C11DB7u;
            }
        }
    }
    return (uint8_t)(crc >> 26);
}

static int bba_mac_accepts(const struct gc_bba* bba, const uint8_t* data, uint32_t len) {
    const uint8_t ncrb = bba->mem[GC_BBA_REG_NCRB];
    uint32_t i;
    int is_broadcast = 1;
    if ((ncrb & GC_BBA_NCRB_PR) != 0u) {
        return 1;
    }
    if (len < 6u) {
        return 0;
    }
    /* Unicast when bit 0 of the first destination MAC byte is 0. */
    if ((data[0] & 0x01u) == 0u) {
        for (i = 0u; i < 6u; ++i) {
            if (data[i] != bba->mem[GC_BBA_REG_PAR0 + i]) {
                return 0;
            }
        }
        return 1;
    }
    for (i = 0u; i < 6u; ++i) {
        if (data[i] != 0xFFu) {
            is_broadcast = 0;
            break;
        }
    }
    if (is_broadcast) {
        return (ncrb & GC_BBA_NCRB_AB) != 0u;
    }
    if ((ncrb & GC_BBA_NCRB_PM) != 0u) {
        return 1;
    }
    {
        const uint8_t hash = bba_multicast_hash(data);
        return (bba->mem[GC_BBA_REG_MAR0 + (hash >> 3)] & (uint8_t)(1u << (hash & 7u))) != 0u;
    }
}

static void bba_finish_tx(struct gc_bba* bba) {
    if (bba->tx_overflow != 0u || bba->tx_fifo_len == 0u || bba->tx_fifo_len > GC_BBA_MAX_FRAME) {
        bba->tx_dropped++;
        bba->tx_fifo_len = 0u;
        bba->tx_overflow = 0u;
        bba_write_le16(bba, GC_BBA_REG_TXFIFOCNT, 0u);
        bba->mem[GC_BBA_REG_LTPS] = 0x80u;
        bba->mem[GC_BBA_REG_IR] |= GC_BBA_INT_T_ERR;
        bba_sync_interrupts(bba);
        return;
    }
    if (bba->tx_ready != 0u) {
        bba->tx_dropped++;
    }
    bba_copy(bba->tx_frame, bba->tx_fifo, bba->tx_fifo_len);
    bba->tx_frame_len = bba->tx_fifo_len;
    bba->tx_ready = 1u;
    bba->tx_frames++;
    bba->tx_fifo_len = 0u;
    bba->tx_overflow = 0u;
    bba_write_le16(bba, GC_BBA_REG_TXFIFOCNT, 0u);
    bba->mem[GC_BBA_REG_LTPS] = 0u;
    bba->mem[GC_BBA_REG_IR] |= GC_BBA_INT_T;
    bba_sync_interrupts(bba);
}

static void bba_exi_write_byte(struct gc_bba* bba, uint8_t byte) {
    switch (bba->cmd_addr) {
    case GC_BBA_EXI_REG_IMR:
        bba->exi_int_mask = byte;
        bba->cmd_addr++;
        break;
    case GC_BBA_EXI_REG_IR:
        bba->exi_int &= (uint8_t)~byte;
        /* If unread packets remain in the ring and RX interrupts are
         * enabled, keep INT_R raised so the driver drains them (Dolphin
         * EXI_DeviceEthernet.cpp). */
        if ((bba->mem[GC_BBA_REG_IMR] & GC_BBA_INT_R) != 0u) {
            uint16_t bp = 0u;
            uint16_t rhbp = 0u;
            uint16_t rwp = 0u;
            uint16_t rrp = 0u;
            if (bba_ring_valid(bba, &bp, &rhbp, &rwp, &rrp) && rrp != rwp) {
                bba->mem[GC_BBA_REG_IR] |= GC_BBA_INT_R;
            }
        }
        bba_sync_interrupts(bba);
        bba->cmd_addr++;
        break;
    case GC_BBA_EXI_REG_DEVID:
        if (bba->data_offset == 0u) {
            bba->exi_dev_id = (uint16_t)((bba->exi_dev_id & 0x00FFu) | ((uint16_t)byte << 8));
            bba->data_offset = 1u;
        } else {
            bba->exi_dev_id = (uint16_t)((bba->exi_dev_id & 0xFF00u) | byte);
            bba->data_offset = 0u;
            bba->cmd_addr++;
        }
        break;
    case GC_BBA_EXI_REG_ACSTART:
        bba->exi_acstart = byte;
        bba->cmd_addr++;
        break;
    default:
        bba->cmd_addr++;
        break;
    }
}

static uint8_t bba_exi_read_byte(struct gc_bba* bba) {
    uint8_t val = 0u;
    switch (bba->cmd_addr) {
    case GC_BBA_EXI_REG_ID: {
        const uint32_t shift = 24u - 8u * (bba->data_offset & 3u);
        val = (uint8_t)((GC_BBA_EXI_ID >> shift) & 0xFFu);
        bba->data_offset++;
        if (bba->data_offset >= 4u) {
            bba->data_offset = 0u;
            bba->cmd_addr++;
        }
        break;
    }
    case GC_BBA_EXI_REG_REV:
        val = bba->exi_rev_id;
        bba->cmd_addr++;
        break;
    case GC_BBA_EXI_REG_IMR:
        val = bba->exi_int_mask;
        bba->cmd_addr++;
        break;
    case GC_BBA_EXI_REG_IR:
        val = bba->exi_int;
        bba->cmd_addr++;
        break;
    case GC_BBA_EXI_REG_DEVID:
        if (bba->data_offset == 0u) {
            val = (uint8_t)((bba->exi_dev_id >> 8) & 0xFFu);
            bba->data_offset = 1u;
        } else {
            val = (uint8_t)(bba->exi_dev_id & 0xFFu);
            bba->data_offset = 0u;
            bba->cmd_addr++;
        }
        break;
    case GC_BBA_EXI_REG_ACSTART:
        val = bba->exi_acstart;
        bba->cmd_addr++;
        break;
    default:
        bba->cmd_addr++;
        break;
    }
    return val;
}

static void bba_mx_write_byte(struct gc_bba* bba, uint8_t byte) {
    if (bba->cmd_addr == GC_BBA_REG_WRTXFIFOD) {
        /* WRTFXFIFOD is a fixed FIFO port: address does not advance. */
        if (bba->tx_overflow == 0u && bba->tx_fifo_len < GC_BBA_MAX_FRAME) {
            bba->tx_fifo[bba->tx_fifo_len++] = byte;
            bba_write_le16(bba, GC_BBA_REG_TXFIFOCNT, (uint16_t)bba->tx_fifo_len);
        } else {
            bba->tx_overflow = 1u;
        }
        return;
    }
    if (bba->cmd_addr >= GC_BBA_MEM_BYTES) {
        return;
    }
    switch (bba->cmd_addr) {
    case GC_BBA_REG_NCRA: {
        const uint8_t prev = bba->mem[GC_BBA_REG_NCRA];
        if ((byte & GC_BBA_NCRA_RESET) != 0u) {
            bba_soft_reset(bba);
        } else {
            if ((prev & (GC_BBA_NCRA_ST0 | GC_BBA_NCRA_ST1)) == 0u) {
                if ((byte & GC_BBA_NCRA_ST1) != 0u) {
                    bba_finish_tx(bba);
                }
            }
            /* Direct FIFO transmission finishes immediately, leaving ST0/ST1 clear. */
            bba->mem[GC_BBA_REG_NCRA] = (uint8_t)(byte & ~(GC_BBA_NCRA_ST0 | GC_BBA_NCRA_ST1));
        }
        bba->cmd_addr++;
        break;
    }
    case GC_BBA_REG_IMR:
        bba->mem[GC_BBA_REG_IMR] = byte;
        bba_sync_interrupts(bba);
        bba->cmd_addr++;
        break;
    case GC_BBA_REG_IR:
        bba->mem[GC_BBA_REG_IR] &= (uint8_t)~byte;
        bba_sync_interrupts(bba);
        bba->cmd_addr++;
        break;
    case GC_BBA_REG_TXFIFOCNT:
    case GC_BBA_REG_TXFIFOCNT + 1u:
        /* TXFIFOCNT is read-only. */
        bba->cmd_addr++;
        break;
    default:
        bba->mem[bba->cmd_addr++] = byte;
        break;
    }
}

static uint8_t bba_mx_read_byte(struct gc_bba* bba) {
    uint8_t val;
    uint16_t bp = 0u;
    uint16_t rhbp = 0u;
    uint16_t rwp = 0u;
    uint16_t rrp = 0u;
    if (bba->cmd_addr >= GC_BBA_MEM_BYTES) {
        return 0u;
    }
    val = bba->mem[bba->cmd_addr];
    if (bba->cmd_addr >= GC_BBA_PAGE_BYTES && bba_ring_valid(bba, &bp, &rhbp, &rwp, &rrp)) {
        const uint32_t ring_start = (uint32_t)bp * GC_BBA_PAGE_BYTES;
        const uint32_t ring_end = ((uint32_t)rhbp + 1u) * GC_BBA_PAGE_BYTES;
        if (bba->cmd_addr >= ring_start && bba->cmd_addr < ring_end) {
            bba->cmd_addr++;
            if (bba->cmd_addr == ring_end) {
                bba->cmd_addr = ring_start;
            }
            return val;
        }
    }
    bba->cmd_addr++;
    if (bba->cmd_addr >= GC_BBA_MEM_BYTES) {
        bba->cmd_addr = 0u;
    }
    return val;
}

static void bba_take_byte(struct gc_bba* bba, uint8_t byte) {
    if (bba->cmd_len == 0u) {
        /* First byte after EXISelect chooses EXI bridge (bit 7 = 0, 2-byte
         * command) or MX space (bit 7 = 1, 4-byte command) and read/write
         * (bit 6). */
        bba->cmd[0] = byte;
        bba->cmd_count = 1u;
        bba->cmd_is_mx = (byte & 0x80u) != 0u;
        bba->cmd_is_write = (byte & 0x40u) != 0u;
        bba->data_offset = 0u;
        if (bba->cmd_is_mx) {
            bba->cmd_len = 4u;
            bba->cmd_addr = 0u;
        } else {
            bba->cmd_len = 2u;
            bba->cmd_addr = byte & 0x3Fu;
        }
        return;
    }
    if (bba->cmd_count < bba->cmd_len) {
        bba->cmd[bba->cmd_count++] = byte;
        if (bba->cmd_count == bba->cmd_len && bba->cmd_is_mx) {
            bba->cmd_addr = ((uint32_t)bba->cmd[1] << 8) | bba->cmd[2];
        }
        return;
    }
    if (bba->cmd_is_write == 0u) {
        return;
    }
    if (bba->cmd_is_mx != 0u) {
        bba_mx_write_byte(bba, byte);
    } else {
        bba_exi_write_byte(bba, byte);
    }
}

static uint8_t bba_give_byte(struct gc_bba* bba) {
    if (bba->cmd_len == 0u || bba->cmd_count < bba->cmd_len) {
        return 0u;
    }
    if (bba->cmd_is_mx != 0u) {
        return bba_mx_read_byte(bba);
    }
    return bba_exi_read_byte(bba);
}

/* One byte of an EXI transfer. Each byte does one thing, chosen by the
 * phase it starts in: while the command header is incomplete it is a
 * header byte (a read-write transfer reads back 0 for it); after that the
 * command's own direction decides whether the byte is taken or given. A
 * read-write transfer therefore never reads a data byte on the header's
 * last byte, and never moves the address twice for one data byte. */
static void bba_transfer_byte(struct gc_bba* bba, uint8_t* byte, uint32_t type) {
    const int header_done = bba->cmd_len != 0u && bba->cmd_count >= bba->cmd_len;
    if (!header_done) {
        if (type != GC_BBA_EXI_READ) {
            bba_take_byte(bba, *byte);
        }
        if (type != GC_BBA_EXI_WRITE) {
            *byte = 0u;
        }
        return;
    }
    if (bba->cmd_is_write != 0u) {
        if (type != GC_BBA_EXI_READ) {
            bba_take_byte(bba, *byte);
        }
        if (type != GC_BBA_EXI_WRITE) {
            *byte = 0u;
        }
        return;
    }
    if (type != GC_BBA_EXI_WRITE) {
        *byte = bba_give_byte(bba);
    }
}

void gc_bba_reset(struct gc_bba* bba, const uint8_t mac[6]) {
    uint32_t i;
    if (bba == 0) {
        return;
    }
    bba_zero((uint8_t*)bba, (uint32_t)sizeof(*bba));
    bba->exi_dev_id = GC_BBA_DEFAULT_DEVID;
    bba->exi_acstart = GC_BBA_DEFAULT_ACSTART;
    bba->mem[GC_BBA_REG_NCRB] = GC_BBA_NCRB_PR;
    bba->mem[GC_BBA_REG_NWAYC] = GC_BBA_NWAYC_LTE | GC_BBA_NWAYC_ANE;
    bba->mem[GC_BBA_REG_NWAYS] = GC_BBA_DEFAULT_NWAYS;
    bba->mem[GC_BBA_REG_MISC1] = GC_BBA_MISC1_DEFAULTS;
    if (mac != 0) {
        for (i = 0u; i < 6u; ++i) {
            bba->mem[GC_BBA_REG_PAR0 + i] = mac[i];
        }
    }
}

uint32_t gc_bba_get_id(void) {
    return GC_BBA_EXI_ID;
}

int gc_bba_select(struct gc_bba* bba) {
    if (bba == 0 || bba->selected != 0u) {
        return 0;
    }
    bba->selected = 1u;
    bba->cmd_count = 0u;
    bba->cmd_len = 0u;
    bba->cmd_is_mx = 0u;
    bba->cmd_is_write = 0u;
    bba->cmd_addr = 0u;
    bba->data_offset = 0u;
    return 1;
}

int gc_bba_deselect(struct gc_bba* bba) {
    if (bba == 0 || bba->selected == 0u) {
        return 0;
    }
    bba->selected = 0u;
    bba->cmd_count = 0u;
    bba->cmd_len = 0u;
    bba->data_offset = 0u;
    return 1;
}

int gc_bba_imm(struct gc_bba* bba, uint8_t* buf, uint32_t len, uint32_t type) {
    uint32_t i;
    if (bba == 0 || bba->selected == 0u || buf == 0 || len == 0u || len > 4u) {
        return 0;
    }
    if (type > GC_BBA_EXI_READ_WRITE) {
        return 0;
    }
    for (i = 0u; i < len; ++i) {
        bba_transfer_byte(bba, &buf[i], type);
    }
    return 1;
}

int gc_bba_dma(struct gc_bba* bba, uint8_t* buf, uint32_t len, uint32_t type) {
    uint32_t i;
    if (bba == 0 || bba->selected == 0u || buf == 0 || len == 0u) {
        return 0;
    }
    if (bba->cmd_len == 0u || bba->cmd_count < bba->cmd_len) {
        return 0;
    }
    if (type == GC_BBA_EXI_READ) {
        for (i = 0u; i < len; ++i) {
            buf[i] = bba_give_byte(bba);
        }
        return 1;
    }
    if (type == GC_BBA_EXI_WRITE) {
        for (i = 0u; i < len; ++i) {
            bba_take_byte(bba, buf[i]);
        }
        return 1;
    }
    return 0;
}

int gc_bba_receive_frame(struct gc_bba* bba, const uint8_t* data, uint32_t len) {
    uint16_t bp = 0u;
    uint16_t rhbp = 0u;
    uint16_t rwp = 0u;
    uint16_t rrp = 0u;
    uint32_t total_pages;
    uint32_t used_pages;
    uint32_t free_pages;
    uint32_t pages_needed;
    uint16_t page;
    uint32_t off;
    uint32_t i;
    uint8_t status;
    uint32_t descriptor;
    uint32_t base;

    if (bba == 0) {
        return 0;
    }
    if (data == 0 || len == 0u || len > GC_BBA_MAX_FRAME) {
        bba->rx_dropped_len++;
        return 0;
    }
    if ((bba->mem[GC_BBA_REG_NCRA] & GC_BBA_NCRA_SR) == 0u) {
        bba->rx_dropped_off++;
        return 0;
    }
    if (!bba_mac_accepts(bba, data, len)) {
        bba->rx_dropped_filter++;
        return 0;
    }
    if (!bba_ring_valid(bba, &bp, &rhbp, &rwp, &rrp)) {
        bba->rx_dropped_full++;
        return 0;
    }

    total_pages = (uint32_t)(rhbp - bp) + 1u;
    used_pages = (rwp >= rrp) ? (uint32_t)(rwp - rrp) : (total_pages - (uint32_t)(rrp - rwp));
    free_pages = total_pages - used_pages;
    pages_needed = (4u + len + GC_BBA_PAGE_BYTES - 1u) / GC_BBA_PAGE_BYTES;

    /* Leave at least one empty sentinel page so RWP never lands on RRP,
     * which drivers treat as an empty ring. */
    if (pages_needed >= free_pages) {
        bba->rx_dropped_full++;
        bba->mem[GC_BBA_REG_IR] |= GC_BBA_INT_RBF;
        bba_sync_interrupts(bba);
        return 0;
    }

    page = rwp;
    off = 4u;
    for (i = 0u; i < len; ++i) {
        bba->mem[((uint32_t)page * GC_BBA_PAGE_BYTES) + off] = data[i];
        off++;
        if (off == GC_BBA_PAGE_BYTES) {
            off = 0u;
            page = bba_next_page(page, bp, rhbp);
        }
    }
    if (((4u + len) % GC_BBA_PAGE_BYTES) != 0u) {
        page = bba_next_page(page, bp, rhbp);
    }

    status = ((data[0] & 0x01u) != 0u) ? (uint8_t)GC_BBA_RX_MF : 0u;
    descriptor = ((uint32_t)status << 24) | (((4u + len) & 0xFFFu) << 12) | ((uint32_t)page & 0xFFFu);
    base = (uint32_t)rwp * GC_BBA_PAGE_BYTES;
    bba->mem[base + 0u] = (uint8_t)(descriptor & 0xFFu);
    bba->mem[base + 1u] = (uint8_t)((descriptor >> 8) & 0xFFu);
    bba->mem[base + 2u] = (uint8_t)((descriptor >> 16) & 0xFFu);
    bba->mem[base + 3u] = (uint8_t)((descriptor >> 24) & 0xFFu);

    bba->mem[GC_BBA_REG_LRPS] = status;
    bba_write_le16(bba, GC_BBA_REG_RWP, page);
    bba->mem[GC_BBA_REG_IR] |= GC_BBA_INT_R;
    bba_sync_interrupts(bba);
    bba->rx_frames++;
    return 1;
}

uint32_t gc_bba_take_sent_frame(struct gc_bba* bba, uint8_t* out, uint32_t max) {
    uint32_t len;
    if (bba == 0 || out == 0 || bba->tx_ready == 0u) {
        return 0u;
    }
    len = bba->tx_frame_len;
    if (len == 0u || len > GC_BBA_MAX_FRAME || len > max) {
        return 0u;
    }
    bba_copy(out, bba->tx_frame, len);
    bba->tx_ready = 0u;
    bba->tx_frame_len = 0u;
    return len;
}

uint32_t gc_bba_discard_sent_frame(struct gc_bba* bba) {
    uint32_t len;
    if (bba == 0 || bba->tx_ready == 0u) {
        return 0u;
    }
    len = bba->tx_frame_len;
    bba->tx_ready = 0u;
    bba->tx_frame_len = 0u;
    return len;
}

int gc_bba_interrupt_pending(const struct gc_bba* bba) {
    if (bba == 0) {
        return 0;
    }
    return (bba->exi_int & bba->exi_int_mask) != 0u;
}
