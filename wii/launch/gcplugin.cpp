// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The DOL's side of a GameCube launch (docs/PLUGINS.md, "Stage (b)"): what
// the GameCube loader needs from the menu's C++ (the settings, the
// launch's extras, the way back's ticket view, the crash screen), looked
// up here and handed to the gamecube plugin as plain C, and the memory
// card's backup, which the menu's own card tools share. The loader itself
// is plugins/gamecube/gcnative.cpp.
#include "gcplugin.hpp"
#include "hidpads.hpp"
#include "i18n.hpp"
#include "gcrealcard.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <gccore.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <new>
#include <utility>

#include "boot.hpp"
#include "channel.hpp"
#include "codehandleronly_bin.h"
#include "gc_bbanet.h"
#include "gc_crash.h"
#include "ios_reload.hpp"
#include "loadersettings.hpp"
#include "log.hpp"
#include "meetsession.hpp"
#include "menumusic.hpp"
#include "memlimits.hpp"
#include "netsock.hpp"
#include "plugins.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/gcbackup.hpp"
#include "riftwii/gccard.hpp"
#include "riftwii/gclan.hpp"
#include "riftwii/gcrequest.hpp"
#include "riftwii/pluginfile.hpp"
#include "riftwii/returnto.hpp"
#include "umsdev.hpp"
#include "riftwii/plugin_gamecube.h"
#include "sdfile.hpp"

