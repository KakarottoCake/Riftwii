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
constexpr int SOCK_DGRAM = 2;
constexpr int IPPROTO_IP = 0;

struct sockaddr {};
struct in_addr {
    u32 s_addr;
};
struct sockaddr_in {
    unsigned char sin_len;
    unsigned char sin_family;
    std::uint16_t sin_port;
    in_addr sin_addr;
    char sin_zero[8];
};
static_assert(sizeof(sockaddr_in) == 16);

#undef htons
#undef ntohs
#undef htonl
#undef ntohl
inline std::uint16_t htons(std::uint16_t value) { return value; }
inline std::uint16_t ntohs(std::uint16_t value) { return value; }
inline u32 htonl(u32 value) { return value; }
inline u32 ntohl(u32 value) { return value; }
inline u32 INADDR_ANY = 0;

s32 net_socket(int domain, int type, int protocol);
s32 net_bind(s32 socket, sockaddr* address, socklen_t length);
s32 net_fcntl(s32 socket, int command, u32 flags);
s32 net_close(s32 socket);
s32 net_sendto(s32 socket, const void* data, s32 size, int flags, const sockaddr* address, socklen_t length);
s32 net_recvfrom(s32 socket, void* data, s32 size, int flags, sockaddr* address, socklen_t* length);
