// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/byteorder.hpp"
#include "rtfs.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>

#include "fat32_image.hpp"
#include "lowbuffer.hpp"
#include "rtfat_test_buffers.hpp"
#include "fs_trace.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(c) do { if (!(c)) { std::cerr << "FAILED: " #c " at " << __LINE__ << std::endl; ++g_failures; } } while (0)
#define EXPECT_EQ(a, b) do { const auto a_ = (a); const auto b_ = (b); if (a_ != b_) { std::cerr << "FAILED: " #a " == " #b " at " << __LINE__ << " (" << a_ << " != " << b_ << ')' << std::endl; ++g_failures; } } while (0)

static_assert(sizeof(rtfs_iovec) == 8, "IOS vector layout");
static_assert(offsetof(rtfs_ipc, args) == 12, "IOS args start at 0x0c");
static_assert(offsetof(rtfs_ipc, callback) == 32, "IOS callback follows five args");
static_assert(offsetof(rtfs_ipc, user_data) == 36, "IOS user data layout");
static_assert(sizeof(rtfs_ipc) == 44, "active IOS request layout");
static_assert(offsetof(rtfs_attr_block, filepath) == 6, "ISFS attr filepath layout");
static_assert(offsetof(rtfs_attr_block, ownerperm) == 70, "ISFS attr permissions layout");
static_assert(sizeof(rtfs_attr_block) == 76, "ISFS attr payload layout");

namespace {
std::uint32_t Addr(const void* p) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p)); }

// Compare the shared fields, not the reference engine's extra copy of each file name.
void TraceContext(const rtfs_context& fs) {
    fs_trace::Bytes(&fs.volume, offsetof(rtfat_volume, root_cluster) + sizeof(fs.volume.root_cluster));
    fs_trace::Bytes(&fs.fs_fd, offsetof(rtfs_context, files) - offsetof(rtfs_context, fs_fd));
    for (const auto& file : fs.files) {
        fs_trace::Value(file.in_use);
        fs_trace::Value(file.generation);
        fs_trace::Value(file.mode);
        fs_trace::Value(file.append);
        fs_trace::Value(file.fat);
    }
    fs_trace::Value(fs.dirs);
}

struct Low {
    std::uint8_t* base = nullptr;
    rtfs_request* request = nullptr;
    rtfs_iovec* vec = nullptr;
    rtfs_attr_block* attr = nullptr;
    std::uint8_t* bounce = nullptr;
    std::uint8_t* data = nullptr;
    static constexpr std::size_t kBounce = 2048;
    static constexpr std::size_t kData = 8192;
    Low() {
        base = LowBuffer(sizeof(rtfs_request) + 1024 + sizeof(rtfs_iovec) * 4 + sizeof(rtfs_attr_block) + kBounce + kData + 128);
        if (!base) return;
        std::uintptr_t p = (reinterpret_cast<std::uintptr_t>(base) + 31) & ~std::uintptr_t(31);
        request = reinterpret_cast<rtfs_request*>(p);
        p = (p + sizeof(rtfs_request) + 31) & ~std::uintptr_t(31);
        p += 1024;
        vec = reinterpret_cast<rtfs_iovec*>(p);
        p += sizeof(rtfs_iovec) * 4;
        attr = reinterpret_cast<rtfs_attr_block*>(p);
        p += sizeof(rtfs_attr_block);
        p = (p + 31) & ~std::uintptr_t(31);
        bounce = reinterpret_cast<std::uint8_t*>(p);
        data = bounce + kBounce;
    }
};

void Begin(rtfs_context* context, rtfs_request* request, const rtfs_ipc* ipc) {
    // Every real arrival is also classified independently, even when the
    // engine is busy. The probe must leave both context and request alone.
    const rtfs_context before_context = *context;
    const rtfs_request before_request = *request;
    rtfs_request probe{};
    rtfs_probe(context, &probe, ipc);
    EXPECT_TRUE(std::memcmp(context, &before_context, sizeof(*context)) == 0);
    EXPECT_TRUE(std::memcmp(request, &before_request, sizeof(*request)) == 0);
    fs_trace::Value(probe.classification);
    fs_trace::Value(probe.result);
    rtfs_begin(context, request, ipc);
    BindFatTestBuffers(request->fat);
}

struct Device {
    fatimg::Image& image;
    std::uint32_t transfers = 0;
    std::uint32_t fail_at = 0;
    std::uint32_t fail_write_lba = 0;
    explicit Device(fatimg::Image& i) : image(i) {}
    int transfer(const rtfat_op& op) {
        ++fs_trace::transfers;
        fs_trace::Value(op.io_lba);
        fs_trace::Value(op.io_count);
        fs_trace::Value(op.io_write);
        const int status = perform_transfer(op);
        fs_trace::Value(status);
        if (status == 0) {
            const auto* data = reinterpret_cast<const std::uint8_t*>(static_cast<std::uintptr_t>(op.io_buffer));
            fs_trace::Bytes(data, std::size_t(op.io_count) * 512);
        }
        return status;
    }
    int perform_transfer(const rtfat_op& op) {
        ++transfers;
        if (fail_at == transfers) return -1;
        if (op.io_write && op.io_lba == fail_write_lba) {
            fail_write_lba = 0;
            return -1;
        }
        const std::uint64_t at = std::uint64_t(op.io_lba) * 512;
        const std::uint64_t bytes = std::uint64_t(op.io_count) * 512;
        if (op.io_count == 0 || at + bytes > image.bytes.size()) return -2;
        auto* p = reinterpret_cast<std::uint8_t*>(static_cast<std::uintptr_t>(op.io_buffer));
        if (op.io_write) std::memcpy(image.bytes.data() + at, p, static_cast<std::size_t>(bytes));
        else std::memcpy(p, image.bytes.data() + at, static_cast<std::size_t>(bytes));
        return 0;
    }
};

struct Fixture {
    static constexpr int kStepLimit = 10000;
    fatimg::Image image{512, 2, 0};
    Device dev{image};
    rtfat_volume volume{};
    rtfs_context fs{};
    std::string prefix = "/title/00010000/524d4345/data";
    Fixture() {
        const auto bytes = image.cluster_bytes();
        fatimg::Bytes save;
        fatimg::Bytes content(bytes + 37);
        for (std::size_t i = 0; i < content.size(); ++i) content[i] = static_cast<std::uint8_t>(i * 7 + 3);
        image.write_data({10, 11}, content);
        fatimg::Bytes banner = fatimg::short_entry("BANNER  BIN", 0x20, 10, static_cast<std::uint32_t>(content.size()), 0x18);
        save.insert(save.end(), banner.begin(), banner.end());
        fatimg::Bytes other = fatimg::short_entry("OTHER   DAT", 0x20, 12, 0);
        save.insert(save.end(), other.begin(), other.end());
        fatimg::Bytes marker = fatimg::short_entry("RIFTWII CLN", 0x22, 0, 0);  // hidden: invisible to the game
        save.insert(save.end(), marker.begin(), marker.end());
        EXPECT_TRUE(image.write_dir({3}, save));
        volume = volume_of(image, 3, 13);
        EXPECT_EQ(rtfs_init(&fs, &volume, prefix.c_str(), 21), RTFAT_OK);
    }
};

void CopyPath(std::uint8_t* out, const std::string& path) {
    std::memset(out, 0, RTFS_PATH_BYTES);
    std::memcpy(out, path.c_str(), path.size());
}

// A request in the slot as the one before it left it.
template <class Card>
int RunInSameSlot(Card& fx, Low& low, const rtfs_ipc& ipc) {
    Begin(&fx.fs, low.request, &ipc);
    for (int guard = 0; guard < Card::kStepLimit && low.request->classification == RTFS_NEEDS_IO; ++guard) {
        const int r = rtfs_step(&fx.fs, low.request);
        if (r == RTFAT_IO) low.request->fat.io_status = fx.dev.transfer(low.request->fat);
    }
    fs_trace::Value(ipc.command);
    fs_trace::Value(low.request->classification);
    fs_trace::Value(low.request->result);
    TraceContext(fx.fs);
    fs_trace::Image(fx.dev.image.bytes.data(), fx.dev.image.bytes.size());
    return low.request->result;
}

template <class Card>
int Run(Card& fx, Low& low, const rtfs_ipc& ipc) {
    std::memset(low.request, 0, sizeof(*low.request));
    low.request->fat.bounce = Addr(low.bounce);
    low.request->fat.bounce_bytes = Low::kBounce;
    return RunInSameSlot(fx, low, ipc);
}

rtfs_ipc Open(std::uint32_t path, std::uint32_t mode, std::uint32_t callback = 0, std::uint32_t user_data = 0) {
    rtfs_ipc ipc{}; ipc.command = RTFS_CMD_OPEN; ipc.args.open.path = path; ipc.args.open.mode = mode; ipc.callback = callback; ipc.user_data = user_data; return ipc;
}

void TestOpenReadSeekAndPass(Low& low) {
    Fixture fx;
    CopyPath(low.data, fx.prefix + "/banner.bin");
    const int fd = Run(fx, low, Open(Addr(low.data), 3, 0x12345678, 0x87654321));
    EXPECT_TRUE(fd >= static_cast<int>(RTFS_FD_BASE));
    EXPECT_EQ(low.request->callback, 0x12345678u);
    EXPECT_EQ(low.request->user_data, 0x87654321u);
    rtfs_ipc read{}; read.command = RTFS_CMD_READ; read.fd = fd; read.args.readwrite.data = Addr(low.data + 128); read.args.readwrite.length = 17;
    EXPECT_EQ(Run(fx, low, read), 17);
    EXPECT_EQ(low.data[128], 3u);
    EXPECT_EQ(low.data[144], static_cast<std::uint8_t>(16 * 7 + 3));
    rtfs_ipc seek{}; seek.command = RTFS_CMD_SEEK; seek.fd = fd; seek.args.seek.where = -7; seek.args.seek.whence = RTFS_SEEK_END;
    EXPECT_EQ(Run(fx, low, seek), 1054);
    seek.args.seek.where = -2000; seek.args.seek.whence = RTFS_SEEK_SET;
    EXPECT_EQ(Run(fx, low, seek), RTFAT_EINVAL);
    seek.args.seek.where = 1062; seek.args.seek.whence = RTFS_SEEK_SET;  // one past the end
    EXPECT_EQ(Run(fx, low, seek), RTFAT_EINVAL);
    seek.args.seek.where = 1061;
    EXPECT_EQ(Run(fx, low, seek), 1061);
    seek.args.seek.where = 1; seek.args.seek.whence = RTFS_SEEK_END;
    EXPECT_EQ(Run(fx, low, seek), RTFAT_EINVAL);
    const std::uint32_t slot = (static_cast<std::uint32_t>(fd) - RTFS_FD_BASE) & (RTFS_MAX_FDS - 1u);
    const std::uint32_t saved_position = fx.fs.files[slot].fat.position;
    seek.args.seek.where = (-2147483647 - 1); seek.args.seek.whence = RTFS_SEEK_SET;
    EXPECT_EQ(Run(fx, low, seek), RTFAT_EINVAL); EXPECT_EQ(fx.fs.files[slot].fat.position, saved_position);
    fx.fs.files[slot].fat.position = 0x7fffffffu;
    seek.args.seek.where = 1; seek.args.seek.whence = RTFS_SEEK_CUR;
    EXPECT_EQ(Run(fx, low, seek), RTFAT_EINVAL); EXPECT_EQ(fx.fs.files[slot].fat.position, 0x7fffffffu);
    fx.fs.files[slot].fat.size = 0x80000000u;
    seek.args.seek.where = 0; seek.args.seek.whence = RTFS_SEEK_END;
    EXPECT_EQ(Run(fx, low, seek), RTFAT_EINVAL); EXPECT_EQ(fx.fs.files[slot].fat.position, 0x7fffffffu);
    CopyPath(low.data, "/title/00010000/524d4345/other/banner.bin");
    rtfs_ipc pass = Open(Addr(low.data), 1);
    Begin(&fx.fs, low.request, &pass);
    EXPECT_EQ(low.request->classification, RTFS_PASS_THROUGH);
    CopyPath(low.data, fx.prefix + "/a/b");
    EXPECT_EQ(Run(fx, low, Open(Addr(low.data), 1)), RTFAT_EINVAL);
}

