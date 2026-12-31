/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* In-game screenshots: the logic the screenshot blob (runtime/shot) runs,
 * freestanding (no libc, no constant data) so the host tests cover it.
 *
 *  - The combo. Wii Remote: hold 1, press HOME. GameCube controller: hold
 *    L and R, press Down. The press that completes it is hidden from the
 *    game for as long as it is held, so HOME opens no HOME Menu. The Wii
 *    Remote's buttons are read from the game's own Bluetooth traffic:
 *    each input report IOS hands the game (an HCI ACL packet from the
 *    bulk-in endpoint of /dev/usb/oh1/57e/305) is looked at, and changed
 *    in place, before the game's callback sees it. A GameCube pad's are
 *    read from PADRead's results.
 *  - The picture: what the video interface shows, from its registers.
 *  - The raw file the menu turns into a PNG (riftwii/shotfile.hpp): a
 *    64-byte header, then the rows.
 *
 * Sources (no code taken from any of them):
 *  - wiibrew, "Wiimote": HID over L2CAP (the 0xA1 input prefix), the
 *    reports that begin with the core buttons (0x20-0x22, 0x30-0x37,
 *    0x3E/0x3F) and the button bits.
 *  - the Bluetooth core specification: the HCI ACL and L2CAP headers.
 *  - wiibrew, "/dev/usb/oh1" and libogc's usb.c: the USBV0 bulk message
 *    ioctlv (1) with the endpoint and length as its two inputs.
 *  - YAGCD and libogc's video.c: the VI registers (VTR's active lines,
 *    the picture configuration's stride and width in 16-pixel units, the
 *    top field base with its page-offset bit).
 *  - wiibrew, "/dev/fs": CreateDir, CreateFile and the attribute block,
 *    Delete and Rename. */
#ifndef RIFTWII_RTSHOT_H
#define RIFTWII_RTSHOT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RTSHOT_REMOTES 4u
#define RTSHOT_PADS 4u
#define RTSHOT_HEADER_BYTES 64u
#define RTSHOT_MAX_WIDTH 720u
#define RTSHOT_MAX_LINES 576u
#define RTSHOT_MAGIC 0x52575348u   /* "RWSH", as riftwii/shotfile.hpp */
#define RTSHOT_VERSION 1u
#define RTSHOT_DOUBLE_LINES 1u     /* each line was shown twice */
#define RTSHOT_WIDE 2u             /* shown at 16:9 (the blob's RT_SHOT_FLAG_WIDE) */

/* The Bluetooth dongle's ACL input endpoint and the USBV0 bulk ioctlv. */
#define RTSHOT_ACL_IN 0x82u
#define RTSHOT_USBV0_BLKMSG 1u

/* Wii Remote core buttons, the report's second button byte. */
#define RTSHOT_REMOTE_ONE 0x02u
#define RTSHOT_REMOTE_HOME 0x80u
/* PADStatus button bits. */
#define RTSHOT_PAD_DOWN 0x0004u
#define RTSHOT_PAD_R 0x0020u
#define RTSHOT_PAD_L 0x0040u
#define RTSHOT_PAD_TRIGGER 0x80u   /* an analog trigger this far down counts as held */

struct rtshot_remote {
    uint16_t connection;  /* ACL handle + 1; zero means unused */
    uint8_t buttons;   /* the second button byte of its last report, as sent */
    uint8_t masking;   /* HOME is hidden until it is let go */
};

struct rtshot_input {
    struct rtshot_remote remotes[RTSHOT_REMOTES];
    uint32_t next_remote;          /* the slot a new connection takes */
    uint8_t pad_down[RTSHOT_PADS];     /* Down in the last PADRead */
    uint8_t pad_masking[RTSHOT_PADS];
    uint32_t reports;              /* Wii Remote reports seen */
};

/* One ACL packet of `size` bytes from the Bluetooth bulk-in endpoint.
 * Returns 1 when it completed the combo. */
