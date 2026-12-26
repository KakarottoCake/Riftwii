# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The RiftWii channel's first code. Launched from the Wii Menu, a
# channel's program starts at 0x3400 with address translation off
# (every retail channel's DOL has its entry there). This sets the CPU
# up as the Homebrew Channel leaves it for a program it starts, then
# jumps to the forwarder's own entry (libogc's) with translation on,
# the one way homebrew is known to start on a Wii and a vWii alike.
#
# tools/make_channel.py (channel_entry) puts this at 0x80003400 as the
# DOL's first text section and fills in `entry`. It runs from physical
# 0x3400, so it uses no absolute addresses but those.

#define HID0	1008
#define HID4	1011
#define L2CR	1017

	.text
	.globl	_start
_start:
	b	setup
	.long	0x52465457		# "RFTW": channel_entry checks this is the stub
entry:
	.long	0			# the forwarder's entry, from channel_entry

setup:
	# Caches off and invalidated, then on (the branch caches too)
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

	# The L2 cache, emptied without writing anything back. A launch leaves
	# the previous program's lines in it (a reset turns the L2 off but
	# keeps what it holds), and libogc 3.1.0's start-up turns it back on
	# without the invalidate it means to do (its PPCEarlyInit sets L2CE
	# where it means L2I; libogc 3.2.0 fixed that, and casts the lines out
	# to memory first). Left there, a game's cached data took the place of
	# this program's and IOS's after leaving some games for the channel:
	# a black screen at random points of the start. L2CFI off, so the
	# invalidate drops the lines, as libogc 1.8 and the Nintendo start do.
	# Not on a Wii U's CPU (Espresso, PVR 0x7001xxxx): channel 11 never
	# started on a vWii with this clear, so a vWii goes on as before 11.
	mfpvr	3
	srwi	3, 3, 16
	cmplwi	3, 0x7001
	beq	9f
	mfspr	3, HID4
	rlwinm	3, 3, 0, 12, 10		# HID4 without L2CFI (bit 11)
	mtspr	HID4, 3
	isync
	sync
	li	3, 0
	mtspr	L2CR, 3			# L2 off
	sync
	lis	3, 0x0020		# L2I: global invalidate
	mtspr	L2CR, 3
1:	mfspr	3, L2CR
	andi.	3, 3, 1			# L2IP: still invalidating
	bne	1b
	li	3, 0
	mtspr	L2CR, 3			# L2I off again; libogc turns the L2 on
	sync
9:

#include "../common/memory_setup.inc"

	# To the forwarder's entry, translation on
	lwz	3, 0x3408(0)		# entry, at physical 0x3400 + 8
	mtsrr0	3
	mfmsr	3
	ori	3, 3, 0x30
	mtsrr1	3
	rfi
