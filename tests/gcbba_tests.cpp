// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// GameCube Broadband Adapter device model (runtime/gc/gc_bba.h): host tests
// driving the adapter with the EXI byte sequences a GameCube driver sends.
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

extern "C" {
#include "gc_bba.h"
}

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { const auto expect_a_ = (a); const auto expect_b_ = (b); if (expect_a_ != expect_b_) { std::cerr << "FAILED: " #a " == " #b " (" << expect_a_ << " != " << expect_b_ << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace {

constexpr std::uint8_t kDefaultMac[6] = {0x00, 0x09, 0xBF, 0x12, 0x34, 0x56};

// Helpers mirroring a GameCube driver's EXI register helpers (libogc gcif.c).
std::uint8_t exi_read8(gc_bba& bba, std::uint8_t reg) {
    std::uint8_t cmd[2] = {static_cast<std::uint8_t>(reg & 0x3Fu), 0x00};
    std::uint8_t val = 0;
    EXPECT_EQ(gc_bba_select(&bba), 1);
    EXPECT_EQ(gc_bba_imm(&bba, cmd, 2, GC_BBA_EXI_WRITE), 1);
    EXPECT_EQ(gc_bba_imm(&bba, &val, 1, GC_BBA_EXI_READ), 1);
    EXPECT_EQ(gc_bba_deselect(&bba), 1);
    return val;
}

void exi_write8(gc_bba& bba, std::uint8_t reg, std::uint8_t val) {
    std::uint8_t cmd[2] = {static_cast<std::uint8_t>((reg & 0x3Fu) | 0x40u), 0x00};
    EXPECT_EQ(gc_bba_select(&bba), 1);
    EXPECT_EQ(gc_bba_imm(&bba, cmd, 2, GC_BBA_EXI_WRITE), 1);
    EXPECT_EQ(gc_bba_imm(&bba, &val, 1, GC_BBA_EXI_WRITE), 1);
    EXPECT_EQ(gc_bba_deselect(&bba), 1);
}

void exi_write16(gc_bba& bba, std::uint8_t reg, std::uint16_t val) {
    std::uint8_t cmd[2] = {static_cast<std::uint8_t>((reg & 0x3Fu) | 0x40u), 0x00};
    std::uint8_t buf[2] = {static_cast<std::uint8_t>(val >> 8), static_cast<std::uint8_t>(val & 0xFFu)};
    EXPECT_EQ(gc_bba_select(&bba), 1);
    EXPECT_EQ(gc_bba_imm(&bba, cmd, 2, GC_BBA_EXI_WRITE), 1);
    EXPECT_EQ(gc_bba_imm(&bba, buf, 2, GC_BBA_EXI_WRITE), 1);
    EXPECT_EQ(gc_bba_deselect(&bba), 1);
}

std::uint32_t exi_read_id(gc_bba& bba) {
    std::uint8_t cmd[2] = {0x00, 0x00};
    std::uint8_t buf[4] = {};
    EXPECT_EQ(gc_bba_select(&bba), 1);
    EXPECT_EQ(gc_bba_imm(&bba, cmd, 2, GC_BBA_EXI_WRITE), 1);
    EXPECT_EQ(gc_bba_imm(&bba, buf, 4, GC_BBA_EXI_READ), 1);
    EXPECT_EQ(gc_bba_deselect(&bba), 1);
    return (static_cast<std::uint32_t>(buf[0]) << 24) |
           (static_cast<std::uint32_t>(buf[1]) << 16) |
           (static_cast<std::uint32_t>(buf[2]) << 8) |
           buf[3];
}

void mx_cmd_header(std::uint8_t* out, std::uint16_t addr, bool write) {
    out[0] = write ? 0xC0u : 0x80u;
    out[1] = static_cast<std::uint8_t>((addr >> 8) & 0xFFu);
    out[2] = static_cast<std::uint8_t>(addr & 0xFFu);
    out[3] = 0x00u;
}

std::uint8_t mx_read8(gc_bba& bba, std::uint16_t addr) {
    std::uint8_t hdr[4];
    std::uint8_t val = 0;
    mx_cmd_header(hdr, addr, false);
    EXPECT_EQ(gc_bba_select(&bba), 1);
    EXPECT_EQ(gc_bba_imm(&bba, hdr, 4, GC_BBA_EXI_WRITE), 1);
    EXPECT_EQ(gc_bba_imm(&bba, &val, 1, GC_BBA_EXI_READ), 1);
    EXPECT_EQ(gc_bba_deselect(&bba), 1);
    return val;
}

void mx_write8(gc_bba& bba, std::uint16_t addr, std::uint8_t val) {
    std::uint8_t hdr[4];
    mx_cmd_header(hdr, addr, true);
    EXPECT_EQ(gc_bba_select(&bba), 1);
    EXPECT_EQ(gc_bba_imm(&bba, hdr, 4, GC_BBA_EXI_WRITE), 1);
    EXPECT_EQ(gc_bba_imm(&bba, &val, 1, GC_BBA_EXI_WRITE), 1);
    EXPECT_EQ(gc_bba_deselect(&bba), 1);
}

std::uint16_t mx_read12(gc_bba& bba, std::uint16_t addr) {
    const std::uint8_t lo = mx_read8(bba, addr);
    const std::uint8_t hi = mx_read8(bba, static_cast<std::uint16_t>(addr + 1u));
    return static_cast<std::uint16_t>(lo | ((hi & 0x0Fu) << 8));
}

void mx_write12(gc_bba& bba, std::uint16_t addr, std::uint16_t val) {
    mx_write8(bba, addr, static_cast<std::uint8_t>(val & 0xFFu));
    mx_write8(bba, static_cast<std::uint16_t>(addr + 1u), static_cast<std::uint8_t>((val >> 8) & 0x0Fu));
}

void mx_read_buf(gc_bba& bba, std::uint16_t addr, std::uint8_t* out, std::uint32_t len, bool via_dma) {
    std::uint8_t hdr[4];
    mx_cmd_header(hdr, addr, false);
    EXPECT_EQ(gc_bba_select(&bba), 1);
    EXPECT_EQ(gc_bba_imm(&bba, hdr, 4, GC_BBA_EXI_WRITE), 1);
    if (via_dma) {
        EXPECT_EQ(gc_bba_dma(&bba, out, len, GC_BBA_EXI_READ), 1);
    } else {
        for (std::uint32_t i = 0; i < len; i += 4) {
            const std::uint32_t chunk = (len - i) < 4 ? (len - i) : 4;
            EXPECT_EQ(gc_bba_imm(&bba, out + i, chunk, GC_BBA_EXI_READ), 1);
        }
    }
    EXPECT_EQ(gc_bba_deselect(&bba), 1);
}

void mx_write_buf(gc_bba& bba, std::uint16_t addr, const std::uint8_t* data, std::uint32_t len, bool via_dma) {
    std::uint8_t hdr[4];
    mx_cmd_header(hdr, addr, true);
    EXPECT_EQ(gc_bba_select(&bba), 1);
    EXPECT_EQ(gc_bba_imm(&bba, hdr, 4, GC_BBA_EXI_WRITE), 1);
    if (via_dma) {
        std::vector<std::uint8_t> copy(data, data + len);
        EXPECT_EQ(gc_bba_dma(&bba, copy.data(), len, GC_BBA_EXI_WRITE), 1);
    } else {
        for (std::uint32_t i = 0; i < len; i += 4) {
            const std::uint32_t chunk = (len - i) < 4 ? (len - i) : 4;
            std::uint8_t buf[4] = {};
            std::memcpy(buf, data + i, chunk);
            EXPECT_EQ(gc_bba_imm(&bba, buf, chunk, GC_BBA_EXI_WRITE), 1);
        }
    }
    EXPECT_EQ(gc_bba_deselect(&bba), 1);
}

// Drives the exact initialization sequence from libogc's gcif.c (__bba_init).
void driver_init_bba(gc_bba& bba, std::uint16_t bp = 0x01u, std::uint16_t rhbp = 0x10u) {
    exi_write8(bba, GC_BBA_EXI_REG_IMR, 0x00u);  // mask EXI interrupts
    mx_write8(bba, 0x60u, 0x00u);
    (void)exi_read8(bba, GC_BBA_EXI_REG_RESET);
    mx_write8(bba, GC_BBA_REG_NCRA, GC_BBA_NCRA_RESET);
    mx_write8(bba, GC_BBA_REG_NCRA, 0x00u);

    EXPECT_EQ(exi_read8(bba, GC_BBA_EXI_REG_REV), 0x00u);
    exi_write16(bba, GC_BBA_EXI_REG_DEVID, 0xD107u);
    exi_write8(bba, GC_BBA_EXI_REG_ACSTART, 0x4Eu);

    mx_write8(bba, GC_BBA_REG_NCRB, GC_BBA_NCRB_AB | GC_BBA_NCRB_CA | 0x40u);
    mx_write8(bba, 0x60u, 0x74u);
    mx_write8(bba, GC_BBA_REG_RXINTT, 0x00u);
    mx_write8(bba, GC_BBA_REG_RXINTT + 1u, 0x06u);
    mx_write8(bba, GC_BBA_REG_MISC2, GC_BBA_MISC2_AUTORCVR);

    mx_write12(bba, GC_BBA_REG_TLBP, 0x00u);
    mx_write12(bba, GC_BBA_REG_BP, bp);
    mx_write12(bba, GC_BBA_REG_RHBP, rhbp);
    mx_write12(bba, GC_BBA_REG_RWP, bp);
    mx_write12(bba, GC_BBA_REG_RRP, bp);

    mx_write8(bba, GC_BBA_REG_GCA, 0x08u);
    mx_write8(bba, GC_BBA_REG_NCRA, GC_BBA_NCRA_SR);

    mx_write8(bba, GC_BBA_REG_IR, 0xFFu);
    mx_write8(bba, GC_BBA_REG_IMR, static_cast<std::uint8_t>(0xFFu & ~GC_BBA_INT_FIFO_ERR));
    exi_write8(bba, GC_BBA_EXI_REG_IMR, 0xF8u);
}

std::vector<std::uint8_t> make_frame(const std::uint8_t dst[6], std::uint32_t len, std::uint8_t seed) {
    std::vector<std::uint8_t> frame(len, 0u);
    for (std::uint32_t i = 0; i < len; ++i) {
        frame[i] = static_cast<std::uint8_t>((seed + i) & 0xFFu);
    }
    if (len >= 6u) {
        std::memcpy(frame.data(), dst, 6u);
    }
    return frame;
}

void TestDeviceIdAndSelectGuards() {
    gc_bba bba;
    gc_bba_reset(&bba, kDefaultMac);

    EXPECT_EQ(gc_bba_get_id(), 0x04020200u);
    EXPECT_EQ(exi_read_id(bba), 0x04020200u);

    // Transfers require an active selection and valid immediate length.
    std::uint8_t buf[4] = {};
    EXPECT_EQ(gc_bba_imm(&bba, buf, 1, GC_BBA_EXI_READ), 0);
    EXPECT_EQ(gc_bba_deselect(&bba), 0);
    EXPECT_EQ(gc_bba_select(&bba), 1);
    EXPECT_EQ(gc_bba_select(&bba), 0);  // already selected
    EXPECT_EQ(gc_bba_imm(&bba, buf, 0, GC_BBA_EXI_READ), 0);
    EXPECT_EQ(gc_bba_imm(&bba, buf, 5, GC_BBA_EXI_READ), 0);
    EXPECT_EQ(gc_bba_deselect(&bba), 1);
}

void TestResetAndMacAddress() {
    gc_bba bba;
    gc_bba_reset(&bba, kDefaultMac);

    // Link starts established (NWAYS LS100) and survives software reset.
    EXPECT_TRUE((mx_read8(bba, GC_BBA_REG_NWAYS) & GC_BBA_NWAYS_LS100) != 0);

    std::uint8_t mac_read[6] = {};
    mx_read_buf(bba, GC_BBA_REG_PAR0, mac_read, 6u, false);
    EXPECT_EQ(std::memcmp(mac_read, kDefaultMac, 6u), 0);

    // Software reset via NCRA_RESET preserves PAR0..5 and clears NCRA_RESET.
    mx_write8(bba, GC_BBA_REG_NCRA, GC_BBA_NCRA_RESET);
    EXPECT_EQ(mx_read8(bba, GC_BBA_REG_NCRA) & GC_BBA_NCRA_RESET, 0u);
    mx_read_buf(bba, GC_BBA_REG_PAR0, mac_read, 6u, false);
    EXPECT_EQ(std::memcmp(mac_read, kDefaultMac, 6u), 0);

    // Writing a new MAC address to NAFR_PAR0..5 reads back identically.
    const std::uint8_t custom_mac[6] = {0x00, 0x17, 0xAB, 0xAA, 0xBB, 0xCC};
    mx_write_buf(bba, GC_BBA_REG_PAR0, custom_mac, 6u, false);
    mx_read_buf(bba, GC_BBA_REG_PAR0, mac_read, 6u, false);
    EXPECT_EQ(std::memcmp(mac_read, custom_mac, 6u), 0);
}

void TestReceiverEnableAndMacFilter() {
    gc_bba bba;
    gc_bba_reset(&bba, kDefaultMac);

    const std::uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const std::uint8_t other[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    const std::vector<std::uint8_t> unicast = make_frame(kDefaultMac, 60u, 0x10u);
    const std::vector<std::uint8_t> broadcast = make_frame(bcast, 60u, 0x20u);
    const std::vector<std::uint8_t> stranger = make_frame(other, 60u, 0x30u);

    // Receiver off (NCRA_SR == 0): incoming frame is dropped and counted.
    EXPECT_EQ(gc_bba_receive_frame(&bba, unicast.data(), static_cast<std::uint32_t>(unicast.size())), 0);
    EXPECT_EQ(bba.rx_dropped_off, 1u);

    // Run full driver init (turns NCRA_SR on, sets AB, clears PR).
    driver_init_bba(bba);
    EXPECT_TRUE((mx_read8(bba, GC_BBA_REG_NCRA) & GC_BBA_NCRA_SR) != 0);

    // Frame for another unicast MAC is filtered out.
    EXPECT_EQ(gc_bba_receive_frame(&bba, stranger.data(), static_cast<std::uint32_t>(stranger.size())), 0);
    EXPECT_EQ(bba.rx_dropped_filter, 1u);

    // Unicast for us and broadcast are accepted.
    EXPECT_EQ(gc_bba_receive_frame(&bba, unicast.data(), static_cast<std::uint32_t>(unicast.size())), 1);
    EXPECT_EQ(gc_bba_receive_frame(&bba, broadcast.data(), static_cast<std::uint32_t>(broadcast.size())), 1);
    EXPECT_EQ(bba.rx_frames, 2u);
}

void TestReceiveRingHeaderAndPointers() {
    gc_bba bba;
    gc_bba_reset(&bba, kDefaultMac);
    driver_init_bba(bba, 0x01u, 0x0Fu);

    // 300-byte frame + 4-byte descriptor = 304 bytes -> consumes 2 pages (pages 1 and 2).
    const std::vector<std::uint8_t> frame = make_frame(kDefaultMac, 300u, 0x41u);
    EXPECT_EQ(gc_bba_receive_frame(&bba, frame.data(), static_cast<std::uint32_t>(frame.size())), 1);

    EXPECT_EQ(mx_read12(bba, GC_BBA_REG_RRP), 0x01u);
    EXPECT_EQ(mx_read12(bba, GC_BBA_REG_RWP), 0x03u);

    // Read the 4-byte little-endian descriptor at page 0x01 << 8.
    std::uint8_t hdr[4] = {};
    mx_read_buf(bba, 0x0100u, hdr, 4u, false);
    const std::uint32_t desc = static_cast<std::uint32_t>(hdr[0]) |
                               (static_cast<std::uint32_t>(hdr[1]) << 8) |
                               (static_cast<std::uint32_t>(hdr[2]) << 16) |
                               (static_cast<std::uint32_t>(hdr[3]) << 24);
    EXPECT_EQ(desc & 0xFFFu, 0x03u);              // next_page
    EXPECT_EQ((desc >> 12) & 0xFFFu, 4u + 300u);   // packet_len = 4 + frame_len
    EXPECT_EQ((desc >> 24) & 0xFFu, 0x00u);        // unicast status = 0

    // DMA-read the frame payload from (0x01 << 8) + 4.
    std::vector<std::uint8_t> got(300u, 0u);
    mx_read_buf(bba, 0x0104u, got.data(), 300u, true);
    EXPECT_EQ(std::memcmp(got.data(), frame.data(), 300u), 0);

    // Advance RRP to next_page as the driver does.
    mx_write12(bba, GC_BBA_REG_RRP, static_cast<std::uint16_t>(desc & 0xFFFu));
    EXPECT_EQ(mx_read12(bba, GC_BBA_REG_RRP), mx_read12(bba, GC_BBA_REG_RWP));
}

void TestReceiveRingWrapAndDmaReadAcrossWrap() {
    gc_bba bba;
    gc_bba_reset(&bba, kDefaultMac);
    // Use pages 0x01..0x0F (15 pages). Position RRP=RWP at page 0x0E so the
    // very next 600-byte frame (ceil(604/256) = 3 pages) wraps 0x0E -> 0x0F -> 0x01 -> 0x02.
    driver_init_bba(bba, 0x01u, 0x10u);
    mx_write12(bba, GC_BBA_REG_RWP, 0x0Eu);
    mx_write12(bba, GC_BBA_REG_RRP, 0x0Eu);

    const std::uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const std::vector<std::uint8_t> frame = make_frame(bcast, 600u, 0x55u);
    EXPECT_EQ(gc_bba_receive_frame(&bba, frame.data(), static_cast<std::uint32_t>(frame.size())), 1);

    EXPECT_EQ(mx_read12(bba, GC_BBA_REG_RWP), 0x02u);

    std::uint8_t hdr[4] = {};
    mx_read_buf(bba, 0x0E00u, hdr, 4u, false);
    const std::uint32_t desc = static_cast<std::uint32_t>(hdr[0]) |
                               (static_cast<std::uint32_t>(hdr[1]) << 8) |
                               (static_cast<std::uint32_t>(hdr[2]) << 16) |
                               (static_cast<std::uint32_t>(hdr[3]) << 24);
    EXPECT_EQ(desc & 0xFFFu, 0x02u);
    EXPECT_EQ((desc >> 12) & 0xFFFu, 4u + 600u);
    EXPECT_EQ((desc >> 24) & 0xFFu, GC_BBA_RX_MF);

    // One contiguous DMA read starting at 0x0E04 wraps from page 0x0F back to 0x01.
    std::vector<std::uint8_t> got(600u, 0u);
    mx_read_buf(bba, 0x0E04u, got.data(), 600u, true);
    EXPECT_EQ(std::memcmp(got.data(), frame.data(), 600u), 0);
}

void TestReceiveRingFullDropsAndCounts() {
    gc_bba bba;
    gc_bba_reset(&bba, kDefaultMac);
    driver_init_bba(bba, 0x01u, 0x0Fu);  // 15 pages total -> max 14 pages occupied (1 sentinel)

    // 500 bytes takes 2 pages (4+500=504 <= 512). 7 frames take 14 pages.
    const std::vector<std::uint8_t> frame = make_frame(kDefaultMac, 500u, 0x70u);
    for (int i = 0; i < 7; ++i) {
        EXPECT_EQ(gc_bba_receive_frame(&bba, frame.data(), static_cast<std::uint32_t>(frame.size())), 1);
    }
    EXPECT_EQ(mx_read12(bba, GC_BBA_REG_RWP), 0x0Fu);

    // Only 1 sentinel page remains free, so an 8th frame must be dropped and counted.
    EXPECT_EQ(gc_bba_receive_frame(&bba, frame.data(), static_cast<std::uint32_t>(frame.size())), 0);
    EXPECT_EQ(bba.rx_dropped_full, 1u);
    EXPECT_EQ(mx_read12(bba, GC_BBA_REG_RWP), 0x0Fu);
    EXPECT_TRUE((mx_read8(bba, GC_BBA_REG_IR) & GC_BBA_INT_RBF) != 0);
}

void TestTransmitFrameByteForByte() {
    gc_bba bba;
    gc_bba_reset(&bba, kDefaultMac);
    driver_init_bba(bba);

    std::uint8_t dummy[16] = {};
    EXPECT_EQ(gc_bba_take_sent_frame(&bba, dummy, sizeof(dummy)), 0u);

    const std::uint8_t dst[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
    const std::vector<std::uint8_t> tx = make_frame(dst, 256u, 0x90u);

    // Scattered write into WRTFXFIFOD via DMA (two halves in one select, as gcif.c does with pbufs).
    std::uint8_t hdr[4];
    mx_cmd_header(hdr, GC_BBA_REG_WRTXFIFOD, true);
    std::vector<std::uint8_t> part1(tx.begin(), tx.begin() + 100);
    std::vector<std::uint8_t> part2(tx.begin() + 100, tx.end());
    EXPECT_EQ(gc_bba_select(&bba), 1);
    EXPECT_EQ(gc_bba_imm(&bba, hdr, 4, GC_BBA_EXI_WRITE), 1);
    EXPECT_EQ(gc_bba_dma(&bba, part1.data(), static_cast<std::uint32_t>(part1.size()), GC_BBA_EXI_WRITE), 1);
    EXPECT_EQ(gc_bba_dma(&bba, part2.data(), static_cast<std::uint32_t>(part2.size()), GC_BBA_EXI_WRITE), 1);
    EXPECT_EQ(gc_bba_deselect(&bba), 1);

    EXPECT_EQ(mx_read12(bba, GC_BBA_REG_TXFIFOCNT), 256u);

    // Trigger transmit via NCRA_ST1 while keeping NCRA_SR on.
    const std::uint8_t ncra = mx_read8(bba, GC_BBA_REG_NCRA);
    mx_write8(bba, GC_BBA_REG_NCRA, static_cast<std::uint8_t>((ncra & ~GC_BBA_NCRA_ST0) | GC_BBA_NCRA_ST1));

    EXPECT_EQ(mx_read12(bba, GC_BBA_REG_TXFIFOCNT), 0u);
    EXPECT_EQ(mx_read8(bba, GC_BBA_REG_NCRA) & GC_BBA_NCRA_ST1, 0u);
    EXPECT_TRUE((mx_read8(bba, GC_BBA_REG_IR) & GC_BBA_INT_T) != 0);

    // Too-small output buffer leaves the sent frame waiting.
    EXPECT_EQ(gc_bba_take_sent_frame(&bba, dummy, 16u), 0u);

    std::vector<std::uint8_t> got(GC_BBA_MAX_FRAME, 0u);
    const std::uint32_t got_len = gc_bba_take_sent_frame(&bba, got.data(), static_cast<std::uint32_t>(got.size()));
    EXPECT_EQ(got_len, 256u);
    EXPECT_EQ(std::memcmp(got.data(), tx.data(), 256u), 0);
    EXPECT_EQ(gc_bba_take_sent_frame(&bba, got.data(), static_cast<std::uint32_t>(got.size())), 0u);
}

void TestInterruptSetMaskedAndCleared() {
    gc_bba bba;
    gc_bba_reset(&bba, kDefaultMac);
    driver_init_bba(bba, 0x01u, 0x0Fu);

    // Mask all MX interrupts first.
    mx_write8(bba, GC_BBA_REG_IMR, 0x00u);
    EXPECT_EQ(gc_bba_interrupt_pending(&bba), 0);

    const std::vector<std::uint8_t> frame = make_frame(kDefaultMac, 64u, 0x05u);
    EXPECT_EQ(gc_bba_receive_frame(&bba, frame.data(), static_cast<std::uint32_t>(frame.size())), 1);

    // Status bit is set in MX IR, but masked at MX IMR so line stays down.
    EXPECT_TRUE((mx_read8(bba, GC_BBA_REG_IR) & GC_BBA_INT_R) != 0);
    EXPECT_EQ(gc_bba_interrupt_pending(&bba), 0);

    // Unmask MX INT_R -> EXI line goes up.
    mx_write8(bba, GC_BBA_REG_IMR, GC_BBA_INT_R);
    EXPECT_EQ(gc_bba_interrupt_pending(&bba), 1);
    EXPECT_EQ(exi_read8(bba, GC_BBA_EXI_REG_IR), GC_BBA_EXI_INT_CHIP);

    // Masking at EXI bridge (as bba_event_handler does) drops the line without losing status.
    exi_write8(bba, GC_BBA_EXI_REG_IMR, 0x00u);
    EXPECT_EQ(gc_bba_interrupt_pending(&bba), 0);
    exi_write8(bba, GC_BBA_EXI_REG_IMR, 0xF8u);
    EXPECT_EQ(gc_bba_interrupt_pending(&bba), 1);

    // Driver clears MX IR by writing the status bit, drains RRP -> RWP, then clears EXI IR 0x80.
    mx_write8(bba, GC_BBA_REG_IR, GC_BBA_INT_R);
    EXPECT_EQ(mx_read8(bba, GC_BBA_REG_IR) & GC_BBA_INT_R, 0u);
    mx_write12(bba, GC_BBA_REG_RRP, mx_read12(bba, GC_BBA_REG_RWP));
    exi_write8(bba, GC_BBA_EXI_REG_IR, GC_BBA_EXI_INT_CHIP);

    EXPECT_EQ(exi_read8(bba, GC_BBA_EXI_REG_IR), 0x00u);
    EXPECT_EQ(gc_bba_interrupt_pending(&bba), 0);
}

void TestOversizedFramesRefused() {
    gc_bba bba;
    gc_bba_reset(&bba, kDefaultMac);
    driver_init_bba(bba);

    // Maximum valid RX frame (1518 bytes) succeeds.
    const std::vector<std::uint8_t> max_rx = make_frame(kDefaultMac, GC_BBA_MAX_FRAME, 0x11u);
    EXPECT_EQ(gc_bba_receive_frame(&bba, max_rx.data(), static_cast<std::uint32_t>(max_rx.size())), 1);

    // One byte over (1519) or empty (0) is refused and counted.
    const std::vector<std::uint8_t> over_rx = make_frame(kDefaultMac, GC_BBA_MAX_FRAME + 1u, 0x22u);
    EXPECT_EQ(gc_bba_receive_frame(&bba, over_rx.data(), static_cast<std::uint32_t>(over_rx.size())), 0);
    EXPECT_EQ(gc_bba_receive_frame(&bba, over_rx.data(), 0u), 0);
    EXPECT_EQ(bba.rx_dropped_len, 2u);

    // Oversized TX write (> 1518 bytes into WRTFXFIFOD) is refused when NCRA_ST1 triggers.
    const std::vector<std::uint8_t> over_tx = make_frame(kDefaultMac, GC_BBA_MAX_FRAME + 1u, 0x33u);
    mx_write_buf(bba, GC_BBA_REG_WRTXFIFOD, over_tx.data(), static_cast<std::uint32_t>(over_tx.size()), true);
    mx_write8(bba, GC_BBA_REG_NCRA, GC_BBA_NCRA_SR | GC_BBA_NCRA_ST1);

    EXPECT_EQ(bba.tx_dropped, 1u);
    EXPECT_TRUE((mx_read8(bba, GC_BBA_REG_IR) & GC_BBA_INT_T_ERR) != 0);
    std::array<std::uint8_t, GC_BBA_MAX_FRAME> out = {};
    EXPECT_EQ(gc_bba_take_sent_frame(&bba, out.data(), static_cast<std::uint32_t>(out.size())), 0u);
}

// A read-write transfer (EXIImm type 2) moves one byte per step: the
// header's last byte reads back 0 without starting the data, a data byte
// of a read moves the address once, and a write's data lands in order
// (CodeRabbit on #792).
void TestReadWriteTransfersStepOnce() {
    gc_bba bba;
    gc_bba_reset(&bba, kDefaultMac);

    std::uint8_t hdr[4];
    mx_cmd_header(hdr, GC_BBA_REG_PAR0, false);
    EXPECT_EQ(gc_bba_select(&bba), 1);
    EXPECT_EQ(gc_bba_imm(&bba, hdr, 4, GC_BBA_EXI_READ_WRITE), 1);
    EXPECT_EQ(hdr[3], 0u);
    std::uint8_t mac[6] = {};
    EXPECT_EQ(gc_bba_imm(&bba, mac, 4, GC_BBA_EXI_READ_WRITE), 1);
    EXPECT_EQ(gc_bba_imm(&bba, mac + 4, 2, GC_BBA_EXI_READ_WRITE), 1);
    EXPECT_EQ(gc_bba_deselect(&bba), 1);
    EXPECT_TRUE(std::memcmp(mac, kDefaultMac, 6) == 0);

    const std::uint8_t new_mac[6] = {0x00, 0x09, 0xBF, 0xAA, 0xBB, 0xCC};
    std::uint8_t write_hdr[4];
    mx_cmd_header(write_hdr, GC_BBA_REG_PAR0, true);
    std::uint8_t data[6];
    std::memcpy(data, new_mac, 6);
    EXPECT_EQ(gc_bba_select(&bba), 1);
    EXPECT_EQ(gc_bba_imm(&bba, write_hdr, 4, GC_BBA_EXI_READ_WRITE), 1);
    EXPECT_EQ(gc_bba_imm(&bba, data, 4, GC_BBA_EXI_READ_WRITE), 1);
    EXPECT_EQ(gc_bba_imm(&bba, data + 4, 2, GC_BBA_EXI_READ_WRITE), 1);
    EXPECT_EQ(gc_bba_deselect(&bba), 1);
    for (std::uint16_t i = 0; i < 6; ++i) {
        EXPECT_EQ(static_cast<unsigned>(mx_read8(bba, static_cast<std::uint16_t>(GC_BBA_REG_PAR0 + i))),
                  static_cast<unsigned>(new_mac[i]));
    }
}

void TestExiRoutingPredicate() {
    // Channels 1 and 2 never route to the adapter.
    for (std::uint32_t chan = 1u; chan <= 2u; ++chan) {
        for (std::uint32_t fn = GC_BBA_FN_IMM; fn <= GC_BBA_FN_GET_ID; ++fn) {
            EXPECT_EQ(gc_bba_handles_exi(fn, chan, 2u, 1u, 1u), 0);
        }
    }

    // Channel 0 device-selection calls route only for device 2.
    const std::uint32_t dev_fns[] = {GC_BBA_FN_SELECT, GC_BBA_FN_LOCK, GC_BBA_FN_GET_ID};
    for (std::uint32_t fn : dev_fns) {
        EXPECT_EQ(gc_bba_handles_exi(fn, 0u, 0u, 1u, 1u), 0);
        EXPECT_EQ(gc_bba_handles_exi(fn, 0u, 1u, 1u, 1u), 0);
        EXPECT_EQ(gc_bba_handles_exi(fn, 0u, 2u, 0u, 0u), 1);
    }

    // Channel 0 transfers and deselect route only while selected.
    const std::uint32_t xfer_fns[] = {GC_BBA_FN_IMM, GC_BBA_FN_DMA, GC_BBA_FN_SYNC, GC_BBA_FN_DESELECT};
    for (std::uint32_t fn : xfer_fns) {
        EXPECT_EQ(gc_bba_handles_exi(fn, 0u, 0u, 0u, 1u), 0);
        EXPECT_EQ(gc_bba_handles_exi(fn, 0u, 0u, 1u, 0u), 1);
    }

    // Channel 0 unlock routes only while locked by the adapter.
    EXPECT_EQ(gc_bba_handles_exi(GC_BBA_FN_UNLOCK, 0u, 0u, 1u, 0u), 0);
    EXPECT_EQ(gc_bba_handles_exi(GC_BBA_FN_UNLOCK, 0u, 0u, 0u, 1u), 1);

    // Slot A probe/attach calls never route to device 2.
    const std::uint32_t slot_fns[] = {GC_BBA_FN_PROBE, GC_BBA_FN_PROBE_EX, GC_BBA_FN_ATTACH};
    for (std::uint32_t fn : slot_fns) {
        EXPECT_EQ(gc_bba_handles_exi(fn, 0u, 2u, 1u, 1u), 0);
    }
}

void TestDriverStartupTransmitAndInterruptClear() {
    const std::uint8_t runtime_mac[6] = {0x00, 0x09, 0xBF, 0x52, 0x57, 0x01};
    gc_bba bba;
    gc_bba_reset(&bba, runtime_mac);

    // 1. Probe device ID via EXIGetID(0, 2) and EXI register 0x00.
    EXPECT_EQ(gc_bba_get_id(), GC_BBA_EXI_ID);
    EXPECT_EQ(exi_read_id(bba), GC_BBA_EXI_ID);

    // 2. Full reset through NCRA and bridge setup.
    exi_write8(bba, GC_BBA_EXI_REG_IMR, 0x00u);
    mx_write8(bba, 0x60u, 0x00u);
    (void)exi_read8(bba, GC_BBA_EXI_REG_RESET);
    mx_write8(bba, GC_BBA_REG_NCRA, GC_BBA_NCRA_RESET);
    EXPECT_EQ(mx_read8(bba, GC_BBA_REG_NCRA) & GC_BBA_NCRA_RESET, 0u);
    mx_write8(bba, GC_BBA_REG_NCRA, 0x00u);
    EXPECT_EQ(exi_read8(bba, GC_BBA_EXI_REG_REV), 0x00u);
    exi_write16(bba, GC_BBA_EXI_REG_DEVID, 0xD107u);
    exi_write8(bba, GC_BBA_EXI_REG_ACSTART, 0x4Eu);

    // 3. Read MAC address back from NAFR_PAR0..5.
    std::uint8_t mac_read[6] = {};
    mx_read_buf(bba, GC_BBA_REG_PAR0, mac_read, 6u, false);
    EXPECT_EQ(std::memcmp(mac_read, runtime_mac, 6u), 0);

    // 4. Ring buffer setup, receiver on, and interrupt masks enabled.
    mx_write8(bba, GC_BBA_REG_NCRB, GC_BBA_NCRB_AB | GC_BBA_NCRB_CA | 0x40u);
    mx_write8(bba, 0x60u, 0x74u);
    mx_write8(bba, GC_BBA_REG_RXINTT, 0x00u);
    mx_write8(bba, GC_BBA_REG_RXINTT + 1u, 0x06u);
    mx_write8(bba, GC_BBA_REG_MISC2, GC_BBA_MISC2_AUTORCVR);
    mx_write12(bba, GC_BBA_REG_TLBP, 0x00u);
    mx_write12(bba, GC_BBA_REG_BP, 0x01u);
    mx_write12(bba, GC_BBA_REG_RHBP, 0x10u);
    mx_write12(bba, GC_BBA_REG_RWP, 0x01u);
    mx_write12(bba, GC_BBA_REG_RRP, 0x01u);
    mx_write8(bba, GC_BBA_REG_GCA, 0x08u);
    mx_write8(bba, GC_BBA_REG_NCRA, GC_BBA_NCRA_SR);
    mx_write8(bba, GC_BBA_REG_IR, 0xFFu);
    mx_write8(bba, GC_BBA_REG_IMR, static_cast<std::uint8_t>(0xFFu & ~GC_BBA_INT_FIFO_ERR));
    exi_write8(bba, GC_BBA_EXI_REG_IMR, 0xF8u);
    EXPECT_EQ(gc_bba_interrupt_pending(&bba), 0);

    // 5. Transmit a frame: stage 2 takes and drops it while raising INT_T.
    const std::uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const std::vector<std::uint8_t> frame = make_frame(bcast, 128u, 0x3Au);
    mx_write_buf(bba, GC_BBA_REG_WRTXFIFOD, frame.data(), static_cast<std::uint32_t>(frame.size()), true);
    mx_write8(bba, GC_BBA_REG_NCRA, GC_BBA_NCRA_SR | GC_BBA_NCRA_ST1);

    std::array<std::uint8_t, GC_BBA_MAX_FRAME> dropped = {};
    EXPECT_EQ(gc_bba_take_sent_frame(&bba, dropped.data(), static_cast<std::uint32_t>(dropped.size())), 128u);
    EXPECT_EQ(gc_bba_take_sent_frame(&bba, dropped.data(), static_cast<std::uint32_t>(dropped.size())), 0u);

    // Interrupt line stays asserted until the driver clears it.
    EXPECT_EQ(gc_bba_interrupt_pending(&bba), 1);
    EXPECT_EQ(exi_read8(bba, GC_BBA_EXI_REG_IR), GC_BBA_EXI_INT_CHIP);

    // Driver interrupt handler masks EXI, clears MX IR and EXI IR, then unmasks EXI.
    exi_write8(bba, GC_BBA_EXI_REG_IMR, 0x00u);
    EXPECT_EQ(gc_bba_interrupt_pending(&bba), 0);
    const std::uint8_t ir = mx_read8(bba, GC_BBA_REG_IR);
    EXPECT_TRUE((ir & GC_BBA_INT_T) != 0);
    mx_write8(bba, GC_BBA_REG_IR, ir);
    exi_write8(bba, GC_BBA_EXI_REG_IR, GC_BBA_EXI_INT_CHIP);
    exi_write8(bba, GC_BBA_EXI_REG_IMR, 0xF8u);

    EXPECT_EQ(exi_read8(bba, GC_BBA_EXI_REG_IR), 0x00u);
    EXPECT_EQ(mx_read8(bba, GC_BBA_REG_IR) & GC_BBA_INT_T, 0u);
    EXPECT_EQ(gc_bba_interrupt_pending(&bba), 0);
}

}  // namespace

static void TestDiscardSentFrame() {
    gc_bba bba{};
    const std::uint8_t mac[6] = {0x00, 0x09, 0xBF, 0x01, 0x02, 0x03};
    gc_bba_reset(&bba, mac);
    EXPECT_EQ(gc_bba_discard_sent_frame(&bba), 0u);
    bba.tx_frame_len = 60;
    bba.tx_ready = 1;
    EXPECT_EQ(gc_bba_discard_sent_frame(&bba), 60u);
    EXPECT_EQ(bba.tx_ready, 0u);
    EXPECT_EQ(gc_bba_discard_sent_frame(&bba), 0u);
}

// Channel 0 has one lock: a second taker, or the memory card holding it,
// gets a refusal and its callback is kept for the unlock (Double Dash's
// interrupt handler racing its own send in LAN setup).
static void TestChannelLockIsShared() {
    uint32_t locked = 0;
    uint32_t waiting = 0;
    EXPECT_EQ(gc_bba_try_lock(&locked, 0u, &waiting, 0x80401234u), 1);
    EXPECT_EQ(locked, 1u);
    EXPECT_EQ(waiting, 0u);
    EXPECT_EQ(gc_bba_try_lock(&locked, 0u, &waiting, 0x80405678u), 0);
    EXPECT_EQ(waiting, 0x80405678u);
    locked = 0;
    waiting = 0;
    EXPECT_EQ(gc_bba_try_lock(&locked, 1u, &waiting, 0x80409abcu), 0);
    EXPECT_EQ(locked, 0u);
    EXPECT_EQ(waiting, 0x80409abcu);
    waiting = 0;
    EXPECT_EQ(gc_bba_try_lock(&locked, 1u, &waiting, 0u), 0);
    EXPECT_EQ(waiting, 0u);
}

int main() {
    TestChannelLockIsShared();
    TestDeviceIdAndSelectGuards();
    TestResetAndMacAddress();
    TestReceiverEnableAndMacFilter();
    TestReceiveRingHeaderAndPointers();
    TestReceiveRingWrapAndDmaReadAcrossWrap();
    TestReceiveRingFullDropsAndCounts();
    TestTransmitFrameByteForByte();
    TestInterruptSetMaskedAndCleared();
    TestOversizedFramesRefused();
    TestReadWriteTransfersStepOnce();
    TestExiRoutingPredicate();
    TestDriverStartupTransmitAndInterruptClear();
    TestDiscardSentFrame();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "gcbba tests passed" << std::endl;
    return 0;
}