void TestModesStaleAndBusy(Low& low) {
    Fixture fx;
    CopyPath(low.data, fx.prefix + "/banner.bin");
    const int read_fd = Run(fx, low, Open(Addr(low.data), 1));
    rtfs_ipc write{}; write.command = RTFS_CMD_WRITE; write.fd = read_fd; write.args.readwrite.data = Addr(low.data + 128); write.args.readwrite.length = 1;
    EXPECT_EQ(Run(fx, low, write), RTFAT_EACCESS);
    rtfs_ipc fake_ioctlv{}; fake_ioctlv.command = RTFS_CMD_IOCTLV; fake_ioctlv.fd = read_fd; fake_ioctlv.args.ioctlv.request = RTFS_IOCTL_READDIR;
    EXPECT_EQ(Run(fx, low, fake_ioctlv), RTFAT_EINVAL);
    rtfs_ipc close{}; close.command = RTFS_CMD_CLOSE; close.fd = read_fd;
    EXPECT_EQ(Run(fx, low, close), RTFAT_OK);
    Begin(&fx.fs, low.request, &close);
    EXPECT_EQ(low.request->result, RTFAT_EINVAL);
    fake_ioctlv.fd = read_fd;
    EXPECT_EQ(Run(fx, low, fake_ioctlv), RTFAT_EINVAL);
    close.fd = static_cast<std::int32_t>(RTFS_FD_BASE + 999u);
    EXPECT_EQ(Run(fx, low, close), RTFAT_EINVAL);
    int fds[RTFS_MAX_FDS]{};
    for (std::uint32_t i = 0; i < RTFS_MAX_FDS; ++i) fds[i] = Run(fx, low, Open(Addr(low.data), 1));
    EXPECT_EQ(Run(fx, low, Open(Addr(low.data), 1)), RTFAT_ENOINODES);
    for (std::uint32_t i = 0; i < RTFS_MAX_FDS; ++i) { close.fd = fds[i]; EXPECT_EQ(Run(fx, low, close), RTFAT_OK); }
    std::memset(low.request, 0, sizeof(*low.request)); low.request->fat.bounce = Addr(low.bounce); low.request->fat.bounce_bytes = Low::kBounce;
    rtfs_ipc first = Open(Addr(low.data), 1);
    Begin(&fx.fs, low.request, &first);
    EXPECT_EQ(low.request->classification, RTFS_NEEDS_IO);
    rtfs_request second{}; second.fat.bounce = Addr(low.bounce); second.fat.bounce_bytes = Low::kBounce;
    rtfs_ipc next = Open(Addr(low.data), 1);
    Begin(&fx.fs, &second, &next);
    EXPECT_EQ(second.classification, RTFS_COMPLETE);
    EXPECT_EQ(second.result, RTFAT_EACCESS);
    while (rtfs_step(&fx.fs, low.request) == RTFAT_IO) low.request->fat.io_status = fx.dev.transfer(low.request->fat);
}

void TestWritePersists(Low& low) {
    Fixture fx;
    CopyPath(low.data, fx.prefix + "/banner.bin");
    const int fd = Run(fx, low, Open(Addr(low.data), 3));
    rtfs_ipc seek{}; seek.command = RTFS_CMD_SEEK; seek.fd = fd; seek.args.seek.where = 40; seek.args.seek.whence = RTFS_SEEK_SET;
    EXPECT_EQ(Run(fx, low, seek), 40);
    const std::uint8_t expected[] = {0x91, 0x27, 0x6C, 0xD4, 0x08, 0xFE};
    std::memcpy(low.data + 128, expected, sizeof(expected));
    rtfs_ipc write{}; write.command = RTFS_CMD_WRITE; write.fd = fd; write.args.readwrite.data = Addr(low.data + 128);
    write.args.readwrite.length = sizeof(expected);
    EXPECT_EQ(Run(fx, low, write), static_cast<int>(sizeof(expected)));
    const std::uint32_t slot = (static_cast<std::uint32_t>(fd) - RTFS_FD_BASE) & (RTFS_MAX_FDS - 1u);
    EXPECT_EQ(fx.fs.files[slot].fat.position, 46u);
    seek.args.seek.where = 40;
    EXPECT_EQ(Run(fx, low, seek), 40);
    rtfs_ipc read{}; read.command = RTFS_CMD_READ; read.fd = fd; read.args.readwrite.data = Addr(low.data + 256);
    read.args.readwrite.length = sizeof(expected);
    EXPECT_EQ(Run(fx, low, read), static_cast<int>(sizeof(expected)));
    EXPECT_EQ(std::memcmp(low.data + 256, expected, sizeof(expected)), 0);
    EXPECT_EQ(fx.fs.files[slot].fat.position, 46u);
}

void TestWriteRetryPersists(Low& low) {
    // Retry through the writer, a descriptor already open, or one opened
    // after the failed write. All three must retain the pending metadata.
    for (bool empty : {false, true}) {
        for (unsigned retry_kind = 0; retry_kind < 3; ++retry_kind) {
            Fixture fx;
            const std::string path = fx.prefix + (empty ? "/fresh.sav" : "/banner.bin");
            if (empty) {
                std::memset(low.attr, 0, sizeof(*low.attr));
                CopyPath(reinterpret_cast<std::uint8_t*>(low.attr->filepath), path);
                rtfs_ipc create{};
                create.command = RTFS_CMD_IOCTL;
                create.fd = 21;
                create.args.ioctl.request = RTFS_IOCTL_CREATEFILE;
                create.args.ioctl.in = Addr(low.attr);
                create.args.ioctl.in_len = sizeof(*low.attr);
                EXPECT_EQ(Run(fx, low, create), RTFAT_OK);
            }
            CopyPath(low.data, path);
            const int writer = Run(fx, low, Open(Addr(low.data), 3));
            int retry_fd = writer;
            if (retry_kind == 1) retry_fd = Run(fx, low, Open(Addr(low.data), 3));
            const std::uint32_t slot = (static_cast<std::uint32_t>(writer) - RTFS_FD_BASE) & (RTFS_MAX_FDS - 1u);
            const std::uint32_t original_size = fx.fs.files[slot].fat.size;
            rtfs_ipc seek{};
            seek.command = RTFS_CMD_SEEK;
            seek.fd = writer;
            seek.args.seek.whence = RTFS_SEEK_END;
            EXPECT_EQ(Run(fx, low, seek), static_cast<int>(original_size));

            const std::uint8_t expected[] = {0x91, 0x27, 0x6C, 0xD4, 0x08, 0xFE};
            std::memcpy(low.data + 128, expected, sizeof(expected));
            rtfs_ipc write{};
            write.command = RTFS_CMD_WRITE;
            write.fd = writer;
            write.args.readwrite.data = Addr(low.data + 128);
            write.args.readwrite.length = sizeof(expected);
            fx.dev.fail_write_lba = fx.fs.files[slot].fat.entry_lba;
            EXPECT_EQ(Run(fx, low, write), RTFAT_EIO);
            if (retry_kind == 2) {
                CopyPath(low.data, path);
                retry_fd = Run(fx, low, Open(Addr(low.data), 3));
            }
            seek.fd = retry_fd;
            seek.args.seek.whence = RTFS_SEEK_SET;
            seek.args.seek.where = static_cast<int>(original_size);
            EXPECT_EQ(Run(fx, low, seek), static_cast<int>(original_size));
            write.fd = retry_fd;
            EXPECT_EQ(Run(fx, low, write), static_cast<int>(sizeof(expected)));

            rtfs_ipc close{};
            close.command = RTFS_CMD_CLOSE;
            close.fd = writer;
            EXPECT_EQ(Run(fx, low, close), RTFAT_OK);
            if (retry_fd != writer) {
                close.fd = retry_fd;
                EXPECT_EQ(Run(fx, low, close), RTFAT_OK);
            }
            // With every descriptor closed, reopening uses the card's entry.
            CopyPath(low.data, path);
            const int reader = Run(fx, low, Open(Addr(low.data), 1));
            seek.fd = reader;
            EXPECT_EQ(Run(fx, low, seek), static_cast<int>(original_size));
            rtfs_ipc read{};
            read.command = RTFS_CMD_READ;
            read.fd = reader;
            read.args.readwrite.data = Addr(low.data + 256);
            read.args.readwrite.length = sizeof(expected);
            EXPECT_EQ(Run(fx, low, read), static_cast<int>(sizeof(expected)));
            EXPECT_EQ(std::memcmp(low.data + 256, expected, sizeof(expected)), 0);
        }
    }
}

void TestIoctlsAndDirectory(Low& low) {
    Fixture fx;
    std::memset(low.attr, 0, sizeof(*low.attr));
    CopyPath(reinterpret_cast<std::uint8_t*>(low.attr->filepath), fx.prefix + "/new.dat");
    low.attr->ownerperm = 3; low.attr->groupperm = 3; low.attr->otherperm = 3;
    rtfs_ipc create{}; create.command = RTFS_CMD_IOCTL; create.fd = 21; create.args.ioctl.request = RTFS_IOCTL_CREATEFILE;
    create.args.ioctl.in = Addr(low.attr); create.args.ioctl.in_len = sizeof(*low.attr);
    EXPECT_EQ(Run(fx, low, create), RTFAT_OK);
    rtfs_ipc attr{}; attr.command = RTFS_CMD_IOCTL; attr.fd = 21; attr.args.ioctl.request = RTFS_IOCTL_GETATTR;
    CopyPath(low.data, fx.prefix + "/new.dat"); attr.args.ioctl.in = Addr(low.data); attr.args.ioctl.in_len = RTFS_PATH_BYTES;
    attr.args.ioctl.out = Addr(low.attr); attr.args.ioctl.out_len = sizeof(*low.attr);
    EXPECT_EQ(Run(fx, low, attr), RTFAT_OK);
    EXPECT_EQ(low.attr->owner_id, RTFS_META_OWNER_ID); EXPECT_EQ(low.attr->group_id, RTFS_META_GROUP_ID);
    EXPECT_EQ(low.attr->attributes, RTFS_META_ATTRIBUTES); EXPECT_EQ(low.attr->ownerperm, RTFS_META_OWNER_PERM);
    EXPECT_EQ(low.attr->groupperm, RTFS_META_GROUP_PERM); EXPECT_EQ(low.attr->otherperm, RTFS_META_OTHER_PERM);
    attr.args.ioctl.request = RTFS_IOCTL_SETATTR; attr.args.ioctl.in = Addr(low.attr); attr.args.ioctl.in_len = sizeof(*low.attr);
    EXPECT_EQ(Run(fx, low, attr), RTFAT_OK);
    rtfs_ipc dir{}; dir.command = RTFS_CMD_IOCTL; dir.fd = 21; dir.args.ioctl.request = RTFS_IOCTL_CREATEDIR;
    std::memset(low.attr, 0, sizeof(*low.attr)); CopyPath(reinterpret_cast<std::uint8_t*>(low.attr->filepath), fx.prefix);
    dir.args.ioctl.in = Addr(low.attr); dir.args.ioctl.in_len = sizeof(*low.attr);
    EXPECT_EQ(Run(fx, low, dir), RTFAT_EEXIST);
    CopyPath(reinterpret_cast<std::uint8_t*>(low.attr->filepath), fx.prefix + "/subdir");
    EXPECT_EQ(Run(fx, low, dir), RTFAT_EACCESS);
    CopyPath(low.data, fx.prefix);
    std::uint32_t* count = reinterpret_cast<std::uint32_t*>(low.data + 128); *count = 8;
    low.vec[0] = {Addr(low.data), RTFS_PATH_BYTES}; low.vec[1] = {Addr(count), 4}; low.vec[2] = {Addr(low.data + 256), 8 * RTFAT_SLOT_BYTES}; low.vec[3] = {Addr(count), 4};
    rtfs_ipc list{}; list.command = RTFS_CMD_IOCTLV; list.fd = 21; list.args.ioctlv.request = RTFS_IOCTL_READDIR;
    list.args.ioctlv.in_count = 2; list.args.ioctlv.out_count = 2; list.args.ioctlv.vectors = Addr(low.vec);
    EXPECT_EQ(Run(fx, low, list), RTFAT_OK); EXPECT_EQ(*count, 3u);
    EXPECT_TRUE(std::string(reinterpret_cast<char*>(low.data + 256)) == "banner.bin");
    EXPECT_TRUE(std::string(reinterpret_cast<char*>(low.data + 256 + 11)).size() > 0);  // the next name follows the NUL, as IOS packs them
    fx.dev.fail_at = fx.dev.transfers + 1;
    EXPECT_EQ(Run(fx, low, list), RTFAT_EIO);
    std::uint32_t* blocks = reinterpret_cast<std::uint32_t*>(low.data + 512); std::uint32_t* files = blocks + 1;
    low.vec[0] = {Addr(low.data), RTFS_PATH_BYTES}; low.vec[1] = {Addr(blocks), 4}; low.vec[2] = {Addr(files), 4};
    rtfs_ipc usage{}; usage.command = RTFS_CMD_IOCTLV; usage.fd = 21; usage.args.ioctlv.request = RTFS_IOCTL_GETUSAGE;
    usage.args.ioctlv.in_count = 1; usage.args.ioctlv.out_count = 2; usage.args.ioctlv.vectors = Addr(low.vec);
    EXPECT_EQ(Run(fx, low, usage), RTFAT_OK); EXPECT_EQ(*files, 3u); EXPECT_TRUE(*blocks >= 1u);
    fx.dev.fail_at = fx.dev.transfers + 1;
    EXPECT_EQ(Run(fx, low, usage), RTFAT_EIO);
}

