/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Local DHCP responder for the GameCube Broadband Adapter (docs/GCNET.md,
 * stage 4): answers DHCP DISCOVER and REQUEST locally in the runtime with a
 * deterministic 169.254.x.y/16 address derived from the BBA MAC, avoiding the
 * ~40-second DHCP timeout at the start of LAN play. */
#ifndef RIFTWII_GC_BBADHCP_H
#define RIFTWII_GC_BBADHCP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Minimum Ethernet frame size for one local DHCPOFFER / DHCPACK response. */
#define GC_BBA_DHCP_REPLY_BYTES 342u

/* Derives a 169.254.x.y link-local address (x, y in 1..254) from `mac`. */
void gc_bbadhcp_ip_from_mac(const uint8_t mac[6], uint8_t ip_out[4]);

/* Checks whether `frame` is an outgoing DHCP DISCOVER (1) or REQUEST (3) on
 * UDP 68 -> 67. If so, writes a DHCPOFFER (2) or DHCPACK (5) Ethernet frame
 * into `out_reply`, sets `*out_len` and returns 1. Returns 0 otherwise. */
int gc_bbadhcp_handle(const uint8_t* frame, uint32_t frame_len, const uint8_t own_mac[6], uint8_t* out_reply,
                      uint32_t out_max, uint32_t* out_len);

#ifdef __cplusplus
}
#endif

#endif /* RIFTWII_GC_BBADHCP_H */
