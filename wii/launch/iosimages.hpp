// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <gctypes.h>

#include <cstdlib>
#include <memory>
#include <string>

#include "nandpermissions.hpp"
#include "nanduse.hpp"
#include "riftwii/sha1.hpp"
#include "riftwii/sysfont.hpp"

namespace riftwii::wii {

using NandBytes = std::unique_ptr<u8, decltype(&std::free)>;

// The installed IOS versions' files in the Wii's memory, opened for as long
// as this lives. It only reads. Not across an IOS reload.
class IosFiles {
public:
    explicit IosFiles(const char* who);
    IosFiles(const IosFiles&) = delete;
    IosFiles& operator=(const IosFiles&) = delete;

    // Whether the Wii's filesystem opened.
    bool is_open() const { return nand_use_.opened >= 0; }
    bool installed(int ios) const;
    // The content the IOS starts from (in MEM2), and its hash. False, with
    // the reason, when it can't be read.
    bool read_boot_content(int ios, NandBytes& out, u32& size, Sha1Digest& sha1, std::string& why) const;

private:
    NandUse nand_use_;
    NandPermissionSession permissions_;
    // The Wii's list of the contents several titles share: an IOS's kernel is
    // usually one of them.
    NandBytes shared_{nullptr, &std::free};
    u32 shared_size_ = 0;
};

// Enough of the hash to tell from two logs whether they hold the same kernel.
std::string short_ios_hash(const Sha1Digest& sha1);

// Reads every installed IOS from the Wii's memory and logs whether RiftWii
// knows its kernel (riftwii/iosimage.hpp, docs/OWN_IOS.md). Only
// reads. False when the Wii's memory can't be opened.
bool LogInstalledIosImages(std::string& error);

}  // namespace riftwii::wii