void TestStatsRenameDeleteAndFailure(Low& low) {
    Fixture fx;
    CopyPath(low.data, fx.prefix + "/banner.bin");
    const int fd = Run(fx, low, Open(Addr(low.data), 3));
    auto* stats = reinterpret_cast<std::uint32_t*>(low.data + 128);
    rtfs_ipc stat{}; stat.command = RTFS_CMD_IOCTL; stat.fd = fd; stat.args.ioctl.request = RTFS_IOCTL_GETFILESTATS; stat.args.ioctl.out = Addr(stats); stat.args.ioctl.out_len = 8;
    EXPECT_EQ(Run(fx, low, stat), RTFAT_OK); EXPECT_EQ(stats[0], 1061u); EXPECT_EQ(stats[1], 0u);
    CopyPath(low.data, fx.prefix + "/other.dat"); CopyPath(low.data + RTFS_PATH_BYTES, fx.prefix + "/moved.dat");
    rtfs_ipc rename{}; rename.command = RTFS_CMD_IOCTL; rename.fd = 21; rename.args.ioctl.request = RTFS_IOCTL_RENAME;
    rename.args.ioctl.in = Addr(low.data); rename.args.ioctl.in_len = 2 * RTFS_PATH_BYTES;
    EXPECT_EQ(Run(fx, low, rename), RTFAT_OK);
    rtfs_ipc del{}; del.command = RTFS_CMD_IOCTL; del.fd = 21; del.args.ioctl.request = RTFS_IOCTL_DELETE; del.args.ioctl.in = Addr(low.data + RTFS_PATH_BYTES); del.args.ioctl.in_len = RTFS_PATH_BYTES;
    EXPECT_EQ(Run(fx, low, del), RTFAT_OK);
    // Renaming onto an existing file replaces it, as IOS does: banner.bin
    // (1061 bytes) becomes other.dat; the old other.dat is gone.
    {
        std::memset(low.attr, 0, sizeof(*low.attr));
        CopyPath(reinterpret_cast<std::uint8_t*>(low.attr->filepath), fx.prefix + "/other.dat");
        rtfs_ipc create{}; create.command = RTFS_CMD_IOCTL; create.fd = 21; create.args.ioctl.request = RTFS_IOCTL_CREATEFILE;
        create.args.ioctl.in = Addr(low.attr); create.args.ioctl.in_len = sizeof(*low.attr);
        EXPECT_EQ(Run(fx, low, create), RTFAT_OK);
        CopyPath(low.data, fx.prefix + "/banner.bin"); CopyPath(low.data + RTFS_PATH_BYTES, fx.prefix + "/other.dat");
        EXPECT_EQ(Run(fx, low, rename), RTFAT_OK);
        CopyPath(low.data, fx.prefix + "/other.dat");
        const int moved = Run(fx, low, Open(Addr(low.data), 1));
        EXPECT_TRUE(moved >= static_cast<int>(RTFS_FD_BASE));
        auto* size = reinterpret_cast<std::uint32_t*>(low.data + 128);
        rtfs_ipc st{}; st.command = RTFS_CMD_IOCTL; st.fd = moved; st.args.ioctl.request = RTFS_IOCTL_GETFILESTATS; st.args.ioctl.out = Addr(size); st.args.ioctl.out_len = 8;
        EXPECT_EQ(Run(fx, low, st), RTFAT_OK); EXPECT_EQ(size[0], 1061u);
        rtfs_ipc close{}; close.command = RTFS_CMD_CLOSE; close.fd = moved;
        EXPECT_EQ(Run(fx, low, close), RTFAT_OK);
        CopyPath(low.data, fx.prefix + "/banner.bin");
        EXPECT_EQ(Run(fx, low, Open(Addr(low.data), 1)), RTFAT_ENOENT);
        EXPECT_EQ(fx.fs.busy, 0u);
        // Put banner.bin back for the failure case below.
        CopyPath(low.data, fx.prefix + "/other.dat"); CopyPath(low.data + RTFS_PATH_BYTES, fx.prefix + "/banner.bin");
        EXPECT_EQ(Run(fx, low, rename), RTFAT_OK);
        // Renamed onto itself (the same name, or in another case, which
        // to FAT is one file): kept, not deleted as a destination being
        // replaced.
        for (const char* self : {"/banner.bin", "/BANNER.BIN", "/Banner.Bin"}) {
            CopyPath(low.data, fx.prefix + "/banner.bin"); CopyPath(low.data + RTFS_PATH_BYTES, fx.prefix + self);
            EXPECT_EQ(Run(fx, low, rename), RTFAT_OK);
            CopyPath(low.data, fx.prefix + "/banner.bin");
            const int kept = Run(fx, low, Open(Addr(low.data), 1));
            EXPECT_TRUE(kept >= static_cast<int>(RTFS_FD_BASE));
            rtfs_ipc st{}; st.command = RTFS_CMD_IOCTL; st.fd = kept; st.args.ioctl.request = RTFS_IOCTL_GETFILESTATS; st.args.ioctl.out = Addr(size); st.args.ioctl.out_len = 8;
            EXPECT_EQ(Run(fx, low, st), RTFAT_OK); EXPECT_EQ(size[0], 1061u);
            close.fd = kept;
            EXPECT_EQ(Run(fx, low, close), RTFAT_OK);
        }
        // Open, and renamed onto its own name in another case: still a
        // rename onto itself (not an open destination being replaced), and
        // the descriptor goes on reading the file.
        {
            CopyPath(low.data, fx.prefix + "/banner.bin");
            const int open = Run(fx, low, Open(Addr(low.data), 1));
            EXPECT_TRUE(open >= static_cast<int>(RTFS_FD_BASE));
            CopyPath(low.data, fx.prefix + "/banner.bin"); CopyPath(low.data + RTFS_PATH_BYTES, fx.prefix + "/BANNER.BIN");
            EXPECT_EQ(Run(fx, low, rename), RTFAT_OK);
            rtfs_ipc st{}; st.command = RTFS_CMD_IOCTL; st.fd = open; st.args.ioctl.request = RTFS_IOCTL_GETFILESTATS; st.args.ioctl.out = Addr(size); st.args.ioctl.out_len = 8;
            EXPECT_EQ(Run(fx, low, st), RTFAT_OK); EXPECT_EQ(size[0], 1061u);
            close.fd = open;
            EXPECT_EQ(Run(fx, low, close), RTFAT_OK);
        }
    }
    // The public classifier.
    {
        char name[RTFAT_NAME_MAX + 1];
        EXPECT_EQ(rtfs_path_type(&fx.fs, "/tmp/banner.bin", name), RTFS_PATH_OUTSIDE);
        EXPECT_EQ(rtfs_path_type(&fx.fs, fx.prefix.c_str(), name), RTFS_PATH_DIR);
        EXPECT_EQ(rtfs_path_type(&fx.fs, (fx.prefix + "/rksys.dat").c_str(), name), RTFS_PATH_FILE);
        EXPECT_TRUE(std::string(name) == "rksys.dat");
        // Longer than NAND's 12 characters: the card holds it, as under Riivolution.
        EXPECT_EQ(rtfs_path_type(&fx.fs, (fx.prefix + "/BlueCoinData.bin").c_str(), name), RTFS_PATH_FILE);
        EXPECT_TRUE(std::string(name) == "BlueCoinData.bin");
        EXPECT_EQ(rtfs_path_type(&fx.fs, (fx.prefix + "/a/b").c_str(), name), RTFS_PATH_BAD);
        EXPECT_EQ(rtfs_path_type(nullptr, "/x", name), RTFS_PATH_OUTSIDE);
    }
    CopyPath(low.data, fx.prefix + "/banner.bin");
    fx.dev.fail_at = fx.dev.transfers + 1;
    EXPECT_EQ(Run(fx, low, Open(Addr(low.data), 1)), RTFAT_EIO);
}

