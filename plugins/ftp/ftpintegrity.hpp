// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/sha256.hpp"

#include <string>

namespace riftwii::ftp {

// Compare independent views of the same stream. Finish copies so a
// checkpoint never resets the running hashes for the rest of the file.
struct UploadIntegrity {
    Sha256 received;
    Sha256 written;
    Sha256 reopened;

    bool before_write(const std::uint8_t* block, std::size_t bytes) {
        written.update(block, bytes);
        return Sha256(written).finish() == Sha256(received).finish();
    }

    bool readback_matches() const {
        return Sha256(reopened).finish() == Sha256(received).finish();
    }

    bool matches_sender(const std::string& expected) const {
        if (expected.empty()) return true;  // Ordinary FTP sends no checksum.
        const auto digest = Sha256(received).finish();
        if (expected.size() != 2 * digest.size()) return false;
        constexpr char hex[] = "0123456789abcdef";
        for (std::size_t i = 0; i < digest.size(); ++i) {
            if (expected[2 * i] != hex[digest[i] >> 4] || expected[2 * i + 1] != hex[digest[i] & 15])
                return false;
        }
        return true;
    }
};

}  // namespace riftwii::ftp
