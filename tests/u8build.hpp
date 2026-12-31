// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace {
using Bytes = std::vector<std::uint8_t>;

void put32(Bytes& b, std::size_t at, std::uint32_t v) {
    if (b.size() < at + 4) b.resize(at + 4);
    b[at] = static_cast<std::uint8_t>(v >> 24);
    b[at + 1] = static_cast<std::uint8_t>(v >> 16);
    b[at + 2] = static_cast<std::uint8_t>(v >> 8);
    b[at + 3] = static_cast<std::uint8_t>(v);
}
void put16(Bytes& b, std::size_t at, std::uint16_t v) {
    if (b.size() < at + 2) b.resize(at + 2);
    b[at] = static_cast<std::uint8_t>(v >> 8);
    b[at + 1] = static_cast<std::uint8_t>(v);
}
void puts_(Bytes& b, std::size_t at, const std::string& s) {
    if (b.size() < at + s.size()) b.resize(at + s.size());
    std::memcpy(b.data() + at, s.data(), s.size());
}

// A U8 archive of files under one directory each: {"dir/name", bytes}.
Bytes make_u8(const std::vector<std::pair<std::string, Bytes>>& files) {
    // Nodes: root, then for each file its directory (if new) and itself.
    struct Node {
        bool dir;
        std::string name;
        std::size_t file = 0;
        std::uint32_t next = 0;
    };
    std::vector<Node> nodes = {{true, "", 0, 0}};
    std::string last_dir;
    std::size_t dir_index = 0;
    for (std::size_t i = 0; i < files.size(); ++i) {
        const std::string& path = files[i].first;
        const std::size_t slash = path.find('/');
        const std::string dir = path.substr(0, slash);
        if (dir != last_dir) {
            if (dir_index) nodes[dir_index].next = static_cast<std::uint32_t>(nodes.size());
            dir_index = nodes.size();
            nodes.push_back({true, dir, 0, 0});
            last_dir = dir;
        }
        nodes.push_back({false, path.substr(slash + 1), i, 0});
    }
    if (dir_index) nodes[dir_index].next = static_cast<std::uint32_t>(nodes.size());
    nodes[0].next = static_cast<std::uint32_t>(nodes.size());
    std::string strings(1, '\0');
    std::vector<std::uint32_t> name_offsets;
    for (const Node& n : nodes) {
        name_offsets.push_back(n.name.empty() ? 0 : static_cast<std::uint32_t>(strings.size()));
        if (!n.name.empty()) strings += n.name + '\0';
    }
    const std::uint32_t header = static_cast<std::uint32_t>(nodes.size() * 12 + strings.size());
    std::uint32_t data = (0x20 + header + 0x3F) & ~0x3Fu;
    Bytes out(data, 0);
    put32(out, 0, 0x55AA382D);
    put32(out, 4, 0x20);
    put32(out, 8, header);
    put32(out, 12, data);
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const std::size_t at = 0x20 + i * 12;
        put32(out, at, (nodes[i].dir ? 0x01000000u : 0) | name_offsets[i]);
        if (nodes[i].dir) {
            put32(out, at + 4, 0);
            put32(out, at + 8, nodes[i].next);
        } else {
            const Bytes& f = files[nodes[i].file].second;
            put32(out, at + 4, static_cast<std::uint32_t>(out.size()));
            put32(out, at + 8, static_cast<std::uint32_t>(f.size()));
            out.insert(out.end(), f.begin(), f.end());
            while (out.size() % 32) out.push_back(0);
        }
    }
    std::memcpy(out.data() + 0x20 + nodes.size() * 12, strings.data(), strings.size());
    return out;
}
}  // namespace
