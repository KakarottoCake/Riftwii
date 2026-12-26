// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

using s32 = std::int32_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using socklen_t = unsigned;

constexpr int AF_INET = 2;
constexpr int SOCK_STREAM = 1;
constexpr int SOCK_DGRAM = 2;
constexpr int IPPROTO_IP = 0;
constexpr int IPPROTO_TCP = 6;
constexpr int SOL_SOCKET = 1;
constexpr int SO_BROADCAST = 6;
constexpr int TCP_NODELAY = 1;

struct sockaddr {};
struct in_addr { u32 s_addr; };
struct sockaddr_in {
    unsigned char sin_len;
    unsigned char sin_family;
    std::uint16_t sin_port;
    in_addr sin_addr;
};
struct hostent { char** h_addr_list; };
struct pollsd { s32 socket; u32 events; u32 revents; };

// The Wii is big-endian, so these change nothing. macOS's system headers
// make them macros (netsock.cpp includes <fcntl.h> first), which these
// definitions would otherwise be expanded through.
#undef htons
#undef ntohs
#undef htonl
#undef ntohl
inline std::uint16_t htons(std::uint16_t value) { return value; }
inline std::uint16_t ntohs(std::uint16_t value) { return value; }
inline u32 htonl(u32 value) { return value; }
inline u32 ntohl(u32 value) { return value; }
s32 net_init();
void net_deinit();
void net_wc24cleanup();
inline u32 net_gethostip() { return 0; }
// What IOS's own resolver (the router) answers for any name; 0: nothing.
inline u32 mock_router_address = 0;
inline hostent* net_gethostbyname(const char*) {
    static u32 address;
    static char* list[2];
    static hostent host;
    if (mock_router_address == 0) return nullptr;
    address = htonl(mock_router_address);
    list[0] = reinterpret_cast<char*>(&address);
    list[1] = nullptr;
    host.h_addr_list = list;
    return &host;
}
// The router's address in the connection's settings; 0: not known.
inline u32 mock_gateway = 0;
inline s32 if_configex(in_addr*, in_addr*, in_addr* gateway, bool, int) {
    gateway->s_addr = htonl(mock_gateway);
    return 0;
}
inline s32 net_socket(int, int, int) { return 1; }
inline s32 net_setsockopt(s32, int, int, const void*, std::size_t) { return 0; }
inline s32 net_fcntl(s32, int, u32) { return 0; }
// What a TCP connect returns (0: connected).
inline s32 mock_connect_result = 0;
// Called at each try, for a test that cancels the job meanwhile.
inline void (*mock_during_connect)() = nullptr;
inline s32 net_connect(s32, const sockaddr*, socklen_t) {
    if (mock_during_connect != nullptr) mock_during_connect();
    return mock_connect_result;
}
inline s32 net_send(s32, const void*, s32 size, int) { return size; }
inline s32 net_recv(s32, void*, s32, int) { return 0; }

s32 net_close(s32 socket);
s32 net_poll(pollsd* sockets, unsigned count, int timeout_ms);
s32 net_sendto(s32, const void*, s32, int, const sockaddr*, socklen_t);
s32 net_recvfrom(s32, void*, s32, int, sockaddr*, socklen_t*);