// A file stays itself while it is open: it is not deleted or replaced by
// a rename (its clusters would go to the next file made, and the stale
// descriptor would write into that file); a rename takes its descriptors
// along; and two descriptors on one file share its chain and size, so
// neither writes over clusters the other gave back or starts a second
// chain of its own.
void TestOpenFiles(Low& low) {
    Fixture fx;
    rtfs_ipc del{}; del.command = RTFS_CMD_IOCTL; del.fd = 21; del.args.ioctl.request = RTFS_IOCTL_DELETE;
    del.args.ioctl.in = Addr(low.data + 1024); del.args.ioctl.in_len = RTFS_PATH_BYTES;
    rtfs_ipc rename{}; rename.command = RTFS_CMD_IOCTL; rename.fd = 21; rename.args.ioctl.request = RTFS_IOCTL_RENAME;
    rename.args.ioctl.in = Addr(low.data + 1024); rename.args.ioctl.in_len = 2 * RTFS_PATH_BYTES;
    rtfs_ipc close{}; close.command = RTFS_CMD_CLOSE;
    auto open_rw = [&](const std::string& name) {
        CopyPath(low.data, fx.prefix + "/" + name);
        return Run(fx, low, Open(Addr(low.data), 3));
    };
    auto stats_of = [&](int fd) {
        auto* st = reinterpret_cast<std::uint32_t*>(low.data + 2048);
        rtfs_ipc ipc{}; ipc.command = RTFS_CMD_IOCTL; ipc.fd = fd; ipc.args.ioctl.request = RTFS_IOCTL_GETFILESTATS;
        ipc.args.ioctl.out = Addr(st); ipc.args.ioctl.out_len = 8;
        EXPECT_EQ(Run(fx, low, ipc), RTFAT_OK);
        return st[0];
    };

    // Delete while open: refused; after the close it goes.
    const int banner = open_rw("banner.bin");
    EXPECT_TRUE(banner >= static_cast<int>(RTFS_FD_BASE));
    CopyPath(low.data + 1024, fx.prefix + "/banner.bin");
    EXPECT_EQ(Run(fx, low, del), RTFAT_EACCESS);
    // Nor replaced by a rename onto it.
    CopyPath(low.data + 1024, fx.prefix + "/other.dat");
    CopyPath(low.data + 1024 + RTFS_PATH_BYTES, fx.prefix + "/banner.bin");
    EXPECT_EQ(Run(fx, low, rename), RTFAT_EACCESS);
    const int other_fd = open_rw("other.dat");
    EXPECT_TRUE(other_fd >= static_cast<int>(RTFS_FD_BASE));  // other.dat is still there
    close.fd = other_fd;
    EXPECT_EQ(Run(fx, low, close), RTFAT_OK);
    close.fd = banner;
    EXPECT_EQ(Run(fx, low, close), RTFAT_OK);
    CopyPath(low.data + 1024, fx.prefix + "/banner.bin");
    EXPECT_EQ(Run(fx, low, del), RTFAT_OK);

    // Renamed while open: a write through the descriptor reaches the file
    // under its new name.
    const int moving = open_rw("other.dat");
    CopyPath(low.data + 1024, fx.prefix + "/other.dat");
    CopyPath(low.data + 1024 + RTFS_PATH_BYTES, fx.prefix + "/moved.dat");
    EXPECT_EQ(Run(fx, low, rename), RTFAT_OK);
    std::memset(low.data + 3072, 0x5A, 40);
    rtfs_ipc write{}; write.command = RTFS_CMD_WRITE; write.fd = moving; write.args.readwrite.data = Addr(low.data + 3072);
    write.args.readwrite.length = 40;
    EXPECT_EQ(Run(fx, low, write), 40);
    close.fd = moving;
    EXPECT_EQ(Run(fx, low, close), RTFAT_OK);
    const int moved = open_rw("moved.dat");
    EXPECT_EQ(stats_of(moved), 40u);
    close.fd = moved;
    EXPECT_EQ(Run(fx, low, close), RTFAT_OK);

    // Two writers on one empty file: one chain, the later write over the
    // earlier one's start, the size the longer write gave.
    std::memset(low.attr, 0, sizeof(*low.attr));
    CopyPath(reinterpret_cast<std::uint8_t*>(low.attr->filepath), fx.prefix + "/two.dat");
    rtfs_ipc create{}; create.command = RTFS_CMD_IOCTL; create.fd = 21; create.args.ioctl.request = RTFS_IOCTL_CREATEFILE;
    create.args.ioctl.in = Addr(low.attr); create.args.ioctl.in_len = sizeof(*low.attr);
    EXPECT_EQ(Run(fx, low, create), RTFAT_OK);
    const int a = open_rw("two.dat");
    const int b = open_rw("two.dat");
    std::memset(low.data + 3072, 0xA1, 100);
    write.fd = a; write.args.readwrite.length = 100;
    EXPECT_EQ(Run(fx, low, write), 100);
    std::memset(low.data + 3072, 0xB2, 10);
    write.fd = b; write.args.readwrite.length = 10;
    EXPECT_EQ(Run(fx, low, write), 10);
    EXPECT_EQ(stats_of(b), 100u);
    const std::uint32_t sa = (static_cast<std::uint32_t>(a) - RTFS_FD_BASE) & (RTFS_MAX_FDS - 1u);
    const std::uint32_t sb = (static_cast<std::uint32_t>(b) - RTFS_FD_BASE) & (RTFS_MAX_FDS - 1u);
    EXPECT_EQ(fx.fs.files[sa].fat.first_cluster, fx.fs.files[sb].fat.first_cluster);
    close.fd = a;
    EXPECT_EQ(Run(fx, low, close), RTFAT_OK);
    close.fd = b;
    EXPECT_EQ(Run(fx, low, close), RTFAT_OK);
    const int c = open_rw("two.dat");
    EXPECT_EQ(stats_of(c), 100u);
    rtfs_ipc read{}; read.command = RTFS_CMD_READ; read.fd = c; read.args.readwrite.data = Addr(low.data + 4096);
    read.args.readwrite.length = 100;
    EXPECT_EQ(Run(fx, low, read), 100);
    EXPECT_EQ(low.data[4096], 0xB2u);
    EXPECT_EQ(low.data[4105], 0xB2u);
    EXPECT_EQ(low.data[4106], 0xA1u);
    EXPECT_EQ(low.data[4195], 0xA1u);
    close.fd = c;
    EXPECT_EQ(Run(fx, low, close), RTFAT_OK);
}

// rtfs_probe classifies like rtfs_begin and changes nothing; the /dev/fs
// fd is learned from its open, forgotten at its close, and unknown means
// any real fd carries ISFS requests.
void TestProbeAndFsFd(Low& low) {
    Fixture fx;
    EXPECT_TRUE(rtfs_is_fs_device("/dev/fs"));
    EXPECT_TRUE(!rtfs_is_fs_device("/dev/fs/"));
    EXPECT_TRUE(!rtfs_is_fs_device("/dev/f"));
    EXPECT_TRUE(!rtfs_is_fs_device(nullptr));
    EXPECT_EQ(fx.fs.fs_fd, 21);

    // A probe of an open: NEEDS_IO, but the engine stays idle.
    CopyPath(low.data, fx.prefix + "/banner.bin");
    rtfs_ipc open = Open(Addr(low.data), 3);
    std::memset(low.request, 0, sizeof(*low.request));
    rtfs_probe(&fx.fs, low.request, &open);
    EXPECT_EQ(low.request->classification, RTFS_NEEDS_IO);
    EXPECT_EQ(fx.fs.busy, 0u);
    EXPECT_EQ(low.request->active, 0u);
    EXPECT_EQ(rtfs_step(&fx.fs, low.request), RTFAT_DONE);  // nothing to drive
    // A probe while busy still says NEEDS_IO (the busy rule is the caller's).
    fx.fs.busy = 1;
    rtfs_probe(&fx.fs, low.request, &open);
    EXPECT_EQ(low.request->classification, RTFS_NEEDS_IO);
    fx.fs.busy = 0;
    const int fd = Run(fx, low, open);
    EXPECT_TRUE(fd >= static_cast<int>(RTFS_FD_BASE));
    const std::uint32_t slot = (static_cast<std::uint32_t>(fd) - RTFS_FD_BASE) & (RTFS_MAX_FDS - 1u);

    // Probed seek and close: the answers, without the effects.
    rtfs_ipc seek{}; seek.command = RTFS_CMD_SEEK; seek.fd = fd; seek.args.seek.where = 5; seek.args.seek.whence = RTFS_SEEK_SET;
    rtfs_probe(&fx.fs, low.request, &seek);
    EXPECT_EQ(low.request->classification, RTFS_COMPLETE);
    EXPECT_EQ(low.request->result, 5);
    EXPECT_EQ(fx.fs.files[slot].fat.position, 0u);
    auto* stats = reinterpret_cast<std::uint32_t*>(low.data + 128);
    stats[0] = 0xAAAAAAAAu; stats[1] = 0xBBBBBBBBu;
    rtfs_ipc stat{}; stat.command = RTFS_CMD_IOCTL; stat.fd = fd; stat.args.ioctl.request = RTFS_IOCTL_GETFILESTATS;
    stat.args.ioctl.out = Addr(stats); stat.args.ioctl.out_len = 8;
    rtfs_probe(&fx.fs, low.request, &stat);
    EXPECT_EQ(low.request->classification, RTFS_COMPLETE);
    EXPECT_EQ(low.request->result, RTFAT_OK);
    EXPECT_EQ(stats[0], 0xAAAAAAAAu);
    rtfs_ipc close{}; close.command = RTFS_CMD_CLOSE; close.fd = fd;
    rtfs_probe(&fx.fs, low.request, &close);
    EXPECT_EQ(low.request->classification, RTFS_COMPLETE);
    EXPECT_EQ(low.request->result, RTFAT_OK);
    EXPECT_EQ(fx.fs.files[slot].in_use, 1u);
    // A probe of a directory GetAttr leaves the block alone.
    std::memset(low.attr, 0x5A, sizeof(*low.attr));
    CopyPath(low.data, fx.prefix);
    rtfs_ipc attr{}; attr.command = RTFS_CMD_IOCTL; attr.fd = 21; attr.args.ioctl.request = RTFS_IOCTL_GETATTR;
    attr.args.ioctl.in = Addr(low.data); attr.args.ioctl.in_len = RTFS_PATH_BYTES;
    attr.args.ioctl.out = Addr(low.attr); attr.args.ioctl.out_len = sizeof(*low.attr);
    rtfs_probe(&fx.fs, low.request, &attr);
    EXPECT_EQ(low.request->classification, RTFS_COMPLETE);
    EXPECT_EQ(low.request->result, RTFAT_OK);
    EXPECT_EQ(low.attr->ownerperm, 0x5Au);
    // Pass-through classifies as such in a probe too.
    CopyPath(low.data, "/dev/fs");
    rtfs_ipc dev = Open(Addr(low.data), 0);
    rtfs_probe(&fx.fs, low.request, &dev);
    EXPECT_EQ(low.request->classification, RTFS_PASS_THROUGH);
    EXPECT_EQ(Run(fx, low, close), RTFAT_OK);

    // The fs fd: a request on another real fd passes while it is known...
    CopyPath(low.data, fx.prefix);
    attr.fd = 22;
    Begin(&fx.fs, low.request, &attr);
    EXPECT_EQ(low.request->classification, RTFS_PASS_THROUGH);
    // ...its close forgets it (and passes through)...
    rtfs_ipc close_fs{}; close_fs.command = RTFS_CMD_CLOSE; close_fs.fd = 21;
    Begin(&fx.fs, low.request, &close_fs);
    EXPECT_EQ(low.request->classification, RTFS_PASS_THROUGH);
    EXPECT_EQ(fx.fs.fs_fd, -1);
    // ...after which any real fd carries ISFS requests, but never a fake one.
    EXPECT_EQ(Run(fx, low, attr), RTFAT_OK);
    EXPECT_EQ(low.attr->ownerperm, RTFS_META_OWNER_PERM);
    // Learning takes a real fd only.
    rtfs_learn_fs_fd(&fx.fs, static_cast<std::int32_t>(RTFS_FD_BASE + 8u));
    EXPECT_EQ(fx.fs.fs_fd, -1);
    rtfs_learn_fs_fd(&fx.fs, -6);
    EXPECT_EQ(fx.fs.fs_fd, -1);
    rtfs_learn_fs_fd(&fx.fs, 9);
    EXPECT_EQ(fx.fs.fs_fd, 9);
    Begin(&fx.fs, low.request, &attr);  // fd 22 again: not the fs device now
    EXPECT_EQ(low.request->classification, RTFS_PASS_THROUGH);
    EXPECT_EQ(rtfs_init(&fx.fs, &fx.volume, fx.prefix.c_str(), -1), RTFAT_OK);
    EXPECT_EQ(fx.fs.fs_fd, -1);

    // With the fd unknown, the ISFS ioctl numbers also reach us from the
    // network devices (/dev/net/ip/top: 3 close, 5 fcntl, 7 getsockname,
    // 9 setsockopt, 4 connect, 6 getpeername, 8 getsockopt, 12 recvfrom
    // as an ioctlv) with small buffers. Nothing is ours until a path
    // under the prefix says so: every such request passes through
    // untouched, never answered -101 on IOS's behalf.
    std::uint32_t* word = reinterpret_cast<std::uint32_t*>(low.data + 1024);
    word[0] = 3; word[1] = 0; word[2] = 0; word[3] = 0;
    for (std::uint32_t code = 3; code <= 9; ++code) {
        rtfs_ipc sock{}; sock.command = RTFS_CMD_IOCTL; sock.fd = 4; sock.args.ioctl.request = code;
        sock.args.ioctl.in = Addr(word); sock.args.ioctl.in_len = 4; sock.args.ioctl.out = Addr(word + 1); sock.args.ioctl.out_len = 12;
        Begin(&fx.fs, low.request, &sock);
        EXPECT_EQ(low.request->classification, RTFS_PASS_THROUGH);
        sock.args.ioctl.in = 0; sock.args.ioctl.in_len = 0;
        Begin(&fx.fs, low.request, &sock);
        EXPECT_EQ(low.request->classification, RTFS_PASS_THROUGH);
    }
    // A 64-byte buffer that is not a path under the prefix: not ours either,
    // and neither is one that is unterminated within 64 bytes.
    std::memset(low.data, 'x', 64);
    rtfs_ipc del{}; del.command = RTFS_CMD_IOCTL; del.fd = 4; del.args.ioctl.request = RTFS_IOCTL_DELETE;
    del.args.ioctl.in = Addr(low.data); del.args.ioctl.in_len = RTFS_PATH_BYTES;
    Begin(&fx.fs, low.request, &del);
    EXPECT_EQ(low.request->classification, RTFS_PASS_THROUGH);
    std::memcpy(low.data, fx.prefix.c_str(), fx.prefix.size());  // the prefix, then 'x' to the end: unterminated
    Begin(&fx.fs, low.request, &del);
    EXPECT_EQ(low.request->classification, RTFS_PASS_THROUGH);
    // Vector-form: too few vectors, a null vector table, a wrong count shape.
    low.vec[0] = {Addr(word), 4}; low.vec[1] = {Addr(word + 1), 4};
    rtfs_ipc recv{}; recv.command = RTFS_CMD_IOCTLV; recv.fd = 4; recv.args.ioctlv.request = RTFS_IOCTL_READDIR;
    recv.args.ioctlv.in_count = 1; recv.args.ioctlv.out_count = 1; recv.args.ioctlv.vectors = Addr(low.vec);
    Begin(&fx.fs, low.request, &recv);
    EXPECT_EQ(low.request->classification, RTFS_PASS_THROUGH);
    recv.args.ioctlv.vectors = 0;
    Begin(&fx.fs, low.request, &recv);
    EXPECT_EQ(low.request->classification, RTFS_PASS_THROUGH);
    recv.args.ioctlv.request = RTFS_IOCTL_GETUSAGE; recv.args.ioctlv.in_count = 3; recv.args.ioctlv.vectors = Addr(low.vec);
    Begin(&fx.fs, low.request, &recv);
    EXPECT_EQ(low.request->classification, RTFS_PASS_THROUGH);
    // ReadDir and GetUsage on a file name (the SDK's existence probe): -101
    // for a file that exists, -106 for none, from a lookup.
    CopyPath(low.data, fx.prefix + "/banner.bin");
    low.vec[0] = {Addr(low.data), RTFS_PATH_BYTES}; low.vec[1] = {Addr(word), 4}; low.vec[2] = {Addr(word + 1), 4};
    recv.args.ioctlv.request = RTFS_IOCTL_READDIR; recv.args.ioctlv.in_count = 1; recv.args.ioctlv.out_count = 1;
    {
        const std::uint32_t before = fx.dev.transfers;
        EXPECT_EQ(Run(fx, low, recv), RTFAT_EINVAL);
        EXPECT_TRUE(fx.dev.transfers > before);
    }
    recv.args.ioctlv.request = RTFS_IOCTL_GETUSAGE; recv.args.ioctlv.out_count = 2;
    EXPECT_EQ(Run(fx, low, recv), RTFAT_EINVAL);
    CopyPath(low.data, fx.prefix + "/rksys.dat");
    EXPECT_EQ(Run(fx, low, recv), RTFAT_ENOENT);
    recv.args.ioctlv.request = RTFS_IOCTL_READDIR; recv.args.ioctlv.out_count = 1;
    EXPECT_EQ(Run(fx, low, recv), RTFAT_ENOENT);
    EXPECT_EQ(fx.fs.busy, 0u);

    // But once the path is ours, the rest of the arguments are checked.
    CopyPath(low.data, fx.prefix);
    low.vec[0] = {Addr(low.data), RTFS_PATH_BYTES}; low.vec[1] = {0, 0}; low.vec[2] = {0, 0};
    recv.args.ioctlv.request = RTFS_IOCTL_GETUSAGE; recv.args.ioctlv.in_count = 1; recv.args.ioctlv.out_count = 2;
    EXPECT_EQ(Run(fx, low, recv), RTFAT_EINVAL);
    recv.args.ioctlv.request = RTFS_IOCTL_READDIR; recv.args.ioctlv.out_count = 1;
    EXPECT_EQ(Run(fx, low, recv), RTFAT_EINVAL);
}
}  // namespace

