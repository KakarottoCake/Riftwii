// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The gamecube plugin (docs/PLUGINS.md, "Stage (b)"): RiftWii's GameCube
// loader, loaded the first time a GameCube game starts. Its table's
// launch takes the DOL's rwp_gc_launch, checks it, turns it back into the
// loader's C++ (GcImage, GcOverlayPlan, GcLaunchExtras) and starts the
// game; it returns only when the game could not be started.
#include <algorithm>
#include <cstdio>

#include "gc_crash.h"
#include "gchost.hpp"
#include "riftwii/gcrequest.hpp"
#include "riftwii/plugin_gamecube.h"

namespace {

// Its own version, for logs; the build stamp is what has to match.
constexpr std::uint32_t kGamecubeVersion = 1;

void copy_reason(const rwp_gc_launch& request, const char* why) {
    std::snprintf(request.error, request.error_bytes, "%s", why);
}

riftwii::wii::GcImage image_of(const rwp_gc_launch& request) {
    riftwii::wii::GcImage image;
    image.path = request.path;
    image.id = request.id;
    image.rvz = request.is_rvz != 0;
    image.real_card = request.real_card == RWP_GC_REAL_CARD_A;
    image.real_card_b = request.real_card == RWP_GC_REAL_CARD_B;
    image.real_card_b_as_a = request.real_card == RWP_GC_REAL_CARD_B_AS_A;
    std::copy_n(request.real_card_flash_id, image.real_card_flash_id.size(), image.real_card_flash_id.begin());
    image.shared_card = request.shared_card != 0;
    if (request.card_path != nullptr) image.card_path = request.card_path;
    if (request.external_card != nullptr) {
        image.external_card = request.external_card;
        image.external_card_bytes = request.external_card_bytes;
        image.card_on_usb = request.card_on_usb != 0;
        image.card_fragments = request.card_fragments;
        image.card_fragment_count = request.card_fragment_count;
    }
    image.drive_timing = request.drive_timing != 0;
    image.progressive = request.progressive != 0;
    image.line240 = request.line240 != 0;
    image.widescreen = request.widescreen != 0;
    image.language = request.language;
    image.sharp = request.sharp != 0;
    image.sixty_hz = request.sixty_hz != 0;
    image.tv_signal = request.tv_signal;
    image.vi_width = request.vi_width;
    image.screen_offset_set = request.screen_offset_set != 0;
    image.screen_offset = request.screen_offset;
    image.volume_boost_db = request.volume_boost_db;
    image.exec = request.exec != 0;
    image.exec_dol = request.exec_dol;
    image.exec_restart = request.exec_restart;
    for (std::uint32_t i = 0, at = 0; i < request.exec_arg_count; ++i) {
        const std::string arg = request.exec_args + at;
        at += static_cast<std::uint32_t>(arg.size()) + 1;
        image.exec_args.push_back(arg);
    }
    image.tgc_offset = request.tgc_offset;
    image.usb_fd = request.usb_fd;
    if (request.usb_fd >= 0) {
        for (std::uint32_t i = 0; i < request.usb_fragment_count; ++i) {
            const rwp_fragment& f = request.usb_fragments[i];
            image.usb_fragments.push_back(riftwii::Fragment{f.sector, f.sector_count});
        }
        image.usb_bytes = request.usb_file_bytes;
    }
    if (request.disc2_path != nullptr) {
        image.disc2_path = request.disc2_path;
        for (std::uint32_t i = 0; i < request.disc2_usb_fragment_count; ++i) {
            const rwp_fragment& f = request.disc2_usb_fragments[i];
            image.disc2_usb_fragments.push_back(riftwii::Fragment{f.sector, f.sector_count});
        }
        image.disc2_usb_bytes = request.disc2_usb_file_bytes;
    }
    return image;
}

riftwii::wii::GcLaunchExtras extras_of(const rwp_gc_launch& request) {
    riftwii::wii::GcLaunchExtras extras;
    extras.rumble_off = request.rumble_off != 0;
    extras.leave_home_only = request.leave_home_only != 0;
    extras.in_dolphin = request.in_dolphin != 0;
    if (request.cheat_gct != nullptr)
        extras.cheat_gct.assign(request.cheat_gct, request.cheat_gct + request.cheat_gct_bytes);
    extras.cheat_count = request.cheat_count;
    extras.code_build_codes = request.code_build_codes != 0;
    extras.code_handler = request.code_handler;
    extras.code_handler_bytes = request.code_handler_bytes;
    extras.crash_screen = request.crash_screen;
    extras.crash_screen_bytes = request.crash_screen_bytes;
    extras.crash_screen_way_back = request.crash_screen_way_back != 0;
    extras.hid_catalog = request.hid_catalog;
    extras.adapter_fd = request.adapter_fd;
    extras.adapter_version = request.adapter_version;
    extras.adapter_dev = request.adapter_dev;
    extras.ven_fd = request.ven_fd;
    extras.adapter_rumble = request.adapter_rumble != 0;
    extras.pad_calibration = request.pad_calibration;
    if (request.way_back_kind != RWP_GC_WAY_BACK_NONE) {
        extras.way_back_title = request.way_back_title;
        extras.way_back_view = request.way_back_view;
        extras.way_back_view_bytes = request.way_back_view_bytes;
    }
    extras.bba_socket = request.bba_socket;
    extras.bba_net_fd = request.bba_net_fd;
    extras.bba_ip = request.bba_ip;
    extras.bba_broadcast_ip = request.bba_broadcast_ip;
    extras.bba_mac_set = request.bba_mac_set != 0;
    extras.bba_active = request.bba_active != 0;
    extras.bba_peer_port = request.bba_peer_port;
    extras.netplay_role = request.netplay_role;
    extras.netplay_delay = request.netplay_delay;
    extras.netplay_jitter = request.netplay_jitter;
    extras.sync_card = request.sync_card;
    extras.bba_mode = request.bba_mode;
    extras.bba_host_ip = request.bba_host_ip;
    extras.bba_local_port = request.bba_local_port;
    extras.bba_netmask = request.bba_netmask;
    std::copy_n(request.bba_proof_key, extras.bba_proof_key.size(), extras.bba_proof_key.begin());
    if (extras.bba_mac_set) {
        std::copy_n(request.bba_mac, extras.bba_mac.size(), extras.bba_mac.begin());
    }
    return extras;
}

// The launch inside escape()'s window (rwpruntime.hpp). Kept out of line:
// __builtin_setjmp's caller and this must be different functions.
__attribute__((noinline)) int32_t run_launch(const rwp_gc_launch& request) {
    std::string error;
    riftwii::GcOverlayPlan plan;
    const bool has_packs = request.pack_fst != nullptr;
    if (has_packs && !riftwii::gc_plan_from_request(request, plan, error)) {
        copy_reason(request, error.c_str());
        return RWP_LAUNCH_FAILED;
    }
    const riftwii::wii::GcImage image = image_of(request);
    riftwii::wii::GcLaunchExtras extras = extras_of(request);
    if (!riftwii::gc_memory_from_request(request, extras.pack_memory, error)) {
        copy_reason(request, error.c_str());
        return RWP_LAUNCH_FAILED;
    }
    riftwii::wii::LaunchGcNative(image, has_packs ? &plan : nullptr, extras, error, request.error_code);
    copy_reason(request, error.empty() ? "the game did not start" : error.c_str());
    return RWP_LAUNCH_FAILED;
}

int32_t gamecube_launch(const void* raw, uint32_t bytes) {
    const auto* request = static_cast<const rwp_gc_launch*>(raw);
    std::string why;
    if (!riftwii::gc_request_check(request, bytes, GC_CRASH_SCREEN_BYTES, why)) {
        riftwii::plugin::host().log("refused the launch: %s", why.c_str());
        if (request != nullptr && request->error != nullptr && request->error_bytes != 0)
            std::snprintf(request->error, request->error_bytes, "%s", why.c_str());
        return RWP_LAUNCH_FAILED;
    }
    if (__builtin_setjmp(riftwii::plugin::escape_buffer()) != 0) {
        // Back from escape(): what would have thrown, as a result.
        const riftwii::plugin::Escape taken = riftwii::plugin::escape_taken();
        copy_reason(*request, taken.why ? taken.why : "the launch stopped");
        riftwii::plugin::host().log("the launch stopped: %s", taken.why ? taken.why : "no reason given");
        return taken.result;
    }
    riftwii::plugin::arm_escape();
    const int32_t result = run_launch(*request);
    riftwii::plugin::disarm_escape();
    return result;
}

}  // namespace

extern "C" {

int32_t rwp_init(const rwp_host* host);
void rwp_shutdown(void);

// extern: a C++ const at namespace scope would otherwise be local to this
// file, and make_plugin.py looks the table up by this name.
extern const rwp_plugin rwp_exports = {
    sizeof(rwp_plugin), RWP_API_VERSION, kGamecubeVersion, 0, nullptr, rwp_shutdown, gamecube_launch,
};

int32_t rwp_init(const rwp_host* host) {
    // A table shorter than this plugin's (an older loader) is refused
    // before any of its functions is called.
    if (!riftwii::plugin::start_runtime(host)) return 1;
    host->log("version %u ready, its code at 0x%08x, for RiftWii %s (build %s)", kGamecubeVersion,
              static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(&rwp_init)), host->version(),
              host->build_stamp());
    return 0;
}

void rwp_shutdown(void) {}

}  // extern "C"
