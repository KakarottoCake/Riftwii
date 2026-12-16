/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "gc_bbadhcp.h"

#define GC_DHCP_ETH_BYTES 14u
#define GC_DHCP_IP_MIN_BYTES 20u
#define GC_DHCP_UDP_BYTES 8u
#define GC_DHCP_BOOTP_HEADER 240u
#define GC_DHCP_REPLY_BOOTP 300u
#define GC_DHCP_REPLY_UDP (GC_DHCP_UDP_BYTES + GC_DHCP_REPLY_BOOTP)
#define GC_DHCP_REPLY_IP (GC_DHCP_IP_MIN_BYTES + GC_DHCP_REPLY_UDP)

static uint16_t dhcp_be16(const uint8_t* p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void dhcp_put16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFu);
}

void gc_bbadhcp_ip_from_mac(const uint8_t mac[6], uint8_t ip_out[4]) {
    uint8_t x = (uint8_t)(mac[3] ^ mac[4]);
    uint8_t y = (uint8_t)(mac[2] ^ mac[5]);
    if (x == 0u || x == 255u) x ^= 0x5Au;
    if (y == 0u || y == 255u) y ^= 0xA5u;
    ip_out[0] = 169u;
    ip_out[1] = 254u;
    ip_out[2] = x;
    ip_out[3] = y;
}