int rtshot_acl(struct rtshot_input* in, uint8_t* acl, uint32_t size);

/* PADRead's four 12-byte PADStatus records. Returns 1 when one completed
 * the combo. */
int rtshot_pads(struct rtshot_input* in, uint8_t* status);

/* The GameCube controller combo on the ports in `ports` (bit n: port n) of
 * four 12-byte PADStatus records, with each port's Down and masking as
 * last seen in `down` and `masking`: rtshot_pads on every port, and the
 * adapter's pad code on the ports its stand-ins play (runtime/pad), which
 * it hides from the game's PADRead before the screenshot blob's hook sees
 * them, and reads itself in a game with no PADRead. Down and masking
 * follow every port, so a port that only just became one of `ports` (a
 * controller that has just arrived, or a channel a real Wii Remote has
 * just left) brings the Down it already held, or has let go of, with it;
 * only a port in `ports` takes a screenshot. Inline, so the pad code needs
 * no more of this file. Returns 1 when one completed it. */
static inline int rtshot_pad_combo(uint8_t* down, uint8_t* masking, uint8_t* status, uint32_t ports) {
    uint32_t i;
    int fired = 0;
    for (i = 0; i < RTSHOT_PADS; ++i) {
        uint8_t* s = status + i * 12u;
        uint32_t buttons, d, l, r;
        if (s[10] != 0) {  /* err: no pad there, or no new data */
            if ((int8_t)s[10] == -1) down[i] = masking[i] = 0;  /* unplugged */
            continue;
        }
        buttons = ((uint32_t)s[0] << 8) | s[1];
        d = buttons & RTSHOT_PAD_DOWN;
        l = (buttons & RTSHOT_PAD_L) || s[6] >= RTSHOT_PAD_TRIGGER;
        r = (buttons & RTSHOT_PAD_R) || s[7] >= RTSHOT_PAD_TRIGGER;
        if (masking[i]) {
            if (d) s[1] = (uint8_t)(s[1] & ~RTSHOT_PAD_DOWN);
            else masking[i] = 0;
        } else if (((ports >> i) & 1u) && d && !down[i] && l && r) {
            masking[i] = 1;
            s[1] = (uint8_t)(s[1] & ~RTSHOT_PAD_DOWN);
            fired = 1;
        }
        down[i] = d ? 1u : 0u;
    }
    return fired;
}

/* What the video interface shows. */
struct rtshot_frame {
    uint32_t address;     /* physical, of the first line */
    uint32_t width;       /* pixels */
    uint32_t lines;
    uint32_t stride;      /* bytes from one line to the next */
    uint32_t flags;       /* RTSHOT_DOUBLE_LINES, RTSHOT_WIDE */
};

/* From VTR (0xCC002000), the picture configuration (0xCC002048) and the
 * top field base (0xCC00201C). Returns 0 when they describe nothing a
 * screenshot can take (VI off, odd sizes, outside RAM). */
int rtshot_frame(uint16_t vtr, uint16_t picture, uint32_t top_base, struct rtshot_frame* out);

/* The raw file's header. */
void rtshot_header(uint8_t* out, const struct rtshot_frame* f, const uint8_t* game_id, uint32_t index,
                   uint32_t time);

/* "/shared2/riftwii/shotNNNN.raw" (NNNN = number % 10000) into 64 bytes;
 * rtshot_temp_path "/shared2/riftwii/part/shotNNNN.raw", where it is
 * written until it is whole (IOS's Rename moves a file to another folder
 * but never changes its name). */
void rtshot_path(char* out, uint32_t number);
void rtshot_temp_path(char* out, uint32_t number);
/* "/shared2/riftwii", and its "part" folder. */
void rtshot_dir(char* out);
void rtshot_part_dir(char* out);

