// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "wiinethook.hpp"

#include <fcntl.h>
#include <gccore.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "hookmemory.hpp"
#include "i18n.hpp"
#include "log.hpp"
#include "wiinetplugin.hpp"
#include "rwpruntime.hpp"
#include "netwire.hpp"
#include "netsock.hpp"
#include "progress.hpp"
#include "riftwii/gxpatches.hpp"
#include "riftwii/hbmsearch.hpp"
#include "riftwii/hook.hpp"
#include "riftwii/mempatch.hpp"
#include "riftwii/netplaysave.hpp"
#include "riftwii/padplace.hpp"
#include "riftwii/symsearch.hpp"
#include "riftwii/wiinetsearch.hpp"
#include "stash.hpp"
#include "wnet_hook.h"
#include "rtwnet.h"
#include "fault/fault_hook.h"

namespace riftwii::wii {
namespace {

static_assert(sizeof(rt_wnet_context) == RT_WNET_CONTEXT_BYTES, "rt_wnet_context size mismatch");
// What the crash recorder's freeze watch reads, from gate_started on.
constexpr std::size_t watch_offset(std::size_t word) { return offsetof(rt_wnet_state, gate_started) + word * 4; }
static_assert(offsetof(rt_wnet_state, stopped) == watch_offset(RT_FAULT_WATCH_STOPPED) &&
                  offsetof(rt_wnet_state, cur_frame) == watch_offset(RT_FAULT_WATCH_UPDATE) &&
                  offsetof(rt_wnet_state, main_thread) == watch_offset(RT_FAULT_WATCH_THREAD) &&
                  offsetof(rt_wnet_state, released_tb) == watch_offset(RT_FAULT_WATCH_RELEASED) &&
                  offsetof(rt_wnet_state, settle_started) == watch_offset(21) &&
                  offsetof(rt_wnet_state, di_slots) == watch_offset(22) &&
                  sizeof(rt_wnet_di_slot) == 32 && RT_WNET_DI_SLOTS == 32 &&
                  watch_offset(RTFAULT_FREEZE_WATCH_WORDS) <= sizeof(rt_wnet_state),
              "the freeze watch's words moved: fault_hook.h");
static_assert(offsetof(rt_wnet_state, rx_buf) % 32 == 0 && offsetof(rt_wnet_state, sends) % 32 == 0 &&
                  sizeof(wnet_send) % 32 == 0,
              "Wii netplay DMA buffers must stay 32-byte aligned");

constexpr std::uint32_t kMem2ArenaEndField = 0x80003128;
constexpr std::uint32_t kBusClock = 0x0E7BE2C0;
constexpr std::uint32_t kTicksPerSec = kBusClock / 4u;
// How long each console waits for the other before giving up. The other
// one may still be getting its Wi-Fi back after the IOS reload, which took
// over 30 s on a tester's Wii, and it may need a second try. The wait is
// measured on the 32-bit time base, which wraps after about 70 s, so 60 s
// is as long as this count can go.
constexpr std::uint32_t kPeerWaitSeconds = 60u;
constexpr std::uint32_t kTicksPerFrame = kTicksPerSec / 60u;
constexpr unsigned kScratchRegister = 12;
constexpr std::uint32_t kNop = 0x60000000;

// The launch screen's step while this console waits for the others, with
// the seconds left, redrawn once a second. Before, the screen kept the last
// step ("Opening the game image") for up to a minute, and a tester switched
// off a console that was only waiting for one whose launch had failed.
// `shown` is the count last drawn, ~0u before the first.
void show_wait_countdown(std::uint32_t start_tb, std::uint32_t now_tb, std::uint32_t wait_seconds,
                         std::uint32_t& shown) {
    const std::uint32_t waited = static_cast<std::uint32_t>(now_tb - start_tb) / kTicksPerSec;
    const std::uint32_t left = waited >= wait_seconds ? 0u : wait_seconds - waited;
    if (left == shown) return;
    shown = left;
    const std::string seconds = std::to_string(left);
    const std::string english = "Waiting for the other consoles (" + seconds + " s)";
    const std::string stage = tr("Waiting for the other consoles ({1} s)", {seconds});
    wiinet_services->ProgressStage_fn(stage.c_str(), english.c_str(), 0);
}

// The wait is over: without a new step the countdown would stay on screen,
// stopped, through the save transfer until the launch's next step.
void show_connected() {
    wiinet_services->ProgressStage_fn(tr("Connected to the other consoles"), "Connected to the other consoles", 0);
}

// The consoles a wait is for, as the log names them: problem reports are
// posted publicly, so addresses keep only their first two numbers, as in
// netsock.cpp.
std::string masked_peers(const WiinetConfig& cfg) {
    std::string list;
    for (unsigned index = 0; index < cfg.peer_count && index < kMaxWiinetPeers; ++index) {
        const std::uint32_t ip = cfg.peer_ips[index];
        char one[32];
        std::snprintf(one, sizeof(one), "%u.%u.x.x:%u", (ip >> 24) & 255u, (ip >> 16) & 255u,
                      static_cast<unsigned>(cfg.peer_ports[index]));
        if (!list.empty()) list += ", ";
        list += one;
    }
    return list;
}

stash::LaunchBlob blob() { return wiinet_services->GetLaunchBlob_fn("wnet.bin"); }
// Fetched once by each step: a later look can fail (stash::GetLaunchBlob).
const rt_wnet_header& header_of(const stash::LaunchBlob& packed) {
    return *reinterpret_cast<const rt_wnet_header*>(packed.data);
}

void sync_code(std::uint32_t address, std::uint32_t bytes) {
    riftwii::plugin::host().sync_code(reinterpret_cast<void*>(address), bytes);
}

bool overlaps(const MemoryPatch& p, std::uint32_t start, std::uint32_t bytes) {
    if (!p.has_offset || p.value.empty()) return false;
    // The uncached alias is the same memory: compare where the write lands.
    const std::uint64_t at = memory_patch_target(p);
    return at < static_cast<std::uint64_t>(start) + bytes && at + p.value.size() > start;
}

std::uint32_t read_tb32() {
    std::uint32_t tb = 0;
    __asm__ volatile("mftb %0" : "=r"(tb) : : "memory");
    return tb;
}

struct SetupPacket {
    std::uint8_t role = 0;
    std::uint8_t local_count = 0;
    std::uint8_t total_players = 0;
    std::uint8_t delay = 0;
    std::uint8_t max_batch = 0;
    std::uint8_t flags = 0;
    std::uint8_t phase = 0;
    std::uint32_t echo_ts = 0;
    std::uint32_t seed_hi = 0;
    std::uint32_t seed_lo = 0;
};

// Consoles that play an update differently must not meet: 2 for the shared
// decision on the delay, 3 for waiting on background threads, their clocks
// and the Wii Motion Plus, 5 for three motion readings an update, 6 for
// pointer tilt, 7 for the graphics reset's clock reads, which no longer
// count toward an update, 8 for files that aren't on the disc, 9 for music
// and movies a pack renamed (their places are compared in the setup check's
// echo word, which nothing else uses there), 10 for what a guest's report says
// about the delay (WNET_PKT_VOTE), 11 for Mario Party 8's refresh work, file
// loads and movies, 12 for a game's own random numbers in the check beside
// the library's, and for tunes that stop at once (both Wii Party), 13 for the
// buttons a game reads straight from WPADRead (Mario Strikers Charged), and for
// a missing Remote and the random numbers in the check in Mario & Sonic's
// London 2012 and Olympic Winter Games. Whether Mario Strikers Charged's wait
// for the graphics chip was changed is compared in the echo word (stream_print).
// 14 for a press in every reading of an update instead of the newest alone (Wii
// Sports baseball): a game on the other version would miss the press. 15 for
// the Nunchuk's movement (Wii Sports boxing), which makes the packets longer.
// 16 for a timer the game never sets (Wii Party): on the other version its
// characters' first idle moves come at other times. 17 for a fourth reading in
// every third update (Wii Sports Resort's basketball): a game that gets three
// there would not start the same shot. 18 for a read that ends while the game
// waits for the graphics chip or the next picture (Mario Super Sluggers): the
// other version hands it back before the agreed update. 19 for a Nunchuk or
// Classic Controller behind a Motion Plus (Wii Sports Resort's archery): the
// other version leaves its sticks and movement out of the packets.
// 20 for Poserobics in Wii Party. Older versions follow local music
// playback and can draw random numbers on different updates.
constexpr std::uint8_t kSetupVersion = kWiinetSetupVersion;
// A console with another version called while this one was connecting.
bool g_other_setup_version = false;

void encode_setup(const SetupPacket& p, std::uint8_t buf[24]) {
    std::memset(buf, 0, 24);
    wnet_put_be32(buf + 0, WNET_MAGIC_SETUP);
    buf[4] = kSetupVersion;
    buf[5] = p.role;
    buf[6] = p.local_count;
    buf[7] = p.total_players;
    buf[8] = p.delay;
    buf[9] = p.max_batch;
    buf[10] = p.flags;
    buf[11] = p.phase;
    wnet_put_be32(buf + 12, p.echo_ts);
    wnet_put_be32(buf + 16, p.seed_hi);
    wnet_put_be32(buf + 20, p.seed_lo);
}

bool decode_setup(const std::uint8_t* buf, std::size_t len, SetupPacket& p) {
    if (len < 24 || wnet_be32(buf) != WNET_MAGIC_SETUP) return false;
    if (buf[4] != kSetupVersion) {
        g_other_setup_version = true;
        return false;
    }
    p.role = buf[5];
    p.local_count = buf[6];
    p.total_players = buf[7];
    p.delay = buf[8];
    p.max_batch = buf[9];
    p.flags = buf[10];
    p.phase = buf[11];
    p.echo_ts = wnet_be32(buf + 12);
    p.seed_hi = wnet_be32(buf + 16);
    p.seed_lo = wnet_be32(buf + 20);
    return true;
}

// A setup answer carries the answering console's own clock in the seed
// fields, which answers left empty before (wiinet_clock_start).
constexpr std::uint64_t kClockMargin = TB_TIMER_CLOCK * 1000ull;  // one second

void put_clock(SetupPacket& p) {
    const std::uint64_t now = gettime();
    p.seed_hi = static_cast<std::uint32_t>(now >> 32);
    p.seed_lo = static_cast<std::uint32_t>(now);
}

std::uint64_t reported_clock(const SetupPacket& p) {
    return (static_cast<std::uint64_t>(p.seed_hi) << 32) | p.seed_lo;
}

void open_wiinet_port_map(const WiinetConfig& cfg, PortMap& mapping) {
    if (cfg.role != WNET_ROLE_HOST) return;
    bool all_loopback = true;
    for (unsigned index = 0; index < cfg.peer_count; ++index)
        all_loopback = all_loopback && (cfg.peer_ips[index] >> 24) == 127u;
    for (std::uint8_t i = 0; i < cfg.watcher_count && i < WNET_MAX_WATCHERS; ++i) {
        if ((cfg.watcher_ips[i] >> 24) != 127u) all_loopback = false;
    }
    if (all_loopback) return;
    struct in_addr local_ip{};
    struct in_addr netmask{};
    struct in_addr gateway{};
    const s32 cfg_rc = wiinet_services->if_configex_fn(&local_ip, &netmask, &gateway, true, 1);
    const u32 local = (cfg_rc >= 0 && local_ip.s_addr != 0) ? ntohl(local_ip.s_addr) : wiinet_services->net_gethostip_fn();
    const u32 gw = (cfg_rc >= 0 && gateway.s_addr != 0) ? ntohl(gateway.s_addr) : 0u;
    const u32 mask = (cfg_rc >= 0) ? ntohl(netmask.s_addr) : 0u;
    if (local == 0u || gw == 0u || mask == 0u) {
        wiinet_services->logf_fn("Wii netplay: Could not read the router address, so automatic port forwarding was skipped.\n");
        return;
    }
    if (!wiinet_needs_port_map(cfg, local, mask)) return;
    const PortMapResult res = wiinet_services->map(mapping, gw, local, cfg.local_port);
    wiinet_services->log_port_map_fn("Wii netplay", res, cfg.local_port);
    if (!res.mapped || res.external_ip.empty()) return;
    const std::string endpoint = res.external_ip + ":" + std::to_string(cfg.local_port);
    const std::string english = "Give guests this address: " + endpoint;
    const std::string message = tr("Give guests this address: {1}", {endpoint});
    wiinet_services->ProgressNote_fn(message.c_str(), english.c_str());
}

sockaddr_in endpoint(std::uint32_t ip, std::uint16_t port) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(ip);
    return addr;
}

bool same_endpoint(const sockaddr_in& from, const sockaddr_in& peer) {
    // IOS can report no source port (0); the address still identifies the peer.
    return wnet_peer_endpoint_matches(ntohl(peer.sin_addr.s_addr), ntohs(peer.sin_port),
                                      ntohl(from.sin_addr.s_addr), ntohs(from.sin_port)) != 0;
}

unsigned setup_sender(const sockaddr_in& from, const sockaddr_in* peers, unsigned count) {
    for (unsigned index = 0; index < count; ++index) {
        if (same_endpoint(from, peers[index])) return index;
    }
    return count;
}

// Advance only after every player has answered this phase. Repeat the
// release too, so a lost first release does not strand a guest.
bool confirm_setup(s32 sock, sockaddr_in* peers, unsigned count, SetupPacket final, bool hosting) {
    if (count == 0) return true;  // only watchers
    constexpr std::uint8_t offer = 3, echo = 4, accept = 5, receipt = 6, release = 7;
    const std::uint32_t send_every = kTicksPerSec / 20u;
    const std::uint32_t start = read_tb32();
    std::uint32_t last_send = start - send_every;
    std::uint32_t released_at = 0;
    unsigned replies = 0;
    final.role = hosting ? WNET_ROLE_HOST : WNET_ROLE_GUEST;
    final.phase = hosting ? offer : echo;
    std::uint8_t tx[24], rx[kNetPackBytes];
    encode_setup(final, tx);
    for (;;) {
        const std::uint32_t now = read_tb32();
        if (final.phase == release) {
            if (now - released_at >= kTicksPerSec) return true;
        } else {
            unsigned seconds = 6;
            if (hosting) seconds = final.phase == offer ? 3u : 5u;
            if (now - start >= seconds * kTicksPerSec) return false;
        }
        if (now - last_send >= send_every) {
            for (unsigned index = 0; index < count; ++index)
                wiinet_services->RoomSend_fn(sock, tx, sizeof(tx), 0, reinterpret_cast<sockaddr*>(&peers[index]), kIosAddressSize);
            last_send = now;
        }
        sockaddr_in from{};
        socklen_t size = kIosAddressSize;
        const s32 got = wiinet_services->receive(sock, rx, sizeof(rx), 0, reinterpret_cast<sockaddr*>(&from), &size);
        if (got <= 0) wiinet_services->usleep_fn(5000);
        if (got != 24) continue;
        const unsigned sender = setup_sender(from, peers, count);
        if (sender == count) continue;
        const auto peer_role = hosting ? WNET_ROLE_GUEST : WNET_ROLE_HOST;
        if (rx[5] != peer_role || rx[11] != final.phase + 1) continue;
        // Apart from the role and phase the entire offer, including the seed, must match.
        rx[5] = final.role;
        rx[11] = final.phase;
        if (std::memcmp(rx, tx, sizeof(tx)) != 0) continue;
        replies |= 1u << sender;
        if (replies != (1u << count) - 1u) continue;
        replies = 0;
        if (final.phase == receipt) return true;
        if (final.phase == offer) {
            final.phase = accept;
        } else if (final.phase == echo) {
            final.phase = receipt;
        } else if (final.phase == accept) {
            final.phase = release;
            released_at = now;
        } else {
            continue;
        }
        encode_setup(final, tx);
        last_send = now - send_every;
    }
}

void send_to_addr(s32 sock, std::uint32_t ip, std::uint16_t port, const void* data, std::size_t size) {
    if (ip == 0 || port == 0) return;
    sockaddr_in dst = endpoint(ip, port);
    wiinet_services->RoomSend_fn(sock, data, static_cast<s32>(size), 0, reinterpret_cast<sockaddr*>(&dst), kIosAddressSize);
}

void send_to_watcher(s32 sock, const WiinetWatcherSlot& w, const void* data, std::size_t size) {
    if (!w.active) return;
    send_to_addr(sock, w.ip, w.port, data, size);
}

// After the hooks are in, the WNS1 setup message carries the effective
// policy once more: offer (each side's own), accept and ack (host and
// members), then release. A refusal means some console's installed clock or
// disc-read hooks differ from the host's, so play must not start.
constexpr std::uint8_t kPolicyOffer = 8, kPolicyAccept = 9, kPolicyAck = 10, kPolicyRelease = 11,
                        kPolicyRefuse = 12, kPolicyReleaseAck = 13;
// Not context flags: which of the game's background-load hooks went in. One
// console without the same ones would see its loads finish at its own pace,
// so each has its own bit: Galaxy's job check, New Super Mario Bros. Wii's
// load mark and Wii Sports' scene poll.
constexpr std::uint32_t kPolicyJobHold = 0x10u;
constexpr std::uint32_t kPolicyLoadMark = 0x01u;
constexpr std::uint32_t kPolicySceneHold = 0x02u;
constexpr std::uint32_t kPolicyLoadHolds = kPolicyJobHold | kPolicyLoadMark | kPolicySceneHold;
constexpr std::uint32_t kPolicyBeat = 0x40u;
constexpr std::uint32_t kPolicyMotionPlus = 0x80u;
constexpr std::uint32_t kPolicyMask = RT_WNET_FLAG_CLOCK | RT_WNET_FLAG_DI_HOLD | kPolicyLoadHolds |
                                      kWiinetPolicySettings | kPolicyBeat | kPolicyMotionPlus;
static_assert((kPolicyLoadHolds & (RT_WNET_FLAG_CLOCK | RT_WNET_FLAG_DI_HOLD | kWiinetPolicySettings | kPolicyBeat |
                                   kPolicyMotionPlus)) == 0u,
              "every setup mark needs its own bit");
constexpr char kPolicyMismatchError[] = "RiftPlay: the consoles set up the game differently, so it stopped. Try again.";
constexpr char kPolicySettingsError[] =
    "RiftPlay: a console's game couldn't be set to the host's language or TV shape, so it stopped. Set that Wii's "
    "language and TV shape (Wii Settings) to the host's, then try again.";
// The error for a refusal: the settings one when they're all that differs.
const char* policy_mismatch_error(std::uint8_t local, std::uint8_t other) {
    return ((local ^ other) & kPolicyMask) == kWiinetPolicySettings ? kPolicySettingsError : kPolicyMismatchError;
}
constexpr char kPolicyTimeoutError[] = "RiftPlay: timed out checking the consoles' setup.";

void encode_policy(std::uint8_t role, std::uint8_t phase, std::uint8_t policy, std::uint32_t stream_print,
                   std::uint8_t out[24]) {
    SetupPacket p{};
    p.echo_ts = stream_print;
    p.role = role;
    p.phase = phase;
    p.flags = static_cast<std::uint8_t>(policy & kPolicyMask);
    encode_setup(p, out);
}

// Drop the setup packets still waiting on the socket once the policy check
// is over, so the game starts with an empty receive queue.
void drain_policy_packets(s32 sock) {
    std::uint8_t rx[64];
    for (unsigned i = 0; i < 64; ++i) {
        sockaddr_in from{};
        socklen_t flen = kIosAddressSize;
        // Stop when the socket is empty, not at a dropped datagram (0).
        if (wiinet_services->receive(sock, rx, sizeof(rx), 0, reinterpret_cast<sockaddr*>(&from), &flen) < 0) break;
    }
}

// Which background loads a console holds, in the log's words.
const char* load_holds_name(std::uint8_t policy) {
    switch (policy & kPolicyLoadHolds) {
        case 0u: return "off";
        case kPolicyJobHold: return "background jobs";
        case kPolicyLoadMark: return "finished loads";
        case kPolicySceneHold: return "scene loads";
        default: return "several kinds";
    }
}

void log_policy_mismatch(std::uint8_t local, std::uint8_t other) {
    wiinet_services->logf_fn("Wii netplay: stopped: the consoles set the game up differently (this Wii: clock sync %s, disc read holding %s, "
         "load holding %s, host's language and TV shape %s, host's music beat %s, Motion Plus %s; the other console: "
         "clock sync %s, disc read holding %s, load holding %s, host's language and TV shape %s, host's music beat %s, "
         "Motion Plus %s).\n",
         (local & RT_WNET_FLAG_CLOCK) ? "on" : "off", (local & RT_WNET_FLAG_DI_HOLD) ? "on" : "off",
         load_holds_name(local), (local & kWiinetPolicySettings) ? "yes" : "no",
         (local & kPolicyBeat) ? "yes" : "no", (local & kPolicyMotionPlus) ? "shared" : "not shared",
         (other & RT_WNET_FLAG_CLOCK) ? "on" : "off", (other & RT_WNET_FLAG_DI_HOLD) ? "on" : "off",
         load_holds_name(other), (other & kWiinetPolicySettings) ? "yes" : "no",
         (other & kPolicyBeat) ? "yes" : "no", (other & kPolicyMotionPlus) ? "shared" : "not shared");
}

struct PolicyPeer {
    std::uint32_t ip = 0;
    std::uint16_t port = 0;
    std::uint8_t role = 0;  // WNET_ROLE_GUEST or WNET_ROLE_WATCH
    bool reported = false;
    bool acked = false;
    std::uint8_t policy = 0;
};

// The setup checks read at most this many datagrams before going back to
// their resend and timeout checks, so a stream of packets (stray ones
// included) can't hold those up. The rest stay queued for the next pass.
constexpr int kPolicyRxBatch = 32;

// Which member a setup-check reply comes from, or `count` for none. The
// reply's role must match the member's, so a watcher on the guest's address
// isn't taken for the guest. IOS can report source port 0; the address then
// stands for the member only when exactly one member of that role has it.
unsigned policy_peer_for(const PolicyPeer* peers, unsigned count, const sockaddr_in& from, std::uint8_t role) {
    unsigned found = count;
    for (unsigned i = 0; i < count; ++i) {
        if (peers[i].role != role) continue;
        if (!same_endpoint(from, endpoint(peers[i].ip, peers[i].port))) continue;
        if (ntohs(from.sin_port) != 0) return i;
        if (found != count) return count;  // two members fit a reply with no port
        found = i;
    }
    return found;
}

void send_watchers_setup(s32 sock, const WiinetWatcherSlot slots[WNET_MAX_WATCHERS], const NetPackCheck& packs,
                         const SetupPacket& sp) {
    std::uint8_t tx[24];
    encode_setup(sp, tx);
    for (unsigned i = 0; i < WNET_MAX_WATCHERS; ++i) {
        if (!slots[i].active || slots[i].port == 0) continue;
        send_to_watcher(sock, slots[i], packs.datagram.data(), packs.datagram.size());
        send_to_watcher(sock, slots[i], tx, sizeof(tx));
    }
}

bool handle_host_watcher_packet(s32 sock, const sockaddr_in& from, const std::uint8_t* rx, s32 got,
                                const WiinetConfig& cfg, const NetPackCheck& packs,
                                WiinetWatcherSlot slots[WNET_MAX_WATCHERS], const SetupPacket& host_sp,
                                std::uint64_t host_seed, std::uint64_t& clock_start) {
    if (got <= 0 || cfg.watcher_count == 0) return false;
    const unsigned last_peer = cfg.peer_count ? cfg.peer_count - 1 : 0;
    const std::uint32_t from_ip = ntohl(from.sin_addr.s_addr);
    const std::uint16_t from_port = ntohs(from.sin_port);
    if (is_net_packs(rx, static_cast<std::size_t>(got))) {
        const std::uint16_t pkt_port = from_port != 0 ? from_port : net_packs_port(rx, static_cast<std::size_t>(got));
        if (from_ip == cfg.peer_ips[last_peer] && (pkt_port == 0 || pkt_port == cfg.peer_ports[last_peer])) return false;
        const int idx = wiinet_match_watcher_slot(cfg, slots, from_ip, pkt_port);
        if (idx < 0) return false;
        std::string watch_err;
        const auto result = packs.check(rx, static_cast<std::size_t>(got), "A watcher", watch_err,
                                        tr("The other console's pack list was cut short."));
        if (result == NetPackCheck::Result::Differs) {
            send_to_addr(sock, from_ip, pkt_port, packs.datagram.data(), packs.datagram.size());
            wiinet_free_watcher_slot(slots[idx]);
            wiinet_services->logf_fn("Wii netplay: refused watcher %u.%u.x.x: %s\n", (from_ip >> 24) & 255u, (from_ip >> 16) & 255u,
                 watch_err.c_str());
            return true;
        }
        if (result == NetPackCheck::Result::Match) {
            slots[idx].packs_ok = true;
            std::uint8_t tx[24];
            encode_setup(host_sp, tx);
            send_to_watcher(sock, slots[idx], packs.datagram.data(), packs.datagram.size());
            send_to_watcher(sock, slots[idx], tx, sizeof(tx));
        }
        return true;
    }
    SetupPacket rp{};
    if (got >= 24 && decode_setup(rx, static_cast<std::size_t>(got), rp) && rp.role == WNET_ROLE_WATCH) {
        if (from_ip == cfg.peer_ips[last_peer] && (from_port == 0 || from_port == cfg.peer_ports[last_peer])) return false;
        const int idx = wiinet_match_watcher_slot(cfg, slots, from_ip, from_port);
        if (idx < 0) return false;
        if (rp.phase == 2 && slots[idx].packs_ok) {
            slots[idx].phase2 = true;
            clock_start = wiinet_clock_start(clock_start, host_seed, gettime(), reported_clock(rp), kClockMargin);
        } else {
            std::uint8_t tx[24];
            encode_setup(host_sp, tx);
            send_to_watcher(sock, slots[idx], packs.datagram.data(), packs.datagram.size());
            send_to_watcher(sock, slots[idx], tx, sizeof(tx));
        }
        return true;
    }
    return false;
}

void apply_session_settings(WiinetSession& out, const WiinetConfig& cfg, std::uint8_t total_players,
                            std::uint8_t agreed_delay, std::uint8_t agreed_batch, std::uint8_t agreed_flags,
                            std::uint64_t agreed_seed) {
    out.total_players = total_players;
    out.delay = agreed_delay;
    out.max_batch = agreed_batch;
    out.low_bw = (agreed_flags & RT_WNET_FLAG_LOW_BW) != 0;
    out.clock_sync = (agreed_flags & RT_WNET_FLAG_CLOCK) != 0;
    out.di_hold = (agreed_flags & RT_WNET_FLAG_DI_HOLD) != 0;
    out.local_port = cfg.local_port;
    out.clock_seed_hi = static_cast<std::uint32_t>(agreed_seed >> 32);
    out.clock_seed_lo = static_cast<std::uint32_t>(agreed_seed);
    for (int i = 0; i < 4; ++i) out.rng_addrs[i] = cfg.rng_addrs[i];
    out.fault_type = cfg.fault_type;
    out.fault_frame = cfg.fault_frame;
}

bool run_watch_handshake(s32 sock, const WiinetConfig& cfg, const NetPackCheck& packs,
                         WiinetSession& out, std::string& error) {
    sockaddr_in host_addr = endpoint(cfg.peer_ips[0], cfg.peer_ports[0]);

    std::uint8_t tx[24], rx[kNetPackBytes];
    bool packs_ok = false;
    bool handshaked = false;
    std::uint8_t total_players = 2;
    std::uint8_t agreed_delay = cfg.delay != 0 ? cfg.delay : WNET_DEFAULT_DELAY;
    std::uint8_t agreed_batch = cfg.max_batch != 0 ? cfg.max_batch : WNET_DEFAULT_BATCH;
    std::uint8_t agreed_flags = 0;
    std::uint64_t agreed_seed = 0;

    const std::uint32_t start_tb = read_tb32();
    std::uint32_t last_send_tb = start_tb - kTicksPerSec;
    // Allow the player's full wait plus the host's five seconds for watchers.
    constexpr std::uint32_t kWatchWaitSeconds = kPeerWaitSeconds + 6u;
    std::uint32_t countdown_shown = ~0u;
    bool heard_host = false;

    while (static_cast<std::uint32_t>(read_tb32() - start_tb) < kWatchWaitSeconds * kTicksPerSec) {
        const std::uint32_t now_tb = read_tb32();
        show_wait_countdown(start_tb, now_tb, kWatchWaitSeconds, countdown_shown);
        if (static_cast<std::uint32_t>(now_tb - last_send_tb) >= kTicksPerSec / 4u) {
            wiinet_services->RoomSend_fn(sock, packs.datagram.data(), static_cast<s32>(packs.datagram.size()), 0,
                       reinterpret_cast<sockaddr*>(&host_addr), kIosAddressSize);
            SetupPacket hello{};
            hello.role = WNET_ROLE_WATCH;
            hello.phase = 1;
            encode_setup(hello, tx);
            wiinet_services->RoomSend_fn(sock, tx, sizeof(tx), 0, reinterpret_cast<sockaddr*>(&host_addr), kIosAddressSize);
            last_send_tb = now_tb;
        }
        sockaddr_in from{};
        socklen_t flen = kIosAddressSize;
        const s32 got = wiinet_services->receive(sock, rx, sizeof(rx), 0, reinterpret_cast<sockaddr*>(&from), &flen);
        if (got > 0 && same_endpoint(from, host_addr)) {
            heard_host = true;
            const auto result = packs.check(rx, static_cast<std::size_t>(got), "The host", error,
                                            tr("The other console's pack list was cut short."), &out.host_settings);
            if (result == NetPackCheck::Result::Match) {
                packs_ok = true;
            } else if (result == NetPackCheck::Result::Differs) {
                wiinet_services->RoomSend_fn(sock, packs.datagram.data(), static_cast<s32>(packs.datagram.size()), 0,
                           reinterpret_cast<sockaddr*>(&host_addr), kIosAddressSize);
                wiinet_services->logf_fn("Wii netplay: refused: %s\n", error.c_str());
                return false;
            }
            if (result != NetPackCheck::Result::Other) {
                wiinet_services->usleep_fn(10000);
                continue;
            }
            SetupPacket rp{};
            if (got >= 24 && decode_setup(rx, static_cast<std::size_t>(got), rp) && rp.role == WNET_ROLE_HOST &&
                packs_ok) {
                if (rp.phase == 1) {
                    SetupPacket ack{};
                    ack.role = WNET_ROLE_WATCH;
                    ack.phase = 2;
                    ack.echo_ts = rp.echo_ts;
                    put_clock(ack);
                    encode_setup(ack, tx);
                    wiinet_services->RoomSend_fn(sock, tx, sizeof(tx), 0, reinterpret_cast<sockaddr*>(&host_addr), kIosAddressSize);
                } else if (rp.phase == 3) {
                    total_players = rp.total_players;
                    agreed_delay = rp.delay;
                    agreed_batch = rp.max_batch;
                    agreed_flags = rp.flags;
                    agreed_seed = (static_cast<std::uint64_t>(rp.seed_hi) << 32) | rp.seed_lo;
                    handshaked = true;
                    break;
                }
            }
        }
        wiinet_services->usleep_fn(10000);
    }

    if (!handshaked || total_players < 1 || total_players > WNET_MAX_SEATS) {
        error = handshaked ? "RiftPlay: host sent invalid player count"
                           : wiinet_wait_timeout_error(false, 1, 1, heard_host, kWatchWaitSeconds);
        return false;
    }

    drain_policy_packets(sock);

    out.active = true;
    apply_session_settings(out, cfg, total_players, agreed_delay, agreed_batch, agreed_flags, agreed_seed);
    out.role = WNET_ROLE_WATCH;
    out.peers[0] = {cfg.peer_ips[0], cfg.peer_ports[0]};
    out.local_count = 0;
    out.local_start = 0;
    out.peer_ip = cfg.peer_ips[0];
    out.peer_port = cfg.peer_ports[0];
    out.seat_note = "Watching only. All Wii Remotes are turned off.";
    out.seat_note_tr = tr("Watching only. All Wii Remotes are turned off.");

    show_connected();
    wiinet_services->logf_fn("Wii netplay: watching %u players (delay %u frames, batch %u, clock %s, di_hold %s)\n",
         out.total_players, out.delay, out.max_batch, out.clock_sync ? "on" : "off", out.di_hold ? "on" : "off");
    wiinet_services->logf_fn("Wii netplay: %s\n", out.seat_note.c_str());
    return true;
}

}  // namespace

