// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/blobstate.hpp"
#include "riftwii/codeledger.hpp"
#include "riftwii/netplaypacks.hpp"
#include "riftwii/dol.hpp"
#include "riftwii/fst.hpp"
#include "riftwii/motionplus.hpp"
#include "riftwii/patch.hpp"

#include "portmap.hpp"
#include "riftwii/wiinetconfig.hpp"
#include "riftwii/wiinetsearch.hpp"

namespace riftwii::wii {

using riftwii::NetPackCheck;
using riftwii::WiinetConfig;

struct WiinetPeer {
    std::uint32_t ip = 0;
    std::uint16_t port = 0;
    std::uint8_t seats = 0;
};

struct WiinetSession {
    bool active = false;
    std::int32_t socket = -1;
    std::int32_t spare_socket = -1;  // for wnet_change_socket; -1: IOS had none left
    std::int32_t net_fd = -1;
    std::uint8_t role = 1;
    std::uint8_t total_players = 2;
    std::uint8_t local_count = 1;
    std::uint8_t local_start = 0;
    std::uint8_t delay = 9;
    bool fixed_delay = false;
    std::uint8_t lead_goal = 0;  // the host's: wiinet_lead_goal
    std::uint8_t max_batch = 8;
    bool low_bw = true;
    bool clock_sync = true;
    bool di_hold = true;
    std::uint32_t peer_ip = 0;
    std::uint16_t peer_port = 0;
    std::uint8_t peer_count = 1;
    WiinetPeer peers[kMaxWiinetPeers]{};
    std::uint32_t clock_seed_hi = 0;
    std::uint32_t clock_seed_lo = 0;
    std::uint32_t rng_addrs[4] = {};
    std::uint32_t fault_type = 0;
    std::uint32_t fault_frame = 0;
    std::uint16_t local_port = 0;
    std::uint8_t watcher_count = 0;
    std::uint32_t watcher_ips[2] = {};
    std::uint16_t watcher_ports[2] = {};
    std::string seat_note;
    std::string seat_note_tr;
    PortMap port_map;
    // A guest's or watcher's: the host's language and TV shape, from its
    // pack list (riftwii/netplaypacks.hpp). The launch gives the game these.
    NetGameSettings host_settings;
    // The Plan request passes this session to the plugin after relocation.
    std::vector<WiinetPackFile> pack_files;
    std::uint32_t stream_print = 0;
};

struct WiinetHook {
    bool active = false;
    std::uint32_t kpad_read = 0;
    std::uint32_t kpad_status_bytes = 0;
    MotionPlusSites motion_plus;  // found() for a game that uses a Wii Motion Plus
    std::uint32_t motion_words[kMotionPlusWords] = {};  // the game's own at those places, checked before they change
    bool kpad_takes_error = false;
    std::uint32_t wpad_probe = 0;
    std::uint32_t kpad_unified = 0;
    // WPADControlMotor, so each seat's rumble reaches the Wii Remote that
    // plays it (wnet_on_motor); 0 when the game has none we know.
    std::uint32_t wpad_motor = 0;
    std::uint32_t wpad_info = 0;  // WPADGetInfoAsync
    // Per-channel Wii Remote speaker calls, so each player's speaker sounds
    // go only to the Wii Remote that plays their seat; all 0 when not all
    // core calls were found (boot.cpp then falls back to gx_speaker_off).
    std::uint32_t wpad_speaker_control = 0;
    std::uint32_t wpad_send_stream = 0;
    std::uint32_t wpad_can_stream = 0;
    std::uint32_t wpad_speaker_enabled = 0;
    bool speaker_routed = false;
    // The speaker hooks' places in the code ledger (-1: none), linked so a
    // code that writes over one takes all of them out (boot.cpp then turns
    // the speaker off, as when they were never found).
    int speaker_ledger[4] = {-1, -1, -1, -1};

    bool speaker_planned() const {
        return wpad_speaker_control != 0 && wpad_send_stream != 0 && wpad_can_stream != 0;
    }
    void clear_speaker_hooks() {
        wpad_speaker_control = 0;
        wpad_send_stream = 0;
        wpad_can_stream = 0;
        wpad_speaker_enabled = 0;
        speaker_routed = false;
    }
    std::uint32_t ioctl_async = 0;
    std::uint32_t ioctlv_async = 0;
    std::uint32_t os_get_time = 0;
    std::uint32_t os_get_tick = 0;
    std::uint32_t os_get_system_time = 0;
    std::uint32_t retrace_count_addr = 0;
    std::uint32_t retrace_queue_addr = 0;
    std::uint32_t os_sleep_thread = 0;
    std::uint32_t sc_find = 0;
    std::uint32_t async_end = 0;
    FileOpenEnd file_open;  // a missing file is the same empty one on every console
    std::uint32_t scene_poll = 0;
    std::uint32_t wpad_read = 0;
    std::uint32_t wpad_set_format = 0;
    std::uint32_t acc_gravity = 0;  // find_acc_gravity_unit, with kpad_unified
    bool motion_needed = false;     // no launch without both: game_loads_in_small_reads
    std::uint32_t force_load = 0;  // find_force_load_loop, for game_loads_in_small_reads
    std::uint32_t draw_wait = 0;   // find_draw_wait
    bool draw_wait_left = false;   // a cheat writes there, so it stays as the game has it
    std::uint32_t start_wait = 0;  // find_controller_start_wait
    std::uint32_t first_waiting = 0;  // find_first_waiting_read, with start_wait
    MoviePlayer movies;            // with start_wait
    TuneGone tune_gone;
    std::uint32_t operator_new = 0;  // find_operator_new, for game_leaves_timer_unset
    std::uint32_t sequence_position = 0;  // find_sequence_position, for Poserobics
    bool sequence_left = false;  // a cheat writes there, so both functions stay as the game has them
    std::uint32_t hung_chip_check = 0;  // find_hung_chip_check
    std::uint32_t ipc_log_read = 0;
    std::uint32_t watch_stats = 0, retrace_call = 0, retrace_word = 0;
    std::uint32_t watch_open = 0, watch_write = 0, watch_close = 0;
    std::uint32_t freeze_watch = 0;  // the part of the state the crash recorder's freeze watch looks at
    std::uint32_t replaced_words = 0;  // what those changes replace, as found (install_wiinet_hook checks it)
    std::uint32_t ipc_send = 0;  // find_ipc_send, for game_loads_in_small_reads
    std::uint32_t load_done = 0;
    std::uint32_t beat_store = 0;
    std::uint32_t return_to_menu = 0;