namespace riftwii::wii {
namespace {

constexpr const char* kPluginName = "gamecube";
constexpr u64 kWiiMenuTitle = 0x0000000100000002ull;

// The crash screen's card and strip (SetGcCrashScreen), as gc_crash.h
// lays them out, and whether its message promises that A goes back.
std::vector<std::uint8_t> g_crash_screen;
bool g_crash_screen_way_back = false;

// Where the way back goes, as Settings > Return to says and as a Wii
// game's HOME Menu goes (boot.cpp's return_title): on "riftwii", the
// installed RiftWii channel. If its ticket cannot be used, try the Homebrew
// Channel when it started RiftWii, then the Wii Menu. Only an actual launch
// logs the destination; the crash-screen hint's earlier lookup stays quiet.
u64 way_back_title(GcWayBack& kind, tikview& view, bool log_destination = false) {
    const bool back_to_riftwii = Settings().return_to == "riftwii";
    const bool started_by_hbc = back_to_riftwii && StartedByHomebrewChannel();
    const u64 channel = back_to_riftwii ? ChannelTitle() : 0;
    const u64 hbc = started_by_hbc ? HomebrewChannelTitle() : 0;
    for (const std::uint64_t title : gamecube_return_titles(back_to_riftwii, started_by_hbc, channel, hbc)) {
        u32 views = 0;
        if (ES_GetNumTicketViews(title, &views) < 0 || views == 0) continue;
        // ES_GetTicketViews fills as many as asked: room for one is enough.
        static tikview found[4] ATTRIBUTE_ALIGN(32);
        if (ES_GetTicketViews(title, found, 1) < 0) continue;
        view = found[0];
        if (title == kWiiMenuTitle) {
            kind = GcWayBack::WiiMenu;
        } else if (title == channel) {
            kind = GcWayBack::Channel;
        } else {
            kind = GcWayBack::HomebrewChannel;
        }
        if (log_destination && kind == GcWayBack::Channel) {
            logf("GameCube: holding HOME returns to RiftWii through its installed channel.\n");
        } else if (log_destination && kind == GcWayBack::HomebrewChannel) {
            if (channel == 0) {
                logf("GameCube: holding HOME returns to the Homebrew Channel because the RiftWii channel is not installed.\n");
            } else {
                logf("GameCube: holding HOME returns to the Homebrew Channel because the RiftWii channel could not be opened.\n");
            }
        }
        return title;
    }
    kind = GcWayBack::None;
    return 0;
}

std::uint32_t way_back_kind(GcWayBack kind) {
    switch (kind) {
        case GcWayBack::Channel: return RWP_GC_WAY_BACK_CHANNEL;
        case GcWayBack::WiiMenu: return RWP_GC_WAY_BACK_WII_MENU;
        case GcWayBack::HomebrewChannel: return RWP_GC_WAY_BACK_HBC;
        case GcWayBack::None: break;
    }
    return RWP_GC_WAY_BACK_NONE;
}

// The emulated card the game saves to: the launch's choice (own, shared
// or a named card), else the game's own or the shared one by its ID, as
// a launch that set no card_path always did.
std::string card_file(const GcImage& image) {
    return image.card_path.empty() ? gc_card_path(image.id, image.shared_card) : image.card_path;
}

// Before the game starts: a copy of the memory card it will use in
// sd:/riftwii/gc/backups/<card>/ (riftwii/gcbackup.hpp), the newest five
// kept, none when the card has not changed since the last one. A shared
// card's copies go in backups/shared, as they hold every game's saves; a
// named card's in backups/named/<name> (named-jp for Japanese games).
// Nothing here stops the start: a copy that fails is only logged.
void back_up_card(const GcImage& image) {
    const std::string path = card_file(image);
    const std::string folder = gc_card_backup_folder(path);
    // The Wii's clock, as the menu's own clock shows it.
    const time_t now = time(nullptr);
    struct tm local;
    localtime_r(&now, &local);
    const GcBackupStamp stamp = gc_backup_stamp(local);
    const u64 started = gettime();
    const GcBackupResult result = gc_backup_card(path, folder, stamp);
    const unsigned ms = static_cast<unsigned>(ticks_to_millisecs(gettime() - started));
    switch (result.what) {
        case GcBackupResult::What::NoCard:
            logf("GameCube: no memory card to back up yet (%s)\n", path.c_str());
            break;
        case GcBackupResult::What::Same:
            logf("GameCube: memory card %s unchanged since its backup %s/%s, so no new copy (%u ms)\n",
                 path.c_str(), folder.c_str(), result.name.c_str(), ms);
            break;
        case GcBackupResult::What::Made:
            logf("GameCube: memory card backed up to %s/%s (%u KB in %u ms)\n", folder.c_str(), result.name.c_str(),
                 static_cast<unsigned>(result.bytes / 1024), ms);
            for (const std::string& old : result.pruned)
                logf("GameCube: oldest backup %s/%s deleted, to keep the newest %u\n", folder.c_str(), old.c_str(),
                     static_cast<unsigned>(kGcBackupsKept));
            break;
        case GcBackupResult::What::Failed:
            logf("GameCube: memory card %s not backed up: %s (%u ms)\n", path.c_str(), result.error.c_str(), ms);
            break;
    }
    // New files change the SD card's folders, which the raw lookups cache.
    if (result.what == GcBackupResult::What::Made) forget_sd_layout();
}

// A card write cut between its two renames left the card at .old: it is
// put back before the game starts, which would otherwise find no card and
// format a new one (NEW-03). False when it is still only at .old: the game
// is not started then. A card beside a .old is used, with a log line.
bool recover_card(const GcImage& image, std::string& error) {
    const std::string path = card_file(image);
    // A card from before an odd ID got a name of its own (MIN-04): copied
    // to the new name once, the old file left for any other ID that shared
    // it. Named cards never had another name.
    const bool own_or_shared = path == gc_card_path(image.id, image.shared_card);
    const std::string legacy = own_or_shared ? gc_card_legacy_path(image.id, image.shared_card) : std::string();
    struct stat card_stat;
    if (!legacy.empty() && stat(path.c_str(), &card_stat) != 0 && stat((path + ".old").c_str(), &card_stat) != 0 &&
        stat(legacy.c_str(), &card_stat) == 0) {
        std::string copy_error;
        if (gc_copy_file(legacy, path, copy_error)) {
            logf("GameCube: memory card %s copied to %s, this game's card name now\n", legacy.c_str(), path.c_str());
            forget_sd_layout();
        } else {
            // Not started: the game would make a new empty card at the new
            // name, and the old one would never be copied over it.
            logf("GameCube: memory card %s not copied to %s: %s\n", legacy.c_str(), path.c_str(), copy_error.c_str());
            error = "The game's memory card at " + legacy + " could not be copied to " + path + ": " + copy_error +
                    " The game was not started, so it cannot make a new card in its place.";
            return false;
        }
    }
    std::string why;
    switch (gc_recover_card(path, why)) {
        case GcRecovery::Nothing:
            return true;
        case GcRecovery::PutBack:
            logf("GameCube: memory card %s was left at .old by a write cut short; put back\n", path.c_str());
            forget_sd_layout();  // a renamed file changes the folder the raw lookups cache
            return true;
        case GcRecovery::BothKept:
            logf("GameCube: %s\n", why.c_str());
            return true;
        case GcRecovery::Failed:
            break;
    }
    logf("GameCube: %s\n", why.c_str());
    error = why + " The game was not started, so it cannot make a new card in its place.";
    return false;
}

#ifdef RIFTWII_TEST_BUILD
// Test settings in the bba switch file, so two Dolphins on one PC can play
// each other: Windows lets only one socket have a port, and Dolphin gives
// every copy the same console ID (so the same adapter address, and each
// would drop the other's frames as its own). One per line:
//   port 53781               listen on this port
//   peer 127.0.0.1:53780     send every frame there
//   mac 00:09:bf:00:00:02    this adapter's address
// An empty file keeps RiftWii's LAN port, broadcasts and the console ID.
struct BbaTestSettings {
    unsigned port = GC_BBA_NET_PORT;
    u32 peer_ip = 0;
    unsigned peer_port = 0;
    bool mac_set = false;
    uint8_t mac[6] = {};
};

BbaTestSettings read_bba_test_settings(const char* path) {
    BbaTestSettings settings;
    FILE* file = fopen(path, "r");
    if (file == nullptr) return settings;
    char line[96];
    while (fgets(line, sizeof(line), file) != nullptr) {
        unsigned port = 0;
        unsigned a = 0, b = 0, c = 0, d = 0;
        unsigned m[6] = {};
        if (std::sscanf(line, "port %u", &port) == 1 && port > 0 && port < 65536) {
            settings.port = port;
        } else if (std::sscanf(line, "peer %u.%u.%u.%u:%u", &a, &b, &c, &d, &port) == 5 && a < 256 && b < 256 &&
                   c < 256 && d < 256 && port > 0 && port < 65536) {
            settings.peer_ip = (a << 24) | (b << 16) | (c << 8) | d;
            settings.peer_port = port;
        } else if (std::sscanf(line, "mac %x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6) {
            bool valid = true;
            for (unsigned part : m) valid = valid && part < 256;
            if (!valid) continue;
            for (int i = 0; i < 6; ++i) settings.mac[i] = static_cast<uint8_t>(m[i]);
            settings.mac_set = true;
        }
    }
    fclose(file);
    return settings;
}
#endif

// Binds `sock` to UDP `port`. A joiner asks for none (0): it gets an
// explicit one from 49152-65535 (a few tries, in case one is taken), so
// the in-game recovery can bind the same port again after a drop without
// relying on IOS saying which port it chose; only if all of them fail does
// IOS pick (port stays 0, read back with bound_udp_port).
s32 bind_udp(s32 sock, std::uint32_t& port) {
    const bool any = port == 0;
    s32 rc = -1;
    for (unsigned attempt = 0; attempt < (any ? 5u : 1u); ++attempt) {
        std::uint32_t tried = port;
        if (any) tried = attempt < 4 ? 49152u + static_cast<std::uint32_t>((gettime() >> 4) + attempt * 7919u) % 16384u : 0u;
        sockaddr_in bind_addr{};
        bind_addr.sin_len = sizeof(bind_addr);
        bind_addr.sin_family = AF_INET;
        bind_addr.sin_port = htons(static_cast<u16>(tried));
        bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
        rc = net_bind(sock, reinterpret_cast<sockaddr*>(&bind_addr), sizeof(bind_addr));
        if (rc >= 0) {
            port = tried;
            return rc;
        }
    }
    return rc;
}

// The UDP port `sock` is bound to, or 0 when IOS doesn't say.
std::uint32_t bound_udp_port(s32 sock) {
    sockaddr_in bound{};
    socklen_t bound_len = sizeof(bound);
    const s32 rc = net_getsockname(sock, reinterpret_cast<sockaddr*>(&bound), &bound_len);
    const std::uint32_t port = rc >= 0 ? ntohs(bound.sin_port) : 0u;
    if (port == 0) {
        logf("GameCube: Broadband Adapter could not read the UDP port it was given (%d); a reconnect will use a new "
             "one.\n",
             static_cast<int>(rc));
    }
    return port;
}

// When LAN play is selected (or the test switch is set in a test build),
// brings the Wii's network back up after NetStopForLaunch, resolves the
// internet host name when joining, opens and binds a nonblocking UDP socket
// plus an IOS /dev/net/ip/top handle for the in-game worker, and sets MAC
// and addresses. For player-selected LAN modes, network or DNS failures
// stop launch cleanly with a message; in test switch mode, stage 2 stays
// active instead.
bool prepare_bba_network(const GcImage& image, rwp_gc_launch& request, bool& net_started, std::string& error) {
    bool has_test_switch = false;
    std::uint32_t mode = RWP_GC_LAN_OFF;
    std::uint32_t bind_port = GC_BBA_NET_PORT;
    std::uint32_t test_peer_ip = 0;
    std::uint32_t test_peer_port = 0;
    bool test_override_peer = false;
    bool custom_mac = false;
    uint8_t override_mac[6] = {};
#ifdef RIFTWII_TEST_BUILD
    struct stat st;
    if (stat("sd:/riftwii/gc/test/bba", &st) == 0) {
        has_test_switch = true;
        const BbaTestSettings ts = read_bba_test_settings("sd:/riftwii/gc/test/bba");
        mode = RWP_GC_LAN_LOCAL;
        bind_port = ts.port;
        test_peer_ip = ts.peer_ip;
        test_peer_port = ts.peer_port;
        test_override_peer = ts.port != GC_BBA_NET_PORT || ts.peer_port != 0;
        if (ts.mac_set) {
            custom_mac = true;
            std::memcpy(override_mac, ts.mac, sizeof(override_mac));
        }
    }
#endif
    if (!has_test_switch) {
        if (image.lan_mode == "lan") {
            mode = RWP_GC_LAN_LOCAL;
            bind_port = GC_BBA_NET_PORT;
        } else if (image.lan_mode == "host") {
            mode = RWP_GC_LAN_HOST;
            bind_port = GC_BBA_NET_PORT;
        } else if (image.lan_mode == "join") {
            mode = RWP_GC_LAN_JOIN;
            bind_port = 0;
        } else {
            return true;
        }
        // The adapter shares the emulated memory card's EXI hooks, which a
        // real card in slot A leaves out: say so rather than start the game
        // with LAN play silently off (CodeRabbit on #797).
        if (image.real_card) {
            logf("GameCube: LAN play needs RiftWii's memory card, and the Memory card option picks the real card in "
                 "slot A.\n");
            error = tr("LAN play needs a memory card on the SD card. Change Memory card or turn LAN play off.");
            return false;
        }
    }
    request.bba_active = 1;
    request.bba_mode = mode;

    auto fail_net = [&](const std::string& player_msg) -> bool {
        if (has_test_switch) return true;
        error = player_msg;
        return false;
    };

    GcLanTarget join_target;
    if (mode == RWP_GC_LAN_JOIN) {
        std::string parse_error;
        if (!parse_gc_lan_host(image.lan_host, join_target, parse_error)) {
            logf("GameCube: LAN play join target (%s) is invalid (%s).\n",
                 gc_lan_target_for_log(image.lan_host).c_str(), parse_error.c_str());
            error = tr("Enter a room code or the host's address in LAN play before starting.");
            return false;
        }
    }

    const uint8_t fallback_mac[6] = {0x00, 0x09, 0xBF, 0x52, 0x57, 0x01};
    u32 device_id = 0;
    const s32 id_rc = ES_GetDeviceID(&device_id);
    if (id_rc >= 0) {
        request.bba_mac[0] = 0x00;
        request.bba_mac[1] = 0x09;
        request.bba_mac[2] = 0xBF;
        request.bba_mac[3] = static_cast<uint8_t>((device_id >> 16) & 0xFFu);
        request.bba_mac[4] = static_cast<uint8_t>((device_id >> 8) & 0xFFu);
        request.bba_mac[5] = static_cast<uint8_t>(device_id & 0xFFu);
    } else {
        std::memcpy(request.bba_mac, fallback_mac, sizeof(request.bba_mac));
        logf("GameCube: Broadband Adapter using fallback MAC 00:09:bf:52:57:01 because the console ID could not be "
             "read (%d).\n",
             static_cast<int>(id_rc));
    }
    if (custom_mac) {
        std::memcpy(request.bba_mac, override_mac, sizeof(request.bba_mac));
        logf("GameCube: Broadband Adapter address %02x:%02x:%02x:%02x:%02x:%02x from the test switch file.\n",
             override_mac[0], override_mac[1], override_mac[2], override_mac[3], override_mac[4], override_mac[5]);
    }
    request.bba_mac_set = 1;

    std::string net_error;
    if (!NetStart(net_error, true)) {
        logf("GameCube: Broadband Adapter network did not start (%s); sent frames will be dropped.\n",
             net_error.c_str());
        return fail_net(tr("The Wii could not connect to the network. Check your internet settings and try again."));
    }
    net_started = true;

    struct in_addr local_ip{};
    struct in_addr netmask{};
    const s32 cfg_rc = if_configex(&local_ip, &netmask, nullptr, true, 1);
    const u32 host_ip = (cfg_rc >= 0 && local_ip.s_addr != 0) ? ntohl(local_ip.s_addr) : net_gethostip();
    if (host_ip == 0) {
        logf("GameCube: Broadband Adapter could not read this Wii's IP address; sent frames will be dropped.\n");
        NetStop();
        net_started = false;
        return fail_net(tr("The Wii did not get an IP address. Check your network connection and try again."));
    }

    u32 broadcast_ip = 0xFFFFFFFFu;
    if (cfg_rc >= 0 && netmask.s_addr != 0 && netmask.s_addr != 0xFFFFFFFFu) {
        const u32 mask = ntohl(netmask.s_addr);
        broadcast_ip = (host_ip & mask) | ~mask;
        logf("GameCube: Broadband Adapter netmask %u.%u.%u.%u gives broadcast %u.%u.%u.%u.\n",
             static_cast<unsigned>((mask >> 24) & 0xFFu), static_cast<unsigned>((mask >> 16) & 0xFFu),
             static_cast<unsigned>((mask >> 8) & 0xFFu), static_cast<unsigned>(mask & 0xFFu),
             static_cast<unsigned>((broadcast_ip >> 24) & 0xFFu), static_cast<unsigned>((broadcast_ip >> 16) & 0xFFu),
             static_cast<unsigned>((broadcast_ip >> 8) & 0xFFu), static_cast<unsigned>(broadcast_ip & 0xFFu));
    } else {
        logf("GameCube: Broadband Adapter netmask could not be read (%d); using 255.255.255.255 for broadcast.\n",
             static_cast<int>(cfg_rc));
    }

    if (mode == RWP_GC_LAN_JOIN && !join_target.is_room_code) {
        if (join_target.is_ipv4) {
            request.bba_host_ip = join_target.ipv4;
        } else {
            NetServer resolved;
            std::string resolve_error;
            if (!ResolveServer(join_target.host, join_target.port, resolved, resolve_error)) {
                logf("GameCube: LAN play could not find host \"%s\" (%s).\n", join_target.host.c_str(),
                     resolve_error.c_str());
                NetStop();
                net_started = false;
                error = tr("Could not find \"{1}\". Check the host address and your internet connection.",
                           {join_target.host});
                return false;
            }
            request.bba_host_ip = resolved.ip;
        }
        request.bba_peer_port = join_target.port;
    }

    const s32 sock = net_socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0) {
        logf("GameCube: Broadband Adapter UDP socket could not be opened (%d); sent frames will be dropped.\n",
             static_cast<int>(sock));
        NetStop();
        net_started = false;
        return fail_net(tr("Could not open the network connection for LAN play. Try again."));
    }

    // No SO_BROADCAST: a Wii UDP socket may send to a broadcast address as
    // it is, and IOS's socket options have no broadcast switch, so asking
    // for one fails on a real Wii (Dolphin accepts it), which stopped every
    // LAN launch on real hardware.
    int rcvbuf = 32768;
    (void)net_setsockopt(sock, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));

