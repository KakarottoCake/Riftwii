// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "wiinethook.hpp"

#include <fcntl.h>
#include <gccore.h>
#include <network.h>
#include <ogc/cache.h>
#include <ogc/lwp_watchdog.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#include "log.hpp"
#include "netsock.hpp"
#include "riftwii/hbmsearch.hpp"
#include "riftwii/hook.hpp"
#include "riftwii/padplace.hpp"
#include "riftwii/symsearch.hpp"
#include "riftwii/wiinetsearch.hpp"
#include "riftwii_wnet_bin.h"
#include "wnet_hook.h"
#include "rtwnet.h"

namespace riftwii::wii {
namespace {

static_assert(sizeof(rt_wnet_context) == RT_WNET_CONTEXT_BYTES, "rt_wnet_context size mismatch");
static_assert(offsetof(rt_wnet_state, rx_buf) % 32 == 0 && offsetof(rt_wnet_state, vec) % 32 == 0,
              "Wii netplay DMA buffers must stay 32-byte aligned");

constexpr std::uint32_t kMem2ArenaEndField = 0x80003128;
constexpr std::uint32_t kBusClock = 0x0E7BE2C0;
constexpr std::uint32_t kTicksPerSec = kBusClock / 4u;
constexpr std::uint32_t kTicksPerFrame = kTicksPerSec / 60u;
constexpr unsigned kScratchRegister = 12;
constexpr std::uint32_t kNop = 0x60000000;
constexpr int kIosNonBlock = 4;

std::uint32_t align_up(std::uint32_t v) { return (v + 31u) & ~31u; }

const rt_wnet_header& header() { return *reinterpret_cast<const rt_wnet_header*>(riftwii_wnet_bin); }

void store_words(std::uint32_t address, const std::uint32_t* words, std::size_t count) {
    volatile std::uint32_t* p = reinterpret_cast<volatile std::uint32_t*>(address);
    for (std::size_t i = 0; i < count; ++i) p[i] = words[i];
}

void sync_code(std::uint32_t address, std::uint32_t bytes) {
    DCFlushRange(reinterpret_cast<void*>(address), bytes);
    ICInvalidateRange(reinterpret_cast<void*>(address), bytes);
}

bool overlaps(const MemoryPatch& p, std::uint32_t start, std::uint32_t bytes) {
    if (!p.has_offset || p.value.empty()) return false;
    return p.offset < static_cast<std::uint64_t>(start) + bytes && p.offset + p.value.size() > start;
}

bool is_plain_branch(std::uint32_t word, std::uint32_t at, std::uint32_t& target) {
    if ((word & 0xFC000003u) != 0x48000000u) return false;
    std::int32_t delta = static_cast<std::int32_t>(word & 0x03FFFFFCu);
    if (delta & 0x02000000) delta -= 0x04000000;
    target = at + static_cast<std::uint32_t>(delta);
    return true;
}

bool parse_ipv4(const std::string& text, std::uint32_t& out_ip, std::uint16_t& out_port, bool has_default_port) {
    std::string host = text;
    const std::size_t colon = text.find(':');
    if (colon != std::string::npos) {
        host = text.substr(0, colon);
        const char* ps = text.c_str() + colon + 1;
        char* end = nullptr;
        const unsigned long pv = std::strtoul(ps, &end, 10);
        if (end == ps || *end != '\0' || pv == 0 || pv > 65535ul) return false;
        out_port = static_cast<std::uint16_t>(pv);
    } else if (!has_default_port) {
        return false;
    }
    unsigned a = 0, b = 0, c = 0, d = 0;
    char extra = '\0';
    if (std::sscanf(host.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &extra) != 4 || a > 255 || b > 255 || c > 255 ||
        d > 255) {
        return false;
    }
    out_ip = (a << 24) | (b << 16) | (c << 8) | d;
    return true;
}

std::string lower_ascii(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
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

void encode_setup(const SetupPacket& p, std::uint8_t buf[24]) {
    std::memset(buf, 0, 24);
    wnet_put_be32(buf + 0, WNET_MAGIC_SETUP);
    buf[4] = 1;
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
    if (len < 24 || wnet_be32(buf) != WNET_MAGIC_SETUP || buf[4] != 1) return false;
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

}  // namespace

bool read_wiinet_config(WiinetConfig& out, std::string& error) {
    out = WiinetConfig{};
    error.clear();
    std::ifstream in("sd:/riftwii/netplay.txt");
    if (!in) return true;  // netplay not configured

    bool role_set = false;
    bool port_set = false;
    bool peer_port_set = false;
    std::string line;
    int line_no = 0;
    while (std::getline(in, line)) {
        ++line_no;
        const std::size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        for (char& ch : line) {
            if (ch == '=') ch = ' ';
        }
        std::istringstream ss(line);
        std::string key;
        if (!(ss >> key)) continue;
        key = lower_ascii(key);
        std::string val;
        if (!(ss >> val)) {
            error = "sd:/riftwii/netplay.txt line " + std::to_string(line_no) + " is missing a value for " + key;
            return false;
        }
        if (key == "role") {
            const std::string v = lower_ascii(val);
            if (v == "host") out.role = WNET_ROLE_HOST;
            else if (v == "guest") out.role = WNET_ROLE_GUEST;
            else {
                error = "sd:/riftwii/netplay.txt: role must be host or guest";
                return false;
            }
            role_set = true;
            if (!port_set) out.local_port = (out.role == WNET_ROLE_HOST) ? 53800 : 53801;
            if (!peer_port_set) out.peer_port = (out.role == WNET_ROLE_HOST) ? 53801 : 53800;
        } else if (key == "port") {
            out.local_port = static_cast<std::uint16_t>(std::strtoul(val.c_str(), nullptr, 10));
            port_set = true;
        } else if (key == "peer") {
            std::uint16_t pp = out.peer_port;
            if (!parse_ipv4(val, out.peer_ip, pp, true)) {
                error = "sd:/riftwii/netplay.txt: invalid peer address " + val;
                return false;
            }
            out.peer_port = pp;
            peer_port_set = true;
        } else if (key == "players") {
            out.total_players = static_cast<std::uint8_t>(std::strtoul(val.c_str(), nullptr, 10));
        } else if (key == "local" || key == "local_seats") {
            out.local_count = static_cast<std::uint8_t>(std::strtoul(val.c_str(), nullptr, 10));
        } else if (key == "delay") {
            out.delay = static_cast<std::uint8_t>(std::strtoul(val.c_str(), nullptr, 10));
        } else if (key == "batch") {
            out.max_batch = static_cast<std::uint8_t>(std::strtoul(val.c_str(), nullptr, 10));
        } else if (key == "low_bw") {
            out.low_bw = std::strtoul(val.c_str(), nullptr, 10) != 0;
        } else if (key == "clock") {
            out.clock_sync = std::strtoul(val.c_str(), nullptr, 10) != 0;
        } else if (key == "di_hold") {
            out.di_hold = std::strtoul(val.c_str(), nullptr, 10) != 0;
        } else if (key == "loss") {
            out.loss_mod = static_cast<std::uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
        } else if (key == "fault") {
            out.fault_type = static_cast<std::uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
            ss >> out.fault_frame;
        } else if (key == "outage") {
            out.outage_frame = static_cast<std::uint32_t>(std::strtoul(val.c_str(), nullptr, 10));
            ss >> out.outage_frames;
        } else if (key == "rng") {
            out.rng_addrs[0] = static_cast<std::uint32_t>(std::strtoul(val.c_str(), nullptr, 16));
            for (int r = 1; r < 4; ++r) {
                std::string extra;
                if (ss >> extra) out.rng_addrs[r] = static_cast<std::uint32_t>(std::strtoul(extra.c_str(), nullptr, 16));
            }
        }
    }

    if (!role_set) {
        error = "sd:/riftwii/netplay.txt: missing role (host or guest)";
        return false;
    }
    if (out.total_players < 2 || out.total_players > WNET_MAX_SEATS || out.local_count < 1 ||
        out.local_count >= out.total_players) {
        error = "sd:/riftwii/netplay.txt: players must be 2..4 and local 1..players-1";
        return false;
    }
    out.enabled = true;
    return true;
}

bool open_wiinet_session(const WiinetConfig& cfg, WiinetSession& out, std::string& error) {
    out = WiinetSession{};
    if (!cfg.enabled) return true;

    std::string net_err;
    if (!NetStart(net_err, true)) {
        error = "Wii netplay: could not start network: " + net_err;
        return false;
    }

    const s32 sock = net_socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0) {
        error = "Wii netplay: net_socket failed (" + std::to_string(sock) + ")";
        return false;
    }

    sockaddr_in local_addr{};
    local_addr.sin_family = AF_INET;
    local_addr.sin_port = htons(cfg.local_port);
    local_addr.sin_addr.s_addr = INADDR_ANY;
    if (net_bind(sock, reinterpret_cast<sockaddr*>(&local_addr), sizeof(local_addr)) < 0) {
        net_close(sock);
        error = "Wii netplay: could not bind UDP port " + std::to_string(cfg.local_port);
        return false;
    }

    const s32 flags = net_fcntl(sock, F_GETFL, 0);
    if (flags < 0 || net_fcntl(sock, F_SETFL, flags | kIosNonBlock) < 0) {
        net_close(sock);
        error = "Wii netplay: could not make UDP socket nonblocking";
        return false;
    }

    const s32 net_fd = IOS_Open("/dev/net/ip/top", 0);
    if (net_fd < 0) {
        net_close(sock);
        error = "Wii netplay: /dev/net/ip/top did not open (" + std::to_string(net_fd) + ")";
        return false;
    }

    sockaddr_in peer_addr{};
    peer_addr.sin_family = AF_INET;
    peer_addr.sin_port = htons(cfg.peer_port);
    peer_addr.sin_addr.s_addr = htonl(cfg.peer_ip);

    const std::uint64_t host_seed = cfg.role == WNET_ROLE_HOST ? gettime() : 0ull;
    const std::uint8_t agreed_flags =
        (cfg.low_bw ? RT_WNET_FLAG_LOW_BW : 0u) | (cfg.clock_sync ? RT_WNET_FLAG_CLOCK : 0u) |
        (cfg.di_hold ? RT_WNET_FLAG_DI_HOLD : 0u);

    logf("Wii netplay: %s on UDP %u waiting for peer %u.%u.%u.%u:%u...\n",
         cfg.role == WNET_ROLE_HOST ? "host" : "guest", cfg.local_port,
         (cfg.peer_ip >> 24) & 255u, (cfg.peer_ip >> 16) & 255u, (cfg.peer_ip >> 8) & 255u,
         cfg.peer_ip & 255u, cfg.peer_port);

    std::uint8_t tx[24], rx[64];
    bool handshaked = false;
    std::uint32_t rtt_ms = 0;
    std::uint8_t peer_local = 0;
    std::uint64_t agreed_seed = host_seed;
    std::uint8_t agreed_delay = cfg.delay != 0 ? cfg.delay : WNET_DEFAULT_DELAY;
    std::uint8_t agreed_batch = cfg.max_batch != 0 ? cfg.max_batch : WNET_DEFAULT_BATCH;

    const std::uint32_t start_tb = read_tb32();
    std::uint32_t last_send_tb = start_tb - kTicksPerSec;

    for (int iter = 0; iter < 3000; ++iter) {  // ~30s timeout
        const std::uint32_t now_tb = read_tb32();
        if (cfg.role == WNET_ROLE_HOST) {
            if (static_cast<std::uint32_t>(now_tb - last_send_tb) >= kTicksPerSec / 40u) {
                SetupPacket sp{};
                sp.role = WNET_ROLE_HOST;
                sp.local_count = cfg.local_count;
                sp.total_players = cfg.total_players;
                sp.delay = agreed_delay;
                sp.max_batch = agreed_batch;
                sp.flags = agreed_flags;
                sp.phase = 1;
                sp.echo_ts = now_tb;
                sp.seed_hi = static_cast<std::uint32_t>(agreed_seed >> 32);
                sp.seed_lo = static_cast<std::uint32_t>(agreed_seed);
                encode_setup(sp, tx);
                net_sendto(sock, tx, sizeof(tx), 0, reinterpret_cast<sockaddr*>(&peer_addr), sizeof(peer_addr));
                last_send_tb = now_tb;
            }
            sockaddr_in from{};
            socklen_t flen = sizeof(from);
            const s32 got = net_recvfrom(sock, rx, sizeof(rx), 0, reinterpret_cast<sockaddr*>(&from), &flen);
            SetupPacket rp{};
            if (got >= 24 && decode_setup(rx, static_cast<std::size_t>(got), rp) && rp.role == WNET_ROLE_GUEST &&
                rp.phase == 2) {
                if (rp.total_players != cfg.total_players || cfg.local_count + rp.local_count != cfg.total_players) {
                    IOS_Close(net_fd);
                    net_close(sock);
                    error = "Wii netplay: player counts do not match between consoles";
                    return false;
                }
                peer_local = rp.local_count;
                const std::uint32_t rtt_ticks = now_tb - rp.echo_ts;
                rtt_ms = rtt_ticks / (kTicksPerSec / 1000u);
                if (cfg.delay == 0) {
                    const std::uint32_t rtt_frames = (rtt_ms + 15u) / 16u;
                    agreed_delay = static_cast<std::uint8_t>(std::min<std::uint32_t>(16u, std::max<std::uint32_t>(WNET_DEFAULT_DELAY, rtt_frames + 2u)));
                }
                if (agreed_delay >= 8u && agreed_batch > agreed_delay - 1u) {
                    agreed_batch = agreed_delay - 1u;
                } else if (agreed_delay < 8u && agreed_batch > 1u) {
                    agreed_batch = agreed_delay > 2u ? agreed_delay - 2u : 1u;
                }
                for (int g = 0; g < 6; ++g) {
                    SetupPacket go{};
                    go.role = WNET_ROLE_HOST;
                    go.local_count = cfg.local_count;
                    go.total_players = cfg.total_players;
                    go.delay = agreed_delay;
                    go.max_batch = agreed_batch;
                    go.flags = agreed_flags;
                    go.phase = 3;
                    go.echo_ts = rp.echo_ts;
                    go.seed_hi = static_cast<std::uint32_t>(agreed_seed >> 32);
                    go.seed_lo = static_cast<std::uint32_t>(agreed_seed);
                    encode_setup(go, tx);
                    net_sendto(sock, tx, sizeof(tx), 0, reinterpret_cast<sockaddr*>(&peer_addr), sizeof(peer_addr));
                    usleep(5000);
                }
                handshaked = true;
                break;
            }
        } else {
            sockaddr_in from{};
            socklen_t flen = sizeof(from);
            const s32 got = net_recvfrom(sock, rx, sizeof(rx), 0, reinterpret_cast<sockaddr*>(&from), &flen);
            SetupPacket rp{};
            if (got >= 24 && decode_setup(rx, static_cast<std::size_t>(got), rp) && rp.role == WNET_ROLE_HOST) {
                if (rp.total_players != cfg.total_players || cfg.local_count + rp.local_count != cfg.total_players) {
                    IOS_Close(net_fd);
                    net_close(sock);
                    error = "Wii netplay: player counts do not match between consoles";
                    return false;
                }
                peer_local = rp.local_count;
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
                    ack.flags = rp.flags;
                    ack.phase = 2;
                    ack.echo_ts = rp.echo_ts;
                    encode_setup(ack, tx);
                    net_sendto(sock, tx, sizeof(tx), 0, reinterpret_cast<sockaddr*>(&peer_addr), sizeof(peer_addr));
                } else if (rp.phase == 3) {
                    handshaked = true;
                    break;
                }
            }
        }
        usleep(10000);
    }

