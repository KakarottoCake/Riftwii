// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netmiis.hpp"

#include <gccore.h>
#include <ogc/isfs.h>

#include <algorithm>
#include <cstring>

#include "d2xsave.hpp"
#include "log.hpp"
#include "nandpermissions.hpp"
#include "nanduse.hpp"
#include "riftwii/miidb.hpp"

namespace riftwii::wii {
namespace {

bool read_file(const char* path, std::vector<std::uint8_t>& bytes, std::string& why) {
    if (NandOpen() < 0) {
        why = "the NAND could not be opened";
        return false;
    }
    bool read = false;
    {
        NandPermissionSession permissions("Netplay Miis");
        read = ReadNandSaveFile(path, bytes, permissions.IsOpen(), why);
    }
    NandClose();
    return read;
}

s32 write_file(const std::vector<std::uint8_t>& bytes) {
    // Readable and writable by the game, whichever it is.
    ISFS_CreateDir("/shared2/riftwii", 0, 3, 3, 3);
    ISFS_CreateFile(kSharedMiiPath, 0, 3, 3, 3);
    const s32 fd = ISFS_Open(kSharedMiiPath, ISFS_OPEN_WRITE);
    if (fd < 0) return fd;
    static std::uint8_t chunk[4096] ATTRIBUTE_ALIGN(32);
    s32 result = 0;
    for (std::size_t at = 0; at < bytes.size() && result >= 0; at += sizeof(chunk)) {
        const std::size_t length = std::min(sizeof(chunk), bytes.size() - at);
        std::memcpy(chunk, bytes.data() + at, length);
        const s32 wrote = ISFS_Write(fd, chunk, length);
        if (wrote != static_cast<s32>(length)) result = wrote < 0 ? wrote : -1;
    }
    const s32 closed = ISFS_Close(fd);
    return result < 0 ? result : closed;
}

}  // namespace

std::vector<std::uint8_t> ReadOwnMiis() {
    std::vector<std::uint8_t> db;
    std::string why;
    if (!read_file(kMiiDbPath, db, why) || !mii_db_valid(db, why)) {
        logf("Netplay Miis: this Wii has none to share (%s)\n", why.c_str());
        db.clear();
    }
    return mii_list_pack(db);
}

std::vector<std::uint8_t> ReadSharedMiis() {
    std::vector<std::uint8_t> db;
    std::string why;
    if (!read_file(kSharedMiiPath, db, why) || !mii_db_valid(db, why)) return {};
    return mii_list_pack(db);
}

bool WriteSharedMiis(const std::uint8_t* list, std::size_t size, unsigned& count, std::string& error) {
    std::vector<std::uint8_t> db;
    if (!mii_list_build(list, size, db, error)) return false;
    count = list[0];
    std::vector<std::uint8_t> now;
    std::string why;
    if (read_file(kSharedMiiPath, now, why) && now == db) return true;
    if (NandOpen() < 0) {
        error = "the NAND could not be opened";
        return false;
    }
    const s32 result = write_file(db);
    NandClose();
    if (result < 0) {
        error = "the Miis could not be written to the Wii (error " + std::to_string(result) + ")";
        return false;
    }
    return true;
}

}  // namespace riftwii::wii
