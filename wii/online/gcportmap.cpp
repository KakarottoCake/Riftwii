// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gcportmap.hpp"

#include <cstring>
#include <fcntl.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <unistd.h>

#include "i18n.hpp"
#include "log.hpp"
#include "netsock.hpp"
#include "progress.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/http.hpp"

namespace riftwii::wii {
namespace {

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
        dest.sin_len = sizeof(dest);
        dest.sin_addr.s_addr = htonl(ip);
        dest.sin_port = htons(port);
        return net_sendto(socket_, data, size, 0, reinterpret_cast<sockaddr*>(&dest), sizeof(dest)) ==
               static_cast<int>(size);
    }
    int receive(std::uint32_t gateway, unsigned port, void* data, unsigned capacity, unsigned timeout) {
        const auto start = gettime();
        for (unsigned attempts = 0; attempts < 300 && diff_msec(start, gettime()) < timeout; ++attempts) {
            sockaddr_in from{};
            socklen_t length = sizeof(from);
            const int got = net_recvfrom(socket_, data, capacity, 0, reinterpret_cast<sockaddr*>(&from), &length);
            if (got > 0 && static_cast<unsigned>(got) < capacity && ntohl(from.sin_addr.s_addr) == gateway &&
                (!port || ntohs(from.sin_port) == port)) return got;
            usleep(5000);
        }
        return 0;
    }
private:
    int socket_ = -1;
};

}  // namespace

bool GcPortMap::http(const std::string& action, std::string& response) {
    SocketTransport connection;
    std::string error;
    if (!connection.connect({gateway_, endpoint_.port}, 1200, error)) return false;
    connection.set_receive_timeout(1200);
    std::string request = action.empty() ? "GET " : "POST ";
    request += endpoint_.path + " HTTP/1.1\r\nHost: " + gcrouter::address(gateway_) + ":" +
               std::to_string(endpoint_.port) + "\r\nConnection: close\r\n";
    request += action.empty() ? "\r\n" : action;
    // At most 32 KiB from the router: its description and SOAP answers are a
    // few KiB. The answer is framed by the shared HTTP parser, so a chunked
    // body is decoded and one cut short is a failure (CodeRabbit on #798).
    constexpr std::size_t limit = 32768;
    std::vector<std::uint8_t> raw;
    if (!connection.send(request.data(), request.size()) || !try_resize(raw, limit)) return false;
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
    if (!parse_http_response(raw, parsed, parse_error) || parsed.status != 200) return false;
    response.assign(parsed.body.begin(), parsed.body.end());
    return response.find(":Fault") == std::string::npos;
}

bool GcPortMap::discover() {
    Datagram socket;
    if (!socket.send(0xeffffffa, 1900, gcrouter::discover, std::strlen(gcrouter::discover))) return false;
    char reply[2049];
    const int got = socket.receive(gateway_, 0, reply, sizeof(reply), 1400);
    std::string response;
    return got && gcrouter::location({reply, static_cast<std::size_t>(got)}, gateway_, endpoint_) &&
           http({}, response) && gcrouter::control(response, gateway_, endpoint_);
}

bool GcPortMap::pmp(bool remove, std::string& ip) {
    Datagram socket;
    std::uint8_t reply[17];
    if (!remove) {
        const std::uint8_t query[2] = {};
        if (!socket.send(gateway_, 5351, query, sizeof(query))) return false;
        const int got = socket.receive(gateway_, 5351, reply, sizeof(reply), 750);
        if (!gcrouter::public_ip(reply, got, ip)) return false;
    }
    const auto packet = gcrouter::mapping(port_, remove);
    if (!remove) pmp_asked_ = true;
    if (!socket.send(gateway_, 5351, packet.data(), packet.size())) return false;
    if (remove) return true;
    const int got = socket.receive(gateway_, 5351, reply, sizeof(reply), 750);
    const auto outside = gcrouter::granted(reply, got, port_);
    if (outside && outside != port_) {
        // Guests check that the host's packets come from the port they were
        // given, so another outside port can't be used: give it back
        // (CodeRabbit on #798). A deletion is by the inside port.
        logf("GameCube: The router offered UDP port %u instead of %u, so RiftWii gave it back.\n", outside, port_);
        const auto deletion = gcrouter::mapping(port_, true);
        socket.send(gateway_, 5351, deletion.data(), deletion.size());
        pmp_asked_ = false;
        return false;
    }
    return outside == port_;
}

void GcPortMap::open(std::uint32_t gateway, std::uint32_t local, std::uint16_t port) {
    if (!gateway || !local || !port) return;
    gateway_ = gateway;
    local_ = local;
    port_ = port;
    std::string response, ip;
    using gcrouter::Action;
    bool upnp = false;
    bool pmp_ok = false;
    if (discover() && http(gcrouter::request(endpoint_, Action::Address, local, port), response) &&
        gcrouter::external(response, ip)) {
        upnp_asked_ = true;
        upnp = http(gcrouter::request(endpoint_, Action::Add, local, port), response);
    }
    if (!upnp) pmp_ok = pmp(false, ip);
    if (!upnp && !pmp_ok) {
        logf("GameCube: The router did not confirm a mapping. Forward UDP port %u manually.\n", port);
        return;
    }
    const auto endpoint = ip + ":" + std::to_string(port);
    const auto english = "Give guests this address: " + endpoint;
    const auto message = tr("Give guests this address: {1}", {endpoint});
    // The screen shows the address; the log, which goes into problem
    // reports, only says it worked (CodeRabbit on #798).
    logf("GameCube: The router opened UDP port %u for guests (%s).\n", port, upnp ? "UPnP" : "NAT-PMP");
    ProgressStage(message.c_str(), 90);
    ProgressNote(message.c_str(), english.c_str());
}

void GcPortMap::close() {
    std::string response;
    if (upnp_asked_) http(gcrouter::request(endpoint_, gcrouter::Action::Remove, local_, port_), response);
    if (pmp_asked_) pmp(true, response);
    upnp_asked_ = pmp_asked_ = false;
}

}  // namespace riftwii::wii
