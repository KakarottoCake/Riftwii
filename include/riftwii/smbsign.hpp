// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "riftwii/wiicrypt.hpp"

// SMB 3.0 message signing, written from the public specifications:
// AES-CMAC from RFC 4493, the counter-mode key derivation from NIST
// SP 800-108 with HMAC-SHA256 (RFC 2104, FIPS 180-4), and how SMB uses
// them from [MS-SMB2] 3.1.4.1 (signing a message) and 3.1.4.2 (the
// signing key of the 3.0.0 dialect). Windows 11 Pro, Enterprise and
// Education require signing on every share connection since 24H2 (#715).
namespace riftwii::netshare {

using SmbKey = std::array<std::uint8_t, 16>;

// AES-CMAC (RFC 4493), fed in pieces of any size: the last block is held
// back until finish(), because only then is it known to be the last.
class AesCmac {
public:
    explicit AesCmac(const std::uint8_t key[16]);
    ~AesCmac();
    AesCmac(const AesCmac&) = delete;
    AesCmac& operator=(const AesCmac&) = delete;
    void update(const std::uint8_t* data, std::size_t length);
    void finish(std::uint8_t mac[16]);

private:
    Aes128 aes_;
    std::uint8_t k1_[16];
    std::uint8_t k2_[16];
    std::uint8_t state_[16] = {};
    std::uint8_t block_[16] = {};
    std::size_t used_ = 0;
};

void aes_cmac(const std::uint8_t key[16], const std::uint8_t* data, std::size_t length, std::uint8_t mac[16]);

// HMAC-SHA256 (RFC 2104 over FIPS 180-4's SHA-256).
std::array<std::uint8_t, 32> hmac_sha256(const std::uint8_t* key, std::size_t key_length,
                                         const std::uint8_t* data, std::size_t length);

// The SMB 3.0.0 signing key ([MS-SMB2] 3.1.4.2): SP 800-108 in counter
// mode with HMAC-SHA256, the session key as the key, the label
// "SMB2AESCMAC\0", the context "SmbSign\0" and 128 bits out.
SmbKey smb30_signing_key(const std::uint8_t session_key[16]);

// SMB2 header facts the signer needs ([MS-SMB2] 2.2.1).
constexpr std::size_t kSmb2HeaderBytes = 64;
constexpr std::size_t kSmb2FlagsAt = 16;
constexpr std::size_t kSmb2SignatureAt = 48;
constexpr std::uint32_t kSmb2FlagSigned = 0x00000008;

// Signs one SMB2 message (from its 0xFE 'S' 'M' 'B', without the 4-byte
// transport header; one message, not a compound): sets SMB2_FLAGS_SIGNED,
// zeroes the signature field and writes the AES-CMAC of the whole
// message there. False if the message is shorter than its header.
bool smb2_sign(std::uint8_t* message, std::size_t length, const SmbKey& signing_key);

// Whether a signed message's signature is the AES-CMAC of the message
// with its signature field taken as zeros. The message is not changed.
bool smb2_signature_valid(const std::uint8_t* message, std::size_t length, const SmbKey& signing_key);

}  // namespace riftwii::netshare

// The NTLMv2 session key pieces ([MS-NLMP] 3.3.2 and 3.4.5.2), in
// src/net/netshare_ntlm.c with the rest of the login. Exposed for the
// host tests, which check them against [MS-NLMP] 4.2.4's example.
extern "C" {
// NTOWFv2: HMAC-MD5, keyed with MD4 of the UTF-16LE password, over the
// UTF-16LE upper case user name and the domain (already UTF-16LE).
void rift_ntlm_ntowfv2(const char* user, const char* password, const std::uint8_t* domain,
                       int domain_length, std::uint8_t out[16]);
// SessionBaseKey: HMAC-MD5 keyed with NTOWFv2 over NTProofStr.
void rift_ntlm_session_base_key(const std::uint8_t ntowfv2[16], const std::uint8_t nt_proof[16],
                                std::uint8_t out[16]);
// RC4 in place, with which [MS-NLMP] 3.1.5.1.2 hides the exported session key.
void rift_ntlm_rc4(const std::uint8_t* key, int key_length, std::uint8_t* data, int length);
}
