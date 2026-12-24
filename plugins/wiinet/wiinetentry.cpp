// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "wiinetplugin.hpp"

#include <cstdarg>

#include "riftwii/netplaysave.hpp"
#include "rwpruntime.hpp"

namespace riftwii::wii {

const WiinetServices* wiinet_services = nullptr;

const char* tr(const char* english) { return wiinet_services->translate(english); }

std::string tr(const char* english, std::initializer_list<std::string> args) {
    return wiinet_services->format(english, args);
}

// Forward logf(...) from moved wii/ sources (netsavepack.cpp, netmiis.cpp)
// straight to the loader's log via rwp_host's format + log_text.
void logf(const char* format, ...) {
    char buffer[512];
    va_list args;
    va_start(args, format);
    riftwii::plugin::host().format(buffer, sizeof(buffer), format, args);
    va_end(args);
    riftwii::plugin::host().log_text(buffer);
}

s32 NandOpen() { return wiinet_services->nand_open_fn(); }
void NandClose() { wiinet_services->nand_close_fn(); }
bool open_nand_permissions(const char* who) { return wiinet_services->nand_perm_open_fn(who); }
void close_nand_permissions(const char* who) { wiinet_services->nand_perm_close_fn(who); }

bool ReadNandSaveFile(const std::string& path, std::vector<std::uint8_t>& out, bool permissions_open,
                      std::string& why) {
    return wiinet_services->read_nand_save_file_fn(path, out, permissions_open, why);
}

NandList ListNandSaveFolder(const std::string& path, std::vector<std::string>& names, std::uint32_t& count) {
    return wiinet_services->list_nand_save_folder_fn(path, names, count);
}

NandList ListNandSaveFolderStrict(const std::string& path, std::vector<std::string>& names, std::uint32_t& count,
                                  std::int32_t& error) {
    return wiinet_services->list_nand_save_folder_strict_fn(path, names, count, error);
}

namespace {

constexpr std::uint32_t kWiinetPluginVersion = 1;

// Keep the operation below the runtime's escape point. The DOL owns the
// session, so a failed operation can still be followed by close_wiinet_session.
__attribute__((noinline)) bool run(WiinetRequest& request) {
    auto& error = *request.error;
    switch (request.action) {
    case WiinetAction::Parse:
        return parse_wiinet_config(*request.text, *request.config, error);
    case WiinetAction::Open:
        return open_wiinet_session(*request.config, *request.packs, *request.session, error);
    case WiinetAction::Send:
        return send_wiinet_save(*request.session, *request.save, request.note, error);
    case WiinetAction::Receive:
        return receive_wiinet_save(*request.session, std::move(*request.copy), *request.bundle, error);
    case WiinetAction::Plan:
        return plan_wiinet_hook(*request.dol, request.arena1_hi, request.mem1_floor, request.arena2_lo,
                                *request.peers, request.ioctl, request.ioctlv, *request.ios, *request.fst,
                                *request.patches, *request.game, *request.hook, error, *request.placement);
    case WiinetAction::Install:
        return install_wiinet_hook(*request.hook, *request.ledger, error);
    case WiinetAction::Confirm:
        return confirm_wiinet_policy(*request.session, request.policy, error);
    case WiinetAction::TvShape:
        note_host_tv_shape(request.wide);
        return true;
    case WiinetAction::Video:
        request.patched = patch_motion_plus_video_seen(request.bytes, request.length);
        return true;
    case WiinetAction::PackSdSave:
        return PackSdSave(*request.dir, *request.bundle, error);
    case WiinetAction::PackNandSave:
        return PackNandSave(request.title_id, *request.bundle, error);
    case WiinetAction::UnpackNetSave:
        return UnpackNetSave(request.const_bytes, request.length, *request.folder, *request.dir, error);
    case WiinetAction::CopyNetSaveInto:
        return CopyNetSaveInto(request.const_bytes, request.length, *request.dir, error);
    case WiinetAction::ReadOwnMiis:
        *request.bundle = ReadOwnMiis();
        return true;
    case WiinetAction::ReadSharedMiis:
        *request.bundle = ReadSharedMiis();
        return true;
    case WiinetAction::WriteSharedMiis:
        return WriteSharedMiis(request.const_bytes, request.length, request.mii_count, error);
    case WiinetAction::EmptySave: {
        NetSaveWriter none;
        *request.bundle = none.finish();
        return true;
    }
    case WiinetAction::SharedJoin:
        *request.bundle = net_shared_join(*request.miis, *request.save);
        return true;
    case WiinetAction::SharedSplit: {
        NetShared shared;
        if (!net_shared_split(request.const_bytes, request.length, shared)) return false;
        request.split_miis = shared.miis;
        request.split_miis_size = shared.miis_size;
        request.split_save = shared.save;
        request.split_save_size = shared.save_size;
        return true;
    }
    }
    return false;
}

int32_t launch(const void* raw, uint32_t bytes) {
    if (!raw || bytes != sizeof(WiinetRequest)) return RWP_LAUNCH_FAILED;
    auto& request = *static_cast<WiinetRequest*>(const_cast<void*>(raw));
    if (request.size != sizeof(WiinetRequest) || request.layout != wiinet_request_layout()) {
        riftwii::plugin::host().log("refused the request: size or layout mismatch");
        return RWP_LAUNCH_FAILED;
    }
    if (!request.services || !request.error) return RWP_LAUNCH_FAILED;
    wiinet_services = request.services;
    if (__builtin_setjmp(riftwii::plugin::escape_buffer()) != 0) {
        const auto failure = riftwii::plugin::escape_taken();
        wiinet_services->logf_fn("Wii netplay: off: %s\n", failure.why ? failure.why : "no reason given");
        return failure.result;
    }
    riftwii::plugin::arm_escape();
    const bool ok = run(request);
    riftwii::plugin::disarm_escape();
    return ok ? RWP_LAUNCH_DONE : RWP_LAUNCH_FAILED;
}

}  // namespace
}  // namespace riftwii::wii