// The hidden marker: no request of the game finds, lists or counts it;
// only a creation of its name collides; an internal request asking for
// hidden entries deletes it.
void TestHiddenMarker(Low& low) {
    Fixture fx;
    CopyPath(low.data, fx.prefix + "/riftwii.cln");
    EXPECT_EQ(Run(fx, low, Open(Addr(low.data), 1)), RTFAT_ENOENT);
    auto* count = reinterpret_cast<std::uint32_t*>(low.data + 256);
    low.vec[0].data = Addr(low.data); low.vec[0].len = RTFS_PATH_BYTES; low.vec[1].data = Addr(count); low.vec[1].len = 4;
    CopyPath(low.data, fx.prefix);
    rtfs_ipc readdir{}; readdir.command = RTFS_CMD_IOCTLV; readdir.fd = 21; readdir.args.ioctlv.request = RTFS_IOCTL_READDIR;
    readdir.args.ioctlv.in_count = 1; readdir.args.ioctlv.out_count = 1; readdir.args.ioctlv.vectors = Addr(low.vec);
    EXPECT_EQ(Run(fx, low, readdir), RTFAT_OK); EXPECT_EQ(*count, 2u);  // the count form: every file, none of the marker
    std::memset(low.attr, 0, sizeof(*low.attr));
    CopyPath(reinterpret_cast<std::uint8_t*>(low.attr->filepath), fx.prefix + "/riftwii.cln");
    rtfs_ipc create{}; create.command = RTFS_CMD_IOCTL; create.fd = 21; create.args.ioctl.request = RTFS_IOCTL_CREATEFILE;
    create.args.ioctl.in = Addr(low.attr); create.args.ioctl.in_len = sizeof(*low.attr);
    EXPECT_EQ(Run(fx, low, create), RTFAT_EEXIST);
    CopyPath(low.data, fx.prefix + "/riftwii.cln");
    rtfs_ipc del{}; del.command = RTFS_CMD_IOCTL; del.fd = 21; del.args.ioctl.request = RTFS_IOCTL_DELETE; del.args.ioctl.in = Addr(low.data); del.args.ioctl.in_len = RTFS_PATH_BYTES;
    EXPECT_EQ(Run(fx, low, del), RTFAT_ENOENT);
    del.hidden = 1;
    EXPECT_EQ(Run(fx, low, del), RTFAT_OK);
    EXPECT_EQ(Run(fx, low, del), RTFAT_ENOENT);
    EXPECT_EQ(Run(fx, low, create), RTFAT_OK);  // the name is free now
    CopyPath(low.data, fx.prefix + "/riftwii.cln");
    EXPECT_TRUE(Run(fx, low, Open(Addr(low.data), 1)) >= static_cast<int>(RTFS_FD_BASE));
}

// Mistakes that only the comparison with the old engine (tests/reference)
// used to notice.
void TestSecondFileAndRenameOutside(Low& low) {
    Fixture fx;
    auto open_rw = [&](const std::string& name) {
        CopyPath(low.data, fx.prefix + "/" + name);
        return Run(fx, low, Open(Addr(low.data), 3));
    };
    const int banner = open_rw("banner.bin");
    const int writer = open_rw("other.dat");
    const int reader = open_rw("other.dat");
    EXPECT_TRUE(reader >= static_cast<int>(RTFS_FD_BASE));
    // A write to a file that was not opened first: the file's other
    // descriptor sees the new size, and the first file keeps its own.
    rtfs_ipc write{};
    write.command = RTFS_CMD_WRITE;
    write.fd = writer;
    write.args.readwrite.data = Addr(low.data + 3072);
    write.args.readwrite.length = 40;
    EXPECT_EQ(Run(fx, low, write), 40);
    auto size_of = [&](int fd) {
        auto* stats = reinterpret_cast<std::uint32_t*>(low.data + 2048);
        rtfs_ipc ipc{};
        ipc.command = RTFS_CMD_IOCTL;
        ipc.fd = fd;
        ipc.args.ioctl.request = RTFS_IOCTL_GETFILESTATS;
        ipc.args.ioctl.out = Addr(stats);
        ipc.args.ioctl.out_len = 8;
        EXPECT_EQ(Run(fx, low, ipc), RTFAT_OK);
        return stats[0];
    };
    EXPECT_EQ(size_of(reader), 40u);
    EXPECT_EQ(size_of(banner), 1061u);
    // One whole sector asked for: one is read, not the next one too.
    rtfs_ipc read{};
    read.command = RTFS_CMD_READ;
    read.fd = banner;
    read.args.readwrite.data = Addr(low.data + 3072);
    read.args.readwrite.length = 512;
    EXPECT_EQ(Run(fx, low, read), 512);
    EXPECT_EQ(low.request->fat.io_count, 1u);
    // A rename into or out of the save folder is refused here: IOS knows
    // only one of its two names. One wholly elsewhere is IOS's.
    const std::string elsewhere = "/tmp/other.dat";
    const struct { std::string from, to; std::uint32_t expected; } renames[] = {
        {fx.prefix + "/other.dat", elsewhere, RTFS_COMPLETE},
        {elsewhere, fx.prefix + "/other.dat", RTFS_COMPLETE},
        {elsewhere, "/tmp/moved.dat", RTFS_PASS_THROUGH},
    };
    for (const auto& item : renames) {
        CopyPath(low.data, item.from);
        CopyPath(low.data + RTFS_PATH_BYTES, item.to);
        rtfs_ipc rename{};
        rename.command = RTFS_CMD_IOCTL;
        rename.fd = 21;
        rename.args.ioctl.request = RTFS_IOCTL_RENAME;
        rename.args.ioctl.in = Addr(low.data);
        rename.args.ioctl.in_len = 2 * RTFS_PATH_BYTES;
        const int result = Run(fx, low, rename);
        EXPECT_EQ(low.request->classification, item.expected);
        if (item.expected == RTFS_COMPLETE) EXPECT_EQ(result, RTFAT_EINVAL);
    }
}

// Riivolution's "file" device over the card's root: a folder with one
// long-named file, as Pulsar keeps its settings.
struct RiivoFixture {
    static constexpr int kStepLimit = 100000;
    fatimg::Image image{512, 2, 0};
    Device dev{image};
    rtfat_volume volume{};
    rtfs_context fs{};
    fatimg::Bytes content;
    explicit RiivoFixture(bool enable = true) {
        content.resize(100);
        for (std::size_t i = 0; i < content.size(); ++i) content[i] = static_cast<std::uint8_t>(i * 5 + 1);
        image.write_data({21}, content);
        fatimg::Bytes root = fatimg::short_entry("PULSAR     ", 0x10, 20, 0);
        EXPECT_TRUE(image.write_dir({2}, root));
        fatimg::Bytes dir = fatimg::short_entry(".          ", 0x10, 20, 0);
        const fatimg::Bytes up = fatimg::short_entry("..         ", 0x10, 0, 0);
        dir.insert(dir.end(), up.begin(), up.end());
        const fatimg::Bytes settings =
            fatimg::lfn_entries(fatimg::ucs(u"Settings.pul"), "SETTIN~1PUL", 0x20, 21, static_cast<std::uint32_t>(content.size()));
        dir.insert(dir.end(), settings.begin(), settings.end());
        EXPECT_TRUE(image.write_dir({20}, dir));
        volume = volume_of(image, 2, 30);
        volume.root_cluster = 2;
        EXPECT_EQ(rtfs_init(&fs, &volume, "", -1), RTFAT_OK);
        if (enable) EXPECT_EQ(rtfs_enable_file_device(&fs), RTFAT_OK);
    }
};

