/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The in-game pad builds (runtime/pad) in the plugin's constants, each
 * one zstd frame packed against a shared dictionary, and the dictionary
 * itself as a plain zstd frame (Makefile.runtime's PADZST and PADDICT: the
 * plain builds outgrew the plugin arena at fourteen). Makefile.plugin
 * assembles this with -Wa,-I<build-runtime>, the folder Makefile.runtime
 * writes them to, where .incbin finds them. Each is 32-byte aligned; the
 * table after them gives each frame's start and size, in padhook.cpp's
 * BlobKind order (riftwii/plugin_pads.h), and pads_dict the dictionary's;
 * a frame holds its build's own size, which the launch checks against the
 * DOL's buffer. */

    .section .rodata.padblobs, "a"

#define PAD_BUILDS pad,pada,padp,padn,padan,padpn,padc,padac,padw,padaw,padsw,padasw,padpt,padapt,padgc,padagc,padln

    .irp build, PAD_BUILDS
    .balign 32
riftwii_\build\()_bin:
    .incbin "riftwii_\build\().padz"
riftwii_\build\()_bin_end:
    .endr

    .balign 32
riftwii_pads_dict:
    .incbin "riftwii_pads.dict.zst"
riftwii_pads_dict_end:

    .balign 4
    .global pads_dict
pads_dict:
    .long riftwii_pads_dict, riftwii_pads_dict_end - riftwii_pads_dict

    .global pads_builds
pads_builds:
    .irp build, PAD_BUILDS
    .long riftwii_\build\()_bin, riftwii_\build\()_bin_end - riftwii_\build\()_bin
    .endr