extern "C" {

int* __errno(void) { return riftwii::wii::wiinet_services->errno_fn(); }
int ferror(FILE* f) { return riftwii::wii::wiinet_services->ferror_fn(f); }
DIR* opendir(const char* path) { return riftwii::wii::wiinet_services->opendir_fn(path); }
struct dirent* readdir(DIR* dir) { return riftwii::wii::wiinet_services->readdir_fn(dir); }
int closedir(DIR* dir) { return riftwii::wii::wiinet_services->closedir_fn(dir); }
int unlink(const char* path) { return riftwii::wii::wiinet_services->unlink_fn(path); }
int rmdir(const char* path) { return riftwii::wii::wiinet_services->rmdir_fn(path); }
int rename(const char* from, const char* to) { return riftwii::wii::wiinet_services->rename_fn(from, to); }
int statvfs(const char* path, struct statvfs* out) { return riftwii::wii::wiinet_services->statvfs_fn(path, out); }
int FAT_getAttr(const char* path) { return riftwii::wii::wiinet_services->fat_get_attr_fn(path); }

s32 ISFS_CreateDir(const char* filepath, u8 attributes, u8 owner_perm, u8 group_perm, u8 other_perm) {
    return riftwii::wii::wiinet_services->isfs_create_dir_fn(filepath, attributes, owner_perm, group_perm, other_perm);
}
s32 ISFS_CreateFile(const char* filepath, u8 attributes, u8 owner_perm, u8 group_perm, u8 other_perm) {
    return riftwii::wii::wiinet_services->isfs_create_file_fn(filepath, attributes, owner_perm, group_perm, other_perm);
}
s32 ISFS_Open(const char* filepath, u8 mode) { return riftwii::wii::wiinet_services->isfs_open_fn(filepath, mode); }
s32 ISFS_Write(s32 fd, const void* buffer, u32 length) {
    return riftwii::wii::wiinet_services->isfs_write_fn(fd, buffer, length);
}
s32 ISFS_Close(s32 fd) { return riftwii::wii::wiinet_services->isfs_close_fn(fd); }

int32_t rwp_init(const rwp_host* host);

extern const rwp_plugin rwp_exports = {
    sizeof(rwp_plugin), RWP_API_VERSION, riftwii::wii::kWiinetPluginVersion, 0, nullptr, nullptr,
    riftwii::wii::launch,
};

int32_t rwp_init(const rwp_host* host) {
    if (!riftwii::plugin::start_runtime(host) || !RWP_HOST_HAS(host, ios_close)) return 1;
    host->log("version %u ready, its code at 0x%08x, for RiftWii %s (build %s)",
              static_cast<unsigned>(riftwii::wii::kWiinetPluginVersion),
              static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(&rwp_init)), host->version(),
              host->build_stamp());
    return 0;
}

}  // extern "C"
