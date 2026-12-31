// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The runtime's AES-128 decryption (runtime/rtaes.c), which decrypts an
// ISO or WBFS game streamed from a network share: FIPS-197's own example,
// then CBC against the menu's AES (riftwii/wiicrypt.hpp) on random data
// and keys, a whole Wii cluster's data at a time.
#include "rtaes.h"

#include <cstdint>
#include <cstring>
#include <iostream>
#include <random>
#include <string>
#include <vector>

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

int main() {
    fips197_example();
    cbc_matches_the_menu();
    if (failures != 0) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "rtaes: all passed\n";
    return 0;
}
