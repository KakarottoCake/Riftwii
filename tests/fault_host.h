// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
static int32_t call(struct rt_fault_context* context, uint32_t* request);
static uint32_t physical(const void* pointer) { return (uint32_t)(uintptr_t)pointer & 0x3fffffffu; }
static void flush(const void* pointer, uint32_t length) {
    (void)pointer;
    (void)length;
}
static void fault_time_base(uint32_t* hi, uint32_t* lo) {
    *hi = 1;
    *lo = 2;
}
#ifndef FAULT_LEGACY
static const char* disc_header(void) { return "SIIE8P\0\1"; }
/* The freeze watch's look at the console. */
static uint32_t host_ticks, host_context, host_interrupts = 1;
static uint32_t rt_ticks(void) { return host_ticks; }
static uint32_t current_context(void) { return host_context; }
static uint32_t host_fp_owner;
static uint32_t fp_owner(void) { return host_fp_owner; }
static void store_live_fp(uint32_t* values) {
    for (uint32_t i = 0; i < 8u; ++i) values[i] = 0x2000u + i;
}
static uint32_t chip_status(void) { return 0x1Eu; }
static uint32_t rt_interrupts_off(void) {
    const uint32_t before = host_interrupts;
    host_interrupts = 0;
    return before;
}
static void rt_interrupts_restore(uint32_t before) { host_interrupts = before; }
#endif
