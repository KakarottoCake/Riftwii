// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "iosimages.hpp"

#include <gccore.h>
#include <malloc.h>

#include <cstdio>
#include <cstdlib>
#include <memory>

#include "log.hpp"
#include "nandpermissions.hpp"
#include "nanduse.hpp"
#include "riftwii/iosimage.hpp"
#include "riftwii/nandchannel.hpp"
#include "riftwii/sysfont.hpp"

namespace riftwii::wii {
namespace {

constexpr int kFirstIos = 3;
constexpr int kLastIos = 255;
constexpr u64 kIosTitles = 0x100000000ull;
constexpr u32 kMaxTmdBytes = 0x10000;
// An IOS's boot content is a few hundred KiB. The ones Nintendo emptied
// ("stubs") are smaller still.
constexpr u32 kMaxImageBytes = 4u * 1024 * 1024;
constexpr u32 kMaxSharedListBytes = 256u * 1024;
constexpr u16 kSharedContent = 0x8000;

using NandBytes = std::unique_ptr<u8, decltype(&std::free)>;

// 32-byte aligned, as the NAND's filesystem and ES ask for. Null when there
// is no room.
NandBytes nand_buffer(u32 size) {
    return NandBytes(static_cast<u8*>(memalign(32, (size + 31) & ~31u)), &std::free);
}

// A whole file of the Wii's memory. False, with the reason, when it can't be
// read.
bool read_whole_file(const std::string& name, u32 max_bytes, NandBytes& out, u32& size, std::string& why) {
    static char path[ISFS_MAXPATH] ATTRIBUTE_ALIGN(32);
    std::snprintf(path, sizeof path, "%s", name.c_str());
    const s32 file = ISFS_Open(path, ISFS_OPEN_READ);
    if (file < 0) {
        why = name + " could not be opened (" + std::to_string(file) + ")";
        return false;
    }
    static fstats stats ATTRIBUTE_ALIGN(32);
    size = ISFS_GetFileStats(file, &stats) < 0 ? 0 : stats.file_length;
    if (size == 0 || size > max_bytes) {
        ISFS_Close(file);
        why = name + " has no size that RiftWii can read";
        return false;
    }
    out = nand_buffer(size);
    const s32 got = out ? ISFS_Read(file, out.get(), size) : -1;
    ISFS_Close(file);
    if (got == static_cast<s32>(size)) return true;
    why = name + (out ? " gave " + std::to_string(got) + " of " + std::to_string(size) + " bytes"
                      : " does not fit in memory");
    return false;
}

// The Wii's list of the contents several titles share. An IOS's kernel is
// usually one of them.
struct SharedContents {
    NandBytes bytes{nullptr, &std::free};
    u32 size = 0;
};

// The content the IOS starts from, and its hash. False, with the reason,
// when it can't be read.
bool read_boot_content(int ios, u32 tmd_size, const SharedContents& shared, NandBytes& out, u32& size,
                       Sha1Digest& sha1, std::string& why) {
    const u64 title = kIosTitles | static_cast<u64>(ios);
    NandBytes tmd = nand_buffer(tmd_size);
    if (!tmd || ES_GetStoredTMD(title, reinterpret_cast<signed_blob*>(tmd.get()), tmd_size) < 0) {
        why = "its list of contents could not be read";
        return false;
    }
    TmdContents contents;
    if (!parse_tmd_contents(tmd.get(), tmd_size, contents, why)) return false;
    const TmdContent* const boot = tmd_content_by_index(contents, contents.boot_index);
    if (boot == nullptr) {
        why = "its list of contents names none to start";
        return false;
    }
    sha1 = boot->sha1;
    if ((boot->type & kSharedContent) == 0)
        return read_whole_file(nand_content_path(title, boot->id), kMaxImageBytes, out, size, why);
    const std::string name =
        shared.bytes ? shared_content_name(shared.bytes.get(), shared.size, boot->sha1.data()) : std::string();
    if (name.empty()) {
        why = "its kernel is not in the Wii's list of shared contents";
        return false;
    }
    return read_whole_file("/shared1/" + name + ".app", kMaxImageBytes, out, size, why);
}

// Enough of the hash to tell from two logs whether they hold the same kernel.
std::string short_hash(const Sha1Digest& sha1) {
    char text[9];
    std::snprintf(text, sizeof text, "%02x%02x%02x%02x", sha1[0], sha1[1], sha1[2], sha1[3]);
    return text;
}

}  // namespace

bool LogInstalledIosImages(std::string& error) {
    NandUse nand_use;
    if (nand_use.opened < 0) {
        error = "the Wii's filesystem could not be opened";
        return false;
    }
    NandPermissionSession permissions("IOS images");
    SharedContents shared;
    std::string no_list;
    if (!read_whole_file("/shared1/content.map", kMaxSharedListBytes, shared.bytes, shared.size, no_list)) {
        shared.bytes.reset();
        logf("IOS images: %s\n", no_list.c_str());
    }
    int installed = 0;
    int known = 0;
    for (int ios = kFirstIos; ios <= kLastIos; ++ios) {
        u32 tmd_size = 0;
        if (ES_GetStoredTMDSize(kIosTitles | static_cast<u64>(ios), &tmd_size) < 0 || tmd_size == 0 ||
            tmd_size > kMaxTmdBytes)
            continue;
        ++installed;
        NandBytes content(nullptr, &std::free);
        u32 size = 0;
        std::string why;
        IosImage image;
        Sha1Digest sha1{};
        if (!read_boot_content(ios, tmd_size, shared, content, size, sha1, why) ||
            !parse_ios_image(content.get(), size, image, why)) {
            logf("IOS images: IOS%d is left alone: %s\n", ios, why.c_str());
            continue;
        }
        why = ios_image_problem(image);
        if (why.empty()) ++known;
        logf("IOS images: IOS%d %s%s (%s, %s, %u pieces, %u bytes)\n", ios,
             why.empty() ? "is known" : "is left alone: ", why.c_str(), ios_kernel_name(image.kernel),
             short_hash(sha1).c_str(), static_cast<unsigned>(image.segments.size()), static_cast<unsigned>(size));
    }
    logf("IOS images: %d of %d installed IOS versions are ones RiftWii knows\n", known, installed);
    return true;
}

}  // namespace riftwii::wii
