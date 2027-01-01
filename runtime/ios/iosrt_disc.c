/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-FileCopyrightText: 2008-2011 Waninkoko, WiiGator, Hermes, davebaol (d2x cIOS)
 * SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
 * SPDX-License-Identifier: GPL-3.0-or-later */

/* The detours in the disc drive's program: put in when the kernel has loaded
 * it, and what runs there. Where they go, their form and what each command is
 * answered with are d2x's (dip-plugin), the kernel's call and the order of the
 * cache steps Pro2vWii's. */

#include "iosrt_disc.h"

#include "iosrt_card.h"
#include "iosrt_ios.h"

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

/* From here on: the disc drive's own thread, in its own process. It may not use
 * what RiftWii's process has opened, so it asks that one through its device, as
 * any other program would, and waits. That one never asks anything of this
 * program. IOS runs both, so what one writes the other sees without more. */

#define DRIVE_OK 0
#define DRIVE_ERROR 0xA000
/* What the drive says of its last error. */
#define NO_ERROR 0u
#define OUT_OF_DISC 0x052100u
#define WRONG_DISC 0x053100u
#define BAD_COMMAND 0x052400u
#define CANT_READ 0x031100u
/* Where discs of one and of two layers end, in words. */
#define ONE_LAYER_WORDS 0x46090000u
#define TWO_LAYER_WORDS 0x7ED38000u
#define SECOND_LAYER_WORDS 0x47000000u
#define SECTOR_WORDS (IOSRT_SECTOR_BYTES / 4)
#define WII_DISC 0x5D1C9EA3u

static struct iosrt_card_range wanted __attribute__((aligned(32)));
static int32_t device;
static uint32_t has_device;
static uint32_t drive_error;
static uint32_t drive_offset; /* added to every read, in words */

void iosrt_disc_forget(void) {
    uint32_t *const words = (uint32_t *)&iosrt_state.disc;
    uint32_t i;
    for (i = 0; i < sizeof(iosrt_state.disc) / 4; ++i) words[i] = 0;
    drive_error = NO_ERROR;
    drive_offset = 0;
}

static int32_t ask_piece(uint32_t sector, uint32_t count) {
    if (!has_device) {
        device = ios_open(IOSRT_DEVICE, 0);
        if (device < 0) return device;
        has_device = 1;
    }
    wanted.sector = sector;
    wanted.count = count;
    return ios_ioctl(device, IOSRT_DISC_READ, &wanted, sizeof(wanted), 0, 0);
}

/* IOS58 gives a game MEM2 up to here, the memory for its requests last (0x135E0000 on).
 * The kernel's own memory for requests is right behind it. */
#define IOSRT_GAMES_MEM2_END 0x13600000u

int iosrt_is_games(uint32_t at, uint32_t bytes) {
    const uint32_t end = at + bytes;
    if (end < at) return 0;
    return end <= 0x01800000u || (at >= 0x10000000u && end <= IOSRT_GAMES_MEM2_END);
}

/* Whether all of it is memory a disc read can be meant for: the game's, or the
 * disc drive program's. */
static int may_write(uint32_t to, uint32_t bytes) {
    const uint32_t end = to + bytes;
    if (iosrt_is_games(to, bytes)) return 1;
    return end >= to && to >= iosrt_config.disc_from && end <= iosrt_config.disc_to;
}

static void copy(uint8_t *to, const uint8_t *from, uint32_t bytes) {
    if ((((uint32_t)to | (uint32_t)from) & 3) == 0) {
        uint32_t *to_word = (uint32_t *)to;
        const uint32_t *from_word = (const uint32_t *)from;
        for (; bytes >= 32; bytes -= 32) {
            uint32_t a = from_word[0], b = from_word[1], c = from_word[2], d = from_word[3];
            to_word[0] = a; to_word[1] = b; to_word[2] = c; to_word[3] = d;
            a = from_word[4]; b = from_word[5]; c = from_word[6]; d = from_word[7];
            to_word[4] = a; to_word[5] = b; to_word[6] = c; to_word[7] = d;
            to_word += 8;
            from_word += 8;
        }
        to = (uint8_t *)to_word;
        from = (const uint8_t *)from_word;
    }
    while (bytes-- != 0) *to++ = *from++;
}

static int32_t fail_read(uint32_t *counter, uint32_t error, uint32_t at, uint32_t bytes, uint32_t to, int32_t answer) {
    struct iosrt_disc_state *const disc = &iosrt_state.disc;
    ++*counter;
    disc->last_at = at;
    disc->last_bytes = bytes;
    disc->last_to = to;
    disc->last_answer = answer;
    drive_error = error;
    return DRIVE_ERROR;
}