/* The recording build (make -f Makefile.wii TEST=1 RECORD=1, RTSHOT_RECORD;
 * for recording gestures, #658 step 5 part 4; never shipped): every Wii
 * Remote report with the accelerometer (0x31, 0x33, 0x35, 0x37) goes into
 * a ring of the last RTSHOT_MOTION_SAMPLES, with its time and which Wii
 * Remote, and each Wii Remote's calibration as the game reads it (memory
 * 0x0016, the read's 0x21 answer); the screenshot combo saves the ring as
 * a motion file instead of a picture (riftwii/shotfile.hpp turns it into
 * text, tools/gesture_trim.py into a gesture). The Wii Remote's own report
 * rate (about 100 a second, 200 in some modes) makes the ring 5 to 10
 * seconds. Sources: wiibrew, "Wiimote": the accelerometer's three bytes
 * after the buttons and its low bits in the button bytes (X bits 0-1 in
 * the first byte's bits 5-6; Y and Z bit 1 in the second byte's bits 5
 * and 6), the read's answer (size and error, the address's low 16 bits,
 * 16 bytes of data) and the calibration's layout at 0x0016. */
#define RTSHOT_MOTION_SAMPLES 1024u
#define RTSHOT_MOTION_MAGIC 0x52574D4Fu    /* "RWMO", as riftwii/shotfile.hpp */
#define RTSHOT_MOTION_VERSION 1u
#define RTSHOT_MOTION_HEADER_BYTES 96u
#define RTSHOT_MOTION_SAMPLE_BYTES 12u
#define RTSHOT_CALIBRATION_BYTES 10u
#define RTSHOT_MOTION_FILE_BYTES (RTSHOT_MOTION_HEADER_BYTES + RTSHOT_MOTION_SAMPLES * RTSHOT_MOTION_SAMPLE_BYTES)

struct rtshot_motion_sample {
    uint32_t time;      /* time base */
    uint16_t axes[3];   /* x, y, z: the raw 10-bit counts */
    uint8_t remote;     /* its slot in rtshot_input.remotes */
    uint8_t report;     /* the report's id */
};

struct rtshot_motion {
    uint32_t next;       /* where the next sample goes */
    uint32_t count;      /* samples kept, at most RTSHOT_MOTION_SAMPLES */
    uint32_t calibrated; /* the remotes whose calibration was read, one bit each */
    uint16_t connection[RTSHOT_REMOTES];  /* whose calibration it is (rtshot_remote.connection) */
    uint8_t calibration[RTSHOT_REMOTES][RTSHOT_CALIBRATION_BYTES];
    struct rtshot_motion_sample samples[RTSHOT_MOTION_SAMPLES];
};

/* One ACL packet from the Bluetooth bulk-in endpoint, after rtshot_acl
 * (which knows its Wii Remote): its accelerometer sample, or its
 * calibration answer, into `m` at time `time`. */
void rtshot_motion_acl(struct rtshot_motion* m, const struct rtshot_input* in, const uint8_t* acl, uint32_t size,
                       uint32_t time);

/* The motion file into `out` (RTSHOT_MOTION_FILE_BYTES at most): a
 * big-endian header (magic, version, samples, time base ticks a second,
 * the game ID at 16, the calibrated bits at 24, each Wii Remote's 10
 * calibration bytes from 28), then the samples, oldest first, each the
 * time, x, y, z, the Wii Remote and the report id. Returns its size. */
uint32_t rtshot_motion_file(const struct rtshot_motion* m, uint8_t* out, const uint8_t* game_id,
                            uint32_t ticks_per_second);

/* /dev/fs requests, the existing-file result and the write-only mode (wiibrew). */
#define FS_CREATE_DIR 3u
#define FS_CREATE_FILE 9u
#define FS_EXISTS (-105)
#define FS_OPEN_WRITE 2u

/* The /dev/fs attribute block (0x4C bytes) for CreateDir and CreateFile
 * of `path`: read and write for everyone, so the menu, which runs under
 * another title's ids, can read and delete it. */
#define RTSHOT_FS_ATTR_BYTES 0x4Cu
void rtshot_fs_attr(uint8_t* out, const char* path);

#ifdef __cplusplus
}
#endif

#endif