    const s32 bind_rc = bind_udp(sock, bind_port);
    if (bind_rc < 0) {
        logf("GameCube: Broadband Adapter socket could not bind UDP port %u (%d); sent frames will be dropped.\n",
             static_cast<unsigned>(bind_port), static_cast<int>(bind_rc));
        net_close(sock);
        NetStop();
        net_started = false;
        return fail_net(tr("Could not open UDP port {1} for LAN play. Try again.", {std::to_string(bind_port)}));
    }
    // The in-game recovery binds bba_local_port again after a drop, so it
    // must be the real port: with 0 it would come back on a new port, and
    // the host (or a router path opened through the meeting server) would
    // not know it. Only when bind_udp fell back to IOS's choice.
    if (bind_port == 0) bind_port = bound_udp_port(sock);

    // IOS /dev/net/ip/top uses bit 4 for nonblocking (netsock.cpp).
    constexpr u32 kIosNonBlock = 4u;
    const s32 flags = net_fcntl(sock, F_GETFL, 0);
    if (flags < 0 || net_fcntl(sock, F_SETFL, static_cast<u32>(flags) | kIosNonBlock) < 0) {
        logf("GameCube: Broadband Adapter socket could not be made nonblocking; sent frames will be dropped.\n");
        net_close(sock);
        NetStop();
        net_started = false;
        return fail_net(tr("Could not prepare the network connection for LAN play. Try again."));
    }

