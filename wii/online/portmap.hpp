// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>

#include "riftwii/gcrouter.hpp"

namespace riftwii::wii {

struct PortMapResult {
    bool mapped = false;
    bool used_upnp = false;
    bool reused_upnp = false;
    bool port_taken = false;
    bool lookup_saw_other = false;
    std::uint16_t offered_port = 0;
    // How much longer the router said it keeps the port open; 0 when it didn't
    // say, or the rule has no end.
    unsigned seconds_open = 0;
    std::string external_ip;
    std::string masked_external_ip;
    gcrouter::AddressClass address_class = gcrouter::AddressClass::Zero;
    gcrouter::AddOutcome upnp_outcome = gcrouter::AddOutcome::Failed;
    unsigned upnp_error_code = 0;
};

void log_port_map(const char* scope, const PortMapResult& result, std::uint16_t port);

// A successful game handoff never returns through the loader. Use a
// finite lease, and explicitly remove it if the launch is abandoned.
class PortMap {
public:
    PortMapResult open(std::uint32_t gateway, std::uint32_t local, std::uint16_t port);
    void close();
    void detach();
    // Closes a port an earlier start of RiftWii had the router open. True
    // when it is closed or no longer RiftWii's; false when the router didn't
    // answer.
    bool close_left_open(std::uint32_t gateway, std::uint32_t local, const gcrouter::OpenPort& left);

private:
    bool http(const std::string& action, std::string& response, int& status);
    bool discover();
    bool try_upnp(PortMapResult& result);
    bool renew_upnp();
    unsigned upnp_seconds_left();
    // Removes the UPnP rule only while it is RiftWii's, for this console and
    // port. False when the router didn't answer.
    bool remove_upnp();
    bool pmp(bool remove, PortMapResult& result);
    gcrouter::Endpoint endpoint_;
    std::uint32_t gateway_ = 0, local_ = 0;
    std::uint16_t port_ = 0;
    // Delete on close only when this run created the mapping; a reused
    // mapping belongs to the player and is never removed.
    gcrouter::MappingOwnership upnp_ownership_ = gcrouter::MappingOwnership::None;
    gcrouter::MappingOwnership pmp_ownership_ = gcrouter::MappingOwnership::None;
};

// Once after RiftWii starts, with the network's worker free: when the last
// session left a port open on the router, closes it, on the network's own
// thread. Reads one small file, and brings the network up only when there is
// a port to close.
void CloseLeftOpenPorts();

}  // namespace riftwii::wii
