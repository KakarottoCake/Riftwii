// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/smbsign.hpp"

#include "riftwii/sha256.hpp"

#include <cstring>

namespace riftwii::netshare {
namespace {

// RFC 4493 2.3: doubling in GF(2^128), a shift left by one bit and, when
// the top bit fell off, the reduction constant Rb (0x87) in the last byte.
void double_block(const std::uint8_t in[16], std::uint8_t out[16]) {
    const bool carry = (in[0] & 0x80) != 0;
    for (int i = 0; i < 15; ++i) out[i] = static_cast<std::uint8_t>((in[i] << 1) | (in[i + 1] >> 7));
    out[15] = static_cast<std::uint8_t>(in[15] << 1);
    if (carry) out[15] ^= 0x87;
}

void wipe(void* data, std::size_t length) {
    volatile auto* bytes = static_cast<volatile std::uint8_t*>(data);
    for (std::size_t i = 0; i < length; ++i) bytes[i] = 0;
}

}  // namespace

AesCmac::AesCmac(const std::uint8_t key[16]) : aes_(key) {
    // RFC 4493 2.3: L = AES(K, 0^128), K1 = 2L, K2 = 2K1.
    std::uint8_t l[16] = {};
    aes_.encrypt_block(l, l);
    double_block(l, k1_);
    double_block(k1_, k2_);
    wipe(l, sizeof(l));
}

AesCmac::~AesCmac() {
    wipe(k1_, sizeof(k1_));
    wipe(k2_, sizeof(k2_));
    wipe(state_, sizeof(state_));
    wipe(block_, sizeof(block_));
}

void AesCmac::update(const std::uint8_t* data, std::size_t length) {
    while (length != 0) {
        // A full block is chained in only when more input follows it: the
        // message's last block (full or not) is mixed with K1 or K2 first.
        if (used_ == 16) {
            for (int i = 0; i < 16; ++i) state_[i] ^= block_[i];
            aes_.encrypt_block(state_, state_);
            used_ = 0;
        }
        const std::size_t room = 16 - used_;
        const std::size_t take = length < room ? length : room;
        std::memcpy(block_ + used_, data, take);
        used_ += take;
        data += take;
        length -= take;
    }
}

void AesCmac::finish(std::uint8_t mac[16]) {
    // RFC 4493 2.4 step 4: a complete last block takes K1; a short one (or
    // an empty message) is padded with 0x80 and zeros and takes K2.
    if (used_ == 16) {
        for (int i = 0; i < 16; ++i) state_[i] ^= block_[i] ^ k1_[i];
    } else {
        block_[used_] = 0x80;
        for (std::size_t i = used_ + 1; i < 16; ++i) block_[i] = 0;
        for (int i = 0; i < 16; ++i) state_[i] ^= block_[i] ^ k2_[i];
    }
    aes_.encrypt_block(state_, mac);
    std::memset(state_, 0, sizeof(state_));
    used_ = 0;
}

void aes_cmac(const std::uint8_t key[16], const std::uint8_t* data, std::size_t length, std::uint8_t mac[16]) {
    AesCmac cmac(key);
    cmac.update(data, length);
    cmac.finish(mac);
}

std::array<std::uint8_t, 32> hmac_sha256(const std::uint8_t* key, std::size_t key_length,
                                         const std::uint8_t* data, std::size_t length) {
    // RFC 2104: a key longer than the 64-byte block is hashed first.
    std::uint8_t block[64] = {};
    if (key_length > sizeof(block)) {
        const auto hashed = sha256(key, key_length);
        std::memcpy(block, hashed.data(), hashed.size());
    } else if (key_length != 0) {
        std::memcpy(block, key, key_length);
    }
    std::uint8_t pad[64];
    for (int i = 0; i < 64; ++i) pad[i] = block[i] ^ 0x36;
    Sha256 inner;
    inner.update(pad, sizeof(pad));
    inner.update(data, length);
    const auto inner_digest = inner.finish();
    for (int i = 0; i < 64; ++i) pad[i] = block[i] ^ 0x5c;
    Sha256 outer;
    outer.update(pad, sizeof(pad));
    outer.update(inner_digest.data(), inner_digest.size());
    wipe(block, sizeof(block));
    wipe(pad, sizeof(pad));
    return outer.finish();
}

SmbKey smb30_signing_key(const std::uint8_t session_key[16]) {
    // SP 800-108 5.1, counter mode, one round since 128 bits <= 256: the
    // counter i = 1 and L = 128 as 32-bit big-endian words, and a zero
    // byte between label and context. [MS-SMB2] 3.1.4.2 counts the
    // terminating zeros as part of the label and the context.
    static const std::uint8_t kInput[] = {
        0, 0, 0, 1,
        'S', 'M', 'B', '2', 'A', 'E', 'S', 'C', 'M', 'A', 'C', 0,
        0,
        'S', 'm', 'b', 'S', 'i', 'g', 'n', 0,
        0, 0, 0, 128,
    };
    auto derived = hmac_sha256(session_key, 16, kInput, sizeof(kInput));
    SmbKey key{};
    std::memcpy(key.data(), derived.data(), key.size());
    wipe(derived.data(), derived.size());
    return key;
}

bool smb2_sign(std::uint8_t* message, std::size_t length, const SmbKey& signing_key) {
    if (length < kSmb2HeaderBytes) return false;
    // [MS-SMB2] 3.2.4.1.1: the flag first, since the signature covers it,
    // then the CMAC over the message with a zeroed signature field.
    message[kSmb2FlagsAt] |= static_cast<std::uint8_t>(kSmb2FlagSigned);
    std::memset(message + kSmb2SignatureAt, 0, 16);
    std::uint8_t mac[16];
    aes_cmac(signing_key.data(), message, length, mac);
    std::memcpy(message + kSmb2SignatureAt, mac, sizeof(mac));
    return true;
}

bool smb2_signature_valid(const std::uint8_t* message, std::size_t length, const SmbKey& signing_key) {
    if (length < kSmb2HeaderBytes) return false;
    static const std::uint8_t kZeros[16] = {};
    AesCmac cmac(signing_key.data());
    cmac.update(message, kSmb2SignatureAt);
    cmac.update(kZeros, sizeof(kZeros));
    cmac.update(message + kSmb2HeaderBytes, length - kSmb2HeaderBytes);
    std::uint8_t mac[16];
    cmac.finish(mac);
    // Every byte compared, so the time taken says nothing of where a
    // forged signature first differs.
    std::uint8_t difference = 0;
    for (int i = 0; i < 16; ++i) difference |= mac[i] ^ message[kSmb2SignatureAt + i];
    return difference == 0;
}

}  // namespace riftwii::netshare
