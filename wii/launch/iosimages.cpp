// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "iosimages.hpp"

#include <gccore.h>
#include <malloc.h>

#include <cstdio>
#include <cstdlib>

#include "log.hpp"
#include "memlimits.hpp"
#include "riftwii/iospiece.hpp"

namespace riftwii::wii {
namespace {

constexpr int kFirstIos = 3;
constexpr int kLastIos = 255;
constexpr int kPieceIos = 58;  // the one that games from a card or drive are played on
constexpr u64 kIosTitles = 0x100000000ull;
constexpr u32 kMaxTmdBytes = 0x10000;
// An IOS's boot content is a few hundred KiB. The ones Nintendo emptied
// ("stubs") are smaller still.
constexpr u32 kMaxImageBytes = 4u * 1024 * 1024;
constexpr u32 kMaxSharedListBytes = 256u * 1024;
constexpr u16 kSharedContent = 0x8000;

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
    // MEM2: a kernel is 170 KB, and MEM1 is what a launch runs out of.
    std::size_t room = (size + 31) & ~31u;
    out.reset(static_cast<u8*>(mem::TryMem2Alloc(room)));
    const s32 got = out ? ISFS_Read(file, out.get(), size) : -1;
    ISFS_Close(file);
    if (got == static_cast<s32>(size)) return true;
    why = name + (out ? " gave " + std::to_string(got) + " of " + std::to_string(size) + " bytes"
                      : " does not fit in memory");
    return false;
}

void LogDiscPlace(int ios, const char* what, const IosDiscPlace& place) {
    logf("IOS memory: IOS%d disc program, %s at 0x%08x: %s (%u calls and %u pointers to it)\n", ios, what,
         static_cast<unsigned>(place.address), place.problem.empty() ? "is there" : place.problem.c_str(),
         static_cast<unsigned>(place.calls), static_cast<unsigned>(place.pointers));
}

// Addresses, sizes and numbers only.
void LogDiscModule(int ios, const IosDiscModule& disc) {
    for (std::size_t i = 0; i < disc.segments.size(); ++i) {
        const IosSegment& segment = disc.segments[i];
        logf("IOS memory: IOS%d disc program map %u: type %u, virtual 0x%08x, physical 0x%08x, file 0x%08x, "
             "memory 0x%08x, flags 0x%08x\n",
             ios, static_cast<unsigned>(i), static_cast<unsigned>(segment.type),
             static_cast<unsigned>(segment.virtual_address), static_cast<unsigned>(segment.physical_address),
             static_cast<unsigned>(segment.file_size), static_cast<unsigned>(segment.memory_size),
             static_cast<unsigned>(segment.flags));
    }
    logf("IOS memory: IOS%d disc program: build word 0x%08x, entry 0x%08x, %u process(es), the first number %u, "
         "priority 0x%x, stack %u bytes\n",
         ios, static_cast<unsigned>(disc.mark), static_cast<unsigned>(disc.entry),
         static_cast<unsigned>(disc.processes), static_cast<unsigned>(disc.process),
         static_cast<unsigned>(disc.priority), static_cast<unsigned>(disc.stack_bytes));
    LogDiscPlace(ios, "what answers requests", disc.ioctl);
    LogDiscPlace(ios, "what commands the drive", disc.command);
    if (disc.build != nullptr) {
        LogDiscPlace(ios, "what reads a disc's hash", disc.read_hash);
        logf("IOS memory: IOS%d disc program: its word is that of %s, which keeps what it knows of a disc at 0x%08x\n",
             ios, disc.build->name, static_cast<unsigned>(disc.build->read_control_at));
    }
    const std::string problem = ios_disc_problem(disc);
    logf("IOS memory: IOS%d disc program %s%s\n", ios, problem.empty() ? "is one RiftWii knows" : "is left alone: ",
         problem.c_str());
}

// What `iosmemory 58 piece count` checks in the files before it changes anything,
// without starting anything.
void LogPieceChecks(const IosFiles& files, int ios, const u8* kernel, u32 size, const IosImage& image) {
    std::vector<IosSegment> modules;  // of its other files
    IosDiscModule disc;
    std::string why;
    if (files.read_module_segments(ios, modules, disc, why)) {
        why = ios_piece_problem(kernel, size, image, modules);
        if (why.empty()) why = ios_disc_problem(disc);
    }
    logf("IOS images: IOS%d %s%s\n", ios, why.empty() ? "can take RiftWii's piece" : "can't take RiftWii's piece: ",
         why.c_str());
}

}  // namespace

IosFiles::IosFiles(const char* who) : permissions_(who, false) {
    if (!is_open()) return;
    permissions_.Open();  // only now: it changes the running IOS
    std::string no_list;
    if (!read_whole_file("/shared1/content.map", kMaxSharedListBytes, shared_, shared_size_, no_list)) {
        shared_.reset();
        logf("%s: %s\n", who, no_list.c_str());
    }
}

bool IosFiles::installed(int ios) const {
    u32 tmd_size = 0;
    return ES_GetStoredTMDSize(kIosTitles | static_cast<u64>(ios), &tmd_size) >= 0 && tmd_size != 0 &&
           tmd_size <= kMaxTmdBytes;
}

