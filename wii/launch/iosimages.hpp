// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <gctypes.h>

#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "nandpermissions.hpp"
#include "nanduse.hpp"
#include "riftwii/iosdisc.hpp"
#include "riftwii/iosimage.hpp"
#include "riftwii/nandchannel.hpp"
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
    // The pieces of all the IOS's other files, the modules it loads once it
    // runs (riftwii/iosimage.hpp). One file is in memory (MEM2) at a time.
    // A file that is not a program is logged and left out. False, with the
    // reason, when one can't be read. The one with the disc drive's program is
    // looked at closer (riftwii/iosdisc.hpp) and logged; `disc` keeps no pieces
    // when none of the files is.
    bool read_module_segments(int ios, std::vector<IosSegment>& out, IosDiscModule& disc, std::string& why) const;

private:
    bool read_contents_list(int ios, TmdContents& out, std::string& why) const;
    // `missing` is the reason when a shared content is not in the Wii's list.
    bool read_content(int ios, const TmdContent& content, const char* missing, NandBytes& out, u32& size,
                      std::string& why) const;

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
