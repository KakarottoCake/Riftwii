// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/smbsign.hpp"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

using namespace riftwii::netshare;

namespace {

int failures = 0;
#define EXPECT(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

std::vector<std::uint8_t> hex(const std::string& text) {
    std::vector<std::uint8_t> bytes;
    for (std::size_t i = 0; i + 1 < text.size(); i += 2) {
        bytes.push_back(static_cast<std::uint8_t>(std::stoul(text.substr(i, 2), nullptr, 16)));
    }
    return bytes;
}

bool same(const std::uint8_t* bytes, const std::string& expected) {
    const auto wanted = hex(expected);
    return std::memcmp(bytes, wanted.data(), wanted.size()) == 0;
}

// RFC 4493 section 4's examples, whole and fed in uneven pieces.
void cmac_vectors() {
    const auto key = hex("2b7e151628aed2a6abf7158809cf4f3c");
    const auto message = hex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"
                             "30c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710");
    const struct {
        std::size_t length;
        const char* mac;
    } examples[] = {
        {0, "bb1d6929e95937287fa37d129b756746"},
        {16, "070a16b46b4d4144f79bdd9dd04a287c"},
        {40, "dfa66747de9ae63030ca32611497c827"},
        {64, "51f0bebf7e3b9d92fc49741779363cfe"},
    };
    for (const auto& example : examples) {
        std::uint8_t mac[16];
        aes_cmac(key.data(), message.data(), example.length, mac);
        EXPECT(same(mac, example.mac));
        for (std::size_t piece : {1u, 3u, 15u, 17u}) {
            AesCmac cmac(key.data());
            for (std::size_t at = 0; at < example.length; at += piece) {
                cmac.update(message.data() + at, std::min(piece, example.length - at));
            }
            std::uint8_t pieces_mac[16];
            cmac.finish(pieces_mac);
            EXPECT(std::memcmp(mac, pieces_mac, 16) == 0);
        }
    }
}

// RFC 4231 test case 2, and one with a key longer than SHA-256's block.
void hmac_vectors() {
    const std::string data = "what do ya want for nothing?";
    const auto mac = hmac_sha256(reinterpret_cast<const std::uint8_t*>("Jefe"), 4,
                                 reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
    EXPECT(same(mac.data(), "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));
    // RFC 4231 test case 6: 131 bytes of 0xaa.
    const std::vector<std::uint8_t> long_key(131, 0xaa);
    const std::string text = "Test Using Larger Than Block-Size Key - Hash Key First";
    const auto long_mac = hmac_sha256(long_key.data(), long_key.size(),
                                      reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    EXPECT(same(long_mac.data(), "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"));
}

// The SMB 3.0 signing key and a signed READ request. The expected values
// come from an independent implementation, OpenSSL 4.1's command line:
//   openssl kdf -keylen 16 -kdfopt mac:HMAC -kdfopt digest:SHA256
//     -kdfopt hexkey:000102030405060708090a0b0c0d0e0f
//     -kdfopt hexsalt:534d4232414553434d414300 (label "SMB2AESCMAC\0")
//     -kdfopt hexinfo:536d625369676e00 (context "SmbSign\0") KBKDF
//   openssl mac -in message.bin -cipher AES-128-CBC -macopt hexkey:<key> CMAC
// over the message below with SMB2_FLAGS_SIGNED set and a zeroed signature.
void smb_signing() {
    std::uint8_t session_key[16];
    for (int i = 0; i < 16; ++i) session_key[i] = static_cast<std::uint8_t>(i);
    const SmbKey key = smb30_signing_key(session_key);
    EXPECT(same(key.data(), "6234814cbb8ea9227440ebfeb5eacbe1"));

    // An SMB2 READ request ([MS-SMB2] 2.2.19): 64 KiB at 0x8000, message 5,
    // tree 1, session 0x0000400000000011, file ID a0..af.
    const std::string unsigned_hex =
        "fe534d4240000100000000000800010000000000000000000500000000000000000000000100000011000000"
        "004000000000000000000000000000000000000031005000000001000080000000000000a0a1a2a3a4a5a6a7"
        "a8a9aaabacadaeaf0000000000000000000000000000000000";
    auto message = hex(unsigned_hex);
    EXPECT(message.size() == 113);
    // Junk where the signature goes: signing must zero it first.
    std::memset(message.data() + kSmb2SignatureAt, 0x5a, 16);
    EXPECT(smb2_sign(message.data(), message.size(), key));
    EXPECT(message[kSmb2FlagsAt] == 0x08);
    EXPECT(same(message.data() + kSmb2SignatureAt, "205c8256cba3471658eeed5da7bd06eb"));
    EXPECT(smb2_signature_valid(message.data(), message.size(), key));

    // A changed byte anywhere, or another key, fails the check.
    for (std::size_t at : {std::size_t{0}, std::size_t{20}, kSmb2SignatureAt, std::size_t{100}, message.size() - 1}) {
        auto changed = message;
        changed[at] ^= 1;
        EXPECT(!smb2_signature_valid(changed.data(), changed.size(), key));
    }
    SmbKey other = key;
    other[0] ^= 1;
    EXPECT(!smb2_signature_valid(message.data(), message.size(), other));
    EXPECT(!smb2_sign(message.data(), 63, key));
    EXPECT(!smb2_signature_valid(message.data(), 63, key));
}

// [MS-NLMP] 4.2.4, the NTLMv2 example: user "User", domain "Domain",
// password "Password"; NTProofStr and the random session key 55..55 are
// the example's.
void ntlm_session_key() {
    const std::uint8_t domain[] = {'D', 0, 'o', 0, 'm', 0, 'a', 0, 'i', 0, 'n', 0};
    std::uint8_t ntowfv2[16];
    rift_ntlm_ntowfv2("User", "Password", domain, sizeof(domain), ntowfv2);
    EXPECT(same(ntowfv2, "0c868a403bfd7a93a3001ef22ef02e3f"));
    const auto nt_proof = hex("68cd0ab851e51c96aabc927bebef6a1c");
    std::uint8_t base_key[16];
    rift_ntlm_session_base_key(ntowfv2, nt_proof.data(), base_key);
    EXPECT(same(base_key, "8de40ccadbc14a82f15cb0ad0de95ca3"));
    // With NTLMv2 the key-exchange key is the session base key (3.4.5.1).
    std::uint8_t exported[16];
    std::memset(exported, 0x55, sizeof(exported));
    rift_ntlm_rc4(base_key, 16, exported, 16);
    EXPECT(same(exported, "c5dad2544fc9799094ce1ce90bc9d03e"));
    rift_ntlm_rc4(base_key, 16, exported, 16);
    EXPECT(exported[0] == 0x55 && exported[15] == 0x55);
}

}  // namespace

int main() {
    cmac_vectors();
    hmac_vectors();
    smb_signing();
    ntlm_session_key();
    if (failures) std::cerr << failures << " smbsign checks failed\n";
    return failures ? 1 : 0;
}