    // A room code: the meeting server finds the host and opens a path to it
    // from this socket, which the game keeps (wii/online/meetsession.hpp).
    if (mode == RWP_GC_LAN_JOIN && join_target.is_room_code) {
        meet::Code code{};
        meet::Addr room_host;
        const meet::RoomRequest room = MeetGcLanRequest(image.id, image.disc_rev, host_ip, static_cast<std::uint16_t>(bind_port));
        const bool code_ok = meet::parse_room_code(join_target.host, code);
        if (!code_ok) error = tr("Enter a room code or the host's address in LAN play before starting.");
        if (!code_ok || !MeetJoinRoom(sock, code, room, room_host, error)) {
            net_close(sock);
            NetStop();
            net_started = false;
            return false;
        }
        request.bba_host_ip = room_host.ip;
        request.bba_peer_port = room_host.port;
    }
    if (mode == RWP_GC_LAN_HOST) MeetHostReopenPaths(sock);

    const s32 net_fd = IOS_Open("/dev/net/ip/top", 0);
    if (net_fd < 0) {
        logf("GameCube: IOS network device did not open (%d); sent frames will be dropped.\n",
             static_cast<int>(net_fd));
        net_close(sock);
        NetStop();
        net_started = false;
        return fail_net(tr("Could not open the Wii network service for LAN play. Try again."));
    }