int gc_bbadhcp_handle(const uint8_t* frame, uint32_t frame_len, const uint8_t own_mac[6], uint8_t* out_reply,
                      uint32_t out_max, uint32_t* out_len) {
    uint32_t ihl;
    uint32_t ip_total;
    uint32_t udp_off;
    uint32_t udp_len;
    const uint8_t* dhcp;
    uint32_t dhcp_len;
    uint32_t pos;
    uint8_t msg_type = 0u;
    uint8_t reply_type;
    uint8_t assigned_ip[4];
    uint8_t* ip;
    uint8_t* udp;
    uint8_t* b;
    uint32_t i;
    uint32_t sum = 0u;
    uint32_t opt;

    if (frame == 0 || own_mac == 0 || out_reply == 0 || out_len == 0) return 0;
    *out_len = 0u;
    if (out_max < GC_BBA_DHCP_REPLY_BYTES) return 0;
    if (frame_len < GC_DHCP_ETH_BYTES + GC_DHCP_IP_MIN_BYTES + GC_DHCP_UDP_BYTES + GC_DHCP_BOOTP_HEADER) return 0;

    /* Ethernet II + IPv4 + non-fragmented UDP on BOOTP client -> server ports. */
    if (frame[12] != 0x08u || frame[13] != 0x00u) return 0;
    if ((frame[14] >> 4) != 4u) return 0;
    ihl = (uint32_t)(frame[14] & 0x0Fu) * 4u;
    if (ihl < GC_DHCP_IP_MIN_BYTES) return 0;
    ip_total = dhcp_be16(frame + 16);
    if (ip_total < ihl + GC_DHCP_UDP_BYTES + GC_DHCP_BOOTP_HEADER) return 0;
    if (GC_DHCP_ETH_BYTES + ip_total > frame_len) return 0;
    if ((frame[20] & 0x20u) != 0u || (dhcp_be16(frame + 20) & 0x1FFFu) != 0u) return 0;
    if (frame[23] != 17u) return 0;

    udp_off = GC_DHCP_ETH_BYTES + ihl;
    if (dhcp_be16(frame + udp_off) != 68u || dhcp_be16(frame + udp_off + 2u) != 67u) return 0;
    udp_len = dhcp_be16(frame + udp_off + 4u);
    if (udp_len < GC_DHCP_UDP_BYTES + GC_DHCP_BOOTP_HEADER || udp_len > ip_total - ihl) return 0;

    dhcp = frame + udp_off + GC_DHCP_UDP_BYTES;
    dhcp_len = udp_len - GC_DHCP_UDP_BYTES;
    if (dhcp[0] != 1u || dhcp[1] != 1u || dhcp[2] != 6u) return 0;
    if (dhcp[236] != 0x63u || dhcp[237] != 0x82u || dhcp[238] != 0x53u || dhcp[239] != 0x63u) return 0;

    pos = GC_DHCP_BOOTP_HEADER;
    while (pos < dhcp_len) {
        const uint8_t code = dhcp[pos++];
        uint8_t len;
        if (code == 0u) continue;
        if (code == 255u) break;
        /* A cut-off option makes the whole request suspect: answer nothing
         * rather than act on an earlier message type (CodeRabbit on #797). */
        if (pos >= dhcp_len) return 0;
        len = dhcp[pos++];
        if ((uint32_t)len > dhcp_len - pos) return 0;
        if (code == 53u && len >= 1u) {
            msg_type = dhcp[pos];
        }
        pos += (uint32_t)len;
    }

    if (msg_type == 1u) {
        reply_type = 2u; /* DHCPOFFER */
    } else if (msg_type == 3u) {
        reply_type = 5u; /* DHCPACK */
    } else {
        return 0;
    }

    for (i = 0u; i < GC_BBA_DHCP_REPLY_BYTES; ++i) out_reply[i] = 0u;
    for (i = 0u; i < 6u; ++i) out_reply[i] = own_mac[i];
    out_reply[6] = 0x02u;
    out_reply[11] = 0x01u;
    out_reply[12] = 0x08u;
    out_reply[13] = 0x00u;

    ip = out_reply + GC_DHCP_ETH_BYTES;
    ip[0] = 0x45u;
    dhcp_put16(ip + 2, (uint16_t)GC_DHCP_REPLY_IP);
    dhcp_put16(ip + 4, 1u);
    ip[8] = 64u;
    ip[9] = 17u;
    ip[12] = 169u;
    ip[13] = 254u;
    ip[14] = 0u;
    ip[15] = 1u;
    ip[16] = 255u;
    ip[17] = 255u;
    ip[18] = 255u;
    ip[19] = 255u;
    for (i = 0u; i < GC_DHCP_IP_MIN_BYTES; i += 2u) {
        sum += (uint32_t)dhcp_be16(ip + i);
    }
    while ((sum >> 16) != 0u) {
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    dhcp_put16(ip + 10, (uint16_t)(~sum & 0xFFFFu));

    udp = ip + GC_DHCP_IP_MIN_BYTES;
    dhcp_put16(udp + 0, 67u);
    dhcp_put16(udp + 2, 68u);
    dhcp_put16(udp + 4, (uint16_t)GC_DHCP_REPLY_UDP);

    gc_bbadhcp_ip_from_mac(own_mac, assigned_ip);
    b = udp + GC_DHCP_UDP_BYTES;
    b[0] = 2u;
    b[1] = 1u;
    b[2] = 6u;
    for (i = 0u; i < 4u; ++i) b[4u + i] = dhcp[4u + i];
    b[10] = dhcp[10];
    b[11] = dhcp[11];
    for (i = 0u; i < 4u; ++i) b[16u + i] = assigned_ip[i];
    b[20] = 169u;
    b[21] = 254u;
    b[22] = 0u;
    b[23] = 1u;
    for (i = 0u; i < 6u; ++i) b[28u + i] = dhcp[28u + i];
    b[236] = 0x63u;
    b[237] = 0x82u;
    b[238] = 0x53u;
    b[239] = 0x63u;

    opt = GC_DHCP_BOOTP_HEADER;
    /* Option 53: DHCP Message Type */
    b[opt++] = 53u;
    b[opt++] = 1u;
    b[opt++] = reply_type;
    /* Option 54: Server Identifier (169.254.0.1) */
    b[opt++] = 54u;
    b[opt++] = 4u;
    b[opt++] = 169u;
    b[opt++] = 254u;
    b[opt++] = 0u;
    b[opt++] = 1u;
    /* Option 1: Subnet Mask (255.255.0.0) */
    b[opt++] = 1u;
    b[opt++] = 4u;
    b[opt++] = 255u;
    b[opt++] = 255u;
    b[opt++] = 0u;
    b[opt++] = 0u;
    /* Option 51: Lease Time (86400 s) */
    b[opt++] = 51u;
    b[opt++] = 4u;
    b[opt++] = 0x00u;
    b[opt++] = 0x01u;
    b[opt++] = 0x51u;
    b[opt++] = 0x80u;
    /* Option 255: End (no router option sent) */
    b[opt++] = 255u;

    *out_len = GC_BBA_DHCP_REPLY_BYTES;
    return 1;
}
