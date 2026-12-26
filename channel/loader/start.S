# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The RiftWii channel's boot program starts here. A Wii and a vWii start
# a channel's boot program differently:
#
# - A Wii starts it at physical 0x3400 with address translation off,
#   whatever the DOL's entry field says: `_start` below.
# - A vWii loads it with a boot program of the Wii U's (BC-NAND), which
#   jumps to the DOL's entry field with translation on: `vwii_entry`.
#
# Both then set the CPU up as the Homebrew Channel does for a program
# (caches, BATs, segments, HID4) and go on to loader.c with translation
# on. The layout follows FIX94's vWii NAND loader and OpenDolBoot: a
# section at 0x80003400, and the loader itself small and at 0x80004000.

#define HID0	1008
#define HID4	1011

	.section .start, "ax", @progbits
	.globl	_start
_start:				# 0x80003400, real mode (a Wii)
	b	setup
	.long	0x52465457		# "RFTW": tools/make_channel.py checks for it

	.globl	vwii_entry
vwii_entry:			# 0x80003408, translation on (a vWii): the DOL's entry
	li	3, 0
	mtsrr1	3			# into setup with interrupts and translation off
	lis	3, setup@h
	ori	3, 3, setup@l
	clrlwi	3, 3, 2			# its physical address
	mtsrr0	3
	rfi

setup:
	# Caches off and invalidated, then on
	lis	3, 0x0011
	ori	3, 3, 0x0c64
	mtspr	HID0, 3
	isync
	li	4, 0x2000		# MSR: floating point on, translation off
	mtmsr	4
	isync
	ori	3, 3, 0xc000
	mtspr	HID0, 3
	isync

	# No L2 clear here, unlike channel/forwarder/start.S: channels 11 and
	# 12 had one and never started on a vWii. tools/make_channel.py
	# refuses this program with it (docs/CHANNEL.md).

#include "../common/memory_setup.inc"

	# On to `crt`, translation on
	lis	3, crt@h
	ori	3, 3, crt@l
	mtsrr0	3
	li	3, 0x2030		# floating point, translation on
	mtsrr1	3
	rfi

crt:
	lis	1, __stack_top@h
	ori	1, 1, __stack_top@l
	li	0, 0
	stwu	0, -64(1)
	lis	3, __bss_start@h
	ori	3, 3, __bss_start@l
	lis	4, __bss_end@h
	ori	4, 4, __bss_end@l
1:	cmplw	3, 4
	bge	2f
	stw	0, 0(3)
	addi	3, 3, 4
	b	1b
2:	bl	loader_main
3:	b	3b