    std::uint32_t code_base = 0;
    std::uint32_t code_bytes = 0;
    std::uint32_t state_base = 0;
    std::uint32_t state_bytes = 0;
    std::uint32_t new_arena1_hi = 0;
    std::uint32_t new_arena2_lo = 0;
    std::uint32_t veneer = 0;
    std::uint32_t new_arena2_hi = 0;
    // RT_WNET_FLAG_CLOCK / RT_WNET_FLAG_DI_HOLD that actually installed.
    std::uint8_t policy = 0;
    std::uint32_t stream_print = 0;
};

// One veneer per hook site in install_wiinet_hook.
constexpr std::uint32_t kWiinetVeneerCount = 25;

// Reads sd:/riftwii/netplay.txt. Missing file sets config.enabled = false and
// returns true; malformed file returns false with an explanation in `error`.
bool read_wiinet_config(WiinetConfig& out, std::string& error);

// Starts network, opens UDP socket + /dev/net/ip/top, performs WNS1 handshake
// and RTT probe with the peer, and fills `session.seat_note`.
// Before agreeing, each console sends the other its mod pack list
// (riftwii/netplaypacks.hpp) and refuses, with `error` saying what
// differs, when the two lists don't match.
bool open_wiinet_session(const WiinetConfig& cfg, const NetPackCheck& packs, WiinetSession& out, std::string& error);
void close_wiinet_session(WiinetSession& session);

// Right after the setup, before the game loads (riftwii/netplaysave.hpp):
// the host sends `bundle`, the save its game is about to use, to its guest
// and watchers, and goes on once every one has it. A watcher that stops
// answering is left out of the session; a guest that does fails the launch.
// What the launch screen says while the host sends: the game's SD save as
// it was, a copy of the Wii's save just made, no save anywhere, or the
// room's Fresh.
enum class HostSaveNote { SdSave, CopiedFromWii, NoSaveYet, Fresh };
bool send_wiinet_save(WiinetSession& session, const std::vector<std::uint8_t>& bundle, HostSaveNote note,
                      std::string& error);
// A guest's or watcher's side: `bundle` gets the host's save. `copy` is
// last session's (empty for none): taken instead of a transfer when it is
// the same save.
bool receive_wiinet_save(WiinetSession& session, std::vector<std::uint8_t>&& copy,
                         std::vector<std::uint8_t>& bundle, std::string& error);

// After hooks are installed, exchanges each console's effective clock and
// disc-read policy (RT_WNET_FLAG_CLOCK | RT_WNET_FLAG_DI_HOLD); a launch
// continues only when every console agrees, otherwise both log and the
// launch error say why. The host checks its guest and all connected watchers.
//
// kWiinetPolicySettings, added to `local_policy` by the launch, says this
// console's game sees the host's language and TV shape (docs/WIINETPLAY.md,
// section 7); a console without it stops everyone.
constexpr std::uint8_t kWiinetPolicySettings = 0x20u;
bool confirm_wiinet_policy(WiinetSession& session, std::uint8_t local_policy, std::string& error);

// The setup screen's note when the host's TV shape isn't this console's.
void note_host_tv_shape(bool host_widescreen);

struct WiinetIos {
    std::uint32_t watch_open{}, watch_write{}, watch_close{};
    std::uint32_t open{};
    std::uint32_t close{};
    std::uint32_t write{};
    std::uint32_t ioctlv{};
    std::uint32_t ioctl{};
};

// Plans placement and resolves game hooks for the loaded DOL.
bool plan_wiinet_hook(const DolHeader& dol, std::uint32_t arena1_hi, std::uint32_t mem1_floor,
                      std::uint32_t arena2_lo, const WiinetSession& session, std::uint32_t known_ioctl_async,
                      std::uint32_t known_ioctlv_async, const WiinetIos& original,
                      const Fst& fst, const std::vector<MemoryPatch>& patches,
                      const std::string& game_id, WiinetHook& out, std::string& why,
                      const BlobHookPlacement& placement = {});

bool install_wiinet_hook(WiinetHook& hook, CodeLedger& ledger, std::string& why);

// Marks the Wii Motion Plus safety video as seen in a loaded game section.
unsigned patch_wiinet_motion_plus_video_seen(std::uint8_t* bytes, std::size_t size);

// Save/Mii bundle helpers served by the wiinet plugin (riftwii/netplaysave.hpp).
std::vector<std::uint8_t> wiinet_empty_save();
std::vector<std::uint8_t> wiinet_shared_join(const std::vector<std::uint8_t>& miis,
                                             const std::vector<std::uint8_t>& save);
bool wiinet_shared_split(const std::uint8_t* bundle, std::size_t size,
                         const std::uint8_t*& miis, std::size_t& miis_size,
                         const std::uint8_t*& save, std::size_t& save_size);

// Unloads the wiinet plugin when it is loaded, returning its MEM2 arena.
void release_wiinet_plugin(const char* why);

}  // namespace riftwii::wii