/* `at` counts words. */
static int32_t read_image(uint32_t *out, uint32_t bytes, uint32_t at, uint32_t out_bytes) {
    struct iosrt_disc_state *const disc = &iosrt_state.disc;
    const uint32_t size = disc->sectors * SECTOR_WORDS, to = (uint32_t)out;
    const uint32_t layers_end = size > SECOND_LAYER_WORDS ? TWO_LAYER_WORDS : ONE_LAYER_WORDS;
    const uint32_t end = size < layers_end ? size : layers_end;
    const uint32_t from = at + drive_offset;
    uint32_t done = 0;
    ++disc->reads;
    if (from < at || from >= end || bytes / 4 + (bytes % 4 != 0) > end - from)
        return fail_read(&disc->refused, OUT_OF_DISC, from, bytes, to, 0);
    if (!may_write(to, bytes)) return fail_read(&disc->bad_places, CANT_READ, from, bytes, to, 0);
    /* d2x does not look at this. */
    if (bytes > out_bytes) return fail_read(&disc->short_rooms, BAD_COMMAND, from, bytes, to, 0);
    while (done < bytes) {
        const uint32_t word = from + done / 4;
        const uint32_t skip = word % SECTOR_WORDS * 4;
        uint32_t now = IOSRT_CARD_ROOM_SECTORS * IOSRT_SECTOR_BYTES - skip, sectors;
        int32_t answer;
        if (now > bytes - done) now = bytes - done;
        sectors = (skip + now + IOSRT_SECTOR_BYTES - 1) / IOSRT_SECTOR_BYTES;
        answer = ask_piece(word / SECTOR_WORDS, sectors);
        if (answer != 0) return fail_read(&disc->failed, CANT_READ, word, now, to + done, answer);
        copy((uint8_t *)out + done, (const uint8_t *)iosrt_card_room + skip, now);
        disc->read_sectors += sectors;
        done += now;
    }
    /* The caller drops these lines before it looks, as after the drive's own
     * transfer; or it is the PowerPC. */
    ios_sync_after_write(out, bytes);
    return DRIVE_OK;
}

static int32_t give_word(uint32_t *out, uint32_t value) {
    if (((uint32_t)out & 3) != 0 || !may_write((uint32_t)out, 4)) return DRIVE_ERROR;
    *out = value;
    ios_sync_after_write(out, 4);
    return DRIVE_OK;
}

static int32_t read_id(uint32_t *out, uint32_t out_bytes) {
    volatile uint8_t *const control = (volatile uint8_t *)iosrt_config.read_control;
    const int32_t result = read_image(out, out_bytes, 0, out_bytes);
    if (result != DRIVE_OK || out_bytes < 28 || ((uint32_t)out & 3) != 0 || out[6] != WII_DISC) return result;
    /* What the program itself does once the drive has given a Wii disc's ID. */
    control[0] = 1;
    return control[1] != 0 ? result : ((int32_t (*)(void))(iosrt_config.read_hash | 1))();
}

/* The requests that would look at the drive or its cover. */
int32_t iosrt_disc_ioctl(uint32_t *request, int32_t handle) {
    typedef int32_t (*routine)(uint32_t *, int32_t);
    const uint32_t command = request[0];
    ++iosrt_state.ioctls[command & 0xFF];
    if (iosrt_state.disc.set) {
        uint32_t *const out = (uint32_t *)request[3];
        switch (command) {
        case 0x79: /* wait until the cover is closed */
        case 0x86: /* forget that it was open */
            return 1;
        case 0x7A: return give_word(out, 0) == DRIVE_OK;    /* the cover's register */
        case 0x88: return give_word(out, 2) == DRIVE_OK;    /* a disc is in */
        case 0x95: return give_word(out, 0x0A) == DRIVE_OK; /* the drive's register */
        default: break;
        }
    }
    return ((routine)((uint32_t)iosrt_config.onward[IOSRT_IOCTL] | 1))(request, handle);
}

int32_t iosrt_disc_command(uint32_t *command, uint32_t *out, uint32_t out_bytes) {
    typedef int32_t (*routine)(uint32_t *, uint32_t *, uint32_t);
    const uint32_t number = command[0] >> 24;
    ++iosrt_state.commands[number];
    if (iosrt_state.disc.set) {
        if (number != 0xE0) drive_error = NO_ERROR;
        switch (number) {
        case 0x70: return read_id(out, out_bytes);
        case 0x8D:
        case 0xA8: return read_image(out, command[1], command[2], out_bytes);
        case 0xD0: /* the same in sectors of 2 KB */
            if (command[1] >= 1u << 21 || command[2] >= 1u << 23)
                return fail_read(&iosrt_state.disc.refused, OUT_OF_DISC, command[2], command[1], (uint32_t)out, 0);
            return read_image(out, command[1] << 11, command[2] << 9, out_bytes);
        case 0xDA: return read_image(out, out_bytes, 0x40, out_bytes); /* the burst cutting area */
        case 0xD9: drive_offset = (command[1] << 30 | command[2]) & ~0x7FFFu; return DRIVE_OK;
        case 0x8A: /* reset */
        case 0xAB: /* seek */
        case 0xE4: /* sound streaming */
            return DRIVE_OK;
        case 0xA4: drive_error = WRONG_DISC; return DRIVE_ERROR; /* a DVD's key */
        case 0xDB: return give_word(out, 0); /* the cover */
        case 0xE0: return give_word(out, drive_error);
        default: break;
        }
    }
    return ((routine)((uint32_t)iosrt_config.onward[IOSRT_COMMAND] | 1))(command, out, out_bytes);
}
