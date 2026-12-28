// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

// One file's expected digest from a CTGP-R hash list
// (jelly.bin's /PACKAGES/HASH/<PACKAGE>.HSH, laid out as riftwii/ctgphash.hpp
// describes). The digest is the SHA-1 of the file as the pack stores it.
//
// The updater uses this to check every file it rebuilds before writing it
// into the pack: a file whose stored bytes do not match the list is never
// written. The updater checks the signature before this lookup reads the
// header, package name and body digest.
namespace riftwii {

// `unlisted` (may be null) is set when the list itself checks out but has no
// entry for `path`: CTGP-R's lists name only the files it checks (the
// courses), not the small plain files beside them.
bool ctgp_hash_list_digest(const std::uint8_t* list, std::size_t size, const std::string& package,
                           const std::string& path, std::array<std::uint8_t, 20>& digest, std::string& error,
                           bool* unlisted = nullptr);

}  // namespace riftwii