    if (!handshaked) {
        IOS_Close(net_fd);
        net_close(sock);
        error = "Wii netplay: timed out waiting for peer";
        return false;
    }

    // Drain any stray setup packets before launching the game.
    while (net_recvfrom(sock, rx, sizeof(rx), 0, nullptr, nullptr) > 0) {
    }

    out.active = true;
    out.socket = sock;
    out.net_fd = net_fd;
    out.role = cfg.role;
    out.total_players = cfg.total_players;
    out.local_count = cfg.local_count;
    out.local_start = (cfg.role == WNET_ROLE_HOST) ? 0u : peer_local;
    out.delay = agreed_delay;
    out.max_batch = agreed_batch;
    out.low_bw = cfg.low_bw;
    out.clock_sync = cfg.clock_sync;
    out.di_hold = cfg.di_hold;
    out.peer_ip = cfg.peer_ip;
    out.peer_port = cfg.peer_port;
    out.clock_seed_hi = static_cast<std::uint32_t>(agreed_seed >> 32);
    out.clock_seed_lo = static_cast<std::uint32_t>(agreed_seed);
    out.rtt_ms = rtt_ms;
    for (int i = 0; i < 4; ++i) out.rng_addrs[i] = cfg.rng_addrs[i];
    out.fault_type = cfg.fault_type;
    out.fault_frame = cfg.fault_frame;
    out.loss_mod = cfg.loss_mod;
    out.outage_frame = cfg.outage_frame;
    out.outage_frames = cfg.outage_frames;

