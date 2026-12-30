/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The netplay blob's mark and version, and its context's size and mark, read by both the C code (wnet_hook.h)
 * and the blob's assembly (wnet_entry.S), which sets the context's space
 * aside. Plain numbers, as the assembler takes no C suffixes: a context
 * larger than that space would have the loader write over the code after it. */
#pragma once

/* The blob's header, which the loader checks. Raise the version when the
 * header or the context changes. */
#define RT_WNET_MAGIC 0x52574E54 /* "RWNT" */
#define RT_WNET_VERSION 10

#define RT_WNET_CONTEXT_MAGIC 0x52574E58 /* "RWNX" */
#define RT_WNET_CONTEXT_BYTES 172
