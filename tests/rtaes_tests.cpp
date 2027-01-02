// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The runtime's AES-128 decryption (runtime/rtaes.c), which decrypts an
// ISO or WBFS game streamed from a network share: FIPS-197's own example,
// then CBC against the menu's AES (riftwii/wiicrypt.hpp) on random data
// and keys, a whole Wii cluster's data at a time.
#include "rtaes.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "riftwii/smbsign.hpp"
#include "riftwii/wiicrypt.hpp"

namespace {

int failures = 0;

void expect(bool condition, const std::string& label) {
    if (!condition) {
        if (failures < 30) std::cerr << "FAILED: " << label << '\n';
        ++failures;
    }
}

void fips197_example() {
    // FIPS-197 Appendix C.1: AES-128.
    const std::uint8_t key[16] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                                  0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
    const std::uint8_t plain[16] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
                                    0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    const std::uint8_t cipher[16] = {0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30,
                                     0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a};
    const std::uint8_t zero_iv[16] = {};
    rtaes aes;
    rtaes_setup(&aes, key);
    std::uint8_t out[16] = {};
    rtaes_cbc_decrypt(&aes, zero_iv, cipher, out, sizeof(out));
    expect(std::memcmp(out, plain, sizeof(plain)) == 0, "FIPS-197 C.1 decrypts to its plaintext");
    // The S-box's known corners (FIPS-197 Figure 7).
    expect(aes.sbox[0x00] == 0x63 && aes.sbox[0x01] == 0x7c && aes.sbox[0x53] == 0xed && aes.sbox[0xff] == 0x16,
           "the S-box matches FIPS-197");
    expect(aes.isbox[0x63] == 0x00 && aes.isbox[0x16] == 0xff, "the inverse S-box undoes it");
}

void cbc_matches_the_menu() {
    std::mt19937 random(0x52574145u);
    for (int trial = 0; trial < 20; ++trial) {
        std::uint8_t key[16];
        std::uint8_t iv[16];
        for (std::uint8_t& b : key) b = static_cast<std::uint8_t>(random());
        for (std::uint8_t& b : iv) b = static_cast<std::uint8_t>(random());
        // A cluster's data, as the runtime decrypts it.
        std::vector<std::uint8_t> plain(riftwii::kClusterDataBytes);
        for (std::uint8_t& b : plain) b = static_cast<std::uint8_t>(random());
        std::vector<std::uint8_t> cipher(plain.size());
        const riftwii::Aes128 menu(key);
        menu.cbc_encrypt(iv, plain.data(), cipher.data(), cipher.size());
        rtaes aes;
        rtaes_setup(&aes, key);
        std::vector<std::uint8_t> out(plain.size(), 0xEE);
        rtaes_cbc_decrypt(&aes, iv, cipher.data(), out.data(), static_cast<std::uint32_t>(out.size()));
        expect(out == plain, "trial " + std::to_string(trial) + ": the cluster decrypts to the menu's plaintext");
    }
}

}  // namespace

// AES-CMAC for SMB signing (#715): RFC 4493's examples, then random keys
// and messages of every length up to 100 bytes, fed in uneven pieces,
// against the menu's CMAC (src/net/smbsign.cpp).
void cmac() {
    const std::uint8_t key[16] = {0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
                                  0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};
    const std::uint8_t message[64] = {
        0x6b, 0xc1, 0xbe, 0xe2, 0x2e, 0x40, 0x9f, 0x96, 0xe9, 0x3d, 0x7e, 0x11, 0x73, 0x93, 0x17, 0x2a,
        0xae, 0x2d, 0x8a, 0x57, 0x1e, 0x03, 0xac, 0x9c, 0x9e, 0xb7, 0x6f, 0xac, 0x45, 0xaf, 0x8e, 0x51,
        0x30, 0xc8, 0x1c, 0x46, 0xa3, 0x5c, 0xe4, 0x11, 0xe5, 0xfb, 0xc1, 0x19, 0x1a, 0x0a, 0x52, 0xef,
        0xf6, 0x9f, 0x24, 0x45, 0xdf, 0x4f, 0x9b, 0x17, 0xad, 0x2b, 0x41, 0x7b, 0xe6, 0x6c, 0x37, 0x10};
    const struct {
        std::uint32_t length;
        std::uint8_t mac[16];
    } examples[] = {
        {0, {0xbb, 0x1d, 0x69, 0x29, 0xe9, 0x59, 0x37, 0x28, 0x7f, 0xa3, 0x7d, 0x12, 0x9b, 0x75, 0x67, 0x46}},
        {16, {0x07, 0x0a, 0x16, 0xb4, 0x6b, 0x4d, 0x41, 0x44, 0xf7, 0x9b, 0xdd, 0x9d, 0xd0, 0x4a, 0x28, 0x7c}},
        {40, {0xdf, 0xa6, 0x67, 0x47, 0xde, 0x9a, 0xe6, 0x30, 0x30, 0xca, 0x32, 0x61, 0x14, 0x97, 0xc8, 0x27}},
        {64, {0x51, 0xf0, 0xbe, 0xbf, 0x7e, 0x3b, 0x9d, 0x92, 0xfc, 0x49, 0x74, 0x17, 0x79, 0x36, 0x3c, 0xfe}},
    };
    static rtaes_cmac m;
    rtaes_cmac_setup(&m, key);
    for (const auto& example : examples) {
        std::uint8_t mac[16];
        rtaes_cmac_start(&m);
        rtaes_cmac_update(&m, message, example.length);
        rtaes_cmac_finish(&m, mac);
        expect(std::memcmp(mac, example.mac, 16) == 0, "RFC 4493 CMAC of " + std::to_string(example.length) + " bytes");
    }
    std::mt19937 random(715);
    for (int round = 0; round < 20; ++round) {
        std::uint8_t k[16];
        for (auto& b : k) b = static_cast<std::uint8_t>(random());
        rtaes_cmac_setup(&m, k);
        for (std::uint32_t length = 0; length <= 100; ++length) {
            std::vector<std::uint8_t> data(length);
            for (auto& b : data) b = static_cast<std::uint8_t>(random());
            std::uint8_t expected[16];
            riftwii::netshare::aes_cmac(k, data.data(), data.size(), expected);
            std::uint32_t at = 0;
            rtaes_cmac_start(&m);
            while (at < length) {
                const std::uint32_t piece = std::min<std::uint32_t>(1u + random() % 23u, length - at);
                rtaes_cmac_update(&m, data.data() + at, piece);
                at += piece;
            }
            std::uint8_t mac[16];
            rtaes_cmac_finish(&m, mac);
            expect(std::memcmp(mac, expected, 16) == 0, "CMAC matches the menu's, " + std::to_string(length) + " bytes");
        }
    }
}

int main() {
    fips197_example();
    cbc_matches_the_menu();
    cmac();
    if (failures != 0) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "rtaes: all passed\n";
    return 0;
}