    wnet_seat_map map{};
    wnet_seat_map_init(&map, out.role, out.total_players, out.local_count, out.local_start);
    char note[192];
    wnet_format_seat_note(&map, note, sizeof(note));
    out.seat_note = note;

    logf("Wii netplay: connected (RTT ~%u ms, delay %u frames, batch %u, clock %s, di_hold %s)\n",
         rtt_ms, out.delay, out.max_batch, out.clock_sync ? "on" : "off", out.di_hold ? "on" : "off");
    logf("Wii netplay: %s\n", out.seat_note.c_str());
    return true;
}

void close_wiinet_session(WiinetSession& session) {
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

bool plan_wiinet_hook(const DolHeader& dol, std::uint32_t arena1_hi, std::uint32_t mem1_floor,
                      std::uint32_t arena2_lo, const WiinetSession& session, std::uint32_t known_ioctl_async,
                      std::uint32_t known_ioctlv_async, const std::vector<MemoryPatch>& patches,
                      WiinetHook& out, std::string& why, const BlobHookPlacement& placement) {
    out = WiinetHook{};
    if (!session.active) return true;
    const rt_wnet_header& h = header();
    if (riftwii_wnet_bin_size < sizeof(rt_wnet_header) || h.magic != RT_WNET_MAGIC ||
        h.version != RT_WNET_VERSION || h.size > riftwii_wnet_bin_size ||
        h.context_offset + RT_WNET_CONTEXT_BYTES > h.size) {
        why = "the embedded Wii netplay blob is damaged";
        return false;
    }

    std::vector<CodeRange> text, all;
    for (std::size_t i = 0; i < kDolSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (!s.used()) continue;
        const CodeRange r{s.address, reinterpret_cast<const std::uint8_t*>(s.address), s.size};
        all.push_back(r);
        if (i < kDolTextSections) text.push_back(r);
    }

    const KpadRead kpad = find_kpad_read(text);
    const std::uint32_t probe = find_wpad_probe(text);
    const KpadUnified unified = find_kpad_unified(text);
    if (kpad.address == 0 || probe == 0) {
        why = "KPADRead or WPADProbe was not found in this game";
        return false;
    }

    std::uint32_t ioctl_async = known_ioctl_async;
    std::uint32_t ioctlv_async = known_ioctlv_async;
    if (ioctl_async == 0 || ioctlv_async == 0) {
        IpcSymbols syms;
        IpcApi api;
        std::string ipc_err;
        if (!find_ipc_symbols(text, syms, ipc_err) || !find_ipc_api(text, syms, api, ipc_err)) {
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
    out.kpad_status_bytes = kpad.status_bytes;
    out.kpad_takes_error = kpad.takes_error;
    out.wpad_probe = probe;
    out.kpad_unified = unified.address;
    out.ioctl_async = session.di_hold ? ioctl_async : 0u;
    out.ioctlv_async = ioctlv_async;
    out.os_get_time = session.clock_sync ? wsyms.os_get_time : 0u;
    out.os_get_tick = session.clock_sync ? wsyms.os_get_tick : 0u;
    out.os_get_system_time = session.clock_sync ? wsyms.os_get_system_time : 0u;
    out.retrace_count_addr = wsyms.retrace_count_addr;

    out.code_bytes = align_up(h.size);
    out.state_bytes = align_up(sizeof(rt_wnet_state));
    const std::uint32_t read_arena2_end = *reinterpret_cast<volatile std::uint32_t*>(kMem2ArenaEndField);
    const std::uint32_t arena2_end =
        placement.arena2_hi != 0 ? std::min(read_arena2_end, placement.arena2_hi) : read_arena2_end;
    BlobStatePlacement state;
    if (placement.mem1_veneer != 0) {
        const std::uint32_t loader_top = std::max(placement.loader_mem2_hi, placement.state_top_floor);
        Mem2TopBlobLayout placed;
        if (!lay_out_mem2_top_blob(arena2_lo, arena2_end, loader_top, out.code_bytes, out.state_bytes, placed, why))
            return false;
        out.code_base = placed.code_base;
        out.state_base = placed.state_base;
        out.veneer = placement.mem1_veneer;
        out.new_arena2_hi = placed.new_arena2_hi;
    } else {
        out.code_base = (arena1_hi - out.code_bytes) & ~31u;
        const bool state_fits = plan_blob_state(arena2_lo, arena2_end, out.state_bytes, placement.state_top_floor, state);
        out.state_base = state.base;
        out.new_arena2_hi = state.new_arena2_hi;
        if (arena1_hi < out.code_bytes || out.code_base < mem1_floor || !state_fits) {
            why = "not enough MEM1/MEM2 room for the Wii netplay blob";
            return false;
        }
    }

    for (const MemoryPatch& p : patches) {
        if (overlaps(p, out.code_base, out.code_bytes) || overlaps(p, out.state_base, out.state_bytes) ||
            (out.veneer != 0 && overlaps(p, out.veneer, kWiinetVeneerCount * 16u))) {
            why = "a memory patch overlaps the Wii netplay blob";
            return false;
        }
    }

    out.new_arena1_hi = placement.mem1_veneer != 0 ? arena1_hi : out.code_base;
    out.new_arena2_lo = placement.mem1_veneer != 0 ? arena2_lo : state.new_arena2_lo;

    std::memset(reinterpret_cast<void*>(out.code_base), 0, out.code_bytes);
    // The in-game code sets its state up only while `initialized` reads 0.
    // MEM2 there can still hold RiftWii's own start-up bytes (Excite Truck's
    // state at 0x90000ba0 did), which left netplay off: each Wii played on
    // its own Wii Remote (grantendo on #799).
    std::memset(reinterpret_cast<void*>(out.state_base), 0, out.state_bytes);
    DCFlushRange(reinterpret_cast<void*>(out.state_base), out.state_bytes);
    std::memcpy(reinterpret_cast<void*>(out.code_base), riftwii_wnet_bin, h.size);
    rt_wnet_context* ctx = reinterpret_cast<rt_wnet_context*>(out.code_base + h.context_offset);
    if (ctx->magic != RT_WNET_CONTEXT_MAGIC) {
        why = "the Wii netplay blob's context is misaligned";
        return false;
    }

    ctx->state = out.state_base;
    ctx->flags = RT_WNET_FLAG_ACTIVE | (session.low_bw ? RT_WNET_FLAG_LOW_BW : 0u) |
                 (session.clock_sync ? RT_WNET_FLAG_CLOCK : 0u) | (session.di_hold ? RT_WNET_FLAG_DI_HOLD : 0u);
    ctx->role = session.role;
    ctx->total_players = session.total_players;
    ctx->local_count = session.local_count;
    ctx->local_start = session.local_start;
    ctx->delay = session.delay;
    ctx->max_batch = session.max_batch;
    ctx->peer_ip = session.peer_ip;
    ctx->peer_port = session.peer_port;
    ctx->socket = session.socket;
    ctx->net_fd = session.net_fd;
    ctx->kpad_status_bytes = out.kpad_status_bytes;
    ctx->kpad_takes_error = out.kpad_takes_error ? 1u : 0u;
    ctx->ioctlv_async = out.ioctlv_async;
    ctx->retrace_count_ptr = out.retrace_count_addr;
    ctx->ticks_per_frame = kTicksPerFrame;
    ctx->clock_seed_hi = session.clock_seed_hi;
    ctx->clock_seed_lo = session.clock_seed_lo;
    for (int i = 0; i < 4; ++i) ctx->rng_addrs[i] = session.rng_addrs[i];
    if (ctx->rng_addrs[0] == 0u && wsyms.rng_seed != 0u) ctx->rng_addrs[0] = wsyms.rng_seed;
    ctx->fault_type = session.fault_type;
    ctx->fault_frame = session.fault_frame;
    ctx->loss_mod = session.loss_mod;
    ctx->outage_frame = session.outage_frame;
    ctx->outage_frames = session.outage_frames;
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

    out.active = true;
    const std::uint32_t mem1_bytes = out.veneer != 0 ? kWiinetVeneerCount * 16u : out.code_bytes;
    const std::uint32_t mem2_bytes = out.veneer != 0 ? (out.code_bytes + out.state_bytes) : out.state_bytes;
    logf("Wii netplay: blob %u bytes at 0x%08x, state %u bytes at 0x%08x (MEM1 %u B, MEM2 %u B); "
         "KPADRead 0x%08x/%u, WPADProbe 0x%08x, retrace 0x%08x, OSGetTime 0x%08x, OSGetTick 0x%08x, "
         "OSGetSysTime 0x%08x, rng 0x%08x\n",
         h.size, out.code_base, out.state_bytes, out.state_base, mem1_bytes, mem2_bytes,
         out.kpad_read, out.kpad_status_bytes, out.wpad_probe, out.retrace_count_addr,
         out.os_get_time, out.os_get_tick, out.os_get_system_time, ctx->rng_addrs[0]);
    return true;
}

bool install_wiinet_hook(WiinetHook& hook, CodeLedger& ledger, std::string& why) {
    if (!hook.active) return false;
    const rt_wnet_header& h = header();
    struct Site {
        std::uint32_t function, hook, replay, resume;
        const char* name;
        bool required;
        std::uint32_t chained_word;
        std::uint8_t chained_words;
    } sites[7] = {
        {hook.kpad_read, h.hook_kpad, h.replay_kpad, h.continue_kpad, "KPADRead", true, 0, 1},
        {hook.wpad_probe, h.hook_probe, h.replay_probe, h.continue_probe, "WPADProbe", true, 0, 1},
        {hook.kpad_unified, h.hook_unified, h.replay_unified, h.continue_unified, "KPADUnified", false, 0, 1},
        {hook.ioctl_async, h.hook_ioctl, h.replay_ioctl, h.continue_ioctl, "IOS_IoctlAsync", false, 0, 1},
        {hook.os_get_time, h.hook_ostime, h.replay_ostime, h.continue_ostime, "OSGetTime", false, 0, 1},
        {hook.os_get_tick, h.hook_ostick, h.replay_ostick, h.continue_ostick, "OSGetTick", false, 0, 1},
        {hook.os_get_system_time, h.hook_ossystime, h.replay_ossystime, h.continue_ossystime, "__OSGetSystemTime", false,
         0, 1},
    };

    for (Site& s : sites) {
        if (s.function == 0) continue;
        const std::uint32_t first = *reinterpret_cast<const std::uint32_t*>(s.function);
        std::uint32_t replay[4] = {first, kNop, kNop, kNop};
        std::uint32_t target = 0;
        std::string reason;
        if (is_plain_branch(first, s.function, target)) {
            if (encode_branch(hook.code_base + s.replay, target, replay[0])) {
                s.chained_word = replay[0];
                s.chained_words = 1;
            } else if (hook.veneer != 0) {
                const auto jump = encode_absolute_jump(kScratchRegister, target);
                for (int i = 0; i < 4; ++i) replay[i] = jump[i];
                s.chained_word = replay[0];
                s.chained_words = 4;
            } else {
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
    unsigned veneers = 0;
    for (const Site& s : sites) {
        if (s.function == 0) continue;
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
                hook.active = false;
                return false;
            }
            continue;
        }
        const std::uint32_t first = *reinterpret_cast<const std::uint32_t*>(s.function);
        const bool chained = s.chained_word != 0;
        if (ledger.add_hook(CodeOwner::Screenshots, s.function, first, branch,
                            chained ? hook.code_base + s.replay : 0, s.chained_word, s.chained_words) < 0) {
            if (s.required) {
                why = "no CodeLedger room for " + std::string(s.name);
                hook.active = false;
                return false;
            }
            continue;
        }
        store_words(s.function, &branch, 1);
        sync_code(s.function & ~31u, 32);
    }
    return true;
}

}  // namespace riftwii::wii