// Buffers inside low.data: the path, a stats block, a name, a handle, file bytes.
struct RiivoBufs {
    std::uint8_t* path;
    std::uint8_t* stats;
    std::uint8_t* name;
    std::int32_t* handle;
    std::uint8_t* bytes;
    explicit RiivoBufs(Low& low)
        : path(low.data), stats(low.data + 512), name(low.data + 1024), handle(reinterpret_cast<std::int32_t*>(low.data + 2048)),
          bytes(low.data + 4096) {}
};

rtfs_ipc DeviceIoctl(RiivoBufs& b, std::uint32_t code, const std::string& path) {
    std::memset(b.path, 0, 256);
    std::memcpy(b.path, path.c_str(), path.size());
    rtfs_ipc ipc{};
    ipc.command = RTFS_CMD_IOCTL;
    ipc.fd = RTFS_RIIVO_FD;
    ipc.args.ioctl.request = code;
    ipc.args.ioctl.in = Addr(b.path);
    ipc.args.ioctl.in_len = static_cast<std::uint32_t>(path.size() + 1);
    ipc.args.ioctl.out = Addr(b.stats);
    ipc.args.ioctl.out_len = RTFS_RIIVO_STATS_BYTES;
    return ipc;
}

int OpenR(RiivoFixture& fx, Low& low, RiivoBufs& b, const std::string& path, std::uint32_t flags) {
    std::memset(b.path, 0, 256);
    std::memcpy(b.path, path.c_str(), path.size());
    return Run(fx, low, Open(Addr(b.path), flags));
}

int CloseR(RiivoFixture& fx, Low& low, int fd) {
    rtfs_ipc close{}; close.command = RTFS_CMD_CLOSE; close.fd = fd;
    return Run(fx, low, close);
}

// NEXTDIR on `handle` into b.name / b.stats.
int NextDir(RiivoFixture& fx, Low& low, RiivoBufs& b) {
    low.vec[0] = {Addr(b.handle), 4};
    low.vec[1] = {Addr(b.name), 1024};
    low.vec[2] = {Addr(b.stats), RTFS_RIIVO_STATS_BYTES};
    rtfs_ipc next{}; next.command = RTFS_CMD_IOCTLV; next.fd = RTFS_RIIVO_FD; next.args.ioctlv.request = RTFS_RIIVO_NEXTDIR;
    next.args.ioctlv.in_count = 1; next.args.ioctlv.out_count = 2; next.args.ioctlv.vectors = Addr(low.vec);
    return Run(fx, low, next);
}

void TestFileDeviceRead(Low& low) {
    RiivoFixture fx;
    RiivoBufs b(low);
    // The device itself.
    EXPECT_EQ(OpenR(fx, low, b, "file", 0), RTFS_RIIVO_FD);
    rtfs_ipc probe_open = Open(Addr(b.path), 0);
    rtfs_probe(&fx.fs, low.request, &probe_open);
    EXPECT_EQ(low.request->classification, RTFS_COMPLETE);
    EXPECT_EQ(low.request->result, RTFS_RIIVO_FD);
    EXPECT_EQ(CloseR(fx, low, RTFS_RIIVO_FD), RTFAT_OK);
    // A folder listed: the long name, its size, "." and ".." left out.
    *b.handle = Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_OPENDIR, "/pulsar"));
    EXPECT_TRUE(static_cast<std::uint32_t>(*b.handle) >= RTFS_DIR_BASE);
    EXPECT_EQ(NextDir(fx, low, b), RTFAT_OK);
    EXPECT_EQ(std::string(reinterpret_cast<char*>(b.name)), std::string("Settings.pul"));
    EXPECT_EQ(riftwii::be32(b.stats + 4), 21u);
    EXPECT_EQ(riftwii::be32(b.stats + 12), 100u);
    EXPECT_EQ(riftwii::be32(b.stats + 20), RTFS_RIIVO_MODE_FILE);
    EXPECT_EQ(NextDir(fx, low, b), RTFS_RIIVO_ERROR);
    EXPECT_EQ(NextDir(fx, low, b), RTFS_RIIVO_ERROR);  // stays at the end
    rtfs_ipc closedir = DeviceIoctl(b, RTFS_RIIVO_CLOSEDIR, "");
    closedir.args.ioctl.in = Addr(b.handle); closedir.args.ioctl.in_len = 4;
    EXPECT_EQ(Run(fx, low, closedir), RTFAT_OK);
    EXPECT_EQ(Run(fx, low, closedir), RTFS_RIIVO_ERROR);  // stale
    EXPECT_EQ(NextDir(fx, low, b), RTFS_RIIVO_ERROR);
    // The same folder by Riivolution's mount name; the root itself. A handle is
    // positive: compared unsigned, an error passed for one.
    EXPECT_TRUE(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_OPENDIR, "/mnt/sd/PULSAR/")) >= static_cast<int>(RTFS_DIR_BASE));
    EXPECT_TRUE(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_OPENDIR, "/")) >= static_cast<int>(RTFS_DIR_BASE));
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_OPENDIR, "/nothing")), RTFS_RIIVO_NOT_OPENED);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_OPENDIR, "/pulsar/settings.pul")), RTFS_RIIVO_NOT_OPENED);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_OPENDIR, "/pulsar/../pulsar")), RTFS_RIIVO_NOT_OPENED);
    // Stat.
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_STAT, "/pulsar")), RTFAT_OK);
    EXPECT_EQ(riftwii::be32(b.stats + 20), RTFS_RIIVO_MODE_DIR);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_STAT, "/pulsar//./settings.pul")), RTFAT_OK);
    EXPECT_EQ(riftwii::be32(b.stats + 12), 100u);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_STAT, "/pulsar/none")), RTFS_RIIVO_ERROR);
    // A file read, sought, told.
    const int fd = OpenR(fx, low, b, "file/pulsar/SETTINGS.PUL", 0);
    EXPECT_TRUE(fd >= static_cast<int>(RTFS_FD_BASE));
    rtfs_ipc read{}; read.command = RTFS_CMD_READ; read.fd = fd; read.args.readwrite.data = Addr(b.bytes); read.args.readwrite.length = 4000;
    EXPECT_EQ(Run(fx, low, read), 100);
    EXPECT_EQ(std::memcmp(b.bytes, fx.content.data(), 100), 0);
    rtfs_ipc seek{}; seek.command = RTFS_CMD_SEEK; seek.fd = fd; seek.args.seek.where = 0; seek.args.seek.whence = RTFS_SEEK_END;
    EXPECT_EQ(Run(fx, low, seek), 100);
    seek.args.seek.where = 7; seek.args.seek.whence = RTFS_SEEK_SET;
    EXPECT_EQ(Run(fx, low, seek), 7);
    seek.args.seek.where = 0; seek.args.seek.whence = RTFS_RIIVO_TELL;
    EXPECT_EQ(Run(fx, low, seek), 7);
    rtfs_ipc write{}; write.command = RTFS_CMD_WRITE; write.fd = fd; write.args.readwrite.data = Addr(b.bytes); write.args.readwrite.length = 1;
    EXPECT_EQ(Run(fx, low, write), RTFAT_EACCESS);  // opened for reading
    EXPECT_EQ(CloseR(fx, low, fd), RTFAT_OK);
    EXPECT_EQ(OpenR(fx, low, b, "file/pulsar/missing.pul", 2), RTFS_RIIVO_NOT_OPENED);
    EXPECT_EQ(OpenR(fx, low, b, "file/pulsar", 0), RTFS_RIIVO_NOT_OPENED);  // a folder
    // An open path longer than IOS's 64 bytes is refused, not cut short to
    // the file its first 64 bytes name; one ending at byte 63 is fine.
    const std::string sixty_four = "file/pulsar" + std::string(41, '/') + "settings.pul";
    EXPECT_EQ(sixty_four.size(), std::size_t(64));
    EXPECT_EQ(OpenR(fx, low, b, sixty_four + "XYZ", 0), RTFS_RIIVO_NOT_OPENED);
    EXPECT_EQ(OpenR(fx, low, b, sixty_four, 0), RTFS_RIIVO_NOT_OPENED);  // no room for the NUL
    const int short_fd = OpenR(fx, low, b, "file/pulsar" + std::string(40, '/') + "settings.pul", 0);
    EXPECT_TRUE(short_fd >= static_cast<int>(RTFS_FD_BASE));
    if (short_fd >= static_cast<int>(RTFS_FD_BASE)) EXPECT_EQ(CloseR(fx, low, short_fd), RTFAT_OK);
    // Unserved device calls fail rather than pass to IOS.
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, 0x31, "")), RTFS_RIIVO_ERROR);
    rtfs_ipc device_read = read; device_read.fd = RTFS_RIIVO_FD;
    EXPECT_EQ(Run(fx, low, device_read), RTFS_RIIVO_ERROR);
}

