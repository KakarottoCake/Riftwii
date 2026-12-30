// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <dirent.h>
#include <fat.h>
#include <gccore.h>
#include <ogc/isfs.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "d2xsave.hpp"
#include "i18n.hpp"
#include "log.hpp"
#include "nandpermissions.hpp"
#include "nanduse.hpp"
#include "netmiis.hpp"
#include "netsavepack.hpp"
#include "netsock.hpp"
#include "netwire.hpp"
#include "progress.hpp"
#include "stash.hpp"
#include "wiinethook.hpp"

namespace riftwii::wii {

// Like the CTGP-R plan, the launch objects belong to the DOL. Both sides
// are built together; only plain function pointers cross the plugin table.
struct WiinetServices {
    decltype(&logf) logf_fn;
    decltype(&ProgressNote) ProgressNote_fn;
    // ProgressStage's translated form (stage, its English, percent).
    void (*ProgressStage_fn)(const char*, const char*, int);
    decltype(&NetStart) NetStart_fn;
    decltype(&RoomSend) RoomSend_fn;
    decltype(&RoomOpenWays) RoomOpenWays_fn;
    decltype(&TakeGameLink) TakeGameLink_fn;
    decltype(&log_port_map) log_port_map_fn;
    decltype(&if_configex) if_configex_fn;
    decltype(&net_gethostip) net_gethostip_fn;
    decltype(&net_socket) net_socket_fn;
    decltype(&net_bind) net_bind_fn;
    decltype(&net_fcntl) net_fcntl_fn;
    decltype(&net_close) net_close_fn;
    decltype(&net_recvfrom) net_recvfrom_fn;
    decltype(&usleep) usleep_fn;
    decltype(&stash::GetLaunchBlob) GetLaunchBlob_fn;
    const char* (*translate)(const char*);
    std::string (*format)(const char*, std::initializer_list<std::string>);
    s32 (*receive)(s32, void*, s32, u32, sockaddr*, socklen_t*);
    PortMapResult (*map)(PortMap&, u32, u32, u16);
    // Step 2: save packing/unpacking and shared Miis (netsavepack.cpp, netmiis.cpp).
    int* (*errno_fn)();
    int (*ferror_fn)(std::FILE*);
    DIR* (*opendir_fn)(const char*);
    struct dirent* (*readdir_fn)(DIR*);
    int (*closedir_fn)(DIR*);
    int (*unlink_fn)(const char*);
    int (*rmdir_fn)(const char*);
    int (*rename_fn)(const char*, const char*);
    int (*statvfs_fn)(const char*, struct statvfs*);
    int (*fat_get_attr_fn)(const char*);
    decltype(&NandOpen) nand_open_fn;
    decltype(&NandClose) nand_close_fn;
    decltype(&open_nand_permissions) nand_perm_open_fn;
    decltype(&close_nand_permissions) nand_perm_close_fn;
    decltype(&ReadNandSaveFile) read_nand_save_file_fn;
    decltype(&ListNandSaveFolder) list_nand_save_folder_fn;
    decltype(&ListNandSaveFolderStrict) list_nand_save_folder_strict_fn;
    decltype(&ISFS_CreateDir) isfs_create_dir_fn;
    decltype(&ISFS_CreateFile) isfs_create_file_fn;
    decltype(&ISFS_Open) isfs_open_fn;
    decltype(&ISFS_Write) isfs_write_fn;
    decltype(&ISFS_Close) isfs_close_fn;
};

enum class WiinetAction : std::uint32_t {
    Parse,
    Open,
    Send,
    Receive,
    Plan,
    Install,
    Confirm,
    TvShape,
    Video,
    PackSdSave,
    PackNandSave,
    UnpackNetSave,
    CopyNetSaveInto,
    ReadOwnMiis,
    ReadSharedMiis,
    WriteSharedMiis,
    EmptySave,
    SharedJoin,
    SharedSplit,
};

struct WiinetRequest {
    std::uint32_t size = sizeof(WiinetRequest);
    std::uint32_t layout = 0;
    WiinetAction action = WiinetAction::Parse;
    const WiinetServices* services = nullptr;
    std::string* error = nullptr;
    const std::string* text = nullptr;
    WiinetConfig* config = nullptr;
    const NetPackCheck* packs = nullptr;
    WiinetSession* session = nullptr;
    const std::vector<u8>* save = nullptr;
    std::vector<u8>* copy = nullptr;
    std::vector<u8>* bundle = nullptr;
    HostSaveNote note{};
    const DolHeader* dol = nullptr;
    u32 arena1_hi = 0;
    u32 mem1_floor = 0;
    u32 arena2_lo = 0;
    const WiinetSession* peers = nullptr;
    u32 ioctl = 0;
    u32 ioctlv = 0;
    const WiinetIos* ios = nullptr;
    const Fst* fst = nullptr;
    const std::vector<MemoryPatch>* patches = nullptr;
    const std::string* game = nullptr;
    WiinetHook* hook = nullptr;
    const BlobHookPlacement* placement = nullptr;
    CodeLedger* ledger = nullptr;
    u8 policy = 0;
    bool wide = false;
    u8* bytes = nullptr;
    const u8* const_bytes = nullptr;
    std::size_t length = 0;
    unsigned patched = 0;
    // Step 2: save/Mii fields.
    const std::string* dir = nullptr;
    const std::string* folder = nullptr;
    std::uint64_t title_id = 0;
    const std::vector<u8>* miis = nullptr;
    unsigned mii_count = 0;
    const u8* split_miis = nullptr;
    std::size_t split_miis_size = 0;
    const u8* split_save = nullptr;
    std::size_t split_save_size = 0;
};

constexpr std::uint32_t wiinet_request_layout() {
    return static_cast<std::uint32_t>(sizeof(WiinetRequest) + 0x100u * sizeof(WiinetConfig) +
                                      0x10000u * sizeof(WiinetSession) + 0x1000000u * sizeof(WiinetHook)) ^
           static_cast<std::uint32_t>(sizeof(std::string) << 4) ^
           static_cast<std::uint32_t>(sizeof(WiinetServices) << 12) ^
           static_cast<std::uint32_t>(sizeof(CodeLedger) << 20);
}

extern const WiinetServices* wiinet_services;

}  // namespace riftwii::wii
