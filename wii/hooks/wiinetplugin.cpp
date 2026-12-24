// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "wiinetplugin.hpp"

#include <cerrno>
#include <cstdio>

#include "memlimits.hpp"
#include "netplayarm.hpp"
#include "plugins.hpp"
#include "riftwii/pluginfile.hpp"

namespace riftwii::wii {
namespace {

constexpr const char* kWiinetPlugin = "wiinet";

const char* translate_plain(const char* english) { return tr(english); }

std::string translate_format(const char* english, std::initializer_list<std::string> args) {
    return tr(english, args);
}

s32 room_receive_wii(s32 socket, void* data, s32 capacity, u32 flags, sockaddr* address, socklen_t* length) {
    return RoomReceive(socket, data, capacity, flags, address, length, false);
}

PortMapResult port_map_open(PortMap& mapping, u32 gw, u32 local, u16 port) { return mapping.open(gw, local, port); }

int* errno_ptr() { return &errno; }

int file_error(std::FILE* f) { return std::ferror(f); }

int rename_path(const char* from, const char* to) { return std::rename(from, to); }

const WiinetServices kServices = {
    logf,
    ProgressNote,
    NetStart,
    RoomSend,
    RoomOpenWays,
    TakeGameLink,
    log_port_map,
    if_configex,
    net_gethostip,
    net_socket,
    net_bind,
    net_fcntl,
    net_close,
    net_recvfrom,
    usleep,
    stash::GetLaunchBlob,
    translate_plain,
    translate_format,
    room_receive_wii,
    port_map_open,
    errno_ptr,
    file_error,
    opendir,
    readdir,
    closedir,
    unlink,
    rmdir,
    rename_path,
    statvfs,
    FAT_getAttr,
    NandOpen,
    NandClose,
    open_nand_permissions,
    close_nand_permissions,
    ReadNandSaveFile,
    ListNandSaveFolder,
    ListNandSaveFolderStrict,
    ISFS_CreateDir,
    ISFS_CreateFile,
    ISFS_Open,
    ISFS_Write,
    ISFS_Close,
};

bool call_wiinet(WiinetRequest& request, std::string& error) {
    request.size = sizeof(WiinetRequest);
    request.layout = wiinet_request_layout();
    request.services = &kServices;
    request.error = &error;
    std::string message;
    const int32_t result = plugin::Launch(kWiinetPlugin, &request, sizeof(request), message);
    if (result == RWP_LAUNCH_DONE) return true;
    if (result == RWP_LAUNCH_NO_MEMORY) {
        error = mem::LaunchOutOfMemoryMessage();
        return false;
    }
    if (result < 0) {
        logf("Wii netplay: needs RiftWii's %s plugin in %s (%s), and it could not be used: %s\n", kWiinetPlugin,
             plugin::Directory().c_str(), plugin_file_name(kWiinetPlugin, RIFTWII_VERSION).c_str(), message.c_str());
        error = message;
        return false;
    }
    if (error.empty()) error = "RiftPlay could not be set up. RiftWii's log says why.";
    return false;
}

}  // namespace

bool read_wiinet_config(WiinetConfig& out, std::string& error) {
    out = WiinetConfig{};
    error.clear();
    // Plain C file reads: C++ streams would cost the menu about 400 KB
    // of MEM1 (include/riftwii/wiinetconfig.hpp). Checked here in the DOL so
    // a launch without netplay never loads the wiinet plugin.
    const NetplayFileStatus status = NetplayFileUsable("sd:/riftwii/netplay.txt");
    if (status == NetplayFileStatus::Off) return true;  // netplay not set up for this launch
    if (status == NetplayFileStatus::Unavailable) {
        error = "Netplay settings (sd:/riftwii/netplay.txt) could not be read for this launch.";
        return false;
    }
    FILE* file = std::fopen("sd:/riftwii/netplay.txt", "rb");
    if (!file) {
        error = "Netplay settings (sd:/riftwii/netplay.txt) could not be read for this launch.";
        return false;
    }
    // A settings file is a few lines; anything this big is not one.
    constexpr std::size_t kMaxSettingsBytes = 16 * 1024;
    std::string text;
    char chunk[512];
    std::size_t got = 0;
    while ((got = std::fread(chunk, 1, sizeof(chunk), file)) > 0 && text.size() <= kMaxSettingsBytes)
        text.append(chunk, got);
    const bool failed = std::ferror(file) != 0;
    std::fclose(file);
    if (failed) {
        error = "Could not read all of sd:/riftwii/netplay.txt.";
        return false;
    }
    if (text.size() > kMaxSettingsBytes) {
        error = "sd:/riftwii/netplay.txt is too big to be a netplay settings file";
        return false;
    }
    WiinetRequest request;
    request.action = WiinetAction::Parse;
    request.text = &text;
    request.config = &out;
    return call_wiinet(request, error);
}

bool open_wiinet_session(const WiinetConfig& cfg, const NetPackCheck& packs, WiinetSession& out, std::string& error) {
    if (!cfg.enabled) {
        out = WiinetSession{};
        return true;
    }
    WiinetRequest request;
    request.action = WiinetAction::Open;
    request.config = const_cast<WiinetConfig*>(&cfg);
    request.packs = &packs;
    request.session = &out;
    if (call_wiinet(request, error)) return true;
    close_wiinet_session(out);
    return false;
}

void close_wiinet_session(WiinetSession& session) {
    session.port_map.close();
    if (session.net_fd >= 0) {
        IOS_Close(session.net_fd);
        session.net_fd = -1;
    }
    if (session.socket >= 0) {
        net_close(session.socket);
        session.socket = -1;
    }
    session.active = false;
}

bool send_wiinet_save(WiinetSession& session, const std::vector<std::uint8_t>& bundle, HostSaveNote note,
                      std::string& error) {
    WiinetRequest request;
    request.action = WiinetAction::Send;
    request.session = &session;
    request.save = &bundle;
    request.note = note;
    return call_wiinet(request, error);
}

bool receive_wiinet_save(WiinetSession& session, std::vector<std::uint8_t>&& copy,
                         std::vector<std::uint8_t>& bundle, std::string& error) {
    WiinetRequest request;
    request.action = WiinetAction::Receive;
    request.session = &session;
    request.copy = &copy;
    request.bundle = &bundle;
    return call_wiinet(request, error);
}

bool confirm_wiinet_policy(WiinetSession& session, std::uint8_t local_policy, std::string& error) {
    if (!session.active) return true;
    WiinetRequest request;
    request.action = WiinetAction::Confirm;
    request.session = &session;
    request.policy = local_policy;
    return call_wiinet(request, error);
}

void note_host_tv_shape(bool host_widescreen) {
    std::string ignored;
    WiinetRequest request;
    request.action = WiinetAction::TvShape;
    request.wide = host_widescreen;
    (void)call_wiinet(request, ignored);
}

bool plan_wiinet_hook(const DolHeader& dol, std::uint32_t arena1_hi, std::uint32_t mem1_floor,
                      std::uint32_t arena2_lo, const WiinetSession& session, std::uint32_t known_ioctl_async,
                      std::uint32_t known_ioctlv_async, const WiinetIos& original,
                      const Fst& fst, const std::vector<MemoryPatch>& patches,
                      const std::string& game_id, WiinetHook& out, std::string& why,
                      const BlobHookPlacement& placement) {
    if (!session.active) {
        out = WiinetHook{};
        return true;
    }
    WiinetRequest request;
    request.action = WiinetAction::Plan;
    request.dol = &dol;
    request.arena1_hi = arena1_hi;
    request.mem1_floor = mem1_floor;
    request.arena2_lo = arena2_lo;
    request.peers = &session;
    request.ioctl = known_ioctl_async;
    request.ioctlv = known_ioctlv_async;
    request.ios = &original;
    request.fst = &fst;
    request.patches = &patches;
    request.game = &game_id;
    request.hook = &out;
    request.placement = &placement;
    return call_wiinet(request, why);
}

bool install_wiinet_hook(WiinetHook& hook, CodeLedger& ledger, std::string& why) {
    if (!hook.active) return false;
    WiinetRequest request;
    request.action = WiinetAction::Install;
    request.hook = &hook;
    request.ledger = &ledger;
    if (call_wiinet(request, why)) return true;
    hook.active = false;  // also when the plugin ran out of memory half way: boot refuses the launch
    return false;
}

unsigned patch_wiinet_motion_plus_video_seen(std::uint8_t* bytes, std::size_t size) {
    std::string ignored;
    WiinetRequest request;
    request.action = WiinetAction::Video;
    request.bytes = bytes;
    request.length = size;
    return call_wiinet(request, ignored) ? request.patched : 0u;
}

bool PackSdSave(const std::string& data_dir, std::vector<std::uint8_t>& bundle, std::string& why) {
    WiinetRequest request;
    request.action = WiinetAction::PackSdSave;
    request.dir = &data_dir;
    request.bundle = &bundle;
    return call_wiinet(request, why);
}

bool PackNandSave(std::uint64_t title_id, std::vector<std::uint8_t>& bundle, std::string& why) {
    WiinetRequest request;
    request.action = WiinetAction::PackNandSave;
    request.title_id = title_id;
    request.bundle = &bundle;
    return call_wiinet(request, why);
}

bool UnpackNetSave(const std::uint8_t* bundle, std::size_t size, const std::string& folder,
                   const std::string& data_dir, std::string& why) {
    WiinetRequest request;
    request.action = WiinetAction::UnpackNetSave;
    request.const_bytes = bundle;
    request.length = size;
    request.folder = &folder;
    request.dir = &data_dir;
    return call_wiinet(request, why);
}

bool CopyNetSaveInto(const std::uint8_t* bundle, std::size_t size, const std::string& data_dir, std::string& why) {
    WiinetRequest request;
    request.action = WiinetAction::CopyNetSaveInto;
    request.const_bytes = bundle;
    request.length = size;
    request.dir = &data_dir;
    return call_wiinet(request, why);
}

std::vector<std::uint8_t> ReadOwnMiis() {
    std::vector<std::uint8_t> out;
    std::string ignored;
    WiinetRequest request;
    request.action = WiinetAction::ReadOwnMiis;
    request.bundle = &out;
    (void)call_wiinet(request, ignored);
    return out;
}

std::vector<std::uint8_t> ReadSharedMiis() {
    std::vector<std::uint8_t> out;
    std::string ignored;
    WiinetRequest request;
    request.action = WiinetAction::ReadSharedMiis;
    request.bundle = &out;
    (void)call_wiinet(request, ignored);
    return out;
}

bool WriteSharedMiis(const std::uint8_t* list, std::size_t size, unsigned& count, std::string& error) {
    WiinetRequest request;
    request.action = WiinetAction::WriteSharedMiis;
    request.const_bytes = list;
    request.length = size;
    if (!call_wiinet(request, error)) return false;
    count = request.mii_count;
    return true;
}

std::vector<std::uint8_t> wiinet_empty_save() {
    std::vector<std::uint8_t> out;
    std::string ignored;
    WiinetRequest request;
    request.action = WiinetAction::EmptySave;
    request.bundle = &out;
    (void)call_wiinet(request, ignored);
    return out;
}

std::vector<std::uint8_t> wiinet_shared_join(const std::vector<std::uint8_t>& miis,
                                             const std::vector<std::uint8_t>& save) {
    std::vector<std::uint8_t> out;
    std::string ignored;
    WiinetRequest request;
    request.action = WiinetAction::SharedJoin;
    request.miis = &miis;
    request.save = &save;
    request.bundle = &out;
    (void)call_wiinet(request, ignored);
    return out;
}

bool wiinet_shared_split(const std::uint8_t* bundle, std::size_t size,
                         const std::uint8_t*& miis, std::size_t& miis_size,
                         const std::uint8_t*& save, std::size_t& save_size) {
    std::string ignored;
    WiinetRequest request;
    request.action = WiinetAction::SharedSplit;
    request.const_bytes = bundle;
    request.length = size;
    if (!call_wiinet(request, ignored)) return false;
    miis = request.split_miis;
    miis_size = request.split_miis_size;
    save = request.split_save;
    save_size = request.split_save_size;
    return true;
}

void release_wiinet_plugin(const char* why) {
    if (plugin::Loaded(kWiinetPlugin)) plugin::ShutdownAll(why);
}

}  // namespace riftwii::wii
