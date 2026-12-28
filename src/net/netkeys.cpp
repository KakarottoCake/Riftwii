// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netkeys.hpp"

#include <bearssl.h>
#include <cstring>
#include "riftwii/netlobby.hpp"

namespace riftwii {

void NetPublic(const uint8_t* secret, uint8_t* public_key) {
    br_ec_c25519_m31.mulgen(public_key, secret, 32, BR_EC_curve25519);
}

int NetDerive(net_link* link, const uint8_t* secret, const void* hello, const void* welcome, int hosting) {
    *link = {};
    const auto* peer = static_cast<const lobby::Packet*>(hosting ? hello : welcome);
    uint8_t shared[32];
    std::memcpy(shared, peer->public_key, sizeof(shared));
    if (!br_ec_c25519_m31.mul(shared, sizeof(shared), secret, 32, BR_EC_curve25519)) return 0;
    unsigned nonzero = 0;
    for (uint8_t byte : shared) nonzero |= byte;
    if (!nonzero) return 0;

    // HKDF-SHA256 with a protocol-specific salt and the exact two wire
    // messages as info. One output block is enough for both nonce spaces.
    constexpr char salt[] = "RiftWii netplay v1";
    br_hmac_key_context key;
    br_hmac_context hash;
    br_hmac_key_init(&key, &br_sha256_vtable, salt, sizeof(salt) - 1);
    br_hmac_init(&hash, &key, 32);
    br_hmac_update(&hash, shared, sizeof(shared));
    br_hmac_out(&hash, shared);
    br_hmac_key_init(&key, &br_sha256_vtable, shared, sizeof(shared));
    br_hmac_init(&hash, &key, 32);
    br_hmac_update(&hash, hello, sizeof(lobby::Packet));
    br_hmac_update(&hash, welcome, sizeof(lobby::Packet));
    const uint8_t block = 1;
    br_hmac_update(&hash, &block, 1);
    br_hmac_out(&hash, link->key);
    link->direction = NET_LOBBY + !hosting;
    return 1;
}

}  // namespace riftwii
