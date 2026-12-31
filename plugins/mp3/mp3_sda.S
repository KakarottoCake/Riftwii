/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Trampoline for libogc libmad's single R_PPC_EMB_SDA21 reference in
 * layer3.o (tools/patch_mad_sda.py). Loads the relocated address of
 * mad_huff_quad_table into r9 without touching r2. */
.text
.globl rwp_mad_huff_quad_table_r9
rwp_mad_huff_quad_table_r9:
	lis	r9, mad_huff_quad_table@ha
	addi	r9, r9, mad_huff_quad_table@l
	blr
