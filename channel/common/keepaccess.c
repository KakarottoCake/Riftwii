// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ES gives a title it starts hardware access only when the title's TMD asks
// for it (the access rights at TMD offset 0x1D8, "movs r2, #0xEC; lsls r2,
// r2, #1" in this sequence of ES's Thumb code), and an IOS's TMD does not.
// Writing 1 to the byte 25 bytes into the sequence makes that test pass for
// every title. This is the byte libruntimeiospatch's IosPatch_AHBPROT
// writes (USB Loader GX, WiiFlow); the code here is RiftWii's own.

#include "keepaccess.h"

#include <gccore.h>
#include <ogc/machine/processor.h>

// The words changed in the running IOS, for keepaccess_undo. IOS has one
// place; more than fit here stay as they are until the next reload.
static struct {
    u32 word, before, after;
} g_changed[2];
static unsigned g_changed_count = 0;

// Turns MEM2's protection off so IOS's code can be read and written, and
// says whether it is. Protection turns off a moment after the write: IOS's
// code is read only once the register says so (read earlier, it is the fill
// pattern; the installer's NAND restore failed that way, 2611-59).
static int unprotect(u16* protection) {
    *protection = read16(0x0D8B420A);
    write16(0x0D8B420A, 2);
    for (int tries = 0; tries < 1000; ++tries) {
        if ((read16(0x0D8B420A) & 1) == 0) return 1;
    }
    write16(0x0D8B420A, *protection);
    return 0;
}

int keepaccess_undo(void) {
    if (g_changed_count == 0) return 0;
    u16 protection = 0;
    if (read32(0x0D800064) != 0xFFFFFFFF || !unprotect(&protection)) return 0;
    int undone = 0;
    for (unsigned i = 0; i < g_changed_count; ++i) {
        volatile u32* w = (volatile u32*)g_changed[i].word;
        if (*w != g_changed[i].after) continue;
        *w = g_changed[i].before;
        ++undone;
    }
    write16(0x0D8B420A, protection);
    g_changed_count = 0;
    return undone;
}

int keepaccess_for_next_ios(void) {
    if (read32(0x0D800064) != 0xFFFFFFFF) return KEEPACCESS_NO_ACCESS;
    static const u8 kRights[] = {0x68, 0x5B, 0x22, 0xEC, 0x00, 0x52, 0x18, 0x9B,
                                 0x68, 0x1B, 0x46, 0x98, 0x07, 0xDB};
    u16 protection = 0;
    if (!unprotect(&protection)) return KEEPACCESS_PROTECTION_ON;
    // Asked again under the same IOS, what was there first is still known.
    unsigned kept = 0;
    for (unsigned i = 0; i < g_changed_count; ++i) {
        if (*(volatile u32*)g_changed[i].word == g_changed[i].after) g_changed[kept++] = g_changed[i];
    }
    g_changed_count = kept;
    int patched = 0;
    for (u32 at = 0xD3400000; at + 26 <= 0xD4000000; at += 2) {
        volatile const u8* p = (volatile const u8*)at;
        int same = 1;
        for (unsigned i = 0; same && i < sizeof kRights; ++i) same = p[i] == kRights[i];
        if (!same) continue;
        // One aligned 32-bit store, not a byte: a lone byte store to MEM2
        // through its uncached mirror may not keep the bytes around it,
        // and these are IOS's own code (CTGP's launch on a Wii stopped
        // right after this, in the reload into the cIOS).
        const u32 word = (at + 25) & ~3u;
        const unsigned shift = (3 - ((at + 25) & 3)) * 8;
        volatile u32* w = (volatile u32*)word;
        const u32 before = *w;
        const u32 after = (before & ~(0xFFu << shift)) | (0x01u << shift);
        *w = after;
        if (after != before && g_changed_count < sizeof g_changed / sizeof g_changed[0]) {
            g_changed[g_changed_count].word = word;
            g_changed[g_changed_count].before = before;
            g_changed[g_changed_count].after = after;
            ++g_changed_count;
        }
        ++patched;
    }
    write16(0x0D8B420A, protection);
    return patched;
}