void TestFileDeviceWrite(Low& low) {
    RiivoFixture fx;
    RiivoBufs b(low);
    // A folder made: its "." and ".." on the card, then listed empty.
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEDIR, "/pulsar/Ghosts")), RTFAT_OK);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEDIR, "/pulsar/ghosts")), RTFS_RIIVO_ERROR);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_STAT, "/pulsar/Ghosts")), RTFAT_OK);
    const std::uint32_t ghosts = riftwii::be32(b.stats + 4);
    EXPECT_TRUE(ghosts >= 30u);
    EXPECT_EQ(riftwii::be32(b.stats + 20), RTFS_RIIVO_MODE_DIR);
    const std::uint8_t* g = fx.image.cluster(ghosts);
    EXPECT_EQ(std::memcmp(g, ".          ", 11), 0);
    EXPECT_EQ(g[11], 0x10u);
    EXPECT_EQ(g[26] | (g[27] << 8), static_cast<int>(ghosts));
    EXPECT_EQ(std::memcmp(g + 32, "..         ", 11), 0);
    EXPECT_EQ(g[32 + 26] | (g[32 + 27] << 8), 20);
    EXPECT_EQ(g[64], 0u);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEDIR, "/top")), RTFAT_OK);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_STAT, "/top")), RTFAT_OK);
    const std::uint8_t* t = fx.image.cluster(riftwii::be32(b.stats + 4));
    EXPECT_EQ(t[32 + 26] | (t[32 + 27] << 8), 0);  // ".." of a folder in the root
    *b.handle = Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_OPENDIR, "/pulsar/Ghosts"));
    EXPECT_EQ(NextDir(fx, low, b), RTFS_RIIVO_ERROR);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEDIR, "/nowhere/sub")), RTFS_RIIVO_ERROR);
    // A file created, then written across clusters and read back.
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEFILE, "/pulsar/Ghosts/1m23s456.rkg")), RTFAT_OK);
    int fd = OpenR(fx, low, b, "file/pulsar/Ghosts/1m23s456.rkg", 1);
    EXPECT_TRUE(fd >= static_cast<int>(RTFS_FD_BASE));
    for (int i = 0; i < 3000; ++i) b.bytes[i] = static_cast<std::uint8_t>(i * 13 + 7);
    rtfs_ipc write{}; write.command = RTFS_CMD_WRITE; write.fd = fd; write.args.readwrite.data = Addr(b.bytes); write.args.readwrite.length = 3000;
    EXPECT_EQ(Run(fx, low, write), 3000);
    rtfs_ipc read{}; read.command = RTFS_CMD_READ; read.fd = fd; read.args.readwrite.data = Addr(b.bytes + 3072); read.args.readwrite.length = 8;
    EXPECT_EQ(Run(fx, low, read), RTFAT_EACCESS);  // opened for writing
    EXPECT_EQ(CloseR(fx, low, fd), RTFAT_OK);
    // CREATEFILE leaves an existing file alone.
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEFILE, "/pulsar/Ghosts/1m23s456.rkg")), RTFAT_OK);
    fd = OpenR(fx, low, b, "file/pulsar/Ghosts/1m23s456.rkg", 2);
    std::memset(b.bytes + 3072, 0, 1000);
    read.fd = fd; read.args.readwrite.length = 1000;
    rtfs_ipc seek{}; seek.command = RTFS_CMD_SEEK; seek.fd = fd; seek.args.seek.where = 2000; seek.args.seek.whence = RTFS_SEEK_SET;
    EXPECT_EQ(Run(fx, low, seek), 2000);
    EXPECT_EQ(Run(fx, low, read), 1000);
    EXPECT_EQ(std::memcmp(b.bytes + 3072, b.bytes + 2000, 1000), 0);
    // Not deleted while open.
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_DELETE, "/pulsar/Ghosts/1m23s456.rkg")), RTFS_RIIVO_ERROR);
    EXPECT_EQ(CloseR(fx, low, fd), RTFAT_OK);
    // O_CREAT makes a missing file; O_EXCL refuses an existing one; O_APPEND writes at the end.
    EXPECT_EQ(OpenR(fx, low, b, "file/pulsar/new.bin", 1), RTFS_RIIVO_NOT_OPENED);
    fd = OpenR(fx, low, b, "file/pulsar/new.bin", 1 | RTFS_RIIVO_CREAT | RTFS_RIIVO_APPEND);
    EXPECT_TRUE(fd >= static_cast<int>(RTFS_FD_BASE));
    write.fd = fd; write.args.readwrite.length = 10;
    EXPECT_EQ(Run(fx, low, write), 10);
    seek.fd = fd; seek.args.seek.where = 0; seek.args.seek.whence = RTFS_SEEK_SET;
    EXPECT_EQ(Run(fx, low, seek), 0);
    EXPECT_EQ(Run(fx, low, write), 10);
    seek.args.seek.whence = RTFS_SEEK_END;
    EXPECT_EQ(Run(fx, low, seek), 20);
    EXPECT_EQ(CloseR(fx, low, fd), RTFAT_OK);
    EXPECT_EQ(OpenR(fx, low, b, "file/pulsar/new.bin", 1 | RTFS_RIIVO_CREAT | RTFS_RIIVO_EXCL), RTFS_RIIVO_NOT_OPENED);
    // O_TRUNC empties a file with data (NewerSMBW's replay recorder: 0x602),
    // but not while it is open.
    {
        const int other = OpenR(fx, low, b, "file/pulsar/new.bin", 0);
        EXPECT_TRUE(other >= static_cast<int>(RTFS_FD_BASE));
        EXPECT_EQ(OpenR(fx, low, b, "file/pulsar/new.bin", 2 | RTFS_RIIVO_CREAT | RTFS_RIIVO_TRUNC), RTFS_RIIVO_NOT_OPENED);
        if (other >= static_cast<int>(RTFS_FD_BASE)) EXPECT_EQ(CloseR(fx, low, other), RTFAT_OK);
    }
    fd = OpenR(fx, low, b, "file/pulsar/new.bin", 2 | RTFS_RIIVO_CREAT | RTFS_RIIVO_TRUNC);
    EXPECT_TRUE(fd >= static_cast<int>(RTFS_FD_BASE));
    seek.fd = fd; seek.args.seek.where = 0; seek.args.seek.whence = RTFS_SEEK_END;
    EXPECT_EQ(Run(fx, low, seek), 0);
    write.fd = fd; write.args.readwrite.length = 7;
    EXPECT_EQ(Run(fx, low, write), 7);
    EXPECT_EQ(CloseR(fx, low, fd), RTFAT_OK);
    fd = OpenR(fx, low, b, "file/pulsar/new.bin", 0);
    seek.fd = fd;
    EXPECT_EQ(Run(fx, low, seek), 7);
    EXPECT_EQ(CloseR(fx, low, fd), RTFAT_OK);
    // Delete.
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_DELETE, "/pulsar/new.bin")), RTFAT_OK);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_DELETE, "/pulsar/new.bin")), RTFS_RIIVO_ERROR);
    EXPECT_EQ(OpenR(fx, low, b, "file/pulsar/new.bin", 0), RTFS_RIIVO_NOT_OPENED);
    // A folder with a file in it stays (its file's clusters would be lost);
    // once empty it goes.
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_DELETE, "/pulsar/Ghosts")), RTFS_RIIVO_ERROR);
    fd = OpenR(fx, low, b, "file/pulsar/Ghosts/1m23s456.rkg", 2);
    EXPECT_TRUE(fd >= static_cast<int>(RTFS_FD_BASE));
    if (fd >= static_cast<int>(RTFS_FD_BASE)) EXPECT_EQ(CloseR(fx, low, fd), RTFAT_OK);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_DELETE, "/pulsar/Ghosts/1m23s456.rkg")), RTFAT_OK);
    // Empty, but still listed by the handle opened above: it stays, or its
    // freed cluster would go on being read and written (BUG-16). Closed, it goes.
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_DELETE, "/pulsar/Ghosts")), RTFS_RIIVO_ERROR);
    rtfs_ipc closedir = DeviceIoctl(b, RTFS_RIIVO_CLOSEDIR, "");
    closedir.args.ioctl.in = Addr(b.handle); closedir.args.ioctl.in_len = 4;
    EXPECT_EQ(Run(fx, low, closedir), RTFAT_OK);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_DELETE, "/pulsar/Ghosts")), RTFAT_OK);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_STAT, "/pulsar/Ghosts")), RTFS_RIIVO_ERROR);
}

#ifdef RTFS_OWN_FOLDERS
// RiftWii's own folders are read through the device but not changed; the
// folders beside them are written as ever. (Not in the transcript: the old
// engine wrote there too.)
void TestFileDeviceOwnFolders(Low& low) {
    RiivoFixture fx;
    RiivoBufs b(low);
    std::FILE* const transcript = fs_trace::output;
    const std::uint64_t transfers = fs_trace::transfers;
    fs_trace::output = nullptr;
    const auto cluster_of = [&](const char* path) {
        EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_STAT, path)), RTFAT_OK);
        return riftwii::be32(b.stats + 4);
    };
    for (const char* folder : {"/apps", "/apps/riftwii", "/apps/riftwii/plugins", "/apps/other", "/riftwii", "/riftwii2"})
        EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEDIR, folder)), RTFAT_OK);
    for (const char* file : {"/apps/riftwii/boot.dol", "/apps/riftwii/plugins/a.rwp", "/riftwii/settings.txt"})
        EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEFILE, file)), RTFAT_OK);
    fx.fs.own_folders[0] = cluster_of("/apps/riftwii");
    fx.fs.own_folders[1] = cluster_of("/riftwii");

    const fatimg::Bytes before = fx.dev.image.bytes;
    // Whichever way the path is written.
    for (const std::string& file : {std::string("/apps/riftwii/boot.dol"), std::string("/mnt/sd/APPS//RiftWii/./Boot.dol"),
                                    std::string("/apps/riftwii/plugins/a.rwp"), std::string("/riftwii/settings.txt")}) {
        for (const std::uint32_t flags : {1u, 2u, 1u | RTFS_RIIVO_APPEND, 2u | RTFS_RIIVO_CREAT | RTFS_RIIVO_TRUNC,
                                          0u | RTFS_RIIVO_CREAT, 0u | RTFS_RIIVO_TRUNC})
            EXPECT_EQ(OpenR(fx, low, b, "file" + file, flags), RTFS_RIIVO_NOT_OPENED);
        EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_DELETE, file)), RTFS_RIIVO_ERROR);
        EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_STAT, file)), RTFAT_OK);
        const int fd = OpenR(fx, low, b, "file" + file, 0);
        EXPECT_TRUE(fd >= static_cast<int>(RTFS_FD_BASE));
        if (fd >= static_cast<int>(RTFS_FD_BASE)) EXPECT_EQ(CloseR(fx, low, fd), RTFAT_OK);
    }
    EXPECT_EQ(OpenR(fx, low, b, "file/riftwii/new.txt", 1 | RTFS_RIIVO_CREAT), RTFS_RIIVO_NOT_OPENED);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEFILE, "/riftwii/new.txt")), RTFS_RIIVO_ERROR);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEDIR, "/apps/riftwii/new")), RTFS_RIIVO_ERROR);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_DELETE, "/riftwii")), RTFS_RIIVO_ERROR);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_DELETE, "/apps/riftwii/plugins")), RTFS_RIIVO_ERROR);
    EXPECT_TRUE(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_OPENDIR, "/riftwii")) >= static_cast<int>(RTFS_DIR_BASE));
    // Reads in the slot an open for writing elsewhere has just used: its
    // flags don't count for them.
    for (const std::uint32_t code : {RTFS_RIIVO_STAT, RTFS_RIIVO_OPENDIR}) {
        for (const char* folder : {"/riftwii", "/apps/riftwii/plugins"}) {
            const std::uint32_t flags = 2u | RTFS_RIIVO_CREAT;
            const int fd = OpenR(fx, low, b, "file/pulsar/Settings.pul", flags);
            EXPECT_TRUE(fd >= static_cast<int>(RTFS_FD_BASE));
            EXPECT_EQ(low.request->flags, flags);  // still there for the next request
            const int result = RunInSameSlot(fx, low, DeviceIoctl(b, code, folder));
            if (code == RTFS_RIIVO_STAT) {
                EXPECT_EQ(result, RTFAT_OK);
            } else {
                EXPECT_TRUE(static_cast<std::uint32_t>(result) >= RTFS_DIR_BASE &&
                            static_cast<std::uint32_t>(result) < RTFS_FD_BASE);
                *b.handle = result;
                rtfs_ipc closedir = DeviceIoctl(b, RTFS_RIIVO_CLOSEDIR, "");
                closedir.args.ioctl.in = Addr(b.handle);
                closedir.args.ioctl.in_len = 4;
                EXPECT_EQ(Run(fx, low, closedir), RTFAT_OK);
            }
            if (fd >= static_cast<int>(RTFS_FD_BASE)) EXPECT_EQ(CloseR(fx, low, fd), RTFAT_OK);
        }
    }
    EXPECT_TRUE(fx.dev.image.bytes == before);
    // Its neighbours, and a folder of the same name elsewhere.
    for (const char* file : {"/apps/other/a.bin", "/riftwii2/a.bin", "/apps/a.bin"})
        EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEFILE, file)), RTFAT_OK);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEDIR, "/pulsar/riftwii")), RTFAT_OK);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEFILE, "/pulsar/riftwii/a.bin")), RTFAT_OK);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_DELETE, "/pulsar/riftwii/a.bin")), RTFAT_OK);
    fs_trace::transfers = transfers;
    fs_trace::output = transcript;
}
#endif

