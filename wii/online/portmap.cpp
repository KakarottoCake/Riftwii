// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "portmap.hpp"

#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <unistd.h>

#include "log.hpp"
#include "netsock.hpp"
#include "online.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/http.hpp"
#include "textfile.hpp"

namespace riftwii::wii {
namespace {

// A real Wii's network stack takes 8-byte addresses (length, family, port,
// IPv4) and refuses a send labelled with sockaddr_in's 16 bytes (error -22).
// libogc passes the size given here straight through (only net_bind fixes
// it), and Dolphin doesn't check, so this only failed on real consoles.
constexpr socklen_t kIosAddressSize = 8;

class Datagram {
public:
    Datagram() {
        socket_ = net_socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
        if (socket_ < 0) return;
        const int flags = net_fcntl(socket_, F_GETFL, 0);
        if (flags < 0 || net_fcntl(socket_, F_SETFL, flags | 4) < 0) {
            net_close(socket_);
            socket_ = -1;
        }
    }
    ~Datagram() {
        if (socket_ >= 0) net_close(socket_);
    }
    bool send(std::uint32_t ip, unsigned port, const void* data, unsigned size) {
        if (socket_ < 0) return false;
        sockaddr_in dest{};
        dest.sin_family = AF_INET;
        dest.sin_len = kIosAddressSize;
        dest.sin_addr.s_addr = htonl(ip);
        dest.sin_port = htons(port);
        return net_sendto(socket_, data, size, 0, reinterpret_cast<sockaddr*>(&dest), kIosAddressSize) ==
               static_cast<int>(size);
    }
    int receive(std::uint32_t gateway, unsigned port, void* data, unsigned capacity, unsigned timeout) {
        const auto start = gettime();
        for (unsigned attempts = 0; attempts < 300 && diff_msec(start, gettime()) < timeout; ++attempts) {
            sockaddr_in from{};
            socklen_t length = kIosAddressSize;
            const int got = net_recvfrom(socket_, data, capacity, 0, reinterpret_cast<sockaddr*>(&from), &length);
            if (got > 0 && static_cast<unsigned>(got) < capacity && ntohl(from.sin_addr.s_addr) == gateway &&
                (!port || ntohs(from.sin_port) == port)) return got;
            usleep(5000);
        }
        return 0;
    }
    bool discover_gateway(std::uint32_t gateway, unsigned window_ms, gcrouter::Endpoint& endpoint) {
        if (socket_ < 0) return false;
        const auto start = gettime();
        bool found = false;
        char reply[2049];
        while (diff_msec(start, gettime()) < window_ms && !NetCancelRequested()) {
            sockaddr_in from{};
            socklen_t length = kIosAddressSize;
            const int got = net_recvfrom(socket_, reply, sizeof(reply), 0, reinterpret_cast<sockaddr*>(&from), &length);
            if (got > 0) {
                if (!found && static_cast<unsigned>(got) < sizeof(reply) &&
                    ntohl(from.sin_addr.s_addr) == gateway) {
                    gcrouter::Endpoint candidate;
                    if (gcrouter::location({reply, static_cast<std::size_t>(got)}, gateway, candidate)) {
                        endpoint = candidate;
                        found = true;
                    }
                }
                continue;
            }
            usleep(5000);
        }
        return found;
    }
private:
    int socket_ = -1;
};

constexpr char kOpenPortsPath[] = "sd:/riftwii/open-ports.txt";

std::uint32_t clock_now() { return static_cast<std::uint32_t>(std::time(nullptr)); }

std::vector<gcrouter::OpenPort> read_open_ports() {
    std::string text;
    if (!ReadTextFile(kOpenPortsPath, text, 1024)) return {};
    return gcrouter::parse_open_ports(text, clock_now());
}

void save_open_ports(const std::vector<gcrouter::OpenPort>& ports) {
    const CardWriteHold hold;
    if (ports.empty()) {
        unlink(kOpenPortsPath);
        return;
    }
    const std::string text = gcrouter::format_open_ports(ports);
    if (!WriteWholeFile(kOpenPortsPath, text.data(), text.size()))
        logf("Router: open-ports.txt could not be written, so the port stays open until the router's time is up.\n");
}

// The job of CloseLeftOpenPorts, on the network's thread.
void close_left_open_ports() {
    const auto ports = read_open_ports();
    std::string error;
    in_addr local{}, mask{}, gateway{};
    if (!NetStart(error) || if_configex(&local, &mask, &gateway, true, 1) < 0 || !gateway.s_addr || !local.s_addr) {
        logf("Router: a port from the last game is still open; no network to close it now.\n");
        return;
    }
    auto left = ports;
    for (const auto& entry : ports) {
        if (NetCancelRequested()) break;
        PortMap mapping;
        const bool done = mapping.close_left_open(ntohl(gateway.s_addr), ntohl(local.s_addr), entry);
        logf(done ? "Router: UDP port %u from the last game is closed.\n"
                  : "Router: UDP port %u from the last game is still open, as the router didn't answer.\n",
             entry.port);
        if (done) gcrouter::drop_open_port(left, entry.upnp, entry.port);
    }
    if (left.size() != ports.size()) save_open_ports(left);
}

}  // namespace

void CloseLeftOpenPorts() {
    if (read_open_ports().empty()) return;
    (void)NetRunInBackground(close_left_open_ports, true, false);
}

void log_port_map(const char* scope, const PortMapResult& result, std::uint16_t port) {
    if (result.offered_port != 0) {
        logf("%s: The router offered UDP port %u instead of %u, so RiftWii gave it back.\n",
             scope, result.offered_port, port);
    }
    if (!result.mapped) {
        if (result.port_taken) {
            if (result.lookup_saw_other) {
                logf("%s: UDP port %u is already mapped to another device on your network.\n", scope, port);
            } else {
                logf("%s: The router said UDP port %u is already taken (UPnP error 718).\n", scope, port);
            }
        } else if (result.upnp_outcome == gcrouter::AddOutcome::Refused) {
            if (result.upnp_error_code == 606) {
                logf("%s: The router refused to open UDP port %u (not authorized, UPnP error 606).\n", scope, port);
            } else {
                logf("%s: The router refused to open UDP port %u because of a port rule (UPnP error %u).\n",
                     scope, port, result.upnp_error_code);
            }
        } else if (result.upnp_outcome == gcrouter::AddOutcome::RetryPermanent) {
            logf("%s: The router only opens ports for good, so RiftWii did not open UDP port %u: it would stay open "
                 "after the game (UPnP error 725).\n",
                 scope, port);
        } else if (result.upnp_error_code != 0) {
            logf("%s: The router rejected opening UDP port %u (UPnP error %u).\n",
                 scope, port, result.upnp_error_code);
        }
        logf("%s: The router did not confirm a mapping. Forward UDP port %u manually if playing over the internet.\n",
             scope, port);
        return;
    }
    if (result.reused_upnp) {
        logf("%s: Reusing this Wii's existing UDP port %u mapping (UPnP).\n", scope, port);
    } else {
        logf("%s: The router opened UDP port %u for guests (%s).\n",
             scope, port, result.used_upnp ? "UPnP" : "NAT-PMP");
    }
    if (result.seconds_open != 0 && result.seconds_open < gcrouter::lease) {
        logf("%s: The router closes it again in about %u minutes. A longer game over the internet can lose its guests "
             "then.\n",
             scope, (result.seconds_open + 59) / 60);
    }
    if (result.external_ip.empty()) {
        logf("%s: The router did not report an outside address, so look up your public address separately if guests need it.\n",
             scope);
    } else if (gcrouter::is_behind_another_router(result.address_class)) {
        logf("%s: The router's outside address (%s) is a %s address, so another router is in the way and port opening will not help from the internet.\n",
             scope, result.masked_external_ip.c_str(),
             result.address_class == gcrouter::AddressClass::CarrierShared ? "carrier-shared" : "private");
    } else if (result.address_class == gcrouter::AddressClass::OtherReserved) {
        logf("%s: The router's outside address (%s) is a reserved address that guests cannot reach over the internet.\n",
             scope, result.masked_external_ip.c_str());
    }
}

bool PortMap::http(const std::string& action, std::string& response, int& status) {
    status = 0;
    response.clear();
    // At most 32 KiB from the router: its description and SOAP answers are a
    // few KiB. Room for the answer comes first, so a request that changes the
    // router is never sent when its answer couldn't be read.
    constexpr std::size_t limit = 32768;
    std::vector<std::uint8_t> raw;
    if (!try_resize(raw, limit)) return false;
    SocketTransport connection;
    std::string error;
    if (!connection.connect({gateway_, endpoint_.port}, 1200, error)) return false;
    connection.set_receive_timeout(1200);
    std::string request = action.empty() ? "GET " : "POST ";
    request += endpoint_.path + " HTTP/1.1\r\nHost: " + gcrouter::address(gateway_) + ":" +
               std::to_string(endpoint_.port) + "\r\nConnection: close\r\n";
    request += action.empty() ? "\r\n" : action;
    // The answer is framed by the shared HTTP parser, so a chunked body is
    // decoded and one cut short is a failure (CodeRabbit on #798).
    if (!connection.send(request.data(), request.size())) return false;
    std::size_t used = 0;
    HttpReadState reading;
    const auto start = gettime();
    bool closed = false;
    bool complete = false;
    for (unsigned part = 0; part < 96 && diff_msec(start, gettime()) < 3000; ++part) {
        std::size_t got = 0;
        if (used == raw.size() || !connection.receive_some(raw.data() + used, raw.size() - used, got)) return false;
        if (!got) {
            closed = true;
            break;
        }
        used += got;
        raw.resize(used);
        complete = http_response_complete(raw, reading);
        if (complete) break;
        raw.resize(limit);
    }
    raw.resize(used);
    // Out of time or pieces before the router finished: not an answer.
    if (!closed && !complete) return false;
    HttpResponse parsed;
    std::string parse_error;
    if (!parse_http_response(raw, parsed, parse_error)) return false;
    if (!try_reserve(response, parsed.body.size())) return false;
    status = parsed.status;
    response.assign(parsed.body.begin(), parsed.body.end());
    return true;
}

bool PortMap::discover() {
    Datagram socket;
    if (!socket.send(0xeffffffa, 1900, gcrouter::discover, std::strlen(gcrouter::discover))) return false;
    if (!socket.discover_gateway(gateway_, 1400, endpoint_)) return false;
    std::string response;
    int status = 0;
    return http({}, response, status) && status == 200 && gcrouter::control(response, gateway_, endpoint_);
}

// Closes RiftWii's own rule and opens it again for the whole time. False only
// when no rule of RiftWii's is there afterwards: a removal or an answer that
// went missing, or a router that refused, can leave a good one in place
// (CodeRabbit on #799).
bool PortMap::renew_upnp() {
    std::string response;
    int status = 0;
    unsigned code = 0;
    (void)http(gcrouter::request(endpoint_, gcrouter::Action::Remove, local_, port_), response, status);
    if (http(gcrouter::request(endpoint_, gcrouter::Action::Add, local_, port_), response, status) &&
        gcrouter::classify_add_reply(status, response, code) == gcrouter::AddOutcome::Added)
        return true;
    return http(gcrouter::request(endpoint_, gcrouter::Action::Lookup, local_, port_), response, status) &&
           gcrouter::mapping_still_ours(status, response, local_, port_);
}

// An Add's answer doesn't say how long the router really gave, which can be
// less than was asked for. The rule does.
unsigned PortMap::upnp_seconds_left() {
    std::string response;
    int status = 0;
    gcrouter::MappingEntry entry;
    if (!http(gcrouter::request(endpoint_, gcrouter::Action::Lookup, local_, port_), response, status) ||
        gcrouter::ownership_after_lookup(status, response, local_, port_) == gcrouter::MappingOwnership::None ||
        !gcrouter::parse_mapping_entry(response, entry))
        return 0;
    return entry.seconds_left;
}

bool PortMap::try_upnp(PortMapResult& result) {
    if (!discover()) return false;
    std::string response;
    int status = 0;
    if (!http(gcrouter::request(endpoint_, gcrouter::Action::Add, local_, port_), response, status)) {
        // The answer was lost, but the router may have opened the port: ask,
        // twice at most. RiftWii's own rule there is used, and closed like
        // any other. Otherwise nothing is removed here, since a rule that
        // shows up later can be the room's, still in use; one left behind
        // ends with its lease.
        for (unsigned attempt = 0; attempt < 2; ++attempt) {
            if (!http(gcrouter::request(endpoint_, gcrouter::Action::Lookup, local_, port_), response, status))
                continue;
            if (!gcrouter::mapping_still_ours(status, response, local_, port_)) return false;
            result.upnp_outcome = gcrouter::AddOutcome::Added;
            upnp_ownership_ = gcrouter::MappingOwnership::Created;
            return true;
        }
        return false;
    }
    unsigned code = 0;
    // A router that only takes forwards that never expire (UPnP error 725)
    // gets none: the launch lets go of the forward (detach) so the game keeps
    // it, and a permanent one would stay open to this address after the
    // session, for whatever device has it next (CodeRabbit on #799). The
    // player forwards the port by hand instead.
    const auto outcome = gcrouter::classify_add_reply(status, response, code);
    if (outcome == gcrouter::AddOutcome::CheckExisting) {
        result.upnp_outcome = outcome;
        result.upnp_error_code = code;
        if (!http(gcrouter::request(endpoint_, gcrouter::Action::Lookup, local_, port_), response, status)) {
            result.port_taken = true;
            return false;
        }
        upnp_ownership_ = gcrouter::ownership_after_lookup(status, response, local_, port_);
        if (upnp_ownership_ == gcrouter::MappingOwnership::Reused) {
            // RiftWii's own rule from an earlier start: with little time left
            // it is opened again, as nothing can once the game runs.
            if (gcrouter::worth_renewing(status, response, local_, port_)) {
                if (!renew_upnp()) {
                    upnp_ownership_ = gcrouter::MappingOwnership::None;
                    return false;
                }
                result.upnp_outcome = gcrouter::AddOutcome::Added;
                result.upnp_error_code = 0;
                upnp_ownership_ = gcrouter::MappingOwnership::Created;
                return true;
            }
            result.reused_upnp = true;
            return true;
        }
        gcrouter::MappingEntry entry;
        result.port_taken = true;
        result.lookup_saw_other = !gcrouter::parse_soap_reply(status, response).fault &&
                                  gcrouter::parse_mapping_entry(response, entry);
        return false;
    }
    result.upnp_outcome = outcome;
    result.upnp_error_code = code;
    if (outcome != gcrouter::AddOutcome::Added) return false;
    upnp_ownership_ = gcrouter::MappingOwnership::Created;
    return true;
}

bool PortMap::pmp(bool remove, PortMapResult& result) {
    Datagram socket;
    const auto packet = gcrouter::mapping(port_, remove);
    if (!socket.send(gateway_, 5351, packet.data(), packet.size())) return false;
    if (remove) return true;
    std::uint8_t reply[17];
    int got = socket.receive(gateway_, 5351, reply, sizeof(reply), 750);
    const auto outside = gcrouter::granted(reply, got, port_);
    if (outside && outside != port_) {
        // Guests check that the host's packets come from the port they were
        // given, so another outside port can't be used: give it back
        // (CodeRabbit on #798). A deletion is by the inside port.
        result.offered_port = outside;
        const auto deletion = gcrouter::mapping(port_, true);
        socket.send(gateway_, 5351, deletion.data(), deletion.size());
        return false;
    }
    if (outside != port_) return false;
    pmp_ownership_ = gcrouter::MappingOwnership::Created;
    result.seconds_open = gcrouter::granted_seconds(reply, static_cast<unsigned>(got), port_);
    const std::uint8_t query[2] = {};
    if (socket.send(gateway_, 5351, query, sizeof(query))) {
        got = socket.receive(gateway_, 5351, reply, sizeof(reply), 750);
        std::uint32_t ext_ip = 0;
        if (gcrouter::public_ipv4(reply, got, ext_ip) && ext_ip != 0) {
            result.external_ip = gcrouter::address(ext_ip);
            result.address_class = gcrouter::classify_address(ext_ip);
            result.masked_external_ip = gcrouter::masked_address(ext_ip);
        }
    }
    return true;
}

PortMapResult PortMap::open(std::uint32_t gateway, std::uint32_t local, std::uint16_t port) {
    PortMapResult result;
    if (!gateway || !local || !port) return result;
    gateway_ = gateway;
    local_ = local;
    port_ = port;
    upnp_ownership_ = gcrouter::MappingOwnership::None;
    pmp_ownership_ = gcrouter::MappingOwnership::None;
    const bool upnp = try_upnp(result);
    if (upnp) {
        result.seconds_open = upnp_seconds_left();
        std::string response;
        int status = 0;
        std::uint32_t ext_ip = 0;
        if (http(gcrouter::request(endpoint_, gcrouter::Action::Address, local, port), response, status) &&
            status == 200 && gcrouter::external_ip(response, ext_ip) && ext_ip != 0) {
            result.external_ip = gcrouter::address(ext_ip);
            result.address_class = gcrouter::classify_address(ext_ip);
            result.masked_external_ip = gcrouter::masked_address(ext_ip);
        }
    }
    const bool pmp_ok = !upnp && pmp(false, result);
    result.mapped = upnp || pmp_ok;
    result.used_upnp = upnp;
    if (gcrouter::should_delete_on_close(upnp ? upnp_ownership_ : pmp_ownership_)) {
        auto ports = read_open_ports();
        gcrouter::add_open_port(ports, {upnp, port, clock_now()});
        save_open_ports(ports);
    }
    return result;
}

bool PortMap::remove_upnp() {
    // A rule we created may have been replaced at the same outside port
    // by the router's owner, so only remove it while the lookup still
    // shows RiftWii's own mapping to this console and port.
    std::string response;
    int status = 0;
    if (!http(gcrouter::request(endpoint_, gcrouter::Action::Lookup, local_, port_), response, status)) return false;
    if (!gcrouter::mapping_still_ours(status, response, local_, port_)) return true;
    return http(gcrouter::request(endpoint_, gcrouter::Action::Remove, local_, port_), response, status) &&
           status == 200;
}

bool PortMap::close_left_open(std::uint32_t gateway, std::uint32_t local, const gcrouter::OpenPort& left) {
    gateway_ = gateway;
    local_ = local;
    port_ = left.port;
    PortMapResult ignored;
    if (!left.upnp) return pmp(true, ignored);
    return discover() && remove_upnp();
}

void PortMap::close() {
    PortMapResult ignored;
    const bool upnp = gcrouter::should_delete_on_close(upnp_ownership_);
    const bool pmp_rule = gcrouter::should_delete_on_close(pmp_ownership_);
    const bool upnp_closed = upnp && remove_upnp();
    const bool pmp_closed = pmp_rule && pmp(true, ignored);
    if (upnp_closed || pmp_closed) {
        auto ports = read_open_ports();
        if (upnp_closed) gcrouter::drop_open_port(ports, true, port_);
        if (pmp_closed) gcrouter::drop_open_port(ports, false, port_);
        save_open_ports(ports);
    }
    upnp_ownership_ = gcrouter::MappingOwnership::None;
    pmp_ownership_ = gcrouter::MappingOwnership::None;
}

void PortMap::detach() {
    upnp_ownership_ = gcrouter::MappingOwnership::None;
    pmp_ownership_ = gcrouter::MappingOwnership::None;
}

}  // namespace riftwii::wii
