// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef RIFTWII_PHONENET_H
#define RIFTWII_PHONENET_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { PHONE_RNDIS, PHONE_NCM, PHONE_ECM };

typedef struct {
    uint8_t protocol, control, data, interrupt_in, bulk_in, bulk_out, mac_string;
} phone_interface;

int phone_detect(const uint8_t *config, unsigned length, phone_interface *result);
// One bounded DHCP exchange. Return 1 on ACK, 0 on silence, -1 on link loss.
int phone_lease(void *memory, uint32_t transaction, uint8_t address[4]);
// Exchange one DNS question with the phone's advertised resolver, in place.
int phone_dns(void *memory, uint8_t *message, unsigned length, unsigned capacity);

// Endpoint zero carries a whole control transaction. Other endpoints use USB
// direction bits. Return byte count, zero when idle, negative on disconnect.
// Bound each call, retain no buffers and keep user alive until the last call.
typedef int (*phone_usb)(void *user, unsigned endpoint, unsigned kind, unsigned request,
                         unsigned value, unsigned index, uint8_t *data, unsigned length);

// One naturally aligned, caller-owned, non-reentrant instance per attachment.
unsigned phone_size(void);
int phone_start(void *memory, unsigned protocol, phone_usb transfer, void *user);
void phone_stop(void *memory);
int phone_control(void *memory, unsigned kind, unsigned request, unsigned value,
                  unsigned index, uint8_t *data, unsigned length);
int phone_status(void *memory, uint8_t *data, unsigned length);
int phone_send(void *memory, const uint8_t *data, unsigned length);
int phone_read(void *memory, uint8_t *data, unsigned capacity);
int phone_poll(void *memory, unsigned elapsed_ms);

#ifdef __cplusplus
}
#endif
#endif