    request.bba_socket = sock;
    request.bba_net_fd = net_fd;
    request.bba_ip = host_ip;
    request.bba_broadcast_ip = broadcast_ip;
    request.bba_local_port = bind_port;
    if (mode == RWP_GC_LAN_LOCAL && test_override_peer) {
        // Every frame goes to the named peer, which replies from its own port.
        if (test_peer_port != 0) {
            request.bba_broadcast_ip = test_peer_ip;
            request.bba_peer_port = test_peer_port;
        }
        logf("GameCube: Broadband Adapter test settings: listening on UDP port %u, sending to %u.%u.%u.%u:%u.\n",
             static_cast<unsigned>(bind_port), static_cast<unsigned>((request.bba_broadcast_ip >> 24) & 0xFFu),
             static_cast<unsigned>((request.bba_broadcast_ip >> 16) & 0xFFu),
             static_cast<unsigned>((request.bba_broadcast_ip >> 8) & 0xFFu),
             static_cast<unsigned>(request.bba_broadcast_ip & 0xFFu),
             request.bba_peer_port != 0 ? request.bba_peer_port : static_cast<unsigned>(GC_BBA_NET_PORT));
    } else if (mode == RWP_GC_LAN_HOST) {
        logf("GameCube: Broadband Adapter hosting over the internet on UDP port %u (home IP %u.%u.%u.%u).\n",
             static_cast<unsigned>(bind_port), static_cast<unsigned>((host_ip >> 24) & 0xFFu),
             static_cast<unsigned>((host_ip >> 16) & 0xFFu), static_cast<unsigned>((host_ip >> 8) & 0xFFu),
             static_cast<unsigned>(host_ip & 0xFFu));
    } else if (mode == RWP_GC_LAN_JOIN) {
        logf("GameCube: Broadband Adapter joining host %s port %u over the internet.\n",
             meet::log_ip(request.bba_host_ip).c_str(), static_cast<unsigned>(request.bba_peer_port));
    }
    return true;
}

}  // namespace

