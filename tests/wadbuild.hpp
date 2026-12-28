// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/wadfile.hpp"

#include <cstring>
#include <vector>

namespace {
void put16(std::uint8_t* p, std::uint16_t v) {
    p[0] = std::uint8_t(v >> 8);
    p[1] = std::uint8_t(v);
}
void put32(std::uint8_t* p, std::uint32_t v) {
    put16(p, std::uint16_t(v >> 16));
    put16(p + 2, std::uint16_t(v));
}
void put64(std::uint8_t* p, std::uint64_t v) {
    put32(p, std::uint32_t(v >> 32));
    put32(p + 4, std::uint32_t(v));
}
void pad_to_64(std::vector<std::uint8_t>& v) { v.resize((v.size() + 63) & ~std::size_t(63), 0); }

struct WadContent {
    std::uint32_t id;
    std::uint16_t index;
    const std::vector<std::uint8_t>& bytes;
    bool shared = false;
};

std::vector<std::uint8_t> make_wad_file(std::uint64_t title, const std::uint8_t* common_key,
                                        const std::uint8_t* title_key, std::uint16_t maker,
                                        std::vector<std::uint8_t> certs, const std::vector<WadContent>& contents) {
    using namespace riftwii;
    std::vector<std::uint8_t> ticket(kTicketBytes, 0);
    put32(ticket.data(), 0x10001);
    put64(ticket.data() + 0x1DC, title);
    std::uint8_t iv[16] = {};
    std::memcpy(iv, ticket.data() + 0x1DC, 8);
    Aes128(common_key).cbc_encrypt(iv, title_key, ticket.data() + 0x1BF, 16);

    std::vector<std::uint8_t> tmd(0x1E4 + contents.size() * 36, 0);
    put32(tmd.data(), 0x10001);
    put64(tmd.data() + 0x18C, title);
    put16(tmd.data() + 0x198, maker);
    put16(tmd.data() + 0x1DE, static_cast<std::uint16_t>(contents.size()));
    put16(tmd.data() + 0x1E0, 1);
    std::vector<std::uint8_t> data;
    for (std::size_t index = 0; index < contents.size(); ++index) {
        const auto& content = contents[index];
        auto* record = tmd.data() + 0x1E4 + index * 36;
        put32(record, content.id);
        put16(record + 4, content.index);
        put16(record + 6, content.shared ? 0x8001 : 1);
        put64(record + 8, content.bytes.size());
        const auto hash = sha1(content.bytes.data(), content.bytes.size());
        std::memcpy(record + 16, hash.data(), hash.size());

        auto padded = content.bytes;
        padded.resize((padded.size() + 15) & ~std::size_t(15), 0);
        std::uint8_t content_iv[16] = {};
        put16(content_iv, content.index);
        Aes128(title_key).cbc_encrypt(content_iv, padded.data(), padded.data(), padded.size());
        data.insert(data.end(), padded.begin(), padded.end());
        pad_to_64(data);
    }

    std::vector<std::uint8_t> file;
    std::vector<std::uint8_t> header(0x20, 0);
    put32(header.data(), 0x20);
    header[4] = 'I';
    header[5] = 's';
    put32(header.data() + 0x08, static_cast<std::uint32_t>(certs.size()));
    put32(header.data() + 0x10, static_cast<std::uint32_t>(ticket.size()));
    put32(header.data() + 0x14, static_cast<std::uint32_t>(tmd.size()));
    put32(header.data() + 0x18, static_cast<std::uint32_t>(data.size()));
    for (const auto* part : {&header, &certs, &ticket, &tmd, &data}) {
        file.insert(file.end(), part->begin(), part->end());
        pad_to_64(file);
    }
    return file;
}
}  // namespace
