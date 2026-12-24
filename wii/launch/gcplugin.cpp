// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The DOL's side of a GameCube launch (docs/PLUGINS.md, "Stage (b)"): what
// the GameCube loader needs from the menu's C++ (the settings, the
// launch's extras, the way back's ticket view, the crash screen), looked
// up here and handed to the gamecube plugin as plain C, and the memory
// card's backup, which the menu's own card tools share. The loader itself
// is plugins/gamecube/gcnative.cpp.
#include "gcplugin.hpp"
#include "portmap.hpp"
#include "netplayarm.hpp"
#include "netwire.hpp"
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
#include "gc_netplay.h"
#include "gc_crash.h"
#include "ios_reload.hpp"
#include "loadersettings.hpp"
#include "log.hpp"
#include "meetsession.hpp"
#include "menumusic.hpp"
#include "memlimits.hpp"
#include "netplaylist.hpp"
#include "netsock.hpp"
#include "plugins.hpp"
#include "progress.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/gcbackup.hpp"
#include "riftwii/gccard.hpp"
#include "riftwii/gclan.hpp"
#include "riftwii/gcrequest.hpp"
#include "riftwii/netplayconfig.hpp"
#include "riftwii/pluginfile.hpp"
#include "riftwii/returnto.hpp"
#include "umsdev.hpp"
#include "riftwii/plugin_gamecube.h"
#include "sdfile.hpp"