GcWayBack FindGcWayBack() {
    GcWayBack kind;
    static tikview view ATTRIBUTE_ALIGN(32);
    way_back_title(kind, view);
    return kind;
}

void SetGcCrashScreen(std::vector<std::uint8_t> screen, bool way_back) {
    g_crash_screen.clear();
    g_crash_screen_way_back = way_back;
    if (screen.size() == GC_CRASH_SCREEN_BYTES) g_crash_screen = std::move(screen);
}

bool LaunchGcNative(const GcImage& image, const GcOverlayPlan* pack, std::string& error) {
    NetStopForLaunch();
    // The backup first, as before the loader moved into the plugin: before
    // the game can write to the card.
    std::array<std::uint8_t, 12> physical_id{};
    // A card still locked is unlocked on the DSP, which music kept playing
    // for the launch would hold (MenuAudioOffForCard says why).
    if (image.real_card || image.real_card_b_as_a || image.real_card_b) LaunchMusicEnd("a memory card is opened");
    if (image.real_card || image.real_card_b_as_a) {
        // Slot B's card as slot A is read from slot B, and its ID goes to
        // SRAM's slot A, where the game looks.
        const int slot = image.real_card ? 0 : 1;
        GcRealCard physical;
        std::vector<std::uint8_t> system;
        GcCardSpace space;
        if (physical.Open(slot) < 0 || physical.ReadSystem(system) < 0 ||
            !gc_card_space(system, physical.Bytes(), space, error) || !gc_card_flash_id(system, physical_id)) {
            error = slot == 0
                ? tr("The memory card could not be read. It may have changed or been removed. Nothing was copied.")
                : tr("The memory card in slot B could not be read. Put it back in, or choose another card on the game's page.");
            return false;
        }
        if ((system[0x25] != 0) != gc_card_shift_jis(image.id)) {
            error = tr("This card uses the other text encoding. Japanese and Western cards cannot be mixed.");
            return false;
        }
        // The game's SDK may check the header against SRAM. An earlier
        // emulated-card launch may have left an SD ID there. libogc's mount
        // only checks the cached ID's byte sum, not the header identity.
        // Pass this physical header's ID, preserving its serial/saves.
        if (slot == 0)
            logf("GameCube: the game will use the real memory card in slot A because the Memory card option (the game's, or Settings' when it is Default) selects it.\n");
        else
            logf("GameCube: the game will use the real memory card in slot B as its slot A, and find slot B empty, because the game's Memory card option selects it.\n");
    } else {
        // Slot B's real card: the loader only takes over slot A, so the
        // card reaches the game as it is; SRAM gets its ID, as for slot A.
        if (image.real_card_b) {
            GcRealCard physical;
            std::vector<std::uint8_t> system;
            GcCardSpace space;
            if (physical.Open(1) < 0 || physical.ReadSystem(system) < 0 ||
                !gc_card_space(system, physical.Bytes(), space, error) || !gc_card_flash_id(system, physical_id)) {
                error = tr("The memory card in slot B could not be read. Put it back in, or choose another card on the game's page.");
                return false;
            }
            if ((system[0x25] != 0) != gc_card_shift_jis(image.id)) {
                error = tr("This card uses the other text encoding. Japanese and Western cards cannot be mixed.");
                return false;
            }
            logf("GameCube: the real memory card in slot B is passed through to the game, beside its own card in "
                 "slot A, because the Memory card option (the game's, or Settings' when it is Default) selects it.\n");
        }
        if (!image.external_card.empty()) {
            logf("GameCube: using the backed-up external memory card %s in place.\n", image.external_card_path.c_str());
        } else if (!recover_card(image, error)) return false;
        if (image.external_card.empty() && Settings().gc_backups != "off") back_up_card(image);
        logf("GameCube: the game will save to %s because the Memory card option (the game's, or Settings' when it is Default) selects this file.\n",
             (image.external_card_path.empty() ? card_file(image) : image.external_card_path).c_str());
    }

    rwp_gc_launch request{};
    request.size = sizeof(request);
    request.path = image.path.c_str();
    request.id = image.id.c_str();
    request.is_rvz = GcImageIsRvz(image.path) ? 1 : 0;
    request.real_card = image.real_card ? RWP_GC_REAL_CARD_A
                      : image.real_card_b_as_a ? RWP_GC_REAL_CARD_B_AS_A
                      : image.real_card_b ? RWP_GC_REAL_CARD_B
                                          : RWP_GC_REAL_CARD_NONE;
    std::copy(physical_id.begin(), physical_id.end(), request.real_card_flash_id);
    request.shared_card = image.shared_card ? 1 : 0;
    request.card_path = image.card_path.empty() ? nullptr : image.card_path.c_str();
    std::vector<rwp_fragment> card_fragments;
    if (!image.external_card.empty()) {
        if (!try_reserve(card_fragments, image.card_fragments.size())) {
            error = mem::LaunchOutOfMemoryMessage();
            return false;
        }
        request.external_card = image.external_card.data();
        request.external_card_bytes = static_cast<std::uint32_t>(image.external_card.size());
        request.card_on_usb = GcImageOnUsb(image.external_card_path) ? 1 : 0;
        for (const Fragment& part : image.card_fragments)
            card_fragments.push_back({part.sector, part.sector_count});
        request.card_fragments = card_fragments.data();
        request.card_fragment_count = static_cast<std::uint32_t>(card_fragments.size());
    }
    request.drive_timing = image.drive_timing ? 1 : 0;
    request.progressive = image.progressive ? 1 : 0;
    request.line240 = image.line240 ? 1 : 0;
    request.widescreen = image.widescreen ? 1 : 0;
    request.sharp = image.sharp ? 1 : 0;
    request.sixty_hz = image.sixty_hz ? 1 : 0;
    request.tv_signal = image.tv_signal;
    request.language = image.language;
    request.vi_width = image.vi_width;
    request.screen_offset_set = image.screen_offset_set ? 1 : 0;
    request.screen_offset = image.screen_offset;
    request.volume_boost_db = image.volume_boost_db;
    // A game packed in a TGC image, started from the disc's menu last time.
    request.tgc_offset = image.tgc_offset;

    // A game or a pack on the USB drive: d2x's USB device its launch opened
    // (gclaunch.cpp's ready_usb) and, for a game on it, the image's pieces.
    // Kept here until the launch returns: the request points into them.
    std::vector<rwp_fragment> usb_fragments;
    request.usb_fd = -1;
    if (image.usb_in_use) {
        if (ums::Fd() < 0 || (GcImageOnUsb(image.path) && image.usb_fragments.empty())) {
            error = "the USB drive was not made ready for the game";
            return false;
        }
        request.usb_fd = ums::Fd();
        for (const Fragment& f : image.usb_fragments) usb_fragments.push_back(rwp_fragment{f.sector, f.sector_count});
        request.usb_fragments = usb_fragments.empty() ? nullptr : usb_fragments.data();
        request.usb_fragment_count = static_cast<std::uint32_t>(usb_fragments.size());
        request.usb_file_bytes = image.usb_bytes;
    }
    // A two-disc game's second disc, with its own pieces on the USB drive.
    std::vector<rwp_fragment> disc2_fragments;
    if (!image.disc2_path.empty()) {
        request.disc2_path = image.disc2_path.c_str();
        for (const Fragment& f : image.disc2_usb_fragments) disc2_fragments.push_back(rwp_fragment{f.sector, f.sector_count});
        request.disc2_usb_fragments = disc2_fragments.empty() ? nullptr : disc2_fragments.data();
        request.disc2_usb_fragment_count = static_cast<std::uint32_t>(disc2_fragments.size());
        request.disc2_usb_file_bytes = disc2_fragments.empty() ? 0 : image.disc2_usb_bytes;
    }

    // A program switch's arguments, each ending in a NUL; kept here until
    // the launch returns.
    std::string exec_args;
    if (image.exec) {
        request.exec = 1;
        request.exec_dol = image.exec_dol;
        request.exec_restart = image.exec_restart;
    }
    // A game a bonus disc's menu started from a TGC image takes the
    // arguments the menu gave it the same way.
    if (image.exec || image.tgc_offset != 0) {
        for (const std::string& a : image.exec_args) exec_args.append(a).push_back('\0');
        request.exec_args = exec_args.empty() ? nullptr : exec_args.data();
        request.exec_args_bytes = static_cast<std::uint32_t>(exec_args.size());
        request.exec_arg_count = static_cast<std::uint32_t>(image.exec_args.size());
    }

    // Kept here until the launch returns: the request points into them.
    std::vector<rwp_gc_pack_entry> pack_entries;
    if (pack != nullptr) gc_plan_to_request(*pack, pack_entries, request);
    std::vector<std::uint8_t> pack_memory;
    if (!gc_memory_to_bytes(image.pack_memory, pack_memory, error)) return false;
    if (!pack_memory.empty()) {
        request.pack_memory = pack_memory.data();
        request.pack_memory_bytes = static_cast<std::uint32_t>(pack_memory.size());
        request.pack_memory_count = static_cast<std::uint32_t>(image.pack_memory.size());
    }

    // The settings and the launch's extras, as they are now.
    const LaunchExtras& extras = CurrentLaunchExtras();
    request.rumble_off = extras.rumble_off ? 1 : 0;
    request.leave_home_only = Settings().leave_buttons == "off" ? 1 : 0;
    request.in_dolphin = running_in_dolphin() ? 1 : 0;
    if (!extras.cheat_gct.empty()) {
        request.cheat_gct = extras.cheat_gct.data();
        request.cheat_gct_bytes = static_cast<std::uint32_t>(extras.cheat_gct.size());
    }
    request.cheat_count = static_cast<std::uint32_t>(extras.cheat_count);
    // A code build's gameconfig.txt (Project+) is for Wii games: its list
    // place and hook type mean nothing for a GameCube game, whose loader
    // turns its codes off when this says so.
    request.code_build_codes =
        (!extras.code_builds.empty() || extras.code_list_start != 0 || extras.code_hooktype == 7) ? 1 : 0;
    request.code_handler = codehandleronly_bin;
    request.code_handler_bytes = codehandleronly_bin_size;

    // LAN play first: a setup that fails returns here, before the adapter's
    // handles below are given to the launch with nothing to release them
    // (CodeRabbit on #797).
    request.bba_socket = -1;
    request.bba_net_fd = -1;
    request.bba_active = 0;
    request.bba_peer_port = 0;
    request.bba_mode = RWP_GC_LAN_OFF;
    request.bba_host_ip = 0;
    request.bba_local_port = 0;
    bool bba_net_started = false;
    const bool bba_ok = prepare_bba_network(image, request, bba_net_started, error);
    struct BbaNetGuard {
        rwp_gc_launch& req;
        bool& started;
        ~BbaNetGuard() {
            if (req.bba_net_fd >= 0) {
                IOS_Close(req.bba_net_fd);
                req.bba_net_fd = -1;
            }
            if (req.bba_socket >= 0) {
                net_close(req.bba_socket);
                req.bba_socket = -1;
            }
            if (started) {
                NetStop();
                started = false;
            }
        }
    } bba_net_guard{request, bba_net_started};
    if (!bba_ok) return false;

    // The GameCube adapter: opened here, on the menu's IOS the game keeps,
    // as a Wii game's launch opens it (gc_gcad.h).
    rthid_catalog hid_catalog{};
    HidPadsCopyCatalog(hid_catalog);
    request.hid_catalog = &hid_catalog;
    request.hid_catalog_bytes = sizeof(hid_catalog);
    request.adapter_fd = -1;
    request.adapter_dev = -1;
    request.ven_fd = -1;
    {
        std::int32_t fd = -1, dev = -1, ven_fd = -1;
        std::uint32_t version = 0;
        if (TakeGcAdapterForGameCube(image.usb_in_use, fd, version, dev, ven_fd)) {
            HidPadsCopyCatalog(hid_catalog); // includes the final IOS device list
            request.adapter_fd = fd;
            request.ven_fd = ven_fd;

            request.adapter_version = version;
            request.adapter_dev = dev;
            request.adapter_rumble = extras.gc_rumble_off ? 0 : 1;
        }
    }

    // Settings > Controllers > Calibrate a GameCube controller.
    if (extras.pad_calibrated) {
        request.pad_calibration = &extras.pad_calibration;
        request.pad_calibration_bytes = sizeof(extras.pad_calibration);
    }

    if (g_crash_screen.size() == GC_CRASH_SCREEN_BYTES) {
        request.crash_screen = g_crash_screen.data();
        request.crash_screen_bytes = static_cast<std::uint32_t>(g_crash_screen.size());
    }
    request.crash_screen_way_back = g_crash_screen_way_back ? 1 : 0;

    GcWayBack kind = GcWayBack::None;
    static tikview view ATTRIBUTE_ALIGN(32);
    request.way_back_title = way_back_title(kind, view, true);
    request.way_back_kind = way_back_kind(kind);
    if (kind != GcWayBack::None) {
        request.way_back_view = &view;
        request.way_back_view_bytes = sizeof(view);
    }


    char reason[512] = "";
    request.error = reason;
    request.error_bytes = sizeof(reason);
    uint32_t error_code = RWP_GC_ERROR_NONE;
    request.error_code = &error_code;

    std::string message;
    const int32_t result = plugin::Launch(kPluginName, &request, sizeof(request), message);
    if (result == RWP_LAUNCH_NO_MEMORY) {
        logf("GameCube: the gamecube plugin ran out of memory: %s\n", reason);
        error = mem::LaunchOutOfMemoryMessage();
        return false;
    }
    if (result < 0) {
        logf("GameCube games need RiftWii's gamecube plugin in %s (%s), and it could not be used: %s\n",
             plugin::Directory().c_str(), plugin_file_name(kPluginName, RIFTWII_VERSION).c_str(), message.c_str());
        error = message;
        return false;
    }
    if (error_code == RWP_GC_ERROR_CARD_MEMORY) {
        error = mem::LaunchOutOfMemoryMessage();
    } else if (error_code == RWP_GC_ERROR_EXTERNAL_CARD) {
        error = tr("The memory card file could not be read. Nothing was changed.");
    } else if (error_code == RWP_GC_ERROR_LAN_HOOKS) {
        // The plugin's own reason, which says which part failed, is in the
        // log; the player gets what to do (CodeRabbit on #797).
        logf("GameCube: LAN play was refused: %s.\n", reason);
        error = tr("LAN play couldn't be set up for this game. Turn LAN play off to play it.");
    } else if (error_code == RWP_GC_ERROR_REAL_CARD_SRAM) {
        logf("GameCube: the real card could not be prepared because its ID could not be written to SRAM.\n");
        error = tr("The real card could not be prepared. Check the card and try again.");
    } else {
        error = reason[0] != '\0' ? reason : "the gamecube plugin did not start the game";
    }
    return false;
}

}  // namespace riftwii::wii