bool open_wiinet_session(const WiinetConfig& cfg, const NetPackCheck& packs, WiinetSession& out, std::string& error) {
    out = WiinetSession{};

    // The network was closed for the launch's IOS reload and has to come
    // back here. On Wi-Fi that rejoin can take half a minute or fail once
    // (a tester's Wii gave up after 32 s while the other console, on a
    // cable, was up in 4 s), so one failure gets a second try.
    std::string net_err;
    if (!wiinet_services->NetStart_fn(net_err, true)) {
        wiinet_services->logf_fn("Wii netplay: the network did not come back for the game (%s); trying once more.\n", net_err.c_str());
        net_err.clear();
        if (!wiinet_services->NetStart_fn(net_err, true)) {
            error = "RiftPlay: could not start network: " + net_err;
            return false;
        }
    }

    const s32 sock = wiinet_services->net_socket_fn(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0) {
        error = "RiftPlay: net_socket failed (" + std::to_string(sock) + ")";
        return false;
    }
    // The session owns both handles from here on: the DOL's side closes them
    // on every failure (open_wiinet_session), also one without memory left.
    out.socket = sock;

    sockaddr_in local_addr{};
    local_addr.sin_family = AF_INET;
    local_addr.sin_port = htons(cfg.local_port);
    local_addr.sin_addr.s_addr = INADDR_ANY;
    if (wiinet_services->net_bind_fn(sock, reinterpret_cast<sockaddr*>(&local_addr), sizeof(local_addr)) < 0) {
        error = "RiftPlay: could not bind UDP port " + std::to_string(cfg.local_port);
        return false;
    }

    const s32 flags = wiinet_services->net_fcntl_fn(sock, F_GETFL, 0);
    if (flags < 0 || wiinet_services->net_fcntl_fn(sock, F_SETFL, flags | kIosNonBlock) < 0) {
        error = "RiftPlay: could not make UDP socket nonblocking";
        return false;
    }

    // The game changes to this one, on the same port, when IOS stops answering
    // for the first (wnet_change_socket). Without it the game goes as before.
    out.spare_socket = wiinet_services->net_socket_fn(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (out.spare_socket >= 0) {
        const s32 spare_flags = wiinet_services->net_fcntl_fn(out.spare_socket, F_GETFL, 0);
        if (spare_flags < 0 || wiinet_services->net_fcntl_fn(out.spare_socket, F_SETFL, spare_flags | kIosNonBlock) < 0) {
            wiinet_services->net_close_fn(out.spare_socket);
            out.spare_socket = -1;
        }
    }
    if (out.spare_socket < 0) wiinet_services->logf_fn("Wii netplay: no spare connection; IOS gave no second socket.\n");

    const s32 net_fd = riftwii::plugin::host().ios_open("/dev/net/ip/top", 0);
    if (net_fd < 0) {
        error = "RiftPlay: /dev/net/ip/top did not open (" + std::to_string(net_fd) + ")";
        return false;
    }
    out.net_fd = net_fd;

    sockaddr_in addresses[kMaxWiinetPeers]{};
    g_other_setup_version = false;
    out.peer_count = cfg.peer_count;
    for (unsigned index = 0; index < cfg.peer_count; ++index) {
        out.peers[index] = {cfg.peer_ips[index], cfg.peer_ports[index]};
        addresses[index] = endpoint(cfg.peer_ips[index], cfg.peer_ports[index]);
    }
    auto& peer_addr = addresses[0];

    /* Start with the host's clock and move back for earlier guests, so it
     * differs each session (a game that seeds its random numbers from the
     * clock doesn't replay the same ones every time) and stays the size of
     * the real clock every other read sees. A small value made the shared
     * clock jump back from the real one, and games that remember their
     * first read (Excite Truck's KERNEL_GetTimeMs) then crashed. The guest
     * takes the host's value. */
    const std::uint64_t host_seed = gettime();
    std::uint8_t agreed_flags =
        (cfg.low_bw ? RT_WNET_FLAG_LOW_BW : 0u) | (cfg.clock_sync ? RT_WNET_FLAG_CLOCK : 0u) |
        (cfg.di_hold ? RT_WNET_FLAG_DI_HOLD : 0u);
    const unsigned last_peer = cfg.peer_count ? cfg.peer_count - 1 : 0;

    // Every console waited for is named: a host of three waits for two, and
    // naming only the last one hid the other in a tester's report.
    const char* const role_name =
        cfg.role == WNET_ROLE_HOST ? "host" : (cfg.role == WNET_ROLE_WATCH ? "watcher" : "guest");
    if (cfg.peer_count == 0) {
        wiinet_services->logf_fn("Wii netplay: host on UDP %u waiting for its watchers...\n", cfg.local_port);
    } else {
        wiinet_services->logf_fn("Wii netplay: %s on UDP %u waiting for %u console%s: %s...\n", role_name,
                                 cfg.local_port, static_cast<unsigned>(cfg.peer_count), cfg.peer_count == 1 ? "" : "s",
                                 masked_peers(cfg).c_str());
    }

    if (cfg.role == WNET_ROLE_HOST) open_wiinet_port_map(cfg, out.port_map);
    if (cfg.role == WNET_ROLE_WATCH) {
        return run_watch_handshake(sock, cfg, packs, out, error);
    }

    std::uint8_t tx[24], rx[kNetPackBytes];
    bool handshaked = false;
    std::uint32_t rtt_ms = 0;
    std::uint8_t total_players = cfg.local_count;
    std::uint8_t expected_total = cfg.total_players;
    std::uint8_t local_start = 0;
    std::uint64_t agreed_seed = host_seed;
    // The earliest clock heard so far (wiinet_clock_start).
    std::uint64_t clock_start = host_seed;
    std::uint8_t agreed_delay = cfg.delay != 0 ? cfg.delay : WNET_DEFAULT_DELAY;
    std::uint8_t agreed_batch = cfg.max_batch != 0 ? cfg.max_batch : WNET_DEFAULT_BATCH;
    // The mod pack check (riftwii/netplaypacks.hpp): each side sends its
    // list until the setup ends, and agrees only once the other's list
    // matched its own.
    const char* const who = cfg.role == WNET_ROLE_HOST ? "The guest" : "The host";
    // Any packet from each peer, for the error if the wait runs out.
    bool heard[kMaxWiinetPeers]{};
    bool matched[kMaxWiinetPeers]{};
    std::uint32_t trips[kMaxWiinetPeers]{};
    WiinetTrips samples[kMaxWiinetPeers];
    unsigned ready_count = 0;
    WiinetWatcherSlot watchers[WNET_MAX_WATCHERS]{};
    bool guest_ready = false;
    std::uint32_t guest_echo_ts = 0;
    std::uint32_t guest_ready_tb = 0;

    const std::uint32_t start_tb = read_tb32();
    std::uint32_t last_send_tb = start_tb - kTicksPerSec;
    std::uint32_t last_packs_tb = start_tb - kTicksPerSec;
    auto send_packs = [&]() {
        for (unsigned index = 0; index < cfg.peer_count; ++index)
            send_to_addr(sock, cfg.peer_ips[index], cfg.peer_ports[index], packs.datagram.data(), packs.datagram.size());
    };
    std::uint32_t countdown_shown = ~0u;
    bool timed_out = false;

    for (;;) {
        const std::uint32_t now_tb = read_tb32();
        // With no guest to wait for, the first watcher starts the count.
        if (cfg.peer_count == 0 && !guest_ready && wiinet_count_watchers_ready(watchers) != 0) {
            guest_ready = true;
            guest_ready_tb = now_tb;
        }
        if (!guest_ready && static_cast<std::uint32_t>(now_tb - start_tb) >= kPeerWaitSeconds * kTicksPerSec) {
            timed_out = true;
            break;
        }
        // A host with every guest ready starts within seconds: the count
        // stops there rather than run on toward a limit no longer kept.
        if (!guest_ready) show_wait_countdown(start_tb, now_tb, kPeerWaitSeconds, countdown_shown);
        SetupPacket host_sp{};
        host_sp.role = WNET_ROLE_HOST;
        host_sp.local_count = cfg.local_count;
        host_sp.total_players = cfg.total_players;
        host_sp.delay = agreed_delay;
        host_sp.max_batch = agreed_batch;
        host_sp.flags = agreed_flags;
        host_sp.phase = 1;
        host_sp.echo_ts = now_tb;
        host_sp.seed_hi = static_cast<std::uint32_t>(agreed_seed >> 32);
        host_sp.seed_lo = static_cast<std::uint32_t>(agreed_seed);
        if (static_cast<std::uint32_t>(now_tb - last_packs_tb) >= kTicksPerSec / 4u) {
            send_packs();
            // The host sends to a watcher only once it heard from it, which
            // its router may not let happen until something went out.
            if (cfg.watcher_count != 0) wiinet_services->RoomOpenWays_fn(sock);
            last_packs_tb = now_tb;
        }
        sockaddr_in from{};
        socklen_t flen = kIosAddressSize;
        if (cfg.role == WNET_ROLE_HOST &&
            static_cast<std::uint32_t>(now_tb - last_send_tb) >= kTicksPerSec / 40u) {
            encode_setup(host_sp, tx);
            for (unsigned index = 0; index < cfg.peer_count; ++index)
                send_to_addr(sock, cfg.peer_ips[index], cfg.peer_ports[index], tx, sizeof(tx));
            send_watchers_setup(sock, watchers, packs, host_sp);
            last_send_tb = now_tb;
        }
        const s32 got = wiinet_services->receive(sock, rx, sizeof(rx), 0, reinterpret_cast<sockaddr*>(&from), &flen);
        const unsigned sender = setup_sender(from, addresses, cfg.peer_count);
        const bool from_peer = got > 0 && sender < cfg.peer_count;
        if (from_peer) heard[sender] = true;
        bool pack_list = false;
        if (cfg.role == WNET_ROLE_HOST && got > 0 && !from_peer)
            handle_host_watcher_packet(sock, from, rx, got, cfg, packs, watchers, host_sp, host_seed, clock_start);
        if (from_peer) {
            const auto result = packs.check(rx, static_cast<std::size_t>(got), who, error,
                                            tr("The other console's pack list was cut short."),
                                            cfg.role == WNET_ROLE_HOST ? nullptr : &out.host_settings);
            if (result == NetPackCheck::Result::Match) {
                matched[sender] = true;
            } else if (result == NetPackCheck::Result::Differs) {
                // The other side learns it too, should its own check not
                // have run yet.
                send_packs();
                wiinet_services->logf_fn("Wii netplay: refused: %s\n", error.c_str());
                return false;
            }
            // Still on to the start check below: a console that keeps
            // sending its list must not hold the others here.
            pack_list = result != NetPackCheck::Result::Other;
        }
        SetupPacket rp{};
        if (from_peer && !pack_list && got == 24 && decode_setup(rx, static_cast<std::size_t>(got), rp)) {
            if (cfg.role == WNET_ROLE_HOST) {
                if (rp.role == WNET_ROLE_GUEST && rp.phase == 2) {
                    auto& peer = out.peers[sender];
                    const unsigned start = rp.flags >> 6;
                    const unsigned first = start ? start : cfg.local_count;
                    if (!rp.local_count || first < cfg.local_count || first + rp.local_count > WNET_MAX_SEATS ||
                        (expected_total && rp.total_players && expected_total != rp.total_players)) {
                        error = "RiftPlay: player counts do not match between consoles";
                        return false;
                    }
                    // The guest answers only after its own check passed; this
                    // side waits for its own too.
                    if (matched[sender]) {
                        // Keep the minimum for the connection log and batching.
                        clock_start =
                            wiinet_clock_start(clock_start, host_seed, gettime(), reported_clock(rp), kClockMargin);
                        const std::uint32_t sample_ms = (now_tb - rp.echo_ts) / (kTicksPerSec / 1000u);
                        samples[sender].add(sample_ms);
                        if (!peer.seats || sample_ms < trips[sender]) trips[sender] = sample_ms;
                        if (!peer.seats) {
                            if (rp.total_players) expected_total = rp.total_players;
                            peer.seats = ((1u << rp.local_count) - 1u) << first;
                            total_players += rp.local_count;
                            guest_ready = ++ready_count == cfg.peer_count;
                            guest_echo_ts = rp.echo_ts;
                            guest_ready_tb = now_tb;
                        }
                    }
                }
            } else if (rp.role == WNET_ROLE_HOST) {
                local_start = cfg.local_start ? cfg.local_start : rp.local_count;
                if (!rp.local_count || local_start < rp.local_count || local_start + cfg.local_count > WNET_MAX_SEATS ||
                    (rp.phase == 3 && (rp.total_players < local_start + cfg.local_count ||
                                     rp.total_players > WNET_MAX_SEATS ||
                                     (cfg.total_players && cfg.total_players != rp.total_players)))) {
                    error = "RiftPlay: player counts do not match between consoles";
                    return false;
                }
                // Answer only after the host's list matched this one.
                if (matched[sender]) {
                    total_players = rp.total_players;
                    agreed_seed = (static_cast<std::uint64_t>(rp.seed_hi) << 32) | rp.seed_lo;
                    agreed_delay = rp.delay;
                    agreed_batch = rp.max_batch;
                    if (rp.phase == 1) {
                        SetupPacket ack{};
                        ack.role = WNET_ROLE_GUEST;
                        ack.local_count = cfg.local_count;
                        ack.total_players = cfg.total_players;
                        ack.delay = agreed_delay;
                        ack.max_batch = agreed_batch;
                        // The two high bits are unused in a probe reply. Zero
                        // keeps the original two-console seat assignment.
                        ack.flags = (rp.flags & 0x3fu) | (cfg.local_start << 6);
                        ack.phase = 2;
                        ack.echo_ts = rp.echo_ts;
                        put_clock(ack);
                        encode_setup(ack, tx);
                        wiinet_services->RoomSend_fn(sock, tx, sizeof(tx), 0, reinterpret_cast<sockaddr*>(&peer_addr), kIosAddressSize);
                    } else if (rp.phase == 3) {
                        agreed_flags = rp.flags;
                        handshaked = confirm_setup(sock, addresses, 1, rp, false);
                        break;
                    }
                }
            }
        }
        const bool sampled = guest_ready && now_tb - guest_ready_tb >= 3u * kTicksPerSec;
        if (cfg.role == WNET_ROLE_HOST && sampled &&
            wiinet_host_ready_to_start(cfg, watchers, guest_ready, now_tb, guest_ready_tb, kTicksPerSec)) {
            std::uint32_t missing_ips[WNET_MAX_WATCHERS]{};
            const unsigned missing_count = wiinet_missing_watcher_ips(cfg, watchers, missing_ips);
            for (unsigned mi = 0; mi < missing_count; ++mi) {
                const std::uint32_t ip = missing_ips[mi];
                wiinet_services->logf_fn("Wii netplay: watcher %u.%u.x.x did not answer; starting without it.\n", (ip >> 24) & 255u,
                     (ip >> 16) & 255u);
            }
            unsigned occupied = (1u << cfg.local_count) - 1u;
            for (unsigned index = 0; index < cfg.peer_count; ++index) {
                auto& peer = out.peers[index];
                occupied |= peer.seats;
                if (trips[index] > rtt_ms) rtt_ms = trips[index];
            }
            if (total_players > WNET_MAX_SEATS || occupied != (1u << total_players) - 1u ||
                (expected_total && expected_total != total_players)) {
                error = "RiftPlay: player counts do not match between consoles";
                return false;
            }
            agreed_delay = wiinet_sampled_delay(cfg, samples);
            agreed_batch = wiinet_batch(agreed_batch, agreed_delay, rtt_ms, wiinet_relays(cfg));
            if (clock_start != host_seed) {
                const unsigned behind_s = static_cast<unsigned>((host_seed - clock_start) / TB_TIMER_CLOCK / 1000u);
                wiinet_services->logf_fn("Wii netplay: another console's clock is %u s behind this one's; the shared clock starts "
                     "from the earliest so no console's timers wait for a time it hasn't reached.\n",
                     behind_s);
                agreed_seed = clock_start;
            }
            SetupPacket go{};
            for (int g = 0; g < 6; ++g) {
                go.role = WNET_ROLE_HOST;
                go.local_count = cfg.local_count;
                go.total_players = total_players;
                go.delay = agreed_delay;
                go.max_batch = agreed_batch;
                go.flags = agreed_flags;
                go.phase = 3;
                go.echo_ts = guest_echo_ts;
                go.seed_hi = static_cast<std::uint32_t>(agreed_seed >> 32);
                go.seed_lo = static_cast<std::uint32_t>(agreed_seed);
                encode_setup(go, tx);
                for (unsigned index = 0; index < cfg.peer_count; ++index)
                    send_to_addr(sock, cfg.peer_ips[index], cfg.peer_ports[index], tx, sizeof(tx));
                for (unsigned wi = 0; wi < WNET_MAX_WATCHERS; ++wi) {
                    if (watchers[wi].active && watchers[wi].packs_ok && watchers[wi].phase2) {
                        send_to_watcher(sock, watchers[wi], tx, sizeof(tx));
                    }
                }
                wiinet_services->usleep_fn(5000);
            }
            handshaked = confirm_setup(sock, addresses, cfg.peer_count, go, true);
            // Watchers answer nothing here, and a short Wi-Fi gap can take all
            // six: say it again for a second, more slowly.
            bool any_watcher = false;
            for (const auto& watcher : watchers) any_watcher |= watcher.active && watcher.packs_ok && watcher.phase2;
            encode_setup(go, tx);
            for (int g = 0; handshaked && any_watcher && g < 10; ++g) {
                wiinet_services->usleep_fn(100000);
                for (unsigned wi = 0; wi < WNET_MAX_WATCHERS; ++wi) {
                    if (watchers[wi].active && watchers[wi].packs_ok && watchers[wi].phase2)
                        send_to_watcher(sock, watchers[wi], tx, sizeof(tx));
                }
            }
            break;
        }
        // Rest only when nothing is waiting, so a backlog drains at once
        // instead of a hundred packets a second.
        if (got <= 0) wiinet_services->usleep_fn(10000);
    }

    if (!handshaked) {
        if (g_other_setup_version) {
            error = "RiftPlay: the other console has another version of RiftWii. Put the same version on every "
                    "console, then try again.";
            return false;
        }
        if (!timed_out) {
            // Every console was there, then the last check (confirm_setup)
            // went unanswered for a few seconds.
            error = "RiftPlay: the consoles lost each other just as the game was starting. Try again.";
            return false;
        }
        // Which console the wait was for, one line each, so a report from
        // any console of the room shows which one never came.
        const bool hosting = cfg.role == WNET_ROLE_HOST;
        unsigned missing = 0;
        for (unsigned index = 0; index < cfg.peer_count && index < kMaxWiinetPeers; ++index) {
            const bool ready = hosting && out.peers[index].seats != 0;
            if (hosting && !ready) ++missing;
            const char* state = "answered but never started the game";
            if (!heard[index]) state = "never answered";
            else if (ready) state = "was ready";
            else if (hosting) state = "answered but never got ready";
            const std::uint32_t ip = cfg.peer_ips[index];
            wiinet_services->logf_fn("Wii netplay: %u.%u.x.x:%u %s.\n", (ip >> 24) & 255u, (ip >> 16) & 255u,
                                     static_cast<unsigned>(cfg.peer_ports[index]), state);
        }
        error = wiinet_wait_timeout_error(hosting, cfg.peer_count, missing, heard[0], kPeerWaitSeconds);
        return false;
    }

    // Drain any stray setup packets before launching the game.
    drain_policy_packets(sock);

    out.active = true;
    apply_session_settings(out, cfg, total_players, agreed_delay, agreed_batch, agreed_flags, agreed_seed);
    out.role = cfg.role;
    out.local_count = cfg.local_count;
    out.local_start = local_start;
    out.fixed_delay = cfg.role == WNET_ROLE_HOST && cfg.delay != 0;
    out.lead_goal = wiinet_lead_goal(cfg);
    out.peer_ip = cfg.peer_ips[last_peer];
    out.peer_port = cfg.peer_ports[last_peer];
    if (cfg.role == WNET_ROLE_HOST) {
        for (unsigned wi = 0; wi < WNET_MAX_WATCHERS; ++wi) {
            if (watchers[wi].active && watchers[wi].packs_ok && watchers[wi].phase2 && watchers[wi].port != 0) {
                out.watcher_ips[out.watcher_count] = watchers[wi].ip;
                out.watcher_ports[out.watcher_count] = watchers[wi].port;
                ++out.watcher_count;
            }
        }
    }

    wnet_seat_map map{};
    wnet_seat_map_init(&map, out.role, out.total_players, out.local_count, out.local_start);
    char note[192];
    wnet_format_seat_note(&map, note, sizeof(note));
    out.seat_note = note;

    show_connected();
    wiinet_services->logf_fn("Wii netplay: connected (RTT ~%u ms, delay %u frames, batch %u, clock %s, di_hold %s, watchers %u)\n",
         rtt_ms, out.delay, out.max_batch, out.clock_sync ? "on" : "off", out.di_hold ? "on" : "off",
         out.watcher_count);
    wiinet_services->logf_fn("Wii netplay: %s\n", out.seat_note.c_str());
    return true;
}

namespace {

// The save transfer's socket side. Its timing (offers, resends, give-ups,
// when a guest goes on) is NetSaveHostRun's and NetSaveGuestRun's
// (riftwii/netplaysave.hpp), host-tested on a made-up clock.

// Packets taken from the socket in one pass of a transfer loop, so its
// timers (resends, statuses, give-ups) still run under a steady stream.
constexpr int kSaveRxBatch = 64;
// Packets thrown away once the transfer is over, before the next step.
constexpr int kSaveDrainMax = 256;

void send_xfer(s32 sock, sockaddr_in& to, const NetSaveXfer& message) {
    static std::uint8_t buffer[kNetSaveXferMaxBytes] ATTRIBUTE_ALIGN(32);
    const std::size_t size = encode_net_save_xfer(message, buffer);
    wiinet_services->RoomSend_fn(sock, buffer, static_cast<s32>(size), 0, reinterpret_cast<sockaddr*>(&to), kIosAddressSize);
}

NetSaveXfer save_message(NetSaveMsg kind, std::uint32_t print, std::uint32_t size) {
    NetSaveXfer message;
    message.kind = kind;
    message.print = print;
    message.size = size;
    return message;
}

void drain_save_packets(s32 sock, std::uint8_t* rx, std::size_t size) {
    for (int n = 0; n < kSaveDrainMax; ++n)
        if (wiinet_services->net_recvfrom_fn(sock, rx, size, 0, nullptr, nullptr) <= 0) break;
}

// The host's consoles: all playing guests, then the watchers.
struct SavePeers final : NetSaveHostRun::Outbox {
    s32 sock = -1;
    const std::vector<std::uint8_t>* bundle = nullptr;
    std::uint32_t print = 0;
    std::uint32_t size = 0;
    unsigned count = 0;
    sockaddr_in addr[kNetSaveMaxPeers] = {};
    std::uint32_t ip[kNetSaveMaxPeers] = {};

    void offer(unsigned peer) override { send_xfer(sock, addr[peer], save_message(NetSaveMsg::Offer, print, size)); }
    void chunk(unsigned peer, std::uint32_t offset) override {
        send_xfer(sock, addr[peer], net_save_chunk(*bundle, print, offset));
    }
    void dropped(unsigned peer) override {
        wiinet_services->logf_fn("Netplay save: watcher %u.%u.x.x stopped answering; starting without it.\n", (ip[peer] >> 24) & 255u,
             (ip[peer] >> 16) & 255u);
    }
};

}  // namespace

void note_host_tv_shape(bool host_widescreen) {
    // A 16:9 picture on a 4:3 TV comes out narrow; a 4:3 one on a 16:9 TV
    // that widens it comes out wide.
    if (host_widescreen)
        wiinet_services->ProgressNote_fn(tr("The host's TV is set to 16:9, so the picture will look squeezed on this TV"),
                     "The host's TV is set to 16:9, so the picture will look squeezed on this TV");
    else
        wiinet_services->ProgressNote_fn(tr("The host's TV is set to 4:3, so the picture will look stretched on this TV"),
                     "The host's TV is set to 4:3, so the picture will look stretched on this TV");
}

bool send_wiinet_save(WiinetSession& session, const std::vector<std::uint8_t>& bundle, HostSaveNote note,
                      std::string& error) {
    SavePeers peers;
    peers.sock = session.socket;
    peers.bundle = &bundle;
    peers.print = net_save_print(bundle);
    peers.size = static_cast<std::uint32_t>(bundle.size());
    static_assert(kNetSaveMaxPeers >= WNET_MAX_PEERS + WNET_MAX_WATCHERS);
    const unsigned guests = session.peer_count;
    for (unsigned index = 0; index < guests; ++index) {
        const auto& guest = session.peers[index];
        peers.addr[index] = endpoint(guest.ip, guest.port);
        peers.ip[index] = guest.ip;
    }
    for (unsigned wi = 0; wi < session.watcher_count; ++wi) {
        peers.addr[guests + wi] = endpoint(session.watcher_ips[wi], session.watcher_ports[wi]);
        peers.ip[guests + wi] = session.watcher_ips[wi];
    }
    peers.count = guests + session.watcher_count;
    const std::uint32_t start_tb = read_tb32();
    NetSaveHostRun run(peers.size, peers.count, start_tb, kTicksPerSec, guests);
    NetShared shared;
    net_shared_split(bundle.data(), bundle.size(), shared);
    wiinet_services->logf_fn("Netplay save: sending %s%s (%u bytes, fingerprint %08x) to %u console(s)\n",
         shared.save_size == kNetSaveHeaderBytes ? "an empty save" : "the host's save",
         shared.miis != nullptr ? " and Miis" : "", static_cast<unsigned>(peers.size),
         static_cast<unsigned>(peers.print), peers.count);
    switch (note) {
    case HostSaveNote::SdSave:
        wiinet_services->ProgressNote_fn(tr("Sending your SD save to the other consoles"), "Sending your SD save to the other consoles");
        break;
    case HostSaveNote::CopiedFromWii:
        wiinet_services->ProgressNote_fn(tr("Copied your Wii save to the SD card; sending it"),
                     "Copied your Wii save to the SD card; sending it");
        break;
    case HostSaveNote::NoSaveYet:
        wiinet_services->ProgressNote_fn(tr("This game has no save yet: everyone starts fresh"),
                     "This game has no save yet: everyone starts fresh");
        break;
    case HostSaveNote::Fresh:
        wiinet_services->ProgressNote_fn(tr("Everyone starts a fresh save (the room's choice)"),
                     "Everyone starts a fresh save (the room's choice)");
        break;
    }
    std::uint8_t rx[kNetSaveXferMaxBytes] ATTRIBUTE_ALIGN(32);
    for (;;) {
        const std::uint32_t now_tb = read_tb32();
        // The statuses that came in first, so a console whose last one is
        // waiting here isn't taken for one that stopped answering.
        bool any = false;
        for (int n = 0; n < kSaveRxBatch; ++n) {
            sockaddr_in from{};
            socklen_t flen = kIosAddressSize;
            const s32 got = wiinet_services->receive(session.socket, rx, sizeof(rx), 0, reinterpret_cast<sockaddr*>(&from), &flen);
            if (got <= 0) break;
            any = true;
            NetSaveXfer message;
            if (!decode_net_save_xfer(rx, static_cast<std::size_t>(got), message) ||
                message.kind != NetSaveMsg::Status || message.print != peers.print || message.size != peers.size)
                continue;
            for (unsigned i = 0; i < peers.count; ++i) {
                if (!same_endpoint(from, peers.addr[i])) continue;
                if (run.status(i, message.offset, now_tb))
                    wiinet_services->logf_fn("Netplay save: %s %u.%u.x.x has the host's save (%.1f s)\n", i < guests ? "guest" : "watcher",
                         (peers.ip[i] >> 24) & 255u, (peers.ip[i] >> 16) & 255u,
                         static_cast<double>(now_tb - start_tb) / kTicksPerSec);
                break;
            }
        }
        const NetSaveHostRun::State state = run.step(now_tb, peers);
        if (state == NetSaveHostRun::State::Failed) {
            error = "RiftPlay: the other console stopped answering while it was getting your save.";
            return false;
        }
        if (state == NetSaveHostRun::State::Done) break;
        if (!any) wiinet_services->usleep_fn(2000);
    }
    // Every console has it: Done, repeated as the setup's release is, then
    // the watchers that dropped out are left out of the session.
    for (int round = 0; round < 6; ++round) {
        for (unsigned i = 0; i < peers.count; ++i)
            if (!run.dropped(i))
                send_xfer(session.socket, peers.addr[i], save_message(NetSaveMsg::Done, peers.print, peers.size));
        wiinet_services->usleep_fn(5000);
    }
    std::uint8_t kept = 0;
    for (unsigned i = guests; i < peers.count; ++i) {
        if (run.dropped(i)) continue;
        session.watcher_ips[kept] = session.watcher_ips[i - guests];
        session.watcher_ports[kept] = session.watcher_ports[i - guests];
        ++kept;
    }
    session.watcher_count = kept;
    drain_save_packets(session.socket, rx, sizeof(rx));
    return true;
}

bool receive_wiinet_save(WiinetSession& session, std::vector<std::uint8_t>&& copy,
                         std::vector<std::uint8_t>& bundle, std::string& error) {
    sockaddr_in host = endpoint(session.peer_ip, session.peer_port);
    const std::uint32_t start_tb = read_tb32();
    NetSaveGuestRun run(start_tb, kTicksPerSec);
    NetSaveReceiver& receiver = run.receiver();
    bool told_complete = false;
    unsigned shown_tenth = 0;
    std::uint8_t rx[kNetSaveXferMaxBytes] ATTRIBUTE_ALIGN(32);
    wiinet_services->ProgressNote_fn(tr("Getting the host's save"), "Getting the host's save");
    for (;;) {
        const std::uint32_t now_tb = read_tb32();
        bool any = false;
        for (int n = 0; n < kSaveRxBatch; ++n) {
            sockaddr_in from{};
            socklen_t flen = kIosAddressSize;
            const s32 got = wiinet_services->receive(session.socket, rx, sizeof(rx), 0, reinterpret_cast<sockaddr*>(&from), &flen);
            if (got <= 0) break;
            any = true;
            if (!same_endpoint(from, host)) continue;
            NetSaveXfer message;
            if (!decode_net_save_xfer(rx, static_cast<std::size_t>(got), message)) {
                // The host's setup check (sent again and again, so the one
                // taken here isn't missed).
                SetupPacket next{};
                if (got == 24 && decode_setup(rx, 24, next) && next.phase == kPolicyOffer) run.host_moved_on();
                continue;
            }
            const NetSaveReceiver::Step step = run.take(message, now_tb, error);
            if (step == NetSaveReceiver::Step::Failed) {
                error = "RiftPlay: " + error;
                return false;
            }
            if (step == NetSaveReceiver::Step::Offered) {
                told_complete = false;
                wiinet_services->logf_fn("Netplay save: the host offers its save (%u bytes, fingerprint %08x)\n",
                     static_cast<unsigned>(message.size), static_cast<unsigned>(message.print));
                if (!copy.empty() && receiver.use_copy(std::move(copy)))
                    wiinet_services->logf_fn("Netplay save: this console already has it from last session; nothing to send\n");
                // Gives back a copy that didn't match, before the download
                // needs the room.
                std::vector<std::uint8_t>().swap(copy);
            }
        }
        if (receiver.complete() && !told_complete) {
            told_complete = true;
            wiinet_services->logf_fn("Netplay save: got the host's save (%.1f s)\n", static_cast<double>(now_tb - start_tb) / kTicksPerSec);
        }
        if (run.status_due(now_tb)) send_xfer(session.socket, host, receiver.status());
        if (receiver.offered() && receiver.size() > 64u * 1024u && !receiver.complete()) {
            const unsigned tenth = static_cast<unsigned>(std::uint64_t(receiver.received()) * 10u / receiver.size());
            if (tenth != shown_tenth) {
                shown_tenth = tenth;
                const std::string percent = std::to_string(tenth * 10u);
                const std::string shown = tr("Getting the host's save ({1}%)", {percent});
                const std::string english = "Getting the host's save (" + percent + "%)";
                wiinet_services->ProgressNote_fn(shown.c_str(), english.c_str());
            }
        }
        std::string why;
        const NetSaveGuestRun::State state = run.check(now_tb, why);
        if (state == NetSaveGuestRun::State::Failed) {
            error = "RiftPlay: " + why;
            return false;
        }
        if (state == NetSaveGuestRun::State::Done) {
            if (run.end() == NetSaveGuestRun::End::MovedOn)
                wiinet_services->logf_fn("Netplay save: the host went on to its setup check; going on with its save\n");
            else if (run.end() == NetSaveGuestRun::End::Quiet)
                wiinet_services->logf_fn("Netplay save: the host's go-ahead didn't come; going on with its save\n");
            break;
        }
        if (!any) wiinet_services->usleep_fn(2000);
    }
    bundle = std::move(receiver.bundle());
    drain_save_packets(session.socket, rx, sizeof(rx));
    return true;
}

bool confirm_wiinet_policy(WiinetSession& session, std::uint8_t local_policy, std::string& error) {
    local_policy = static_cast<std::uint8_t>(local_policy & kPolicyMask);
    const auto matches = [&](const SetupPacket& remote) {
        if (remote.echo_ts != session.stream_print) {
            wiinet_services->logf_fn("Wii netplay: the consoles differ in the music and movies they found, in sharing the "
                                     "buttons the game reads through WPADRead, in stopping its tunes at once, in "
                                     "setting a missing timer, in the beat in Poserobics or in the graphics wait.\n");
            return false;
        }
        return (remote.flags & kPolicyMask) == local_policy;
    };
    const s32 sock = session.socket;
    const std::uint32_t send_every = kTicksPerSec / 50u;
    const std::uint32_t timeout = 20u * kTicksPerSec;
    std::uint8_t tx[24], rx[24];
    if (session.role == WNET_ROLE_HOST) {
        PolicyPeer peers[WNET_MAX_PEERS + WNET_MAX_WATCHERS];
        unsigned count = 0;
        for (unsigned index = 0; index < session.peer_count; ++index) {
            const auto& peer = session.peers[index];
            peers[count++] = PolicyPeer{peer.ip, peer.port, WNET_ROLE_GUEST};
        }
        for (unsigned wi = 0; wi < session.watcher_count && wi < WNET_MAX_WATCHERS; ++wi) {
            if (session.watcher_ips[wi] == 0 || session.watcher_ports[wi] == 0) continue;
            peers[count++] = PolicyPeer{session.watcher_ips[wi], session.watcher_ports[wi], WNET_ROLE_WATCH};
        }
        auto send_all = [&](std::uint8_t phase, std::uint8_t policy) {
            encode_policy(WNET_ROLE_HOST, phase, policy, session.stream_print, tx);
            for (unsigned i = 0; i < count; ++i) send_to_addr(sock, peers[i].ip, peers[i].port, tx, sizeof(tx));
        };
        auto refuse = [&]() {
            for (int i = 0; i < 30; ++i) {
                send_all(kPolicyRefuse, local_policy);
                wiinet_services->usleep_fn(10000);
            }
        };
        // Wait until every member has offered its installed policy.
        std::uint32_t start = read_tb32(), last_send = start - send_every;
        bool mismatch = false;
        std::uint8_t other_policy = 0;
        for (;;) {
            const std::uint32_t now = read_tb32();
            if (now - start >= timeout) {
                wiinet_services->logf_fn("Wii netplay: timed out waiting for the other console's setup check.\n");
                error = kPolicyTimeoutError;
                return false;
            }
            if (now - last_send >= send_every) {
                send_all(kPolicyOffer, local_policy);
                last_send = now;
            }
            bool drained = false;
            for (int n = 0; n < kPolicyRxBatch; ++n) {
                sockaddr_in from{};
                socklen_t flen = kIosAddressSize;
                const s32 got = wiinet_services->receive(sock, rx, sizeof(rx), 0, reinterpret_cast<sockaddr*>(&from), &flen);
                // A dropped datagram (0) isn't an empty socket: a watcher's
                // offer may still be queued behind it.
                if (got < 0) {
                    drained = true;
                    break;
                }
                if (got != 24) continue;
                SetupPacket rp{};
                if (!decode_setup(rx, static_cast<std::size_t>(got), rp) || rp.phase != kPolicyOffer) continue;
                const unsigned idx = policy_peer_for(peers, count, from, rp.role);
                if (idx == count) continue;
                const std::uint8_t policy = static_cast<std::uint8_t>(rp.flags & kPolicyMask);
                if (!peers[idx].reported) {
                    peers[idx].reported = true;
                    peers[idx].policy = policy;
                }
                if (!matches(rp)) {
                    mismatch = true;
                    other_policy = policy;
                }
            }
            // A watcher that never answers (one that couldn't install the
            // host's save stops before this check) is left out after 8
            // seconds, as at the connect, well inside the guest's own 20:
            // the guest's answer is still needed. The game keeps the
            // watcher's address and sends to it as to one that turned off
            // mid-game.
            // Only once this pass has read every packet waiting, so an
            // answer already queued still counts; from 9 seconds on even
            // without that, so a steady stream of other packets can't hold
            // the start until the 20-second timeout.
            const std::uint32_t waited = now - start;
            const bool watcher_late = waited >= 9u * kTicksPerSec || (drained && waited >= 8u * kTicksPerSec);
            // Every player is needed, and somebody to play for: a host alone
            // with watchers goes on with the ones that did answer.
            bool players_in = true, any_in = false;
            for (unsigned i = 0; i < count; ++i) {
                any_in = any_in || peers[i].reported;
                if (i < session.peer_count) players_in = players_in && peers[i].reported;
            }
            if (watcher_late && players_in && any_in) {
                unsigned kept = 0;
                for (unsigned i = 0; i < count; ++i) {
                    if (i < session.peer_count || peers[i].reported) {
                        peers[kept++] = peers[i];
                        continue;
                    }
                    wiinet_services->logf_fn("Wii netplay: watcher %u.%u.x.x did not answer the setup check; starting without it.\n",
                         (peers[i].ip >> 24) & 255u, (peers[i].ip >> 16) & 255u);
                }
                count = kept;
            }
            if (mismatch) break;
            bool all_reported = true;
            for (unsigned i = 0; i < count; ++i) all_reported = all_reported && peers[i].reported;
            if (all_reported) break;
            wiinet_services->usleep_fn(2000);
        }
        // The host's own game must see the language and TV shape it sent:
        // consoles that all missed them would otherwise agree with each other.
        const bool settings_missed = (local_policy & kWiinetPolicySettings) == 0;
        if (mismatch || settings_missed) {
            if (mismatch) log_policy_mismatch(local_policy, other_policy);
            else wiinet_services->logf_fn("Wii netplay: stopped: this game doesn't see the language and TV shape this console sent.\n");
            refuse();
            error = settings_missed ? kPolicySettingsError : policy_mismatch_error(local_policy, other_policy);
            return false;
        }
        const auto confirm_phase = [&](std::uint8_t phase, std::uint8_t answer) {
            start = read_tb32();
            last_send = start - send_every;
            for (;;) {
                const std::uint32_t now = read_tb32();
                if (now - start >= timeout) {
                    wiinet_services->logf_fn("Wii netplay: timed out waiting for the other console's setup check.\n");
                    error = kPolicyTimeoutError;
                    return false;
                }
                if (now - last_send >= send_every) {
                    send_all(phase, local_policy);
                    last_send = now;
                }
                for (int n = 0; n < kPolicyRxBatch; ++n) {
                    sockaddr_in from{};
                    socklen_t flen = kIosAddressSize;
                    const s32 got = wiinet_services->receive(sock, rx, sizeof(rx), 0,
                                                             reinterpret_cast<sockaddr*>(&from), &flen);
                    if (got <= 0) break;
                    if (got != 24) continue;
                    SetupPacket rp{};
                    if (!decode_setup(rx, static_cast<std::size_t>(got), rp) || rp.phase != answer) continue;
                    const unsigned idx = policy_peer_for(peers, count, from, rp.role);
                    if (idx == count) continue;
                    const std::uint8_t policy = static_cast<std::uint8_t>(rp.flags & kPolicyMask);
                    if (!matches(rp)) {
                        mismatch = true;
                        other_policy = policy;
                    } else {
                        peers[idx].acked = true;
                    }
                }
                if (mismatch) break;
                bool all_acked = true;
                for (unsigned i = 0; i < count; ++i) all_acked = all_acked && peers[i].acked;
                if (all_acked) return true;
                wiinet_services->usleep_fn(2000);
            }
            log_policy_mismatch(local_policy, other_policy);
            refuse();
            error = policy_mismatch_error(local_policy, other_policy);
            return false;
        };
        // Accept only once every member has acknowledged the same policy.
        if (!confirm_phase(kPolicyAccept, kPolicyAck)) return false;
        // Release both sides together, then clear packets left on this socket.
        for (unsigned i = 0; i < count; ++i) peers[i].acked = false;
        if (!confirm_phase(kPolicyRelease, kPolicyReleaseAck)) return false;
        drain_policy_packets(sock);
        return true;
    }

    sockaddr_in host_addr = endpoint(session.peer_ip, session.peer_port);
    std::uint32_t start = read_tb32(), last_send = start - send_every;
    bool accepted = false;
    for (;;) {
        const std::uint32_t now = read_tb32();
        if (now - start >= timeout) {
            wiinet_services->logf_fn("Wii netplay: timed out waiting for the other console's setup check.\n");
            error = kPolicyTimeoutError;
            return false;
        }
        if (now - last_send >= send_every) {
            encode_policy(session.role, accepted ? kPolicyAck : kPolicyOffer, local_policy, session.stream_print, tx);
            send_to_addr(sock, session.peer_ip, session.peer_port, tx, sizeof(tx));
            last_send = now;
        }
        for (int n = 0; n < kPolicyRxBatch; ++n) {
            sockaddr_in from{};
            socklen_t flen = kIosAddressSize;
            const s32 got = wiinet_services->receive(sock, rx, sizeof(rx), 0, reinterpret_cast<sockaddr*>(&from), &flen);
            if (got <= 0) break;
            if (got != 24 || !same_endpoint(from, host_addr)) continue;
            SetupPacket rp{};
            if (!decode_setup(rx, static_cast<std::size_t>(got), rp) || rp.role != WNET_ROLE_HOST) continue;
            const std::uint8_t policy = static_cast<std::uint8_t>(rp.flags & kPolicyMask);
            if (rp.phase == kPolicyOffer || rp.phase == kPolicyAccept || rp.phase == kPolicyRelease) {
                if (!matches(rp)) {
                    log_policy_mismatch(local_policy, policy);
                    error = policy_mismatch_error(local_policy, policy);
                    return false;
                }
                if (rp.phase == kPolicyAccept) accepted = true;
                if (rp.phase == kPolicyRelease) {
                    encode_policy(session.role, kPolicyReleaseAck, local_policy, session.stream_print, tx);
                    for (int i = 0; i < 3; ++i) {
                        send_to_addr(sock, session.peer_ip, session.peer_port, tx, sizeof(tx));
                        wiinet_services->usleep_fn(5000);
                    }
                    // All three can be lost to one short Wi-Fi gap, and the
                    // host would then wait in vain while this game starts.
                    // Answer its repeats for a second, as confirm_setup does,
                    // then leave a clean receive queue for the game.
                    const std::uint32_t released = read_tb32();
                    while (read_tb32() - released < kTicksPerSec) {
                        flen = kIosAddressSize;
                        const s32 again = wiinet_services->receive(sock, rx, sizeof(rx), 0,
                                                                   reinterpret_cast<sockaddr*>(&from), &flen);
                        if (again == 24 && same_endpoint(from, host_addr) &&
                            decode_setup(rx, static_cast<std::size_t>(again), rp) && rp.role == WNET_ROLE_HOST &&
                            rp.phase == kPolicyRelease)
                            send_to_addr(sock, session.peer_ip, session.peer_port, tx, sizeof(tx));
                        wiinet_services->usleep_fn(5000);
                    }
                    drain_policy_packets(sock);
                    return true;
                }
            } else if (rp.phase == kPolicyRefuse) {
                wiinet_services->logf_fn("Wii netplay: stopped: the host saw a different setup on another console.\n");
                error = policy_mismatch_error(local_policy, policy);
                return false;
            }
        }
        wiinet_services->usleep_fn(2000);
    }
}

// The instructions the changes at the controllers' start, in the movie player,
// in the sound and object code, in the beat in Poserobics, in the wait
// for the graphics chip and in the check for a hung one replace, as one number
// (FNV-1a). They are found before a pack's memory patches go in and replaced
// after, so a patch in between shows.
static std::uint32_t words_to_replace(const WiinetHook& hook) {
    std::uint32_t sum = 2166136261u;
    const auto add = [&sum](std::uint32_t address, std::size_t words) {
        for (std::size_t i = 0; i < words; ++i)
            sum = (sum ^ reinterpret_cast<const std::uint32_t*>(address)[i]) * 16777619u;
    };
    if (hook.tune_gone.address != 0) add(hook.tune_gone.address, TuneGone::kWords);
    if (hook.operator_new != 0) {
        add(hook.operator_new + kNewGoesOnAt, 1);
        add(hook.operator_new + kNewSpareAt, std::size(kNewSpareWords));
    }
    if (hook.sequence_position != 0) {
        add(hook.sequence_position, sizeof(SequencePatch::position) / 4);
        add(hook.sequence_position + kSequenceDetachOffset, sizeof(SequencePatch::detach) / 4);
    }
    if (hook.hung_chip_check != 0) add(hook.hung_chip_check, 1);
    if (hook.draw_wait != 0) {
        add(hook.draw_wait, 1);
        add(hook.draw_wait + kDrawWaitSecondRead, 1);
    }
    if (hook.start_wait == 0) return sum;
    add(hook.start_wait, 1);
    add(hook.start_wait + kRetraceWorkAddress, 2);
    if (hook.movies.pace == 0) return sum;
    add(hook.movies.pace, MoviePlayer::kPaceWords);
    add(hook.movies.loop, MoviePlayer::kLoopWords);
    for (const std::uint32_t yield : hook.movies.yields) add(yield, 1);
    for (const MoviePlayer::Word& change : hook.movies.preview) add(change.address, 1);
    return sum;
}

bool plan_wiinet_hook(const DolHeader& dol, std::uint32_t arena1_hi, std::uint32_t mem1_floor,
                      std::uint32_t arena2_lo, const WiinetSession& session, std::uint32_t known_ioctl_async,
                      std::uint32_t known_ioctlv_async, const WiinetIos& original,
                      const Fst& fst, const std::vector<MemoryPatch>& patches,
                      const std::string& game_id, WiinetHook& out, std::string& why,
                      const BlobHookPlacement& placement) {
    out = WiinetHook{};
    const stash::LaunchBlob packed = blob();
    const std::uint32_t blob_bytes = packed.size;
    if (blob_bytes < sizeof(rt_wnet_header)) {
        why = stash::kNoLaunchBlob;
        return false;
    }
    const rt_wnet_header& h = header_of(packed);
    if (h.magic != RT_WNET_MAGIC ||
        h.version != RT_WNET_VERSION || h.size > blob_bytes ||
        h.context_offset != 0 || h.size < sizeof(rt_wnet_header)) {
        why = "the embedded RiftPlay blob is damaged";
        return false;
    }

    const auto text = loaded_ranges(dol, DolRanges::Text);
    const auto all = loaded_ranges(dol, DolRanges::All);

    const KpadRead kpad = find_kpad_read(text);
    const std::uint32_t probe = find_wpad_probe(text);
    const KpadUnified unified = find_kpad_unified(text);
    if (kpad.address == 0 || probe == 0) {
        why = "KPADRead or WPADProbe was not found in this game";
        return false;
    }
    if (kpad.status_bytes < WNET_KPAD_EX_END) {
        why = "the game's KPAD status is shorter than the 132 bytes RiftPlay fills";
        return false;
    }
    if (kpad.status_bytes > WNET_KPAD_SAMPLE_BYTES) {
        why = "the game's KPAD status is longer than the 256 bytes RiftPlay can read it into";
        return false;
    }

    std::uint32_t ioctl_async = known_ioctl_async;
    std::uint32_t ioctlv_async = known_ioctlv_async;
    IpcSymbols syms;
    IpcApi api{};
    std::string ipc_err;
    const bool need_api = !ioctl_async || !ioctlv_async || !original.open || !original.ioctlv || !original.ioctl;
    const bool found_api = need_api && find_ipc_symbols(text, syms, ipc_err) && find_ipc_api(text, syms, api, ipc_err);
    if (ioctl_async == 0 || ioctlv_async == 0) {
        if (!found_api) {
            why = "IOS IPC calls were not found: " + ipc_err;
            return false;
        }
        if (ioctl_async == 0) ioctl_async = api.async[kIpcIoctlCmd] ? api.async[kIpcIoctlCmd] : syms.ioctl_async;
        if (ioctlv_async == 0) ioctlv_async = api.async[kIpcIoctlvCmd] ? api.async[kIpcIoctlvCmd] : syms.ioctlv_async;
    }
    if (ioctlv_async == 0) {
        why = "IOS_IoctlvAsync was not found for UDP sync";
        return false;
    }

    const WiinetGameSymbols wsyms = find_wiinet_game_symbols(text, all, dol.entry);

    out.kpad_read = kpad.address;
    bool unusable = false;
    const auto read = find_wpad_read(text, &unusable);
    const auto set_format = find_wpad_set_format(text);
    if (!unusable && read && set_format) {
        out.wpad_read = read;
        out.wpad_set_format = set_format;
    }
    out.kpad_status_bytes = kpad.status_bytes;
    out.kpad_takes_error = kpad.takes_error;
    out.wpad_probe = probe;
    out.kpad_unified = unified.status_bytes >= 56 ? unified.address : 0;
    if (out.kpad_unified != 0) {
        out.acc_gravity = find_acc_gravity_unit(text);
        if (out.acc_gravity == 0)
            wiinet_services->logf_fn("Wii netplay: the game's look at a Wii Remote's calibration was not found; a game that "
                                     "works out shakes from it may see others on every console.\n");
    }
    // Only where nothing sleeps until the answer comes: the game thread must
    // get to its next update to hear it.
    out.wpad_info = find_wpad_get_info_async_later(text, find_wpad_connect_later(text).table);
    out.wpad_motor = find_wpad_control_motor(text).address;
    if (out.wpad_motor == 0) {
        wiinet_services->logf_fn("Wii netplay: the game's rumble call (WPADControlMotor) was not found, so a guest's Wii Remote may "
             "rumble for another player.\n");
    }
    {
        const WpadControlSpeaker spk_ctrl = find_wpad_control_speaker(text);
        const WpadSendStream spk_send = find_wpad_send_stream_data(text);
        const std::uint32_t spk_can = find_wpad_can_send_stream_data(text, spk_send);
        const std::uint32_t spk_enabled = find_wpad_is_speaker_enabled(text, spk_ctrl);
        if (spk_ctrl.address != 0 && spk_send.address != 0 && spk_can != 0) {
            out.wpad_speaker_control = spk_ctrl.address;
            out.wpad_send_stream = spk_send.address;
            out.wpad_can_stream = spk_can;
            out.wpad_speaker_enabled = spk_enabled;
        }
    }
    // A synchronous load may never reach the next controller read. Only
    // hold callbacks when the clock hooks can release stale reads.
    const bool hold_reads = session.di_hold && session.clock_sync && wsyms.retrace_count_addr &&
                            (wsyms.os_get_time || wsyms.os_get_tick || wsyms.os_get_system_time) && ioctl_async;
    if (session.di_hold && !hold_reads) {
        wiinet_services->logf_fn(session.clock_sync
                 ? "Wii netplay: disc read holding is off because the game's clock or retrace counter was not found "
                   "to release a held read.\n"
                 : "Wii netplay: disc read holding is off because clock sync is off, so a held read could not be "
                   "released.\n");
    }
    out.ioctl_async = hold_reads ? ioctl_async : 0u;
    out.ioctlv_async = ioctlv_async;
    out.os_get_time = session.clock_sync ? wsyms.os_get_time : 0u;
    out.os_get_tick = session.clock_sync ? wsyms.os_get_tick : 0u;
    out.os_get_system_time = session.clock_sync ? wsyms.os_get_system_time : 0u;
    if (out.os_get_system_time && wsyms.gx_reset_bytes) {
        wiinet_services->logf_fn("Wii netplay: the game's graphics reset is at 0x%08x (%u bytes) and keeps the real clock.\n",
             wsyms.gx_reset_start, wsyms.gx_reset_bytes);
    } else if (out.os_get_system_time) {
        wiinet_services->logf_fn("Wii netplay: the game's graphics reset was not found, so it waits on the shared clock, as "
             "before.\n");
    }
    if (out.os_get_system_time && wsyms.ipc_log_read) {
        wiinet_services->logf_fn("Wii netplay: the game's log of its system calls reads the clock at 0x%08x and keeps the real "
             "clock.\n", wsyms.ipc_log_read - 4u);
    }
    if (wsyms.draw_queue_addr) {
        wiinet_services->logf_fn("Wii netplay: the game waits for the graphics chip on queue 0x%08x; that isn't taken for a wait "
             "for a file.\n", wsyms.draw_queue_addr);
    } else {
        wiinet_services->logf_fn("Wii netplay: the game's wait for the graphics chip was not found, so it can be taken for a "
             "wait for a file, as before.\n");
    }
    out.retrace_count_addr = wsyms.retrace_count_addr;
    out.retrace_queue_addr = wsyms.retrace_queue_addr;
    out.os_sleep_thread = wsyms.os_sleep_thread;
    out.sc_find = wsyms.sc_find_byte_array;
    std::string menu_error;
    if (!find_os_return_to_menu(text, all, out.return_to_menu, menu_error)) {
        wiinet_services->logf_fn("Wii netplay: leaving cannot notify the other console because %s.\n", menu_error.c_str());
    }
    if (out.sc_find == 0) {
        wiinet_services->logf_fn("Wii netplay: the game's console nickname lookup was not found, so a game that reads the owner "
             "nickname may still split.\n");
    }

    // The game's "is this background job done" check, where a game loads on
    // another thread and polls it from the game thread every frame; netplay
    // answers it at the same update on every console (wnet_async_answer).
    // Found by its shape (checked on the US Super Mario Galaxy and Galaxy 2;
    // other regions share the engine but are unchecked).
    out.async_end = find_async_end(text);
    out.file_open = find_file_open_end(text);
    out.scene_poll = find_scene_poll(text);
    if (out.async_end)
        wiinet_services->logf_fn("Wii netplay: the game's background-load check is at 0x%08x, so loads finish at the same update on "
             "every console.\n", out.async_end);
    // New Super Mario Bros. Wii's loader thread marking a load finished:
    // netplay hands that mark to the game like a disc read, at the same
    // update on every console (wnet_on_load_done).
    if (hold_reads) out.load_done = find_load_done(text);
    if (out.load_done)
        wiinet_services->logf_fn("Wii netplay: the game's load-finished step is at 0x%08x, so loads finish at the same update on "
             "every console.\n", out.load_done);

    // Mario Party 8 loads its first files during a wait of two seconds, and
    // how far it got when the updates began was each console's own. Without
    // the wait they begin at the same place in the game.
    const std::uint32_t read_status = find_read_status(text);
    out.start_wait = out.retrace_count_addr != 0 && read_status != 0 ? find_controller_start_wait(text) : 0;
    if (out.start_wait != 0) {
        out.force_load = read_status;
        wiinet_services->logf_fn("Wii netplay: the game reads the controllers at once, without its two-second wait "
                                 "(0x%08x); files it waits for come back at once (0x%08x).\n",
                                 out.start_wait, out.force_load);
        out.first_waiting = find_first_waiting_read(text, read_status);
        if (out.first_waiting == 0)
            wiinet_services->logf_fn("Wii netplay: the drive's queue was not found, so files read behind music can come "
                                     "back at different times.\n");
        out.movies = find_movie_player(text);
        wiinet_services->logf_fn(out.movies.pace != 0
                                     ? "Wii netplay: movies run by the picture instead of the sound (0x%08x).\n"
                                     : "Wii netplay: the game's movie player was not found (0x%08x), so movies can end "
                                       "at different times.\n",
                                 out.movies.pace);
    }

    // Wii Party's scripts wait until a tune has stopped, and how long that
    // takes depends on how far each console had read the music.
    out.tune_gone = find_tune_gone(text);
    if (out.tune_gone.address != 0)
        wiinet_services->logf_fn("Wii netplay: a tune the game waits for stops at once (0x%08x), so the game goes on at "
                                 "the same update on every console.\n", out.tune_gone.address);

    // A timer the game never sets is whatever its memory held before, and
    // that is each console's own.
    if (game_leaves_timer_unset(game_id)) {
        out.operator_new = find_operator_new(text);
        if (out.operator_new != 0)
            wiinet_services->logf_fn("Wii netplay: a board character's timer that the game never sets starts at 0 "
                                     "(0x%08x), the same on every console.\n", out.operator_new);
        else
            wiinet_services->logf_fn("Wii netplay: where the game makes its objects was not found, so a timer it never "
                                     "sets can differ and split the game.\n");
    }

    if (game_sets_a_beat_by_music(game_id)) {
        out.sequence_position = find_sequence_position(text);
        if (out.sequence_position != 0)
            wiinet_services->logf_fn("Wii netplay: Poserobics counts updates for its beat (0x%08x).\n",
                                     out.sequence_position);
        else
            wiinet_services->logf_fn("Wii netplay: the music code for Poserobics could not be identified. "
                                     "Its beat still follows each console's music and the game can split.\n");
    }

    // Mario Strikers Charged asks the clock until the graphics chip has drawn
    // the frame. A thousand reads make an update, so a console with a slower
    // frame made more of them. And when the other console was gone, the wait
    // for it ended in there with the change to the real clock: more than a
    // second at once, so the game took its graphics chip for hung and reset it.
    out.draw_wait = find_draw_wait(text, out.os_get_tick);
    if (out.draw_wait != 0)
        wiinet_services->logf_fn("Wii netplay: the game's wait for the graphics chip (0x%08x) keeps the real clock.\n",
                                 out.draw_wait);
    else if (out.os_get_tick != 0 && game_times_its_draw_wait(game_id))
        wiinet_services->logf_fn("Wii netplay: the game's wait for the graphics chip was not found, so it stays on the "
                                 "shared clock, and slow frames can make extra updates.\n");

    // Mario & Sonic at the London 2012 Olympic Games does the same on
    // another thread, whose clock moves with each of its reads
    // (wnet_clock_step): 0.4 seconds were over after 14 ms, and a frame that
    // took the chip longer was thrown away and the chip reset.
    out.hung_chip_check = find_hung_chip_check(text);
    if (out.hung_chip_check != 0)
        wiinet_services->logf_fn("Wii netplay: the game no longer takes its graphics chip for hung (0x%08x), as that "
                                 "thread's clock runs fast here.\n", out.hung_chip_check);
    else if (game_resets_a_hung_chip(game_id))
        wiinet_services->logf_fn("Wii netplay: the game's check for a hung graphics chip was not found, so slow "
                                 "frames can be cut off.\n");
    out.replaced_words = words_to_replace(out);

    out.code_bytes = align_up(h.size);
    // Music and movie reads are left out of the shared read count, so each
    // console reads them as its own playback needs. Kirby's Return to Dream
    // Land's opening movie counted otherwise: the host read it one held read
    // every two seconds while the guest's player never started. In Mario
    // Party 9 a menu song that waited kept the disc busy, and the game's
    // own files got a turn only every four seconds or so.
    bool streams_full = false;
    auto streams = find_wiinet_streams(fst, RT_WNET_MUSIC_SPANS, streams_full, session.pack_files);
    // Donkey Kong Country Returns reads its movies on its only thread, one
    // piece after the other like a level (game_loads_in_small_reads). Left
    // out, its opening movie ended at an update of each console's own, and
    // the first level began at different ones.
    if (game_loads_in_small_reads(game_id)) {
        streams.clear();
        out.ipc_send = find_ipc_send(text, out.ioctl_async);
        out.force_load = find_force_load_loop(text);
        if (out.kpad_unified == 0 || out.acc_gravity == 0) {
            why = "the game's look at a Wii Remote's raw motion was not found, and it would see other shakes on every "
                  "console";
            return false;
        }
        out.motion_needed = true;
        if (out.ipc_send == 0 || out.force_load == 0) {
            why = out.ipc_send == 0 ? "the game's calls to the Wii's memory were not found, and its loads would differ "
                                      "on every console"
                                    : "the loop the game loads files in was not found, and its loads would differ on "
                                      "every console";
            return false;
        }
        wiinet_services->logf_fn("Wii netplay: this game's files in the Wii's memory are read and written in step too "
                                 "(IOS calls at 0x%08x).\n", out.ipc_send);
    }
    // The pack check covers paths and lengths, not the headers or the final merged list.
    out.stream_print = net_pack_hash_word(static_cast<std::uint32_t>(streams.size()), 2166136261u);
    for (const auto& span : streams) {
        out.stream_print = net_pack_hash_word(span.start_word, out.stream_print);
        out.stream_print = net_pack_hash_word(span.bytes, out.stream_print);
    }
    // A console whose tunes stop at once and one whose tunes fade would go on
    // at different updates, so the room compares this change too.
    if (out.tune_gone.address != 0) out.stream_print = net_pack_hash_word(out.tune_gone.address, out.stream_print);
    if (out.operator_new != 0) out.stream_print = net_pack_hash_word(out.operator_new, out.stream_print);
    if (out.sequence_position != 0)
        out.stream_print = net_pack_hash_word(out.sequence_position, out.stream_print);
    if (out.hung_chip_check != 0) out.stream_print = net_pack_hash_word(out.hung_chip_check, out.stream_print);
    // So would one that makes updates while it waits for the graphics chip.
    if (out.draw_wait != 0) out.stream_print = net_pack_hash_word(out.draw_wait, out.stream_print);
    if (streams_full)
        wiinet_services->logf_fn("Wii netplay: some music and movie files will wait with game loads because the list is full.\n");
    std::string no_motion;
    out.motion_plus = find_motion_plus(text, kpad.address, kpad.status_bytes, probe, wsyms.small_data_base, no_motion);
    if (out.motion_plus.found()) {
        MotionPlusWord words[kMotionPlusWords];
        motion_plus_netplay_words(out.motion_plus, 0, 0, words);
        for (std::size_t i = 0; i < kMotionPlusWords; ++i)
            out.motion_words[i] = *reinterpret_cast<const std::uint32_t*>(words[i].address);
    }
    if (out.motion_plus.found())
        wiinet_services->logf_fn("Wii netplay: the game uses a Wii Motion Plus, so every player's is shared (mode check at 0x%08x, work "
             "at 0x%08x, %u bytes a channel).\n",
             out.motion_plus.status, out.motion_plus.work_pointer, out.motion_plus.channel_bytes);
    else if (!no_motion.empty())
        wiinet_services->logf_fn("Wii netplay: a Wii Motion Plus isn't shared in this game: %s was not found (a game that never uses one "
             "has none).\n",
             no_motion.c_str());
    const std::size_t motion_at = sizeof(rt_wnet_state) + streams.size() * sizeof(wnet_music_span);
    out.state_bytes = align_up(motion_at + (out.motion_plus.found() ? sizeof(wnet_motion_state) : 0));
    const std::uint32_t read_arena2_end = *reinterpret_cast<volatile std::uint32_t*>(kMem2ArenaEndField);
    const std::uint32_t arena2_end =
        placement.arena2_hi != 0 ? std::min(read_arena2_end, placement.arena2_hi) : read_arena2_end;
    BlobStatePlacement state;
    bool jumps_at_arena_top = false;
    if (placement.mem1_veneer != 0) {
        const std::uint32_t loader_top = std::max(placement.loader_mem2_hi, placement.state_top_floor);
        Mem2TopBlobLayout placed;
        if (!lay_out_mem2_top_blob(arena2_lo, arena2_end, loader_top, out.code_bytes, out.state_bytes, placed, why))
            return false;
        out.code_base = placed.code_base;
        out.state_base = placed.state_base;
        out.veneer = placement.mem1_veneer;
        out.new_arena2_hi = placed.new_arena2_hi;
    } else if (constexpr std::uint32_t kJumpBytes = (kWiinetVeneerCount * 16u + 31u) & ~31u;
               placement.code_in_mem2 && arena1_hi >= kJumpBytes && ((arena1_hi - kJumpBytes) & ~31u) >= mem1_floor &&
               plan_blob_state(arena2_lo, arena2_end, out.code_bytes + out.state_bytes, 0, state)) {
        // Games have little MEM1 to spare: only the jumps take any.
        out.veneer = (arena1_hi - kJumpBytes) & ~31u;
        out.code_base = state.base;
        out.state_base = state.base + out.code_bytes;
        jumps_at_arena_top = true;
    } else {
        out.code_base = (arena1_hi - out.code_bytes) & ~31u;
        const bool state_fits = plan_blob_state(arena2_lo, arena2_end, out.state_bytes, placement.state_top_floor, state);
        out.state_base = state.base;
        out.new_arena2_hi = state.new_arena2_hi;
        if (arena1_hi < out.code_bytes || out.code_base < mem1_floor || !state_fits) {
            why = "not enough MEM1/MEM2 room for the RiftPlay blob";
            return false;
        }
    }

    for (const MemoryPatch& p : patches) {
        if (overlaps(p, out.code_base, out.code_bytes) || overlaps(p, out.state_base, out.state_bytes) ||
            (out.veneer != 0 && overlaps(p, out.veneer, kWiinetVeneerCount * 16u))) {
            why = "a memory patch overlaps the RiftPlay blob";
            return false;
        }
    }

    out.new_arena1_hi = placement.mem1_veneer != 0 ? arena1_hi : jumps_at_arena_top ? out.veneer : out.code_base;
    out.new_arena2_lo = placement.mem1_veneer != 0 ? arena2_lo : state.new_arena2_lo;

    std::memset(reinterpret_cast<void*>(out.code_base), 0, out.code_bytes);
    // MEM2 can still hold RiftWii's start-up bytes (Excite Truck, #799).
    std::memset(reinterpret_cast<void*>(out.state_base), 0, out.state_bytes);
    // How long the first update may wait for the game to come to rest
    // (wnet_on_retrace_work): 19 seconds from here, nine past this time.
    reinterpret_cast<rt_wnet_state*>(out.state_base)->last_gate_tb = read_tb32() + 10u * kTicksPerSec;
    if (game_shares_music_beat(game_id)) {
        MusicBeatSite beat = find_music_beat(text);
        if (!beat.store) beat = find_music_position(text);
        out.beat_store = beat.store;
        auto* state = reinterpret_cast<rt_wnet_state*>(out.state_base);
        state->tempo_offset = beat.tempo_offset;
        state->beat_offset = beat.beat_offset;
        if (!beat.store) wiinet_services->logf_fn("Wii netplay: the music beat stays local because no unique update matched.\n");
    }
    std::memcpy(reinterpret_cast<void*>(out.code_base), packed.data, h.size);
    rt_wnet_context* ctx = reinterpret_cast<rt_wnet_context*>(out.code_base + h.context_offset);
    static_assert(sizeof(*ctx) <= sizeof(h), "the installed context must fit in the loader header");
    std::memset(ctx, 0, sizeof(*ctx));
    ctx->magic = RT_WNET_CONTEXT_MAGIC;
    ctx->state = out.state_base;
    ctx->flags = RT_WNET_FLAG_ACTIVE | (session.low_bw ? RT_WNET_FLAG_LOW_BW : 0u) |
                 (session.clock_sync ? RT_WNET_FLAG_CLOCK : 0u) | (hold_reads ? RT_WNET_FLAG_DI_HOLD : 0u);
    ctx->unified_bytes = unified.status_bytes;
    ctx->kpad_read = kpad.address;
    ctx->role = session.role;
    ctx->total_players = session.total_players;
    ctx->local_count = session.local_count;
    ctx->local_start = session.local_start;
    ctx->delay = session.delay;
    ctx->max_batch = session.max_batch;
    ctx->socket = session.socket;
    ctx->net_fd = session.net_fd;
    ctx->kpad_status_bytes = out.kpad_status_bytes;
    ctx->kpad_takes_error = out.kpad_takes_error ? 1u : 0u;
    ctx->ioctlv_async = out.ioctlv_async;
    ctx->retrace_count_ptr = out.retrace_count_addr;
    ctx->retrace_queue = out.retrace_queue_addr;
    ctx->os_sleep_thread = out.os_sleep_thread;
    ctx->gx_reset_start = wsyms.gx_reset_start;
    ctx->gx_reset_bytes = wsyms.gx_reset_bytes;
    ctx->ipc_log_read = wsyms.ipc_log_read;
    ctx->ticks_per_frame = kTicksPerFrame;
    ctx->clock_seed_hi = session.clock_seed_hi;
    ctx->clock_seed_lo = session.clock_seed_lo;
    for (int i = 0; i < 4; ++i) ctx->rng_addrs[i] = session.rng_addrs[i];
    if (ctx->rng_addrs[0] == 0u && wsyms.rng_seed != 0u) {
        ctx->rng_addrs[0] = wsyms.rng_seed;
        if (ctx->rng_addrs[1] == 0u) ctx->rng_addrs[1] = wsyms.rng_other;
    }
    ctx->draw_queue = wsyms.draw_queue_addr;
    ctx->fault_frame = session.fault_type != 0u ? session.fault_frame : 0xFFFFFFFFu;
    ctx->complete_net = out.code_base + h.complete_net;
    ctx->complete_di = out.code_base + h.complete_di;

    const KpadConnect connect = find_kpad_connect(text, kpad.address);
    if (connect.address != 0) {
        ctx->kpad_connect = connect.block + connect.offset;
        ctx->kpad_stride = connect.stride;
    }
    const WpadConnect2006 old_connect = find_wpad_connect_2006(text);
    const WpadConnect2006 wpad_connect = old_connect.table != 0 ? old_connect : find_wpad_connect_later(text);
    const WpadConnect2006 extension = find_wpad_extension(text, wpad_connect);
    ctx->extension_table = extension.table;
    ctx->extension_offset = extension.offset;
    ctx->local_port = session.local_port;
    ctx->watcher_count = session.watcher_count;
    auto* prepared = reinterpret_cast<rt_wnet_state*>(out.state_base);
    std::uint8_t masks[WNET_MAX_PEERS]{};
    for (unsigned index = 0; index < session.peer_count; ++index) {
        const auto& peer = session.peers[index];
        auto& endpoint = prepared->endpoints[index];
        endpoint.ip = peer.ip;
        endpoint.port = peer.port;
        masks[index] = peer.seats;
        if (!wiinet_services->TakeGameLink_fn(peer.ip, peer.port, endpoint.link)) {
            why = "the room has no key for the other player";
            return false;
        }
    }
    for (unsigned i = 0; i < session.watcher_count; ++i) {
        ctx->watcher_ips[i] = session.watcher_ips[i];
        ctx->watcher_ports[i] = session.watcher_ports[i];
        auto& endpoint = prepared->endpoints[session.peer_count + i];
        endpoint.ip = session.watcher_ips[i];
        endpoint.port = session.watcher_ports[i];
        if (!wiinet_services->TakeGameLink_fn(endpoint.ip, endpoint.port, endpoint.link)) {
            why = "the room has no key for a watcher";
            return false;
        }
    }

    prepared->single_remote_sweep = game_polls_one_remote(game_id);
    prepared->connected_sweep = game_polls_connected_remotes(game_id);
    prepared->announce_early = game_loads_until_remote_connects(game_id);
    prepared->small_reads = game_loads_in_small_reads(game_id);
    prepared->music = reinterpret_cast<wnet_music_span*>(prepared + 1);
    for (std::size_t i = 0; i < streams.size(); ++i) {
        prepared->music[i].start_word = streams[i].start_word;
        prepared->music[i].bytes = streams[i].bytes;
    }
    prepared->music_count = streams.size();
    wiinet_services->logf_fn("Wii netplay: music and movies play without waiting for the other console (%u places on the disc).\n",
         static_cast<unsigned>(prepared->music_count));
    prepared->fixed_delay = session.fixed_delay;
    prepared->lead_goal = session.lead_goal;
    if (game_waits_for_background_threads(game_id)) {
        prepared->poll_ioctlv = original.ioctlv ? original.ioctlv : api.sync[kIpcIoctlvCmd];
    } else {
        prepared->poll_ioctlv = 0;
        wiinet_services->logf_fn("RiftPlay lets the game advance while its movie worker waits for space.\n");
    }
    const auto open = original.open ? original.open : api.sync[kIpcOpen];
    const auto close = original.open ? original.close : api.sync[kIpcClose];
    const auto write = original.open ? original.write : api.sync[kIpcWrite];
    const auto control = original.ioctl ? original.ioctl : api.sync[kIpcIoctlCmd];
    if (open && close && write && control) {
        prepared->stats.magic = WNET_STATS_MAGIC;
        const std::string motion_plus = out.motion_plus.found() ? "every player's is shared"
                                        : no_motion.empty()     ? "the game has no code for one"
                                                                : "not shared, because " + no_motion + " was not found";
        motion_plus.copy(prepared->stats.motion_plus, sizeof(prepared->stats.motion_plus) - 1);
        std::memcpy(prepared->stats_path, WNET_STATS_PATH, sizeof(WNET_STATS_PATH));
        prepared->stats_open = open;
        prepared->stats_write = write;
        prepared->stats_close = close;
        prepared->ios_ioctl = control;
        if (session.spare_socket >= 0) {
            prepared->spare_bind[0] = static_cast<std::uint32_t>(session.spare_socket);
            prepared->spare_bind[1] = 1u;
            prepared->spare_bind[2] = (8u << 24) | (AF_INET << 16) | session.local_port;
            prepared->spare_ready = 1u;
        }
        constexpr char network[] = "/dev/net/kd/request";
        static_assert(sizeof(network) <= sizeof(prepared->network_path));
        std::memcpy(prepared->network_path, network, sizeof(network));
    }
    if (!wnet_prepare_state(ctx, prepared, kTicksPerSec) ||
        (session.role == WNET_ROLE_HOST && session.peer_count != 0 && !wnet_sync_set_peers(&prepared->sync, masks, session.peer_count))) {
        why = "the players or watchers do not fit this session";
        return false;
    }
    if (out.motion_plus.found()) {
        // After the players are set up, which starts the shared input afresh.
        const MotionPlusSites& found = out.motion_plus;
        auto* motion = reinterpret_cast<wnet_motion_state*>(out.state_base + motion_at);
        motion->work_pointer = found.work_pointer;
        motion->channel_bytes = found.channel_bytes;
        motion->ready_offset = found.ready_offset;
        motion->measuring_offset = found.measuring_offset;
        motion->result_offset = found.result_offset;
        motion->kpad_block = found.kpad_block;
        motion->kpad_stride = found.kpad_stride;
        motion->wanted_offset = found.wanted_offset;
        motion->callback_offset = found.callback_offset;
        prepared->motion = motion;
        prepared->sync.motion = motion->ring;
        prepared->sync.motion_local = motion->local;
    }
    riftwii::plugin::host().flush_range(prepared, out.state_bytes);
    out.ipc_log_read = wsyms.ipc_log_read;
    out.watch_stats = out.state_base + offsetof(rt_wnet_state, stats);
    out.retrace_call = wsyms.retrace_call;
    out.retrace_word = wsyms.retrace_word;
    out.watch_open = original.watch_open ? original.watch_open : api.async[kIpcOpen];
    out.watch_write = original.watch_write ? original.watch_write : api.async[kIpcWrite];
    out.watch_close = original.watch_close ? original.watch_close : api.async[kIpcClose];
    out.freeze_watch = out.state_base + offsetof(rt_wnet_state, gate_started);
    out.active = true;
    const std::uint32_t mem1_bytes = out.veneer != 0 ? kWiinetVeneerCount * 16u : out.code_bytes;
    const std::uint32_t mem2_bytes = out.veneer != 0 ? (out.code_bytes + out.state_bytes) : out.state_bytes;
    wiinet_services->logf_fn("Wii netplay: blob %u bytes at 0x%08x, state %u bytes at 0x%08x (MEM1 %u B, MEM2 %u B); "
         "KPADRead 0x%08x/%u, WPADProbe 0x%08x, retrace 0x%08x (queue 0x%08x, sleep 0x%08x), "
         "OSGetTime 0x%08x, OSGetTick 0x%08x, OSGetSysTime 0x%08x, rng 0x%08x, SCFind 0x%08x\n",
         h.size, out.code_base, out.state_bytes, out.state_base, mem1_bytes, mem2_bytes,
         out.kpad_read, out.kpad_status_bytes, out.wpad_probe, out.retrace_count_addr,
         out.retrace_queue_addr, out.os_sleep_thread,
         out.os_get_time, out.os_get_tick, out.os_get_system_time, ctx->rng_addrs[0], out.sc_find);
    return true;
}

bool install_wiinet_hook(WiinetHook& hook, CodeLedger& ledger, std::string& why) {
    const stash::LaunchBlob packed = blob();
    if (packed.size < sizeof(rt_wnet_header)) {
        why = stash::kNoLaunchBlob;
        hook.active = false;
        return false;
    }
    if (words_to_replace(hook) != hook.replaced_words) {
        why = "a memory patch changed the game's controller start, its movie player, its music, how it makes its "
              "objects or its wait for the graphics chip, which RiftPlay changes too";
        hook.active = false;
        return false;
    }
    const rt_wnet_header& h = header_of(packed);
    struct Site {
        std::uint32_t function, hook, replay, resume;
        const char* name;
        bool required;
        bool clock_release;
        bool hold_ioctl;
        bool alarm_wrapper;
        bool speaker;
        std::uint32_t chained_word;
        std::uint8_t chained_words;
        std::uint32_t branch = 0;
    } sites[kWiinetVeneerCount] = {
        {hook.kpad_read, h.hook_kpad, h.replay_kpad, h.continue_kpad, "KPADRead", true, false, false, false, false, 0,
         1},
        {hook.wpad_probe, h.hook_probe, h.replay_probe, h.continue_probe, "WPADProbe", true, false, false, false,
         false, 0, 1},
        {hook.kpad_unified, h.hook_unified, h.replay_unified, h.continue_unified, "KPADUnified", hook.motion_needed, false, false,
         false, false, 0, 1},
        {hook.os_get_time, h.hook_ostime, h.replay_ostime, h.continue_ostime, "OSGetTime", false, true, false, true,
         false, 0, 1},
        {hook.os_get_tick, h.hook_ostick, h.replay_ostick, h.continue_ostick, "OSGetTick", false, true, false, false,
         false, 0, 1},
        {hook.os_get_system_time, h.hook_ossystime, h.replay_ossystime, h.continue_ossystime, "__OSGetSystemTime",
         false, true, false, false, false, 0, 1},
        {hook.sc_find, h.hook_scfind, h.replay_scfind, h.continue_scfind, "SCFindByteArrayItem", false, false, false,
         false, false, 0, 1},
        {hook.ioctl_async, h.hook_ioctl, h.replay_ioctl, h.continue_ioctl, "IOS_IoctlAsync", false, false, true, false,
         false, 0, 1},
        {hook.async_end, h.hook_asyncend, h.replay_asyncend, h.continue_asyncend, "FunctionAsyncExecutor::isEnd", false,
         false, false, false, false, 0, 1},
        {hook.load_done, h.hook_loaddone, h.replay_loaddone, h.continue_loaddone, "mDvd load finished", false, false,
         false, false, false, 0, 1},
        {hook.wpad_motor, h.hook_motor, h.replay_motor, h.continue_motor, "WPADControlMotor", false, false, false,
         false, false, 0, 1},
        {hook.beat_store, h.hook_beat, h.replay_beat, h.continue_beat, "music beat", false, false, false, false, false,
         0, 1},
        {hook.return_to_menu, h.hook_leave, h.replay_leave, h.continue_leave, "OSReturnToMenu", false, false,
         false, false, false, 0, 1},
        {hook.scene_poll, h.hook_scene, h.replay_scene, h.continue_scene, "scene load poll", false, false,
         false, false, false, 0, 1},
        {hook.wpad_info, h.hook_info, h.replay_info, h.continue_info, "WPADGetInfoAsync", false, false,
         false, false, false, 0, 1},
        {hook.motion_plus.status, h.hook_motion, h.replay_motion, h.continue_motion, "WPADGetMplsStatus", false, false,
         false, false, false, 0, 1},
        {hook.acc_gravity, h.hook_gravity, h.replay_gravity, h.continue_gravity, "WPADGetAccGravityUnit", hook.motion_needed, false,
         false, false, false, 0, 1},
        {hook.force_load, h.hook_force, h.replay_force, h.continue_force, "load loop", hook.force_load != 0, false, false,
         false, false, 0, 1},
        {hook.ipc_send, h.hook_ipc, h.replay_ipc, h.continue_ipc, "__ios_Ipc2", hook.ipc_send != 0, false, false, false, false, 0, 1},
        {hook.wpad_read, h.hook_read, h.replay_read, h.continue_read, "WPADRead", false, false, false, false, false, 0, 1},
        {hook.wpad_set_format, h.hook_format, h.replay_format, h.continue_format, "WPADSetDataFormat", false,
         false, false, false, false, 0, 1},
        // Speaker hooks stay last so a partial speaker failure rolls back cleanly.
        {hook.wpad_speaker_control, h.hook_spkctrl, h.replay_spkctrl, h.continue_spkctrl, "WPADControlSpeaker", false,
         false, false, false, true, 0, 1},
        {hook.wpad_send_stream, h.hook_sendstream, h.replay_sendstream, h.continue_sendstream, "WPADSendStreamData",
         false, false, false, false, true, 0, 1},
        {hook.wpad_can_stream, h.hook_canstream, h.replay_canstream, h.continue_canstream, "WPADCanSendStreamData",
         false, false, false, false, true, 0, 1},
        {hook.wpad_speaker_enabled, h.hook_spkenabled, h.replay_spkenabled, h.continue_spkenabled,
         "WPADIsSpeakerEnabled", false, false, false, false, true, 0, 1},
    };

    unsigned speaker_wanted = 0;
    for (const Site& s : sites) {
        if (s.speaker && s.function != 0) ++speaker_wanted;
    }

    for (Site& s : sites) {
        if (s.function == 0) continue;
        const std::uint32_t first = *reinterpret_cast<const std::uint32_t*>(s.function);
        std::uint32_t replay[4] = {first, kNop, kNop, kNop};
        std::uint32_t target = 0;
        std::string reason;
        if (is_plain_branch(first, s.function, target)) {
            if (!chain_hook(hook.code_base + s.replay, target, hook.veneer != 0, replay,
                            s.chained_word, s.chained_words)) {
                if (s.required) {
                    why = std::string(s.name) + " hook is out of branch reach";
                    hook.active = false;
                    return false;
                }
                s.function = 0;
                continue;
            }
        } else if (!displaceable(first, kScratchRegister, reason)) {
            if (s.required) {
                why = std::string(s.name) + " cannot be displaced (" + reason + ")";
                hook.active = false;
                return false;
            }
            s.function = 0;
            continue;
        }
        store_words(hook.code_base + s.replay, replay, 4);
        const auto resume = encode_absolute_jump(kScratchRegister, s.function + 4);
        store_words(hook.code_base + s.resume, resume.data(), 4);
    }

    sync_code(hook.code_base, hook.code_bytes);
    if (hook.tune_gone.address != 0) {
        store_words(hook.tune_gone.address, hook.tune_gone.words, TuneGone::kWords);
        sync_code(hook.tune_gone.address, TuneGone::kWords * 4);
    }
    if (hook.operator_new != 0) {
        const std::uint32_t spare = hook.operator_new + kNewSpareAt;
        store_words(spare, kNewSpareWords, std::size(kNewSpareWords));
        sync_code(spare, sizeof(kNewSpareWords));
        store_words(hook.operator_new + kNewGoesOnAt, &kNewGoesOnWord, 1);
        sync_code(hook.operator_new + kNewGoesOnAt, 4);
    }
    if (hook.sequence_position != 0 && !hook.sequence_left) {
        const auto patch = sequence_patch(hook.sequence_position);
        const auto detach = hook.sequence_position + kSequenceDetachOffset;
        store_words(hook.sequence_position, patch.position, std::size(patch.position));
        store_words(detach, patch.detach, std::size(patch.detach));
        sync_code(hook.sequence_position, sizeof(patch.position));
        sync_code(detach, sizeof(patch.detach));
    }
    if (hook.hung_chip_check != 0) {
        store_words(hook.hung_chip_check, &kChipNeverHung, 1);
        sync_code(hook.hung_chip_check, 4);
    }
    if (hook.draw_wait != 0 && !hook.draw_wait_left) {
        const std::uint32_t real_clock = 0x7C6C42E6u;  // mftb r3
        for (const std::uint32_t at : {hook.draw_wait, hook.draw_wait + kDrawWaitSecondRead}) {
            store_words(at, &real_clock, 1);
            sync_code(at, 4);
        }
    }
    if (hook.start_wait != 0) {
        const std::uint32_t no_wait = 0x38000000u;  // li r0, 0
        store_words(hook.start_wait, &no_wait, 1);
        sync_code(hook.start_wait, 4);
        reinterpret_cast<rt_wnet_state*>(hook.state_base)->first_waiting = hook.first_waiting;
        // Its retrace callback goes through netplay (wnet_on_retrace_work).
        const std::uint32_t at = hook.start_wait + kRetraceWorkAddress;
        const auto* const words = reinterpret_cast<const std::uint32_t*>(at);
        const std::uint32_t low = static_cast<std::uint32_t>(static_cast<std::int16_t>(words[1] & 0xFFFFu));
        reinterpret_cast<rt_wnet_state*>(hook.state_base)->retrace_work = (words[0] << 16) + low;
        const std::uint32_t ours = hook.code_base + h.hook_retrace;
        const std::uint32_t load[2] = {0x3C600000u | ((ours + 0x8000u) >> 16),  // lis r3
                                       0x38630000u | (ours & 0xFFFFu)};         // addi r3, r3
        store_words(at, load, 2);
        sync_code(at, 8);
        // Its sound empties a movie's buffers and the drive fills them at each
        // console's own time, and what follows the movie began at different
        // updates. Now it shows a picture at set retraces, and a read ends in
        // the update it began in: no retrace counts while a thread is busy.
        const MoviePlayer& movies = hook.movies;
        if (movies.pace != 0) {
            const std::uint32_t nothing = 0x60000000u;
            store_words(movies.pace, movies.pace_words, MoviePlayer::kPaceWords);
            reinterpret_cast<rt_wnet_state*>(hook.state_base)->movie_reading = movies.reading;
            const std::uint32_t call = hook.code_base + h.movie_picture;
            const std::uint32_t loop[MoviePlayer::kLoopWords] = {
                0x3C600000u | ((call + 0x8000u) >> 16),             // lis r3
                0x38630000u | (call & 0xFFFFu),                     // addi r3, r3
                0x7C6903A6u,                                        // mtctr r3
                0x3C600000u | ((hook.state_base + 0x8000u) >> 16),  // lis r3
                0x38630000u | (hook.state_base & 0xFFFFu),          // addi r3, r3
                0x4E800421u,                                        // bctrl
            };
            store_words(movies.loop, loop, MoviePlayer::kLoopWords);
            sync_code(movies.pace, MoviePlayer::kPaceWords * 4);
            sync_code(movies.loop, MoviePlayer::kLoopWords * 4);
            for (const std::uint32_t yield : movies.yields) {
                store_words(yield, &nothing, 1);
                sync_code(yield, 4);
            }
            for (const MoviePlayer::Word& change : movies.preview) {
                store_words(change.address, &change.word, 1);
                sync_code(change.address, 4);
            }
        }
    }
    unsigned veneers = 0;
    const unsigned initial_hooks = ledger.hook_count;
    unsigned clock_hooks = 0, ioctl_hooks = 0, speaker_hooks = 0;
    int speaker_ledger[4] = {-1, -1, -1, -1};
    unsigned speaker_ledger_start = ledger.hook_count;
    bool speaker_ledger_marked = false;
    Site* first_raw = nullptr;
    int first_raw_index = -1;
    bool wrapper_installed = false;
    for (Site& s : sites) {
        if (s.speaker && !speaker_ledger_marked) {
            // The two raw hooks immediately precede the speakers. Roll back
            // a lone hook before anything else uses the ledger.
            if (first_raw) {
                first_raw->branch = 0;
                ledger.hook_count = first_raw_index;
            }
            speaker_ledger_start = ledger.hook_count;
            speaker_ledger_marked = true;
        }
        if (s.function == 0) continue;
        /* The alarm wrapper (OSGetTime) must go in for any clock release
         * hook: without it __OSGetSystemTime alone answers the alarm's
         * interrupts-off read with shared time. */
        if (s.clock_release && !s.alarm_wrapper && !wrapper_installed) {
            s.function = 0;
            continue;
        }
        /* Hold disc reads only when a clock release hook goes in too: the
         * ioctl hook alone would keep reads the game never gets back. */
        if (s.hold_ioctl && clock_hooks == 0) {
            s.function = 0;
            continue;
        }
        std::uint32_t target = hook.code_base + s.hook;
        if (hook.veneer != 0) {
            const std::uint32_t at = hook.veneer + veneers++ * 16u;
            const auto jump = encode_absolute_jump(kScratchRegister, target);
            store_words(at, jump.data(), 4);
            sync_code(at, 16);
            target = at;
        }
        std::uint32_t branch = 0;
        if (!encode_branch(s.function, target, branch)) {
            if (s.required) {
                why = std::string(s.name) + " is out of branch reach";
                ledger.hook_count = initial_hooks;
                hook.active = false;
                return false;
            }
            continue;
        }
        const std::uint32_t first = *reinterpret_cast<const std::uint32_t*>(s.function);
        const bool chained = s.chained_word != 0;
        const int ledger_index = ledger.add_hook(CodeOwner::Screenshots, s.function, first, branch,
                                                 chained ? hook.code_base + s.replay : 0, s.chained_word,
                                                 s.chained_words);
        if (ledger_index < 0) {
            if (s.required) {
                why = "no CodeLedger room for " + std::string(s.name);
                ledger.hook_count = initial_hooks;
                hook.active = false;
                return false;
            }
            continue;
        }
        s.branch = branch;
        if (s.hook == h.hook_read || s.hook == h.hook_format) {
            // A virtual format is safe only while we also control how many
            // bytes WPADRead writes, even if a cheat replaces one hook.
            if (!first_raw) {
                first_raw = &s;
                first_raw_index = ledger_index;
            } else {
                ledger.require(first_raw_index, ledger_index);
                ledger.require(ledger_index, first_raw_index);
                first_raw = nullptr;
            }
        }
        if (s.clock_release) {
            ++clock_hooks;
            if (s.alarm_wrapper) wrapper_installed = true;
        }
        if (s.hold_ioctl) ++ioctl_hooks;
        if (s.speaker) speaker_ledger[speaker_hooks++] = ledger_index;
    }
    // Speaker hooks are all-or-nothing so we never route setup without stream
    // sends (or vice versa); boot.cpp falls back to gx_speaker_off otherwise.
    hook.speaker_routed = false;
    for (int& index : hook.speaker_ledger) index = -1;
    if (speaker_wanted > 0 && speaker_hooks < speaker_wanted) {
        for (Site& s : sites) {
            if (s.speaker) s.branch = 0;
        }
        ledger.hook_count = speaker_ledger_start;
        wiinet_services->logf_fn("Wii netplay: not all Wii Remote speaker hooks could be installed, so the Wii Remote speaker falls back "
             "to off.\n");
    } else if (speaker_wanted > 0) {
        hook.speaker_routed = true;
        // Routing only works whole: a code that writes over one speaker
        // hook in the codes' run before the game takes the others out with
        // it (settle_after_codes), and boot.cpp then turns the speaker off.
        for (unsigned i = 0; i < speaker_hooks; ++i) {
            hook.speaker_ledger[i] = speaker_ledger[i];
            for (unsigned j = 0; j < speaker_hooks; ++j) {
                if (i != j) ledger.require(speaker_ledger[i], speaker_ledger[j]);
            }
        }
    }
    // Publish only after both required branches and ledger entries fit.
    ledger.require(initial_hooks, initial_hooks + 1);
    ledger.require(initial_hooks + 1, initial_hooks);
    for (const Site& s : sites) {
        if (!s.branch) continue;
        store_words(s.function, &s.branch, 1);
        sync_code(s.function & ~31u, 32);
    }
    // Not when a pack or a cheat changed the function since it was found.
    if (hook.file_open.address != 0 &&
        std::memcmp(reinterpret_cast<const void*>(hook.file_open.address), hook.file_open.before,
                    sizeof(hook.file_open.before)) == 0) {
        store_words(hook.file_open.address, hook.file_open.after, kFileOpenWords);
        sync_code(hook.file_open.address & ~31u,
                  align_up((hook.file_open.address & 31u) + sizeof(hook.file_open.after)));
    } else {
        wiinet_services->logf_fn("Wii netplay: opening a file that isn't on the disc keeps each console's own answer, because the "
                                 "game's code for it was not found or was changed.\n");
    }
    bool motion_plus_shared = false;
    if (hook.motion_plus.found()) {
        bool answers = false;
        for (const Site& s : sites) {
            if (s.branch && s.replay == h.replay_motion) answers = true;
        }
        // A pack or a cheat that changed those functions since they were
        // found keeps its own version of them.
        MotionPlusWord found_words[kMotionPlusWords];
        motion_plus_netplay_words(hook.motion_plus, 0, 0, found_words);
        for (std::size_t i = 0; i < kMotionPlusWords; ++i) {
            if (*reinterpret_cast<const std::uint32_t*>(found_words[i].address) != hook.motion_words[i]) answers = false;
        }
        motion_plus_shared = answers;
        if (answers) {
            MotionPlusWord words[kMotionPlusWords];
            const auto* motion = reinterpret_cast<rt_wnet_state*>(hook.state_base)->motion;
            motion_plus_netplay_words(hook.motion_plus, reinterpret_cast<std::uint32_t>(motion->asked),
                                      reinterpret_cast<std::uint32_t>(motion->game_cb), words);
            for (const MotionPlusWord& word : words) {
                store_words(word.address, &word.value, 1);
                sync_code(word.address & ~31u, 32);
            }
        } else {
            // Its answers must come from netplay too, or not at all.
            auto* state = reinterpret_cast<rt_wnet_state*>(hook.state_base);
            state->motion = nullptr;
            state->sync.motion = nullptr;
            state->sync.motion_local = nullptr;
            riftwii::plugin::host().flush_range(state, sizeof(*state));
            wiinet_services->logf_fn("Wii netplay: the Wii Motion Plus isn't shared: its mode check could not be hooked, or a "
                                     "pack changed it.\n");
        }
    }
    // The hold and clock decisions made while planning are only valid when
    // the hooks they rely on are actually installed. A missing alarm wrapper
    // also turns the shared clock off: its plain read would otherwise see
    // shared time with interrupts off.
    rt_wnet_context* ctx = reinterpret_cast<rt_wnet_context*>(hook.code_base + h.context_offset);
    const bool had_clock = (ctx->flags & RT_WNET_FLAG_CLOCK) != 0u;
    const bool had_hold = (ctx->flags & RT_WNET_FLAG_DI_HOLD) != 0u;
    const std::uint32_t policy =
        wnet_effective_policy(ctx->flags, wrapper_installed ? 1 : 0, ioctl_hooks > 0 ? 1 : 0);
    if ((ctx->flags & (RT_WNET_FLAG_CLOCK | RT_WNET_FLAG_DI_HOLD)) != policy) {
        ctx->flags = (ctx->flags & ~(RT_WNET_FLAG_CLOCK | RT_WNET_FLAG_DI_HOLD)) | policy;
        riftwii::plugin::host().flush_range(ctx, RT_WNET_CONTEXT_BYTES);
    }
    if (had_clock && (policy & RT_WNET_FLAG_CLOCK) == 0u) {
        wiinet_services->logf_fn("Wii netplay: clock sync is off: the game's OSGetTime alarm wrapper could not be hooked, so an "
             "alarm read could have used shared time.\n");
    }
    if (had_hold && (policy & RT_WNET_FLAG_DI_HOLD) == 0u) {
        if (ioctl_hooks == 0)
            wiinet_services->logf_fn("Wii netplay: disc read holding is off: IOS_IoctlAsync could not be hooked.\n");
        else if (!wrapper_installed)
            wiinet_services->logf_fn("Wii netplay: disc read holding is off: the real-time alarm clock wrapper could not be hooked.\n");
    }
    if (hook.motion_needed && (policy & RT_WNET_FLAG_DI_HOLD) == 0u) {
        why = "this game's loads can't be kept in step here, so it would be another game on every console";
        ledger.hook_count = initial_hooks;
        hook.active = false;
        return false;
    }
    if (ioctl_hooks == 0) hook.ioctl_async = 0;
    // On one console alone, these would show its game every player's buttons
    // where another's sees only its own Remotes: the room compares this too.
    for (const Site& s : sites) {
        if (!s.branch || s.hook != h.hook_read) continue;
        hook.stream_print = net_pack_hash_word(s.function, hook.stream_print);
        wiinet_services->logf_fn("Wii netplay: the game's own WPADRead calls (at 0x%08x) get every player's buttons.\n",
                                 s.function);
    }
    for (const Site& s : sites) {
        if (s.branch && s.replay == h.replay_info)
            wiinet_services->logf_fn("Wii netplay: WPADGetInfoAsync at 0x%08x answers for every player's Wii Remote.\n", s.function);
    }
    if (hook.wpad_motor != 0) {
        bool motor_hooked = false;
        for (const Site& s : sites) {
            if (s.branch && s.function == hook.wpad_motor) motor_hooked = true;
        }
        if (motor_hooked)
            wiinet_services->logf_fn("Wii netplay: rumble goes to the Wii Remote of the player it is for (WPADControlMotor at 0x%08x).\n",
                 hook.wpad_motor);
        else
            wiinet_services->logf_fn("Wii netplay: WPADControlMotor at 0x%08x could not be hooked, so a guest's Wii Remote may rumble "
                 "for another player.\n",
                 hook.wpad_motor);
    }
    if (hook.speaker_routed) {
        if (hook.wpad_speaker_enabled != 0)
            wiinet_services->logf_fn("Wii netplay: Wii Remote speaker sound goes to the remote of the player it is for "
                 "(WPADControlSpeaker 0x%08x, WPADSendStreamData 0x%08x, WPADCanSendStreamData 0x%08x, "
                 "WPADIsSpeakerEnabled 0x%08x).\n",
                 hook.wpad_speaker_control, hook.wpad_send_stream, hook.wpad_can_stream, hook.wpad_speaker_enabled);
        else
            wiinet_services->logf_fn("Wii netplay: Wii Remote speaker sound goes to the remote of the player it is for "
                 "(WPADControlSpeaker 0x%08x, WPADSendStreamData 0x%08x, WPADCanSendStreamData 0x%08x).\n",
                 hook.wpad_speaker_control, hook.wpad_send_stream, hook.wpad_can_stream);
    }
    // The loader's finished mark is held only while disc reads are
    // (wnet_on_load_done does nothing without the hold), so it counts as a
    // load hold only then; the background-job answer needs no disc hold.
    const bool reads_held = (policy & RT_WNET_FLAG_DI_HOLD) != 0u;
    std::uint32_t load_holds = 0;
    bool beat_shared = false;
    for (const Site& s : sites) {
        if (!s.branch) continue;
        if (s.function == hook.async_end) load_holds |= kPolicyJobHold;
        if (s.function == hook.scene_poll) load_holds |= kPolicySceneHold;
        if (s.function == hook.beat_store) beat_shared = true;
        if (s.function == hook.load_done && reads_held) load_holds |= kPolicyLoadMark;
    }
    if (beat_shared)
        wiinet_services->logf_fn("Wii netplay: every console uses the host's music beat for gameplay.\n");
    else if (hook.beat_store)
        wiinet_services->logf_fn("Wii netplay: the music beat stays local because the update hook could not be installed.\n");
    hook.policy = static_cast<std::uint8_t>(policy | load_holds |
                                            (beat_shared ? kPolicyBeat : 0u) |
                                            (motion_plus_shared ? kPolicyMotionPlus : 0u));
    return true;
}

}  // namespace riftwii::wii
