// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/gcrouter.hpp"

namespace riftwii::wii {

// A successful game handoff never returns through the loader. Use a
// finite lease, and explicitly remove it if the launch is abandoned.
class GcPortMap {
public:
    void open(std::uint32_t gateway, std::uint32_t local, std::uint16_t port);
    void close();

private:
    bool http(const std::string& action, std::string& response);
    bool discover();
    bool pmp(bool remove, std::string& ip);
    gcrouter::Endpoint endpoint_;
    std::uint32_t gateway_ = 0, local_ = 0;
    std::uint16_t port_ = 0;
    // Set once a mapping was asked for, whether or not the router's answer
    // came back: a lost answer may still have opened the port, so close()
    // removes it either way (CodeRabbit on #798).
    bool upnp_asked_ = false, pmp_asked_ = false;
};

}  // namespace riftwii::wii