namespace riftwii::wii {
namespace {

constexpr const char* kPluginName = "gamecube";
constexpr const char* kNetplayPluginName = "gcnet";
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
void back_up_card(const std::string& path) {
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
bool recover_card(const std::string& id, bool shared, const std::string& path, std::string& error) {
    // A card from before an odd ID got a name of its own (MIN-04): copied
    // to the new name once, the old file left for any other ID that shared
    // it. Named cards never had another name.
    const bool own_or_shared = path == gc_card_path(id, shared);
    const std::string legacy = own_or_shared ? gc_card_legacy_path(id, shared) : std::string();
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

// Test settings in the bba switch file, so two Dolphins on one PC can play
// each other: Windows lets only one socket have a port, and Dolphin gives
// every copy the same console ID (so the same adapter address, and each
// would drop the other's frames as its own). One per line:
//   port 53781               listen on this port
//   peer 127.0.0.1:53780     send every frame there
//   mac 00:09:bf:00:00:02    this adapter's address
// An empty file keeps RiftWii's LAN port, broadcasts and the console ID.
struct BbaTestSettings {
    unsigned role = 0, players = 2, delay = 4, jitter = 0;
    unsigned seats = 1, links = 0;
    unsigned slack = GC_NET_SLACK_DEFAULT;  // the host's choice counts
    struct Endpoint {
        unsigned ip, port;
    } peers[3]{};
    PeerSeats peer_seats;  // what the room gave each of them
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
        if (std::strncmp(line, "role host", 9) == 0) settings.role = GC_NET_HOST;
        else if (std::strncmp(line, "role guest", 10) == 0) settings.role = GC_NET_GUEST;
        else if (std::sscanf(line, "players %u", &settings.players) == 1) continue;
        else if (std::sscanf(line, "seats %u", &settings.seats) == 1) continue;
        else if (ParsePeerSeats(line, settings.peer_seats)) continue;
        else if (std::sscanf(line, "delay %u", &settings.delay) == 1) continue;
        else if (std::sscanf(line, "slack %u", &settings.slack) == 1) continue;
#ifdef RIFTWII_TEST_BUILD
        else if (std::sscanf(line, "jitter %u", &settings.jitter) == 1) continue;
#endif
        else if (std::sscanf(line, "port %u", &port) == 1 && port > 0 && port < 65536) {
            settings.port = port;
        } else if (std::sscanf(line, "peer %u.%u.%u.%u:%u", &a, &b, &c, &d, &port) == 5 && a < 256 && b < 256 &&
                   c < 256 && d < 256 && port > 0 && port < 65536) {
            settings.peer_ip = (a << 24) | (b << 16) | (c << 8) | d;
            settings.peer_port = port;
            if (settings.links == 3) {
                settings.role = 0;
                break;
            }
            settings.peers[settings.links++] = {settings.peer_ip, port};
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

constexpr char netplay_path[] = "sd:/riftwii/netplay.txt";
static const rwp_gc_launch* active_launch;
static BbaTestSettings active_settings;
// The mod pack check (riftwii/netplaypacks.hpp) for the launch under way,
// and what it refused, for the message LaunchGcNative shows.
static const NetPackCheck* active_packs;
static std::string pack_refusal;

void show_seats(unsigned first, unsigned count) {
    std::string message, english;
    if (!count) {
        english = "Watching only. All controller ports are off.";
        message = tr("Watching only. All controller ports are off.");
    } else {
        std::string players, ports;
        for (unsigned index = 0; index < count; ++index) {
            if (index) {
                players += ", ";
                ports += ", ";
            }
            players += std::to_string(first + index + 1);
            ports += std::to_string(index + 1);
        }
        // This console's controllers always use ports 1 and up; they play
        // as the seats the host gave it (players 3 and 4, say).
        if (count == 1) {
            english = "You are player " + players + ". Use controller port 1. The other ports are off.";
            message = tr("You are player {1}. Use controller port 1. The other ports are off.", {players});
        } else {
            english = "You are players " + players + ". Use controller ports " + ports + ". The other ports are off.";
            message = tr("You are players {1}. Use controller ports {2}. The other ports are off.", {players, ports});
        }
    }
    logf("GameCube: %s\n", english.c_str());
    ProgressNote(message.c_str(), english.c_str());
}

// A request names the first missing byte. Send a small burst so a full
// card doesn't need one round trip per chunk. After loss or reordering
// the guest retries from the first gap, without buffering later chunks.
// A real Wii's network stack takes 8-byte addresses (length, family, port,
// IPv4) and refuses a send labelled with sockaddr_in's 16 bytes (error -22).
// libogc passes the size given here straight through (only net_bind fixes
// it), and Dolphin doesn't check, so this only failed on real consoles.
constexpr socklen_t kIosAddressSize = 8;

uint32_t sync_netplay_card(uint8_t* card, uint32_t bytes, const uint8_t* disc, uint32_t* options) {
    if (!active_launch || !active_packs) return 0;
    const auto& launch = *active_launch;
    const bool host = launch.netplay_role == GC_NET_HOST;
    const auto& settings = active_settings;
    // The host's slack, which the guests take from its confirmation.
    unsigned slack = gc_net_slack(settings.slack);
    struct Partner {
        sockaddr_in address{};
        uint32_t session = 0, first = 0, seats = 0, travel = 0;
        unsigned place = 0;  // which peer line of netplay.txt it is
        uint32_t acknowledged = 0;
        bool ready = false;
        bool accepted = false;
        bool started = false;
        bool released = false;
        // Its pack list matched this console's.
        bool packs_ok = false;
    } partners[3];
    unsigned joined = 0, ready = 0, total = settings.seats;
    unsigned travel = 0;
    for (unsigned index = 0; index < settings.links; ++index) {
        partners[index].place = index;
        auto& address = partners[index].address;
        address.sin_family = AF_INET;
        address.sin_len = kIosAddressSize;
        address.sin_port = htons(settings.peers[index].port);
        address.sin_addr.s_addr = htonl(settings.peers[index].ip);
    }
    auto send = [&](const auto& packet, unsigned size, sockaddr_in& address) {
        RoomSend(launch.bba_socket, &packet, size, 0, reinterpret_cast<sockaddr*>(&address), kIosAddressSize);
    };
    struct Packet {
        uint32_t magic = 0x52574241;
        uint8_t version = 3, kind = GC_NET_SETUP;
        uint16_t length = 32;
        uint8_t id[8];
        uint32_t session, offset, span, delay;
        uint16_t port;
        uint8_t seats, first, total, slack, finish, more;
        uint8_t data[448];
    } outgoing{}, incoming{};
    std::memcpy(outgoing.id, disc, 8);
    outgoing.delay = 0;
    // The slowest reply is left out of the delay: one Wi-Fi hiccup among the
    // eight would otherwise hold every press back for the whole game.
    uint32_t probes = 0, minimum = UINT32_MAX, maximum = 0, slowest = 0;
    constexpr uint32_t probe_base = 0x80000000u;
    constexpr uint32_t probe_count = 9;
    // Every probe send gets its own echoed ID and its own send time, so a
    // retry cannot overwrite the time the echo is measured from. One
    // sample is counted per probe round, whichever retry answers first.
    constexpr uint32_t probe_id_limit = 0x40000000u;
    constexpr unsigned probe_pending_count = 64;
    struct ProbeSend {
        uint32_t id = 0;
        u64 sent = 0;
        uint8_t sample = 0;
    } probe_pending[probe_pending_count]{};
    unsigned probe_pending_next = 0;
    uint32_t next_probe_id = 0;
    const auto is_probe_offset = [](uint32_t offset) {
        return offset >= probe_base && offset - probe_base < probe_id_limit;
    };
    auto checksum = [&]() {
        uint32_t hash = 2166136261u;
        for (uint32_t index = 0; index < bytes; ++index) hash = (hash ^ card[index]) * 16777619u;
        return hash;
    };
    constexpr unsigned header = 40;
    static_assert(offsetof(Packet, data) == header);
    outgoing.session = static_cast<uint32_t>(gettime()) | 1u;
    outgoing.port = settings.port;
    outgoing.seats = settings.seats;
    const auto host_checksum = host ? checksum() : 0;
    if (host) show_seats(0, settings.seats);
    constexpr unsigned window = 8;
    constexpr uint8_t offer = 1, accept = 2, start = 3, started = 4, release = 5, released = 6;
    unsigned accepted = 0, started_count = 0, released_count = 0;
    auto send_settings = [&](Partner& partner, uint8_t finish) {
        outgoing.delay = travel;
        outgoing.total = total;
        outgoing.slack = slack;
        outgoing.offset = bytes;
        outgoing.span = host_checksum;
        outgoing.length = header - 8;
        outgoing.first = partner.first;
        outgoing.session = partner.session;
        outgoing.finish = finish;
        outgoing.more = 0;
        send(outgoing, header, partner.address);
    };
    u64 progress = gettime();
    u64 sent = 0;
    uint32_t cursor = 0;
    bool confirmed = false;
    bool start_received = false;
    u64 started_sent = 0;
    bool release_received = false;
    // Every console sends its pack list to the others until its setup ends.
    // The host offers the final settings, and a guest accepts them, only
    // after the other side's list matched its own.
    const auto& packs = *active_packs;
    u64 packs_sent = 0;
    unsigned packs_matched = 0;
    auto send_packs = [&](sockaddr_in& address) {
        RoomSend(launch.bba_socket, packs.datagram.data(), packs.datagram.size(), 0,
                   reinterpret_cast<sockaddr*>(&address), kIosAddressSize);
    };
    uint8_t raw[kNetPackBytes];
    static_assert(sizeof(raw) >= sizeof(incoming));
    while (diff_msec(progress, gettime()) < 90000) {
        if (!packs_sent || diff_msec(packs_sent, gettime()) >= 250) {
            for (unsigned index = 0; index < settings.links; ++index) send_packs(partners[index].address);
            packs_sent = gettime();
        }
        // Repeat the offer until every console echoes its own settings.
        // Guests linger to answer retries if their acknowledgment was lost.
        if (host && !confirmed && ready == settings.links && packs_matched == settings.links &&
            (!sent || diff_msec(sent, gettime()) >= 80)) {
            for (unsigned guest = 0; guest < joined; ++guest) {
                if (!partners[guest].accepted) send_settings(partners[guest], offer);
            }
            sent = gettime();
        }
        // Once every guest accepted, tell them all to start and wait for
        // each to echo the start back. Keep sending to every guest, even
        // one that already answered, until the whole barrier completes so
        // an acknowledged guest cannot time out while another is retried.
        const bool all_started = started_count == settings.links;
        if (host && confirmed && (!sent || diff_msec(sent, gettime()) >= 80)) {
            for (unsigned guest = 0; guest < joined; ++guest) {
                if (!partners[guest].released) send_settings(partners[guest], all_started ? release : start);
            }
            sent = gettime();
        }
        if (!host && confirmed && !start_received && (!sent || diff_msec(sent, gettime()) >= 80)) {
            send(outgoing, header, partners[0].address);
            sent = gettime();
        }
        if (!host && start_received && diff_msec(started_sent, gettime()) >= 100) {
            send(outgoing, header, partners[0].address);
            started_sent = gettime();
        }
        if (!host && !confirmed && (!sent || diff_msec(sent, gettime()) >= 80)) {
            if (probes < probe_count) {
                const uint32_t id = probe_base + next_probe_id++;
                ProbeSend& pending = probe_pending[probe_pending_next++ % probe_pending_count];
                pending.id = id;
                pending.sent = gettime();
                pending.sample = static_cast<uint8_t>(probes);
                outgoing.offset = id;
            } else {
                outgoing.offset = cursor;
            }
            // Until the last check the guest's requests carry its card's size.
            if (cursor < bytes) outgoing.span = bytes;
            send(outgoing, header, partners[0].address);
            sent = gettime();
        }
        sockaddr_in from{};
        socklen_t length = kIosAddressSize;
        const int got = RoomReceive(launch.bba_socket, raw, sizeof(raw), 0, reinterpret_cast<sockaddr*>(&from),
                                    &length, host && all_started);
        // A guest whose release reply was lost is already in the game. Its
        // repeated input proves delivery too. Do not acknowledge that input:
        // the game needs the retransmission once it takes over this socket.
        if (host && all_started && got >= 32 && raw[5] == GC_NET_INPUT) {
            for (unsigned guest = 0; guest < joined; ++guest) {
                auto& peer = partners[guest];
                if (peer.released || peer.address.sin_addr.s_addr != from.sin_addr.s_addr ||
                    (from.sin_port && peer.address.sin_port != from.sin_port)) continue;
                if (!gc_net_input_header(raw, got, peer.session, GC_NET_GUEST, gc_net_delay(travel, slack))) continue;
                peer.released = true;
                ++released_count;
                break;
            }
            if (released_count == settings.links) break;
            continue;
        }
        // A pack list (riftwii/netplaypacks.hpp) or a setup packet; both
        // carry the sender's port.
        const bool pack_list = got > 0 && is_net_packs(raw, static_cast<std::size_t>(got));
        if (!pack_list) {
            if (got < static_cast<int>(header) || got > static_cast<int>(sizeof(incoming))) continue;
            std::memcpy(&incoming, raw, got);
            if (incoming.magic != outgoing.magic || incoming.version != outgoing.version ||
                incoming.kind != GC_NET_SETUP || incoming.length != got - 8 ||
                std::memcmp(incoming.id, disc, 8) || !incoming.session || incoming.seats > 4 ||
                (!host && incoming.session != outgoing.session)) continue;
        }
        // Some IOS builds omit the source port. Never send a reply to a
        // packet-supplied address: only the configured endpoints are valid.
        const unsigned port = from.sin_port ? ntohs(from.sin_port) : pack_list ? net_packs_port(raw, got) : incoming.port;
        unsigned index = 0;
        while (index < settings.links && (partners[index].address.sin_addr.s_addr != from.sin_addr.s_addr ||
               ntohs(partners[index].address.sin_port) != port)) ++index;
        if (index == settings.links) continue;
        if (pack_list) {
            auto& partner = partners[index];
            // The other console, as the pack check's words name it. Problem
            // reports are posted publicly, so an address keeps only its
            // first two numbers, as in netsock.cpp.
            char who[32] = "The host";
            const uint32_t ip = ntohl(from.sin_addr.s_addr);
            if (host)
                std::snprintf(who, sizeof who, "The guest at %u.%u.x.x", static_cast<unsigned>(ip >> 24),
                              static_cast<unsigned>((ip >> 16) & 255));
            const auto result = packs.check(raw, got, who, pack_refusal,
                                            tr("The other console's pack list was cut short."));
            if (result == NetPackCheck::Result::Differs) {
                // The other side learns it too, should its own check not
                // have run yet.
                send_packs(partner.address);
                logf("GameCube: netplay refused: %s\n", pack_refusal.c_str());
                return 0;
            }
            if (result == NetPackCheck::Result::Match && !partner.packs_ok) {
                partner.packs_ok = true;
                ++packs_matched;
            }
            continue;
        }
        if (host && index >= joined) {
            if (!is_probe_offset(incoming.offset) || incoming.delay || got != header) continue;
            if (!settings.peer_seats.allows(partners[index].place, incoming.seats)) {
                logf("GameCube: a guest asked for %u controllers, which isn't the number it had in the room.\n",
                     static_cast<unsigned>(incoming.seats));
                return 0;
            }
            if (total + incoming.seats > 4) {
                logf("GameCube: The requested seats exceed four players.\n");
                return 0;
            }
            std::swap(partners[index], partners[joined]);
            index = joined++;
            partners[index].session = incoming.session;
            partners[index].first = total;
            partners[index].seats = incoming.seats;
            total += incoming.seats;
        }
        auto& partner = partners[index];
        if (host && (partner.session != incoming.session || partner.seats != incoming.seats)) continue;
        if (is_probe_offset(incoming.offset) && got == header && !incoming.delay) {
            if (host) {
                incoming.port = settings.port;
                send(incoming, header, partner.address);
            } else if (probes < probe_count) {
                for (unsigned slot = 0; slot < probe_pending_count; ++slot) {
                    ProbeSend& pending = probe_pending[slot];
                    if (pending.id != incoming.offset || pending.sample != probes) continue;
                    const auto ticks = static_cast<uint32_t>(gettime() - pending.sent);
                    pending.id = 0;
                    // The first echo includes waiting for the host to boot.
                    if (probes) {
                        minimum = std::min(minimum, ticks);
                        maximum = std::max(maximum, std::min(slowest, ticks));
                        slowest = std::max(slowest, ticks);
                    }
                    sent = 0;
                    if (++probes == probe_count) outgoing.delay = gc_net_latency(minimum, maximum);
                    break;
                }
            }
            continue;
        }
        if (!incoming.delay || incoming.delay > 12 || (!host && probes < probe_count)) continue;
        if (host) {
            if (got != header || incoming.offset > bytes) continue;
            if (ready == settings.links) {
                if (incoming.offset != bytes || incoming.span != host_checksum) continue;
                // Only to a console whose pack list matched: one without the
                // check (an older build) would accept without it.
                if (!partner.packs_ok) continue;
                if (!incoming.finish) {
                    send_settings(partner, offer);
                    continue;
                }
                if (incoming.finish == started || incoming.finish == released) {
                    if (!confirmed || incoming.delay != travel || incoming.slack != slack ||
                        incoming.total != total || incoming.first != partner.first) continue;
                    if (incoming.finish == released) {
                        if (!all_started || partner.released) continue;
                        partner.released = true;
                        if (++released_count == settings.links) break;
                    } else if (!partner.started) {
                        partner.started = true;
                        ++started_count;
                        progress = gettime();
                        if (started_count == settings.links) sent = 0;
                    }
                    continue;
                }
                if (incoming.finish != accept || incoming.delay != travel || incoming.slack != slack ||
                    incoming.total != total || incoming.first != partner.first || partner.accepted) continue;
                partner.accepted = true;
                progress = gettime();
                if (++accepted != settings.links) continue;
                confirmed = true;
                sent = 0;
                continue;
            }
            if (incoming.finish) continue;
            if (incoming.offset < bytes && !gc_session_card_fits(incoming.span, bytes)) {
                logf("GameCube: The guest and host need the same memory card size.\n");
                return 0;
            }
            if (partner.travel && partner.travel != incoming.delay) continue;
            partner.travel = incoming.delay;
            travel = std::max(travel, incoming.delay);
            outgoing.delay = incoming.delay;
            outgoing.session = incoming.session;
            cursor = incoming.offset;
            if (cursor > partner.acknowledged) {
                partner.acknowledged = cursor;
                progress = gettime();
            }
            if (cursor == bytes) {
                if (incoming.span != host_checksum) return 0;
                if (!partner.ready) ++ready;
                partner.ready = true;
                if (ready == settings.links && !total) return 0;
                continue;
            }
            for (unsigned chunk = 0; chunk < window && cursor < bytes; ++chunk) {
                outgoing.offset = cursor;
                uint32_t end = cursor;
                while (end < bytes && card[end] == 0xff) ++end;
                uint32_t payload = 0;
                if (end == cursor) {
                    payload = std::min<uint32_t>(sizeof(outgoing.data), bytes - cursor);
                    std::memcpy(outgoing.data, card + cursor, payload);
                    end += payload;
                }
                outgoing.span = end - cursor;
                outgoing.length = header - 8 + payload;
                outgoing.more = end < bytes && chunk + 1 < window;
                send(outgoing, header + payload, partner.address);
                cursor = end;
            }
        } else {
            if (cursor == bytes && incoming.offset == bytes && got == header && incoming.span == outgoing.span &&
                incoming.finish == offer && partner.packs_ok && !start_received) {
                if (!incoming.total || incoming.total > 4 || incoming.first + settings.seats > incoming.total ||
                    incoming.delay < outgoing.delay || incoming.slack != gc_net_slack(incoming.slack)) return 0;
                if (confirmed && (incoming.first != outgoing.first || incoming.total != total ||
                    incoming.delay != outgoing.delay || incoming.slack != slack)) continue;
                options[GC_NET_FIRST] = incoming.first;
                total = incoming.total;
                partner.seats = total - settings.seats;
                partner.session = outgoing.session;
                outgoing.delay = incoming.delay;
                slack = incoming.slack;
                outgoing.first = incoming.first;
                outgoing.total = total;
                outgoing.slack = slack;
                outgoing.finish = accept;
                send(outgoing, header, partner.address);
                sent = gettime();
                if (!confirmed) show_seats(incoming.first, settings.seats);
                confirmed = true;
                continue;
            }
            if (cursor == bytes && incoming.offset == bytes && got == header && incoming.span == outgoing.span &&
                (incoming.finish == start || incoming.finish == release) && partner.packs_ok && confirmed &&
                incoming.first == outgoing.first && incoming.total == total && incoming.delay == outgoing.delay &&
                incoming.slack == slack) {
                if (incoming.finish == release) {
                    if (!start_received) continue;
                    release_received = true;
                    outgoing.finish = released;
                    send(outgoing, header, partner.address);
                    break;
                }
                if (!start_received) progress = gettime();
                start_received = true;
                outgoing.finish = started;
                started_sent = gettime();
                send(outgoing, header, partner.address);
                continue;
            }
            if (incoming.offset != cursor || !incoming.span || incoming.span > bytes - cursor) continue;
            if (got == header) std::memset(card + cursor, 0xff, incoming.span);
            else if (incoming.span == static_cast<uint32_t>(got) - header)
                std::memcpy(card + cursor, incoming.data, incoming.span);
            else continue;
            cursor += incoming.span;
            progress = gettime();
            sent = incoming.more && cursor < bytes ? progress : 0;
            if (cursor == bytes) {
                outgoing.offset = bytes;
                outgoing.span = checksum();
            }
        }
    }
    if (!confirmed || (!host && !release_received)) return 0;
    if (host && (started_count != settings.links || released_count != settings.links)) return 0;
    options[GC_NET_SEATS] = settings.seats;
    options[GC_NET_TOTAL] = total;
    options[GC_NET_LINKS] = settings.links;
    for (unsigned index = 0; index < settings.links; ++index) {
        auto* fields = options + GC_NET_PEERS + index * 5;
        fields[0] = ntohl(partners[index].address.sin_addr.s_addr);
        fields[1] = ntohs(partners[index].address.sin_port);
        fields[2] = partners[index].first;
        fields[3] = partners[index].seats;
        fields[4] = partners[index].session;
        net_link link{};
        if (!TakeGameLink(fields[0], fields[1], link)) return 0;
        auto* keys = reinterpret_cast<uint8_t*>(options + GC_NET_KEYS);
        std::memcpy(keys + index * sizeof(link), &link, sizeof(link));
    }
    options[GC_NET_TRAVEL] = outgoing.delay;
    options[GC_NET_SLACK] = slack;
#ifdef RIFTWII_TEST_BUILD
    if (auto* settings = std::fopen(netplay_path, "r")) {
        char line[96];
        while (std::fgets(line, sizeof(line), settings)) {
            unsigned value, frame;
            if (std::sscanf(line, "fault %u %u", &value, &frame) == 2 && value <= 3) {
                options[GC_NET_FAULT] = value;
                options[GC_NET_AT] = frame;
            } else if (std::sscanf(line, "outage %u %u", &value, &frame) == 2 && value <= 30000) {
                options[GC_NET_OUTAGE] = value;
                options[GC_NET_AT] = frame;
            } else if (std::sscanf(line, "loss %u", &value) == 1) {
                options[GC_NET_LOSS] = value;
            } else if (std::sscanf(line, "lag %u", &value) == 1 && value <= 100) {
                options[GC_NET_LAG] = value * 60750u;
            }
        }
        std::fclose(settings);
    }
#endif
    logf("GameCube: netplay allows %u frames for travel and delays input by %u frames (probe ticks %u to %u).\n",
         outgoing.delay, gc_net_delay(outgoing.delay, slack), host ? 0 : minimum, maximum);
    logf("GameCube: both players have the host's %u-byte card for %.6s revision %u.\n", bytes, disc, disc[7]);
    return outgoing.session;
}

void open_gc_port_map(PortMap& mapping, std::uint32_t gateway, std::uint32_t local, std::uint16_t port) {
    if (!gateway || !local || !port) return;
    const PortMapResult res = mapping.open(gateway, local, port);
    log_port_map("GameCube", res, port);
    if (!res.mapped || res.external_ip.empty()) return;
    const auto endpoint = res.external_ip + ":" + std::to_string(port);
    const auto english = "Give guests this address: " + endpoint;
    const auto message = tr("Give guests this address: {1}", {endpoint});
    ProgressStage(message.c_str(), 90);
    ProgressNote(message.c_str(), english.c_str());
}

// Netplay (sd:/riftwii/netplay.txt): brings the Wii's network back up after
// NetStopForLaunch, opens a nonblocking UDP socket on the file's port and an
// IOS /dev/net/ip/top handle for the in-game worker, and asks the router to
// open the port for guests from outside the home network. Any failure logs
// one plain line why and leaves the handles closed, which stops the launch.
void prepare_netplay_network(rwp_gc_launch& request, bool& net_started, PortMap& mapping) {
    const auto test_settings = read_bba_test_settings(netplay_path);
    if (!test_settings.role || !test_settings.peer_port || !test_settings.peer_ip || test_settings.seats > 4 ||
        (test_settings.role == GC_NET_GUEST && test_settings.links != 1) ||
        !test_settings.delay || test_settings.delay > 12 || test_settings.jitter > 100) return;
    active_settings = test_settings;
    request.netplay_role = test_settings.role;
    request.netplay_delay = test_settings.delay;
    request.netplay_jitter = test_settings.jitter;
    request.sync_card = [](uint8_t* card, uint32_t bytes, const uint8_t* disc, uint32_t* options) {
        const uint32_t session = sync_netplay_card(card, bytes, disc, options);
        if (!session) LogRoomTraffic();
        return session;
    };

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
    if (test_settings.mac_set) {
        std::memcpy(request.bba_mac, test_settings.mac, sizeof(request.bba_mac));
        logf("GameCube: Broadband Adapter address %02x:%02x:%02x:%02x:%02x:%02x from the test switch file.\n",
             test_settings.mac[0], test_settings.mac[1], test_settings.mac[2], test_settings.mac[3],
             test_settings.mac[4], test_settings.mac[5]);
    }
    request.bba_mac_set = 1;

    std::string net_error;
    if (!NetStart(net_error, true)) {
        logf("GameCube: Broadband Adapter network did not start (%s); sent frames will be dropped.\n",
             net_error.c_str());
        return;
    }
    net_started = true;

    struct in_addr local_ip{};
    struct in_addr netmask{};
    struct in_addr gateway{};
    const s32 cfg_rc = if_configex(&local_ip, &netmask, &gateway, true, 1);
    const u32 host_ip = (cfg_rc >= 0 && local_ip.s_addr != 0) ? ntohl(local_ip.s_addr) : net_gethostip();
    if (host_ip == 0) {
        logf("GameCube: Broadband Adapter could not read this Wii's IP address; sent frames will be dropped.\n");
        NetStop();
        net_started = false;
        return;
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

    const s32 sock = net_socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0) {
        logf("GameCube: Broadband Adapter UDP socket could not be opened (%d); sent frames will be dropped.\n",
             static_cast<int>(sock));
        NetStop();
        net_started = false;
        return;
    }

    // No SO_BROADCAST: a Wii UDP socket may send to a broadcast address as
    // it is, and IOS's socket options have no broadcast switch, so asking
    // for one fails on a real Wii (Dolphin accepts it).

    sockaddr_in bind_addr{};
    bind_addr.sin_len = kIosAddressSize;
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = htons(static_cast<u16>(test_settings.port));
    bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    const s32 bind_rc = net_bind(sock, reinterpret_cast<sockaddr*>(&bind_addr), sizeof(bind_addr));
    if (bind_rc < 0) {
        logf("GameCube: Broadband Adapter socket could not bind UDP port %u (%d); sent frames will be dropped.\n",
             test_settings.port, static_cast<int>(bind_rc));
        net_close(sock);
        NetStop();
        net_started = false;
        return;
    }

    // IOS /dev/net/ip/top uses bit 4 for nonblocking (netsock.cpp).
    constexpr u32 kIosNonBlock = 4u;
    const s32 flags = net_fcntl(sock, F_GETFL, 0);
    if (flags < 0 || net_fcntl(sock, F_SETFL, static_cast<u32>(flags) | kIosNonBlock) < 0) {
        logf("GameCube: Broadband Adapter socket could not be made nonblocking; sent frames will be dropped.\n");
        net_close(sock);
        NetStop();
        net_started = false;
        return;
    }

    const s32 net_fd = IOS_Open("/dev/net/ip/top", 0);
    if (net_fd < 0) {
        logf("GameCube: IOS network device did not open (%d); sent frames will be dropped.\n",
             static_cast<int>(net_fd));
        net_close(sock);
        NetStop();
        net_started = false;
        return;
    }

    request.bba_socket = sock;
    request.bba_net_fd = net_fd;
    request.bba_ip = host_ip;
    request.bba_broadcast_ip = broadcast_ip;
    request.bba_peer_port = 0;
    if (request.netplay_role == GC_NET_HOST && cfg_rc >= 0) {
        for (unsigned index = 0; index < test_settings.links; ++index) {
            const auto remote = test_settings.peers[index].ip;
            if ((remote >> 24) == 127 || !((remote ^ host_ip) & ntohl(netmask.s_addr))) continue;
            open_gc_port_map(mapping, ntohl(gateway.s_addr), host_ip, test_settings.port);
            break;
        }
    }
    if (test_settings.port != GC_BBA_NET_PORT || test_settings.peer_port != 0) {
        // Every frame goes to the named peer, which replies from its own port.
        if (test_settings.peer_port != 0) {
            request.bba_broadcast_ip = test_settings.peer_ip;
            request.bba_peer_port = test_settings.peer_port;
        }
        logf("GameCube: netplay listens on UDP port %u and sends to %u.%u.x.x:%u.\n",
             test_settings.port, static_cast<unsigned>((request.bba_broadcast_ip >> 24) & 0xFFu),
             static_cast<unsigned>((request.bba_broadcast_ip >> 16) & 0xFFu),
             request.bba_peer_port != 0 ? request.bba_peer_port : static_cast<unsigned>(GC_BBA_NET_PORT));
    }
}

// Binds `sock` to UDP `port`. A joiner asks for none (0): it gets an
// explicit one from 49152-65535 (eight tries, in case one is taken), never
// one IOS picks, so the in-game recovery binds the same port again after a
// drop. If every try fails the bind fails and LAN play does not start;
// `port` then holds the last port tried, for the message.
s32 bind_udp(s32 sock, std::uint32_t& port) {
    const bool any = port == 0;
    s32 rc = -1;
    for (unsigned attempt = 0; attempt < (any ? 8u : 1u); ++attempt) {
        std::uint32_t tried = port;
        if (any) tried = 49152u + static_cast<std::uint32_t>((gettime() >> 4) + attempt * 7919u) % 16384u;
        sockaddr_in bind_addr{};
        bind_addr.sin_len = sizeof(bind_addr);
        bind_addr.sin_family = AF_INET;
        bind_addr.sin_port = htons(static_cast<u16>(tried));
        bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
        rc = net_bind(sock, reinterpret_cast<sockaddr*>(&bind_addr), sizeof(bind_addr));
        if (rc >= 0 || attempt + 1 == (any ? 8u : 1u)) {
            port = tried;
            if (rc >= 0) return rc;
        }
    }
    return rc;
}

// When LAN play is selected (or the test switch is set in a test build),
// brings the Wii's network back up after NetStopForLaunch, resolves the
// internet host name when joining, opens and binds a nonblocking UDP socket
// plus an IOS /dev/net/ip/top handle for the in-game worker, and sets MAC
// and addresses. For player-selected LAN modes, network or DNS failures
// stop launch cleanly with a message; in test switch mode, stage 2 stays
// active instead.
bool prepare_bba_network(const GcImage& image, rwp_gc_launch& request, bool& net_started, PortMap& mapping,
                         std::string& error) {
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
    struct in_addr gateway{};
    const s32 cfg_rc = if_configex(&local_ip, &netmask, &gateway, true, 1);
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
    // bind_port is now the real, non-zero port: the in-game recovery binds
    // bba_local_port again after a drop, and the host (or a router path
    // opened through the meeting server) knows only this one.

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

    // Hosting over the internet: ask the router to open the port for friends
    // given the host's IP address. Its result is logged. When the meeting
    // server brought everyone in, no open port is needed: the room said
    // nobody can join after Start.
    if (mode == RWP_GC_LAN_HOST && !MeetHostNeedsPort()) {
        logf("GameCube: every friend came in with the room code, so the router isn't asked to open a port.\n");
    } else if (mode == RWP_GC_LAN_HOST && cfg_rc >= 0 && gateway.s_addr != 0) {
        open_gc_port_map(mapping, ntohl(gateway.s_addr), host_ip, static_cast<std::uint16_t>(bind_port));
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
    bool guest = false;
    bool shared = image.shared_card;
    std::string card = card_file(image);
    const NetplayFileStatus netplay_file = NetplayFileUsable(netplay_path);
    if (netplay_file == NetplayFileStatus::Unavailable) {
        error = "Netplay settings (sd:/riftwii/netplay.txt) could not be read for this launch.";
        return false;
    }
    const bool playing = netplay_file == NetplayFileStatus::Usable;
    if (playing) {
        if (image.real_card || image.real_card_b || image.real_card_b_as_a || !image.external_card.empty()) {
            error = "RiftPlay needs an emulated card.";
            return false;
        }
        if (image.exec || image.tgc_offset != 0) {
            error = "RiftPlay does not support multi-program or bonus-disc launches.";
            return false;
        }
        const auto role = read_bba_test_settings(netplay_path).role;
        if (role != GC_NET_HOST && role != GC_NET_GUEST) {
            error = "RiftPlay needs a host or guest role.";
            return false;
        }
        const auto session = gc_session_card(image.id, card, role == GC_NET_GUEST);
        if (session.overrides_option)
            logf("Netplay uses this game's own card, %s, instead of %s from the Memory card option so everyone starts from the same save.\n",
                 session.path.c_str(), card.c_str());
        guest = session.temporary;
        card = session.path;
        shared = false;
        if (guest) {
            // The guest's card is the host's copy, made again every
            // session: start from no file so one cut short last time (a
            // short guest.tmp the loader would refuse) can't block every
            // later session (CodeRabbit on #798). The loader formats a
            // fresh one and the host's save is copied over it.
            if (std::remove(card.c_str()) == 0) logf("Netplay removed the last session's guest card.\n");
        }
    }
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
        } else if (!guest && !recover_card(image.id, shared, card, error)) return false;
        if (!guest && image.external_card.empty() && Settings().gc_backups != "off") back_up_card(card);
        if (guest) logf("Netplay starts from the host's card. Guest saves stay on a temporary card and are discarded at the next netplay launch. Your own save stays unchanged.\n");
        else logf("GameCube: the game will save to %s.\n",
                  (image.external_card_path.empty() ? card : image.external_card_path).c_str());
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
    request.shared_card = shared ? 1 : 0;
    request.card_path = card.c_str();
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
    // Netplay: every console shows the same number of pictures a second, or
    // the faster ones wait for the slowest every few frames and stutter. US
    // and Japanese games are 60 Hz on every console already; a European
    // game follows each console's own Game speed, so every console gets 60
    // Hz (a game without a 60 Hz mode stays 50 Hz everywhere, the same disc).
    if (playing && gc_pal_game(image.id) && !request.sixty_hz) {
        request.sixty_hz = 1;
        if (request.tv_signal == RWP_TV_PAL) request.tv_signal = RWP_TV_EURGB60;
        logf("GameCube: netplay runs this European game at 60 Hz where it has a 60 Hz mode, on every console, "
             "whatever each one's Game speed says\n");
    }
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

    // The network first: a setup that fails returns here, before the
    // adapter's handles below are given to the launch with nothing to
    // release them (CodeRabbit on #797 and #798). Netplay opens its own
    // socket; otherwise the LAN play choice decides.
    request.bba_socket = -1;
    request.bba_net_fd = -1;
    request.bba_active = 0;
    request.bba_peer_port = 0;
    request.bba_mode = RWP_GC_LAN_OFF;
    request.bba_host_ip = 0;
    request.bba_local_port = 0;
    bool bba_net_started = false;
    PortMap mapping;
    bool bba_ok = true;
    if (playing) {
        prepare_netplay_network(request, bba_net_started, mapping);
    } else {
        bba_ok = prepare_bba_network(image, request, bba_net_started, mapping, error);
    }
    struct BbaNetGuard {
        rwp_gc_launch& req;
        bool& started;
        PortMap& mapping;
        ~BbaNetGuard() {
            mapping.close();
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
    } bba_net_guard{request, bba_net_started, mapping};
    if (!bba_ok) return false;
    if (playing && (!request.netplay_role || request.bba_socket < 0 || request.bba_net_fd < 0)) {
        error = "RiftPlay settings or network unavailable.";
        return false;
    }
    if (request.netplay_role != (playing ? (guest ? GC_NET_GUEST : GC_NET_HOST) : 0)) {
        error = "RiftPlay settings changed during launch.";
        return false;
    }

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


    // What the other consoles must apply alike: the packs and choices, the
    // patched files (paths and sizes) and memory patches, and the codes
    // (riftwii/netplaypacks.hpp).
    const std::uint32_t files = NetPackMemoryPrint(image.pack_memory, image.netplay_files);
    const NetPackCheck packs(LaunchNetPacks(image.netplay_packs, files, CurrentLaunchExtras()),
                             static_cast<std::uint16_t>(active_settings.port));
    active_packs = &packs;
    pack_refusal.clear();
    active_launch = &request;

    char reason[512] = "";
    request.error = reason;
    request.error_bytes = sizeof(reason);
    uint32_t error_code = RWP_GC_ERROR_NONE;
    request.error_code = &error_code;

    const char* const plugin_name = playing ? kNetplayPluginName : kPluginName;
    if (playing) {
        logf("GameCube: starting with the gcnet add-on for netplay.\n");
    } else {
        logf("GameCube: starting with the gamecube add-on.\n");
    }
    std::string message;
    const int32_t result = plugin::Launch(plugin_name, &request, sizeof(request), message);
    active_launch = nullptr;
    active_packs = nullptr;
    if (result == RWP_LAUNCH_NO_MEMORY) {
        logf("GameCube: the %s plugin ran out of memory: %s\n", plugin_name, reason);
        error = mem::LaunchOutOfMemoryMessage();
        return false;
    }
    if (result < 0) {
        logf("GameCube games need RiftWii's %s plugin in %s (%s), and it could not be used: %s\n",
             plugin_name, plugin::Directory().c_str(), plugin_file_name(plugin_name, RIFTWII_VERSION).c_str(),
             message.c_str());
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
    } else if (!pack_refusal.empty()) {
        // The pack check's own words: what differs between the consoles.
        error = pack_refusal;
    } else if (error_code == RWP_GC_ERROR_REAL_CARD_SRAM) {
        logf("GameCube: the real card could not be prepared because its ID could not be written to SRAM.\n");
        error = tr("The real card could not be prepared. Check the card and try again.");
    } else {
        error = reason[0] != '\0' ? reason : (playing ? "the gcnet plugin did not start the game" : "the gamecube plugin did not start the game");
    }
    return false;
}

}  // namespace riftwii::wii