bool IosFiles::read_contents_list(int ios, TmdContents& out, std::string& why) const {
    const u64 title = kIosTitles | static_cast<u64>(ios);
    u32 tmd_size = 0;
    if (!installed(ios) || ES_GetStoredTMDSize(title, &tmd_size) < 0) {
        why = "it is not installed";
        return false;
    }
    // 32-byte aligned, as ES asks for.
    NandBytes tmd(static_cast<u8*>(memalign(32, (tmd_size + 31) & ~31u)), &std::free);
    if (!tmd || ES_GetStoredTMD(title, reinterpret_cast<signed_blob*>(tmd.get()), tmd_size) < 0) {
        why = "its list of contents could not be read";
        return false;
    }
    return parse_tmd_contents(tmd.get(), tmd_size, out, why);
}

bool IosFiles::read_content(int ios, const TmdContent& content, const char* missing, NandBytes& out, u32& size,
                            std::string& why) const {
    const u64 title = kIosTitles | static_cast<u64>(ios);
    if ((content.type & kSharedContent) == 0)
        return read_whole_file(nand_content_path(title, content.id), kMaxImageBytes, out, size, why);
    const std::string name =
        shared_ ? shared_content_name(shared_.get(), shared_size_, content.sha1.data()) : std::string();
    if (name.empty()) {
        why = missing;
        return false;
    }
    return read_whole_file("/shared1/" + name + ".app", kMaxImageBytes, out, size, why);
}

bool IosFiles::read_boot_content(int ios, NandBytes& out, u32& size, Sha1Digest& sha1, std::string& why) const {
    TmdContents contents;
    if (!read_contents_list(ios, contents, why)) return false;
    const TmdContent* const boot = tmd_content_by_index(contents, contents.boot_index);
    if (boot == nullptr) {
        why = "its list of contents names none to start";
        return false;
    }
    sha1 = boot->sha1;
    return read_content(ios, *boot, "its kernel is not in the Wii's list of shared contents", out, size, why);
}

bool IosFiles::read_module_segments(int ios, std::vector<IosSegment>& out, IosDiscModule& disc,
                                    std::string& why) const {
    disc = IosDiscModule{};
    TmdContents contents;
    if (!read_contents_list(ios, contents, why)) return false;
    for (const TmdContent& content : contents.contents) {
        if (content.index == contents.boot_index) continue;
        const std::string name = "content " + std::to_string(content.index);
        NandBytes bytes(nullptr, &std::free);
        u32 size = 0;
        if (!read_content(ios, content, "it is not in the Wii's list of shared contents", bytes, size, why)) {
            why = name + ": " + why;
            return false;
        }
        // What is not a program has no pieces, and can't say where it goes.
        if (!is_ios_module(bytes.get(), size)) {
            logf("IOS memory: IOS%d %s (%u bytes) is not a program, so it is not checked\n", ios, name.c_str(),
                 static_cast<unsigned>(size));
            continue;
        }
        if (!parse_ios_module(bytes.get(), size, out, why)) {
            why = name + ": " + why;
            return false;
        }
        if (!is_ios_disc_module(bytes.get(), size)) continue;
        if (!read_ios_disc_module(bytes.get(), size, disc, why)) {
            why = name + ": " + why;
            return false;
        }
        logf("IOS memory: IOS%d %s (%s, %u bytes) is the disc drive's program\n", ios, name.c_str(),
             short_ios_hash(content.sha1).c_str(), static_cast<unsigned>(size));
        LogDiscModule(ios, disc);
    }
    if (disc.segments.empty()) logf("IOS memory: IOS%d has no disc drive program that RiftWii can find\n", ios);
    return true;
}

std::string short_ios_hash(const Sha1Digest& sha1) {
    char text[9];
    std::snprintf(text, sizeof text, "%02x%02x%02x%02x", sha1[0], sha1[1], sha1[2], sha1[3]);
    return text;
}

bool LogInstalledIosImages(std::string& error) {
    const IosFiles files("IOS images");
    if (!files.is_open()) {
        error = "the Wii's filesystem could not be opened";
        return false;
    }
    int installed = 0;
    int known = 0;
    for (int ios = kFirstIos; ios <= kLastIos; ++ios) {
        if (!files.installed(ios)) continue;
        ++installed;
        NandBytes content(nullptr, &std::free);
        u32 size = 0;
        std::string why;
        IosImage image;
        Sha1Digest sha1{};
        if (!files.read_boot_content(ios, content, size, sha1, why) ||
            !parse_ios_image(content.get(), size, image, why)) {
            logf("IOS images: IOS%d is left alone: %s\n", ios, why.c_str());
            continue;
        }
        why = ios_image_problem(image);
        if (why.empty()) ++known;
        logf("IOS images: IOS%d %s%s (%s, %s, %u pieces, %u bytes)\n", ios,
             why.empty() ? "is known" : "is left alone: ", why.c_str(), ios_kernel_name(image.kernel),
             short_ios_hash(sha1).c_str(), static_cast<unsigned>(image.segments.size()), static_cast<unsigned>(size));
        if (ios == kPieceIos) LogPieceChecks(files, ios, content.get(), size, image);
    }
    logf("IOS images: %d of %d installed IOS versions are ones RiftWii knows\n", known, installed);
    return true;
}

}  // namespace riftwii::wii
