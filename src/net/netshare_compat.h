// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Included before upstream headers: socket creation lives in Transport,
// and only the wrappers below bridge upstream's read/write calls.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include "compat/endian.h"
#include "netshare_vendor.h"

#ifndef O_DIRECTORY
#define O_DIRECTORY 0x100000
#endif

#define read(fd, buffer, length) rift_share_read(fd, buffer, length)
#define write(fd, buffer, length) rift_share_write(fd, buffer, length)
#define close(fd) rift_share_close(fd)
// The original initializers are retained in the whole upstream files but
// never used: our initializers receive an already connected transport.
#define socket(domain, type, protocol) (-1)
#define connect(fd, address, length) (-1)
