// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The report link's QR code: every version and mask against python-qrcode's
// symbols (tests/qrcode_ref.inc), and the automatic choice.
#include "riftwii/qrcode.hpp"

#include <iostream>
#include <string>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

#include "qrcode_ref.inc"

using riftwii::QrCode;
using riftwii::make_qr;

static std::string rows_of(const QrCode& q) {
    std::string s;
    for (int y = 0; y < q.size; ++y)
        for (int x = 0; x < q.size; ++x) s += q.at(x, y) ? '1' : '0';
    return s;
}

int main() {
    for (const QrRef& ref : kQrRefs) {
        QrCode q;
        EXPECT_TRUE(make_qr(ref.text, q, ref.mask));
        EXPECT_EQ(q.version, ref.version);
        EXPECT_EQ(q.mask, ref.mask);
        if (rows_of(q) != ref.rows) {
            std::cerr << "FAILED: \"" << ref.text << "\" version " << ref.version << " mask " << ref.mask
                      << " differs from python-qrcode" << std::endl;
            g_failures++;
        }
    }
    // The automatic mask is one of the eight, and gives the same symbol
    // as forcing it.
    for (const char* text : {"hi", "https://paste.rs/AbC12"}) {
        QrCode automatic, forced;
        EXPECT_TRUE(make_qr(text, automatic));
        EXPECT_TRUE(automatic.mask >= 0 && automatic.mask < 8);
        EXPECT_TRUE(make_qr(text, forced, automatic.mask));
        EXPECT_TRUE(automatic.dark == forced.dark);
    }
    // Up to 78 bytes fit (version 4); more do not.
    QrCode big;
    EXPECT_TRUE(make_qr(std::string(78, 'a'), big));
    EXPECT_EQ(big.version, 4);
    EXPECT_TRUE(!make_qr(std::string(79, 'a'), big));

    if (g_failures == 0) {
        std::cout << "ALL QR TESTS PASSED" << std::endl;
        return 0;
    }
    std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
    return 1;
}
