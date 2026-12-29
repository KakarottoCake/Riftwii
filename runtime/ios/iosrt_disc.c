/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-FileCopyrightText: 2008-2011 Waninkoko, WiiGator, Hermes, davebaol (d2x cIOS)
 * SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
 * SPDX-License-Identifier: GPL-3.0-or-later */

/* The detours in the disc drive's program: put in when the kernel has loaded
 * it, and what runs there. Where they go and their form are d2x's (dip-plugin),
 * the kernel's call and the order of the cache steps Pro2vWii's. */

#include "iosrt_disc.h"

#define ELF_MAGIC 0x7F454C46u
/* Thumb: ldr r3, [pc]; bx r3. The word behind it is where that goes. */
#define DETOUR_THUMB 0x4B004718u

struct iosrt_state iosrt_state;

static uint32_t read_domains(void) {
    uint32_t domains;
    __asm__ volatile("mrc p15, 0, %0, c3, c0, 0" : "=r"(domains));
    return domains;
}

static void write_domains(uint32_t domains) {
    __asm__ volatile("mcr p15, 0, %0, c3, c0, 0" : : "r"(domains) : "memory");
}

/* Nothing else may run while the domains are open: IOS sets them again for
 * every process it goes on with. Returns what restore_interrupts wants. */
static uint32_t stop_interrupts(void) {
    uint32_t before;
    __asm__ volatile("mrs %0, cpsr\n\t"
                     "orr r12, %0, #0x80\n\t"
                     "msr cpsr_c, r12" : "=r"(before) : : "r12", "memory");
    return before;
}

static void restore_interrupts(uint32_t before) {
    __asm__ volatile("msr cpsr_c, %0" : : "r"(before) : "memory");
}

/* A changed word of a program: out of the data cache and the write buffer,
 * then the old one out of the instruction cache. */
static void sync_code(uint32_t address) {
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 1\n\t"
                     "mcr p15, 0, %1, c7, c10, 4\n\t"
                     "mcr p15, 0, %0, c7, c5, 1"
                     : : "r"(address), "r"(0) : "memory");
}

static uint32_t put_detours(void) {
    const uint32_t detours[IOSRT_PLACES] = {(uint32_t)iosrt_disc_ioctl, (uint32_t)iosrt_disc_command};
    uint32_t place, i;
    if (*(const volatile uint32_t *)iosrt_config.disc_mark_at != iosrt_config.disc_mark) return IOSRT_OTHER_BUILD;
    for (place = 0; place < IOSRT_PLACES; ++place) {
        const volatile uint32_t *const words = (const volatile uint32_t *)iosrt_config.places[place].address;
        for (i = 0; i < IOSRT_MOVED_WORDS; ++i)
            if (words[i] != iosrt_config.places[place].words[i]) return IOSRT_OTHER_WORDS;
    }
    if (!iosrt_config.put_detours) return IOSRT_ONLY_LOOKED;
    for (place = 0; place < IOSRT_PLACES; ++place) {
        const uint32_t address = iosrt_config.places[place].address;
        ((volatile uint32_t *)address)[0] = DETOUR_THUMB;
        ((volatile uint32_t *)address)[1] = detours[place];
        sync_code(address);
        sync_code(address + 4);
    }
    return IOSRT_INSTALLED;
}

void iosrt_module_loaded(uint32_t header) {
    uint32_t entry, domains, interrupts;
    const uint32_t call = iosrt_state.module_calls++;
    iosrt_state.last_header = header;
    /* IOS's kernel has its heap in this part of memory. Anything else is not
     * what Pro2vWii describes, and is not touched. */
    if ((header & 3) != 0 || header < 0x13000000u || header >= 0x14000000u ||
        *(const volatile uint32_t *)header != ELF_MAGIC) {
        ++iosrt_state.odd_calls;
        return;
    }
    entry = ((const volatile uint32_t *)header)[6];
    if (call < IOSRT_MODULES) iosrt_state.entries[call] = entry;
    if (iosrt_config.disc_entry == 0 || entry != iosrt_config.disc_entry) return;
    /* Every part of memory may be read and written while this lasts. */
    interrupts = stop_interrupts();
    domains = read_domains();
    write_domains(0xFFFFFFFFu);
    iosrt_state.detour = put_detours();
    write_domains(domains);
    restore_interrupts(interrupts);
}

int32_t iosrt_disc_ioctl(uint32_t *request, int32_t handle) {
    typedef int32_t (*routine)(uint32_t *, int32_t);
    ++iosrt_state.ioctls[request[0] & 0xFF];
    return ((routine)((uint32_t)iosrt_config.onward[IOSRT_IOCTL] | 1))(request, handle);
}

int32_t iosrt_disc_command(uint32_t *command, uint32_t *out, uint32_t out_bytes) {
    typedef int32_t (*routine)(uint32_t *, uint32_t *, uint32_t);
    ++iosrt_state.commands[command[0] >> 24];
    return ((routine)((uint32_t)iosrt_config.onward[IOSRT_COMMAND] | 1))(command, out, out_bytes);
}