// A listing that runs over sectors and clusters (the folder grows as
// files are made in it), resumed call by call from the cursor.
void TestFileDeviceLongListing(Low& low) {
    RiivoFixture fx;
    RiivoBufs b(low);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEDIR, "/pulsar/Ghosts")), RTFAT_OK);
    const int kFiles = 40;
    for (int i = 0; i < kFiles; ++i) {
        char name[64];
        std::snprintf(name, sizeof(name), "/pulsar/Ghosts/ghost_long_name_%02d.rkg", i);
        EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEFILE, name)), RTFAT_OK);
    }
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEDIR, "/pulsar/Ghosts/150cc")), RTFAT_OK);
    *b.handle = Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_OPENDIR, "/pulsar/Ghosts"));
    bool seen[kFiles] = {};
    int files = 0, dirs = 0;
    for (int guard = 0; guard < 100 && NextDir(fx, low, b) == RTFAT_OK; ++guard) {
        const std::string name(reinterpret_cast<char*>(b.name));
        if (riftwii::be32(b.stats + 20) == RTFS_RIIVO_MODE_DIR) {
            EXPECT_EQ(name, std::string("150cc"));
            ++dirs;
            continue;
        }
        int n = -1;
        if (std::sscanf(name.c_str(), "ghost_long_name_%d.rkg", &n) == 1 && n >= 0 && n < kFiles && !seen[n]) {
            seen[n] = true;
            ++files;
        } else {
            std::cerr << "unexpected entry " << name << std::endl;
            ++g_failures;
        }
    }
    EXPECT_EQ(files, kFiles);
    EXPECT_EQ(dirs, 1);
}

#ifndef RTFAT_REFERENCE
// Folders and files with spaces in their names, as packs have them. The
// reference engine refuses them, so this runs with the transcript paused.
void TestFileDeviceSpaces(Low& low) {
    std::FILE* const transcript = fs_trace::output;
    const std::uint64_t transfers = fs_trace::transfers;
    fs_trace::output = nullptr;
    RiivoFixture fx;
    RiivoBufs b(low);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEDIR, "/pulsar/My Pack")), RTFAT_OK);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_STAT, "/pulsar/my pack")), RTFAT_OK);
    EXPECT_EQ(riftwii::be32(b.stats + 20), RTFS_RIIVO_MODE_DIR);
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEFILE, "/pulsar/My Pack/Save File 1.bin")), RTFAT_OK);
    // Written, closed, opened again and read back.
    int fd = OpenR(fx, low, b, "file/pulsar/My Pack/Save File 1.bin", 2);
    EXPECT_TRUE(fd >= static_cast<int>(RTFS_FD_BASE));
    for (int i = 0; i < 40; ++i) b.bytes[i] = static_cast<std::uint8_t>(i * 3);
    rtfs_ipc write{};
    write.command = RTFS_CMD_WRITE;
    write.fd = fd;
    write.args.readwrite.data = Addr(b.bytes);
    write.args.readwrite.length = 40;
    EXPECT_EQ(Run(fx, low, write), 40);
    EXPECT_EQ(CloseR(fx, low, fd), RTFAT_OK);
    std::memset(b.bytes, 0, 40);
    fd = OpenR(fx, low, b, "file/pulsar/My Pack/Save File 1.bin", 0);
    EXPECT_TRUE(fd >= static_cast<int>(RTFS_FD_BASE));
    rtfs_ipc read = write;
    read.command = RTFS_CMD_READ;
    read.fd = fd;
    EXPECT_EQ(Run(fx, low, read), 40);
    EXPECT_EQ(b.bytes[39], 117);
    EXPECT_EQ(CloseR(fx, low, fd), RTFAT_OK);
    // The listing gives the name back as it was written.
    *b.handle = Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_OPENDIR, "/pulsar/My Pack"));
    EXPECT_EQ(NextDir(fx, low, b), RTFAT_OK);
    EXPECT_EQ(std::string(reinterpret_cast<char*>(b.name)), std::string("Save File 1.bin"));
    // A name that ends in a space is one a PC could not keep.
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_CREATEDIR, "/pulsar/ends ")), RTFS_RIIVO_ERROR);
    fs_trace::output = transcript;
    fs_trace::transfers = transfers;
}
#endif

// Every folder handle there is can be open at once, one more is refused, and
// a closed one is free again.
void TestFileDeviceOpenFolders(Low& low) {
    RiivoFixture fx;
    RiivoBufs b(low);
    std::int32_t handles[RTFS_MAX_DIRS];
    for (std::int32_t& handle : handles) {
        handle = Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_OPENDIR, "/pulsar"));
        EXPECT_TRUE(handle >= static_cast<int>(RTFS_DIR_BASE));
    }
    EXPECT_EQ(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_OPENDIR, "/pulsar")), RTFS_RIIVO_NOT_OPENED);
    *b.handle = handles[0];
    rtfs_ipc closedir = DeviceIoctl(b, RTFS_RIIVO_CLOSEDIR, "");
    closedir.args.ioctl.in = Addr(b.handle);
    closedir.args.ioctl.in_len = 4;
    EXPECT_EQ(Run(fx, low, closedir), RTFAT_OK);
    EXPECT_TRUE(Run(fx, low, DeviceIoctl(b, RTFS_RIIVO_OPENDIR, "/pulsar")) >= static_cast<int>(RTFS_DIR_BASE));
}

// Off unless the loader turns it on: "file" is then someone else's.
void TestFileDeviceOff(Low& low) {
    RiivoFixture fx(false);
    RiivoBufs b(low);
    std::memcpy(b.path, "file", 5);
    rtfs_ipc open = Open(Addr(b.path), 0);
    Begin(&fx.fs, low.request, &open);
    EXPECT_EQ(low.request->classification, RTFS_PASS_THROUGH);
    rtfs_ipc ioctl = DeviceIoctl(b, RTFS_RIIVO_OPENDIR, "/pulsar");
    Begin(&fx.fs, low.request, &ioctl);
    EXPECT_EQ(low.request->classification, RTFS_COMPLETE);  // a fake-range fd that is no file
    EXPECT_EQ(low.request->result, RTFAT_EINVAL);
    // And with no save directory, ISFS paths are never ours.
    std::memcpy(b.path, "/title/00010000/524d4345/data/x", 32);
    rtfs_ipc isfs = Open(Addr(b.path), 1);
    Begin(&fx.fs, low.request, &isfs);
    EXPECT_EQ(low.request->classification, RTFS_PASS_THROUGH);
    rtfat_volume bad = fx.volume;
    bad.root_cluster = 0;
    rtfs_context other{};
    EXPECT_EQ(rtfs_init(&other, &bad, "", -1), RTFAT_OK);
    EXPECT_EQ(rtfs_enable_file_device(&other), RTFAT_EINVAL);
}

// Classify all IPC families with malformed lengths, stale handles, both
// device modes and a busy engine. No probe has any sector storage.
static void TestProbeMatrix(Low& low) {
    Fixture fx;
    fx.fs.volume.root_cluster = 2;
    const std::string paths[] = {
        "", "/dev/fs", "file", "file/", "file/../escape", "file/./folder//name",
        "/mnt/sd", "/outside/file", fx.prefix, fx.prefix + "/banner.bin",
        fx.prefix + "/bad/name", fx.prefix + "/..", fx.prefix + "/bad name",
        std::string(63, 'x'), std::string(64, 'x'), std::string(256, 'x')
    };
    const std::uint32_t lengths[] = {0, 4, 63, 64, 76, 128, 256};
    const std::int32_t descriptors[] = {-1, 4, 22, RTFS_RIIVO_FD,
        static_cast<std::int32_t>(RTFS_FD_BASE + RTFS_MAX_FDS),
        static_cast<std::int32_t>(RTFS_FD_BASE + 2 * RTFS_MAX_FDS)};
    auto probe = [&](const rtfs_ipc& ipc) {
        const rtfs_context before = fx.fs;
        std::uint8_t data_before[Low::kData];
        std::memcpy(data_before, low.data, sizeof(data_before));
        const rtfs_attr_block attr_before = *low.attr;
        rtfs_request request{};
        rtfs_probe(&fx.fs, &request, &ipc);
        EXPECT_TRUE(std::memcmp(&before, &fx.fs, sizeof(before)) == 0);
        EXPECT_TRUE(std::memcmp(data_before, low.data, sizeof(data_before)) == 0);
        EXPECT_TRUE(std::memcmp(&attr_before, low.attr, sizeof(attr_before)) == 0);
        fs_trace::Value(request.classification);
        fs_trace::Value(request.result);
        fs_trace::Value(request.callback);
        fs_trace::Value(request.user_data);
    };
    for (std::uint32_t mode = 0; mode < 4; ++mode) {
        fx.fs.file_device = mode & 1;
        fx.fs.busy = mode >> 1;
        fx.fs.fs_fd = (mode & 1) ? 22 : -1;
        fx.fs.files[0].in_use = 1;
        fx.fs.files[0].mode = 3;
        fx.fs.files[0].fat.size = 512;
        fx.fs.files[0].fat.position = 20;
        fx.fs.dirs[0].in_use = 1;
        for (const auto& path : paths) {
            std::memset(low.data, 0, Low::kData);
            std::memcpy(low.data, path.data(), path.size());
            std::memset(low.attr, 0, sizeof(*low.attr));
            std::memcpy(low.attr->filepath, path.data(), std::min<std::size_t>(path.size(), RTFS_PATH_BYTES));
            for (std::uint32_t i = 0; i < 4; ++i) {
                low.vec[i].data = Addr(low.data + i * 1024);
                low.vec[i].len = i == 0 ? RTFS_PATH_BYTES : 256;
            }
            *reinterpret_cast<std::uint32_t*>(low.data + 1024) = RTFS_DIR_BASE + RTFS_MAX_DIRS;
            for (auto fd : descriptors) {
                for (auto length : lengths) {
                    rtfs_ipc ipc{};
                    ipc.fd = fd;
                    ipc.callback = 123;
                    ipc.user_data = 456;
                    for (std::uint32_t command = RTFS_CMD_OPEN; command <= RTFS_CMD_SEEK; ++command) {
                        ipc.command = command;
                        ipc.args.open.path = Addr(low.data);
                        ipc.args.open.mode = length;
                        probe(ipc);
                    }
                    for (std::uint32_t code = 0; code <= RTFS_RIIVO_CLOSEDIR + 1; ++code) {
                        ipc.command = RTFS_CMD_IOCTL;
                        ipc.args.ioctl.request = code;
                        ipc.args.ioctl.in = (code == RTFS_IOCTL_CREATEDIR || code == RTFS_IOCTL_CREATEFILE ||
                            code == RTFS_IOCTL_SETATTR) ? Addr(low.attr) : Addr(low.data);
                        ipc.args.ioctl.in_len = length;
                        ipc.args.ioctl.out = Addr(low.data + 2048);
                        ipc.args.ioctl.out_len = length;
                        probe(ipc);
                        ipc.command = RTFS_CMD_IOCTLV;
                        ipc.args.ioctlv.request = code;
                        ipc.args.ioctlv.vectors = Addr(low.vec);
                        ipc.args.ioctlv.in_count = length == 4 ? 2 : 1;
                        ipc.args.ioctlv.out_count = length == 4 ? 2 : length == 0 ? 0 : 1;
                        probe(ipc);
                    }
                }
            }
        }
    }
}

int main(int argc, char** argv) {
    fs_trace::Open(argc, argv);
    Low low;
    if (!low.base) { std::cerr << "no memory below 4 GiB; skipping rtfs tests" << std::endl; return 77; }
    TestOpenReadSeekAndPass(low);
    TestModesStaleAndBusy(low);
    TestWritePersists(low);
    TestWriteRetryPersists(low);
    TestIoctlsAndDirectory(low);
    TestStatsRenameDeleteAndFailure(low);
    TestOpenFiles(low);
    TestSecondFileAndRenameOutside(low);
    TestProbeAndFsFd(low);
    TestProbeMatrix(low);
    TestHiddenMarker(low);
    TestFileDeviceRead(low);
    TestFileDeviceWrite(low);
#ifdef RTFS_OWN_FOLDERS
    TestFileDeviceOwnFolders(low);
#endif
    TestFileDeviceLongListing(low);
    TestFileDeviceOpenFolders(low);
#ifndef RTFAT_REFERENCE
    TestFileDeviceSpaces(low);
#endif
    TestFileDeviceOff(low);
    if (g_failures == 0) std::cout << "rtfs tests passed" << std::endl;
    fs_trace::Close();
    return g_failures == 0 ? 0 : 1;
}
