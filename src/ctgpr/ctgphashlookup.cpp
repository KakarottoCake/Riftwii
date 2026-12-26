// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/ctgphashlookup.hpp"
#include "riftwii/ctgphash.hpp"

#include <cstring>

#include "riftwii/fst.hpp"

namespace riftwii {

bool ctgp_hash_list_digest(const std::uint8_t* list, std::size_t size, const std::string& package,
                           const std::string& path, std::array<std::uint8_t, 20>& digest, std::string& error,
                           bool* unlisted) {
    if (unlisted != nullptr) *unlisted = false;
    std::array<std::uint8_t, 20> body;
    if (!ctgp_hash_list_body_ok(list, size, package, body, error)) return false;
    // The body is a file system table whose file entries hold the position of
    // their 20-byte digest where a disc offset would be.
    Fst tree;
    if (!Fst::parse(list + kCtgpHashBody, size - kCtgpHashBody, false, tree, error)) {
        error = "the hash list's table is wrong: " + error;
        return false;
    }
    const std::uint32_t index = tree.find(path, false);
    if (index == Fst::npos) {
        error = "the hash list does not name " + path;
        if (unlisted != nullptr) *unlisted = true;
        return false;
    }
    const FstEntry& e = tree.entries()[index];
    if (e.is_directory || e.size != 20 || e.offset > size - kCtgpHashBody || size - kCtgpHashBody - e.offset < 20) {
        error = "the hash list's entry for " + path + " is wrong";
        return false;
    }
    std::memcpy(digest.data(), list + kCtgpHashBody + e.offset, 20);
    return true;
}

}  // namespace riftwii
