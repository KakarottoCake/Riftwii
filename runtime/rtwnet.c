/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Freestanding Wii netplay lockstep core, quantization, seat mapping, and packet codec. */
#include "rtwnet.h"

#include <stddef.h>

#define WNET_HDR_IDLE 0x80u
#define WNET_HDR_READS 0x40u

#define WNET_CH_BTN 0x01u
#define WNET_CH_POS 0x02u
#define WNET_CH_ACC 0x04u
#define WNET_CH_EXT 0x08u
#define WNET_CH_MUSIC 0x10u
#define WNET_CH_MOTION 0x20u
#define WNET_CH_OLDER 0x40u /* the update's older motion readings: never carried over to the next one */
#define WNET_CH_TILT 0x80u

#define WNET_FLOAT_ONE 0x3F800000u

void wnet_zero(void* dst, size_t n) {
    uint8_t* p = (uint8_t*)dst;
    size_t i;
    for (i = 0; i < n; ++i) p[i] = 0u;
}

/* The Wii keeps numbers in this order itself and stores them at any address:
 * one instruction each there, as the in-game blob is short of room. */
#ifdef RT_TARGET_PPC
uint32_t wnet_be32(const uint8_t* p) {
    uint32_t v;
    __builtin_memcpy(&v, p, sizeof(v));
    return v;
}

void wnet_put_be32(uint8_t* p, uint32_t v) { __builtin_memcpy(p, &v, sizeof(v)); }

uint16_t wnet_be16(const uint8_t* p) {
    uint16_t v;
    __builtin_memcpy(&v, p, sizeof(v));
    return v;
}

void wnet_put_be16(uint8_t* p, uint16_t v) { __builtin_memcpy(p, &v, sizeof(v)); }
#else
uint32_t wnet_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

void wnet_put_be32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

uint16_t wnet_be16(const uint8_t* p) { return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]); }

void wnet_put_be16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}
#endif

static uint32_t wnet_isqrt32(uint32_t x) {
    uint32_t res = 0u;
    uint32_t bit = 1u << 30;
    while (bit > x) bit >>= 2;
    while (bit != 0u) {
        if (x >= res + bit) {
            x -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

int32_t wnet_float_bits_to_fixed(uint32_t bits, int32_t scale, int32_t min_q, int32_t max_q) {
    const uint32_t sign = bits >> 31;
    const int32_t exp = (int32_t)((bits >> 23) & 0xFFu);
    const uint32_t mant = bits & 0x7FFFFFu;
    uint64_t m;
    int32_t shift;
    int32_t mag;
    if (scale <= 0) return 0;
    if (exp == 0) return 0; /* zero or subnormal */
    if (exp == 0xFF) return mant != 0u ? 0 : (sign ? min_q : max_q);
    shift = 150 - exp; /* (127 + 23) - exp */
    if (shift <= 0) return sign ? min_q : max_q;
    if (shift > 40) return 0;
    m = (uint64_t)((1u << 23) | mant) * (uint32_t)scale;
    mag = (int32_t)((m + (1ULL << (shift - 1))) >> shift);
    mag = sign ? -mag : mag;
    if (mag < min_q) mag = min_q;
    if (mag > max_q) mag = max_q;
    return mag;
}

uint32_t wnet_fixed_to_float_bits(int32_t q, uint32_t scale) {
    const uint32_t sign = q < 0 ? 0x80000000u : 0u;
    uint32_t left = (uint32_t)(q < 0 ? -q : q);
    uint32_t exp = 127u, mant = 0u, bit;
    if (q == 0 || scale == 0u) return 0u;
    while (left < scale) {
        left <<= 1;
        --exp;
    }
    while (left >= scale * 2u) {
        scale <<= 1;
        ++exp;
    }
    /* A long division, one bit at a time: 24 bits and one to round by. */
    for (bit = 0u; bit < 25u; ++bit) {
        mant <<= 1;
        if (left >= scale) {
            left -= scale;
            mant |= 1u;
        }
        left <<= 1;
    }
    mant = (mant + 1u) >> 1;
    if ((mant >> 24) != 0u) {
        mant >>= 1;
        ++exp;
    }
    return sign | (exp << 23) | (mant & 0x7FFFFFu);
}

/* q / 2^shift as float bits, exact for the 16-bit readings it is for. */
static uint32_t wnet_shifted_to_float_bits(int32_t q, uint32_t shift) {
    const uint32_t sign = q < 0 ? 0x80000000u : 0u;
    uint32_t mant = (uint32_t)(q < 0 ? -q : q);
    uint32_t exp = 127u + 23u - shift;
    if (q == 0) return 0u;
    while ((mant & 0x800000u) == 0u) {
        mant <<= 1;
        --exp;
    }
    return sign | (exp << 23) | (mant & 0x7FFFFFu);
}

/* The scales: a speed of 1.0 is a full turn a second and the sensor stops
 * short of 6; angles are in turns; axes are at most 1.0. */
static uint32_t wnet_motion_shift(uint32_t index) {
    return index < WNET_MOTION_ANGLE ? 12u : index < WNET_MOTION_AXES ? 10u : 14u;
}

void wnet_kpad_to_motion(const uint8_t* rotation, struct wnet_motion* out) {
    uint32_t i;
    for (i = 0u; i < WNET_MOTION_VALUES; ++i)
        out->value[i] = (int16_t)wnet_float_bits_to_fixed(wnet_be32(rotation + i * 4u),
                                                          (int32_t)(1u << wnet_motion_shift(i)), -32767, 32767);
}

void wnet_motion_to_kpad(const struct wnet_motion* motion, uint8_t* rotation) {
    const int16_t* const x = motion->value + WNET_MOTION_AXES;
    const int16_t* const y = x + 3;
    uint32_t i;
    if (motion->mode == 0u) {
        /* The library's own start: no turning, the axes straight. */
        for (i = 0u; i < WNET_MOTION_KPAD_BYTES; i += 4u) wnet_put_be32(rotation + i, 0u);
        for (i = 24u; i < WNET_MOTION_KPAD_BYTES; i += 16u) wnet_put_be32(rotation + i, WNET_FLOAT_ONE);
        return;
    }
    for (i = 0u; i < WNET_MOTION_VALUES; ++i)
        wnet_put_be32(rotation + i * 4u, wnet_shifted_to_float_bits(motion->value[i], wnet_motion_shift(i)));
    for (i = 0u; i < 3u; ++i) {
        const uint32_t a = i == 2u ? 0u : i + 1u;
        const uint32_t b = i == 0u ? 2u : i - 1u;
        const int32_t z = ((int32_t)x[a] * y[b] - (int32_t)x[b] * y[a]) >> 14;
        wnet_put_be32(rotation + (WNET_MOTION_VALUES + i) * 4u, wnet_shifted_to_float_bits(z, 14u));
    }
}

/* Calls, not copies of the code: readings are compared and copied in many
 * places, and the in-game code has little room. */
static __attribute__((noinline)) void wnet_copy_motion(struct wnet_motion* to, const struct wnet_motion* from) {
    *to = *from;
}

static __attribute__((noinline)) void wnet_copy_seat(struct wnet_seat_input* to, const struct wnet_seat_input* from) {
    *to = *from;
}

static __attribute__((noinline)) size_t wnet_copy_fields(void* to, const void* from, uint32_t bytes) {
    uint32_t i;
    for (i = 0u; i < bytes; ++i) ((uint8_t*)to)[i] = ((const uint8_t*)from)[i];
    return bytes;
}

static __attribute__((noinline)) int wnet_motion_equal(const struct wnet_motion* a, const struct wnet_motion* b) {
    uint32_t i;
    if (a->mode != b->mode) return 0;
    for (i = 0u; i < WNET_MOTION_VALUES; ++i)
        if (a->value[i] != b->value[i]) return 0;
    return 1;
}

int16_t wnet_quantize_pos(uint32_t float_bits) {
    return (int16_t)wnet_float_bits_to_fixed(float_bits, 256, -511, 511);
}

uint32_t wnet_dequantize_pos(int16_t q) { return wnet_fixed_to_float_bits((int32_t)q, 256u); }

int8_t wnet_quantize_acc(uint32_t float_bits) {
    return (int8_t)wnet_float_bits_to_fixed(float_bits, 32, -127, 127);
}

uint32_t wnet_dequantize_acc(int8_t q) { return wnet_fixed_to_float_bits((int32_t)q, 32u); }

int8_t wnet_quantize_stick(uint32_t float_bits) {
    return (int8_t)wnet_float_bits_to_fixed(float_bits, 127, -127, 127);
}

uint32_t wnet_dequantize_stick(int8_t q) { return wnet_fixed_to_float_bits((int32_t)q, 127u); }

uint8_t wnet_quantize_trig(uint32_t float_bits) {
    return (uint8_t)wnet_float_bits_to_fixed(float_bits, 255, 0, 255);
}

uint32_t wnet_dequantize_trig(uint8_t q) { return wnet_fixed_to_float_bits((int32_t)q, 255u); }

int wnet_seat_map_init(struct wnet_seat_map* map, uint32_t role, uint32_t total_players,
                       uint32_t local_count, uint32_t local_start) {
    if (map == 0) return 0;
    if (total_players < 1u || total_players > WNET_MAX_SEATS) return 0;
    if (role == WNET_ROLE_WATCH) {
        if (local_count != 0u || local_start != 0u) return 0;
    } else {
        if (role != WNET_ROLE_HOST && role != WNET_ROLE_GUEST) return 0;
        if (local_count < 1u || local_count > total_players) return 0;
        if (local_start > total_players - local_count) return 0; /* the sum could wrap */
        /* A host may play alone for its watchers; a guest always has one. */
        if (role == WNET_ROLE_GUEST && total_players < 2u) return 0;
    }
    map->role = (uint8_t)role;
    map->total_players = (uint8_t)total_players;
    map->local_count = (uint8_t)local_count;
    map->local_start = (uint8_t)local_start;
    return 1;
}

int wnet_seat_is_local(const struct wnet_seat_map* map, uint32_t seat) {
    if (map == 0 || seat >= map->total_players) return 0;
    return seat >= map->local_start && seat < (uint32_t)map->local_start + map->local_count;
}

uint32_t wnet_seat_to_phys(const struct wnet_seat_map* map, uint32_t seat) {
    if (!wnet_seat_is_local(map, seat)) return 0xFFu;
    return seat - map->local_start;
}

static size_t wnet_append_str(char* dst, size_t cap, size_t at, const char* s) {
    while (*s != '\0') {
        if (at + 1u < cap) dst[at] = *s;
        ++at;
        ++s;
    }
    if (cap > 0u) dst[at < cap ? at : cap - 1u] = '\0';
    return at;
}

size_t wnet_format_seat_note(const struct wnet_seat_map* map, char* buf, size_t cap) {
    static const char* const one_player[4] = {"1", "2", "3", "4"};
    size_t n = 0u;
    if (map == 0 || buf == 0 || cap == 0u) return 0u;
    buf[0] = '\0';
    if (map->role == WNET_ROLE_WATCH || map->local_count == 0u) {
        return wnet_append_str(buf, cap, 0u, "Watching only. All Wii Remotes are turned off.");
    }
    if (map->local_count == 1u) {
        const char* p = one_player[map->local_start & 3u];
        n = wnet_append_str(buf, cap, n, "You are player ");
        n = wnet_append_str(buf, cap, n, p);
        n = wnet_append_str(buf, cap, n, ". Use Wii Remote 1; it plays as player ");
        n = wnet_append_str(buf, cap, n, p);
        n = wnet_append_str(buf, cap, n, ". Other Wii Remotes are turned off.");
    } else {
        const char* first_p = one_player[map->local_start & 3u];
        const char* last_p = one_player[(map->local_start + map->local_count - 1u) & 3u];
        const char* last_r = one_player[(map->local_count - 1u) & 3u];
        n = wnet_append_str(buf, cap, n, "You are players ");
        n = wnet_append_str(buf, cap, n, first_p);
        n = wnet_append_str(buf, cap, n, "-");
        n = wnet_append_str(buf, cap, n, last_p);
        n = wnet_append_str(buf, cap, n, ". Use Wii Remotes 1-");
        n = wnet_append_str(buf, cap, n, last_r);
        n = wnet_append_str(buf, cap, n, "; they play as players ");
        n = wnet_append_str(buf, cap, n, first_p);
        n = wnet_append_str(buf, cap, n, "-");
        n = wnet_append_str(buf, cap, n, last_p);
        n = wnet_append_str(buf, cap, n, ". Other Wii Remotes are turned off.");
    }
    return n;
}

static uint32_t wnet_ex_offset(uint32_t status_bytes) {
    /* Older 192-byte KPADStatus shifted EXStatus by 16 bytes (runtime/pad/pad_hook.c). */
    return status_bytes == 192u ? 16u : 0u;
}

static __attribute__((noinline)) void wnet_read_acc(const uint8_t* floats, int8_t* acc) {
    uint32_t i;
    for (i = 0u; i < 3u; ++i) acc[i] = wnet_quantize_acc(wnet_be32(floats + i * 4u));
}

/* Rotate to the nearest axis. Within 45 degrees of it, tan(angle / 2)
 * is minor / (length + major). Scale by 32 / tan(22.5 degrees), about
 * 309/4, so the diagonals meet at step 32 without a lookup table. */
static uint8_t wnet_read_tilt(const uint8_t* status, const struct wnet_seat_input* previous) {
    int32_t major = wnet_float_bits_to_fixed(wnet_be32(status + WNET_KPAD_HORIZON_X), 16384, -16384, 16384);
    int32_t minor = wnet_float_bits_to_fixed(wnet_be32(status + WNET_KPAD_HORIZON_Y), 16384, -16384, 16384);
    const int32_t length = (int32_t)wnet_isqrt32(major * major + minor * minor);
    int32_t axis = 0;
    if (length == 0) return 0u;
    while (major < minor || major < -minor) {
        const int32_t saved = major;
        major = minor;
        minor = -saved;
        axis += 64;
    }

    /* Keep 32nds of a step until after the jitter check. Hold the last
     * shared direction just past a rounding boundary, even across zero.
     * A slow turn still accumulates against that same shared direction. */
    const int32_t offset = minor * (309 * 8) / (length + major);
    if (previous && previous->dpd_valid) {
        const int32_t last = (int8_t)(previous->tilt - axis);
        const int32_t change = offset - last * 32;
        if (change >= -20 && change <= 20) return previous->tilt;
    }
    return (uint8_t)(axis + (offset + (offset < 0 ? -16 : 16)) / 32);
}

/* The sensor bar's direction as (line[0], line[1]) over the returned length. */
static int32_t wnet_tilt_line(uint8_t tilt, int32_t* line) {
    /* Invert the half-angle using (1-t*t, 2*t) / (1+t*t), then undo
     * the quarter turns. Every possible wire byte is a valid direction. */
    const int32_t numerator = ((int32_t)((tilt + 32u) & 63u) - 32) * 4;
    const int32_t scale = 309 * 309 + numerator * numerator;
    int32_t horizontal = 309 * 309 - numerator * numerator;
    int32_t vertical = 2 * 309 * numerator;
    uint32_t turns = ((tilt + 32u) >> 6) & 3u;
    while (turns > 0u) {
        const int32_t saved = horizontal;
        horizontal = -vertical;
        vertical = saved;
        --turns;
    }
    line[0] = horizontal;
    line[1] = vertical;
    return scale;
}

static void wnet_put_tilt(uint8_t* status, uint8_t tilt) {
    int32_t line[2];
    const int32_t scale = wnet_tilt_line(tilt, line);
    wnet_put_be32(status + WNET_KPAD_HORIZON_X, wnet_fixed_to_float_bits(line[0], scale));
    wnet_put_be32(status + WNET_KPAD_HORIZON_Y, wnet_fixed_to_float_bits(line[1], scale));
}

void wnet_put_dots(uint8_t* objects, const struct wnet_seat_input* seat) {
    int32_t line[2];
    const int32_t scale = wnet_tilt_line(seat->tilt, line);
    uint32_t dot;
    for (dot = 0u; dot < 2u; ++dot, objects += 8) {
        const int32_t reach = dot ? -68 : 69;
        const uint32_t x = (uint32_t)(512 - seat->pos_x * 3 / 2 + reach * line[0] / scale);
        const uint32_t y = (uint32_t)(384 - seat->pos_y * 9 / 8 + reach * line[1] / scale);
        /* Past the camera's edge it isn't seen: size 0. */
        if (x >= 1024u || y >= 768u) continue;
        wnet_put_be32(objects, (x << 16) | y);
        wnet_put_be32(objects + 4, (3u << 16) | (dot << 8));
    }
}

void wnet_kpad_to_input(const uint8_t* kpad_status, uint32_t kpad_status_bytes, int32_t kpad_result,
                        int32_t probe_res, uint32_t probe_dev, const struct wnet_seat_input* previous,
                        struct wnet_seat_input* out) {
    uint8_t dev;
    uint32_t ex, i;
    /* Neighbouring byte fields are filled in short loops, to keep the in-game
     * code small, by their place in the whole input: a pointer to one field
     * may not reach the next (GCC at -O2 refuses it). */
    int8_t* const bytes = (int8_t*)out;
    const int old = kpad_status_bytes == WNET_KPAD_2006_BYTES;
    wnet_zero(out, sizeof(*out));
    if (probe_res != 0 || probe_dev == 253u || probe_dev == WNET_DEV_NONE) {
        out->dev_type = WNET_DEV_NONE;
        out->wpad_err = (int8_t)(probe_res != 0 ? probe_res : -1);
        return;
    }
    dev = (uint8_t)probe_dev;
    if (kpad_result <= 0 || kpad_status == 0 || kpad_status_bytes < WNET_KPAD_EX_END ||
        kpad_status[old ? WNET_KPAD_2006_WPAD_ERR : WNET_KPAD_WPAD_ERR] != 0) {
        /* Ignore stale device and button fields when only the probe succeeded. */
        out->dev_type = dev;
        out->wpad_err = 0;
        out->acc_y = -32; /* -1.0g pointing rest */
        if (dev == WNET_DEV_FREESTYLE) out->fs_acc_y = -32;
        return;
    }
    dev = kpad_status[WNET_KPAD_DEV_TYPE + (old ? 3u : 0u)]; /* the word's low byte in 2006 */
    if (dev == WNET_DEV_NONE) dev = (uint8_t)probe_dev;
    out->dev_type = dev;
    out->wpad_err = 0;
    out->hold = (uint16_t)(wnet_be32(kpad_status + WNET_KPAD_HOLD) & 0xFFFFu);
    out->dpd_valid = (int8_t)kpad_status[old ? WNET_KPAD_2006_DPD_VALID : WNET_KPAD_DPD_VALID];
    if (out->dpd_valid < 0) out->dpd_valid = 0;
    if (out->dpd_valid > 2) out->dpd_valid = 2;
    if (out->dpd_valid) out->tilt = wnet_read_tilt(kpad_status, previous);
    out->pos_x = wnet_quantize_pos(wnet_be32(kpad_status + WNET_KPAD_POS_X));
    out->pos_y = wnet_quantize_pos(wnet_be32(kpad_status + WNET_KPAD_POS_X + 4u));
    wnet_read_acc(kpad_status + WNET_KPAD_ACC_X, bytes + offsetof(struct wnet_seat_input, acc_x));

    ex = wnet_ex_offset(kpad_status_bytes);
    if (dev == WNET_DEV_FREESTYLE) {
        wnet_read_acc(kpad_status + ex + WNET_KPAD_FS_ACC_X, bytes + offsetof(struct wnet_seat_input, fs_acc_x));
        out->stick_x = wnet_quantize_stick(wnet_be32(kpad_status + ex + WNET_KPAD_FS_STICK_X));
        out->stick_y = wnet_quantize_stick(wnet_be32(kpad_status + ex + WNET_KPAD_FS_STICK_X + 4u));
    } else if (dev == WNET_DEV_CLASSIC) {
        const uint8_t* axes = kpad_status + ex + WNET_KPAD_CL_AXES;
        out->cl_hold = (uint16_t)(wnet_be32(kpad_status + ex + WNET_KPAD_CL_HOLD) & 0xFFFFu);
        for (i = 0u; i < 4u; ++i)
            bytes[offsetof(struct wnet_seat_input, stick_x) + i] = wnet_quantize_stick(wnet_be32(axes + i * 4u));
        out->l_trig = wnet_quantize_trig(wnet_be32(axes + 16u));
        out->r_trig = wnet_quantize_trig(wnet_be32(axes + 20u));
    }
}

static __attribute__((noinline)) int32_t wnet_acc_square(const int8_t* acc) {
    return (int32_t)acc[0] * acc[0] + (int32_t)acc[1] * acc[1] + (int32_t)acc[2] * acc[2];
}

static void wnet_hold_still(struct wnet_seat_input* seat) {
    const uint32_t from = offsetof(struct wnet_seat_input, older);
    wnet_zero((uint8_t*)seat + from, offsetof(struct wnet_seat_input, tilt) - from);
}

void wnet_add_older_readings(const uint8_t* statuses, uint32_t kpad_status_bytes, int32_t kpad_result,
                             struct wnet_seat_input* out) {
    const int8_t* const newest = (const int8_t*)out + offsetof(struct wnet_seat_input, acc_x);
    uint32_t hand, i;
    if (out->dev_type == WNET_DEV_NONE || out->wpad_err != 0 || kpad_result < 2) return;
    statuses += WNET_KPAD_ACC_X;
    /* The Remote's readings, then the Nunchuk's: a boxer punches with both. */
    for (hand = 0u; hand < WNET_READING_ACC; hand += 3u) {
        int8_t* const oldest = out->older + WNET_READING_ACC + hand;
        wnet_read_acc(statuses + kpad_status_bytes, out->older + hand);
        wnet_read_acc(statuses + (kpad_result > 2 ? 2u : 1u) * kpad_status_bytes, oldest);
        if (kpad_result > 3) {
            /* One more than fits: the stronger of the two oldest stays, so a
             * throw keeps its peak. */
            const int32_t before = wnet_acc_square(oldest);
            wnet_read_acc(statuses + 3u * kpad_status_bytes, oldest);
            if (wnet_acc_square(oldest) < before) wnet_read_acc(statuses + 2u * kpad_status_bytes, oldest);
        }
        if (out->dev_type != WNET_DEV_FREESTYLE) break;
        statuses += wnet_ex_offset(kpad_status_bytes) + WNET_KPAD_FS_ACC_X - WNET_KPAD_ACC_X;
    }
    for (i = 0u; i < sizeof(out->older); ++i) {
        const int32_t apart = (int32_t)out->older[i] - (int32_t)newest[i % WNET_READING_ACC];
        if (apart > WNET_STILL || apart < -WNET_STILL) out->moving = 1u;
    }
    if (!out->moving) wnet_hold_still(out);
}

static uint8_t wnet_data_format_for(uint8_t dev_type, int8_t dpd_valid) {
    if (wnet_is_motion_device(dev_type)) return WNET_FORMAT_MOTION;
    if (dev_type == WNET_DEV_FREESTYLE) return dpd_valid > 0 ? 5u : 4u;
    if (dev_type == WNET_DEV_CLASSIC) return dpd_valid > 0 ? 8u : 7u;
    return dpd_valid > 0 ? 2u : 1u;
}

static void wnet_put_device(uint8_t* kpad_status, uint32_t kpad_status_bytes, uint8_t dev, int8_t err,
                            int8_t dpd_valid) {
    if (kpad_status_bytes == WNET_KPAD_2006_BYTES) {
        wnet_put_be32(kpad_status + WNET_KPAD_DEV_TYPE, dev);
        kpad_status[WNET_KPAD_2006_WPAD_ERR] = (uint8_t)err;
        kpad_status[WNET_KPAD_2006_DPD_VALID] = (uint8_t)dpd_valid;
        return;
    }
    kpad_status[WNET_KPAD_DEV_TYPE] = dev;
    kpad_status[WNET_KPAD_WPAD_ERR] = (uint8_t)err;
    kpad_status[WNET_KPAD_DPD_VALID] = (uint8_t)dpd_valid;
    if (err == 0) kpad_status[WNET_KPAD_DATA_FORMAT] = wnet_data_format_for(dev, dpd_valid);
}

/* The five floats KPAD keeps for a Remote and for a Nunchuk: the pull on
 * each axis, its length, and how far it went from `before` (null: nothing to
 * compare with). Returns the length in 1/256 g. */
static __attribute__((noinline)) uint32_t wnet_put_acc(uint8_t* floats, const int8_t* acc, const int8_t* before) {
    const uint32_t length = wnet_isqrt32((uint32_t)wnet_acc_square(acc) * 64u);
    uint32_t i, change = 0u;
    for (i = 0u; i < 3u; ++i) {
        const int32_t step = before != 0 ? (int32_t)acc[i] - (int32_t)before[i] : 0;
        change += (uint32_t)(step * step);
        wnet_put_be32(floats + i * 4u, wnet_dequantize_acc(acc[i]));
    }
    wnet_put_be32(floats + 12u, wnet_fixed_to_float_bits((int32_t)length, 256u));
    wnet_put_be32(floats + 16u, wnet_fixed_to_float_bits((int32_t)wnet_isqrt32(change * 64u), 256u));
    return length;
}

int32_t wnet_input_to_kpad(const struct wnet_seat_input* cur, const struct wnet_seat_input* prev,
                           uint8_t* kpad_status, uint32_t kpad_status_bytes, int32_t* out_err) {
    const uint32_t acc = offsetof(struct wnet_seat_input, acc_x);
    const uint32_t fs_acc = offsetof(struct wnet_seat_input, fs_acc_x);
    uint32_t i;
    uint32_t ex;
    uint32_t prev_hold = 0u;
    uint32_t prev_cl = 0u;
    uint32_t mag256;

    if (kpad_status == 0 || kpad_status_bytes < WNET_KPAD_EX_END) {
        if (out_err != 0) *out_err = -1;
        return 0;
    }
    for (i = 0u; i + 4u <= kpad_status_bytes; i += 4u) wnet_put_be32(kpad_status + i, 0u);
    for (; i < kpad_status_bytes; ++i) kpad_status[i] = 0u;

    if (cur == 0 || cur->dev_type == WNET_DEV_NONE || cur->wpad_err != 0) {
        const int8_t err = cur != 0 ? (cur->wpad_err != 0 ? cur->wpad_err : -1) : -1;
        wnet_put_device(kpad_status, kpad_status_bytes, WNET_DEV_NONE, err, 0);
        if (out_err != 0) *out_err = (int32_t)err;
        return 0;
    }

    if (prev != 0 && (prev->dev_type == WNET_DEV_NONE || prev->wpad_err != 0)) prev = 0;
    if (prev != 0) {
        prev_hold = prev->hold;
        prev_cl = prev->cl_hold;
    }

    wnet_put_be32(kpad_status + WNET_KPAD_HOLD, (uint32_t)cur->hold);
    wnet_put_be32(kpad_status + WNET_KPAD_TRIG, (uint32_t)cur->hold & ~prev_hold);
    wnet_put_be32(kpad_status + WNET_KPAD_RELEASE, prev_hold & ~(uint32_t)cur->hold);

    mag256 = wnet_put_acc(kpad_status + WNET_KPAD_ACC_X, (const int8_t*)cur + acc,
                          prev != 0 ? (const int8_t*)prev + acc : 0);

    {
        const int16_t pos[2] = {cur->pos_x, cur->pos_y};
        for (i = 0u; i < 2u; ++i)
            wnet_put_be32(kpad_status + WNET_KPAD_POS_X + i * 4u, wnet_dequantize_pos(pos[i]));
    }

    /* Wii Play's Pose Mii turns with the bar, not gravity. Without a bar
     * keep KPAD's level default (SMNE01). Distance stays fixed at one. */
    wnet_put_tilt(kpad_status, cur->dpd_valid ? cur->tilt : 0u);
    wnet_put_be32(kpad_status + WNET_KPAD_DIST, WNET_FLOAT_ONE);

    if (mag256 > 0u) {
        /* KPAD's settled pitch uses the whole XY projection, even when
         * rolled onto an edge. Raising the remote's nose gives negative Y. */
        const uint32_t planar2 = (uint32_t)((int32_t)cur->acc_x * cur->acc_x + (int32_t)cur->acc_y * cur->acc_y);
        const uint32_t planar256 = wnet_isqrt32(planar2 * 64u);
        const int32_t vertical_x = (int32_t)(planar256 * 256u / mag256);
        const int32_t vertical_y = -(int32_t)cur->acc_z * 2048 / (int32_t)mag256;
        wnet_put_be32(kpad_status + WNET_KPAD_VERTICAL_X, wnet_fixed_to_float_bits(vertical_x, 256u));
        wnet_put_be32(kpad_status + WNET_KPAD_VERTICAL_Y, wnet_fixed_to_float_bits(vertical_y, 256u));
    } else {
        wnet_put_be32(kpad_status + WNET_KPAD_VERTICAL_X, WNET_FLOAT_ONE);
        wnet_put_be32(kpad_status + WNET_KPAD_VERTICAL_Y, 0u);
    }

    wnet_put_device(kpad_status, kpad_status_bytes, cur->dev_type, 0, cur->dpd_valid);

    ex = wnet_ex_offset(kpad_status_bytes);
    if (cur->dev_type == WNET_DEV_FREESTYLE) {
        const int8_t sticks[2] = {cur->stick_x, cur->stick_y};
        for (i = 0u; i < 2u; ++i)
            wnet_put_be32(kpad_status + ex + WNET_KPAD_FS_STICK_X + i * 4u, wnet_dequantize_stick(sticks[i]));
        wnet_put_acc(kpad_status + ex + WNET_KPAD_FS_ACC_X, (const int8_t*)cur + fs_acc,
                     prev != 0 && prev->dev_type == WNET_DEV_FREESTYLE ? (const int8_t*)prev + fs_acc : 0);
    } else if (cur->dev_type == WNET_DEV_CLASSIC) {
        wnet_put_be32(kpad_status + ex + WNET_KPAD_CL_HOLD, (uint32_t)cur->cl_hold);
        wnet_put_be32(kpad_status + ex + WNET_KPAD_CL_TRIG, (uint32_t)cur->cl_hold & ~prev_cl);
        wnet_put_be32(kpad_status + ex + WNET_KPAD_CL_RELEASE, prev_cl & ~(uint32_t)cur->cl_hold);
        {
            const int8_t sticks[4] = {cur->stick_x, cur->stick_y, cur->rstick_x, cur->rstick_y};
            const uint8_t trigs[2] = {cur->l_trig, cur->r_trig};
            for (i = 0u; i < 4u; ++i)
                wnet_put_be32(kpad_status + ex + WNET_KPAD_CL_AXES + i * 4u, wnet_dequantize_stick(sticks[i]));
            for (i = 0u; i < 2u; ++i)
                wnet_put_be32(kpad_status + ex + WNET_KPAD_CL_AXES + 16u + i * 4u,
                              wnet_dequantize_trig(trigs[i]));
        }
    }

    if (out_err != 0) *out_err = 0;
    return 1;
}

int32_t wnet_input_to_kpads(const struct wnet_seat_input* cur, const struct wnet_seat_input* prev, uint8_t* statuses,
                            uint32_t kpad_status_bytes, uint32_t count, uint32_t frame, int32_t* out_err) {
    struct wnet_seat_input reading, before;
    const int connected = prev->dev_type != WNET_DEV_NONE && prev->wpad_err == 0;
    const int same = connected && prev->dev_type == cur->dev_type;
    const uint32_t most = same && frame % 3u == 0u ? WNET_KPAD_MOST : WNET_KPAD_READINGS;
    uint32_t at;
    int32_t result = 0;
    if (count > most) count = most;
    if (cur->dev_type == WNET_DEV_NONE || cur->wpad_err != 0) count = 1u;
    wnet_copy_seat(&before, prev);
    /* The SDK works the buttons out once a call and copies them into every
     * reading it hands over, so all of them show the same press. Wii Sports
     * baseball goes through the readings and ends on the second newest: with
     * the press in the newest alone, A did nothing on its "VS." screen. */
    for (at = count; at-- > 0u;) {
        /* The fourth is the update before's newest reading once more, so the
         * three shared ones and their speed stay as they are without it. */
        wnet_copy_seat(&reading, at == WNET_KPAD_READINGS ? prev : cur);
        reading.hold = cur->hold;
        reading.cl_hold = cur->cl_hold;
        if (cur->moving && at - 1u < WNET_KPAD_READINGS - 1u)
            (void)wnet_copy_fields(&reading.acc_x, cur->older + (at - 1u) * WNET_READING_ACC, WNET_READING_ACC);
        result = wnet_input_to_kpad(&reading, &before, statuses + at * kpad_status_bytes, kpad_status_bytes, out_err);
        /* The next reading's speed is from this one, its buttons from the update before. */
        wnet_copy_seat(&before, &reading);
        before.hold = connected ? prev->hold : 0u;
        before.cl_hold = connected ? prev->cl_hold : 0u;
    }
    return result > 0 ? (int32_t)count : 0;
}

static uint32_t wnet_seat_mask_range(uint32_t start, uint32_t count) {
    return ((1u << count) - 1u) << start;
}

static void wnet_init_rest_seat(struct wnet_seat_input* s) {
    wnet_zero(s, sizeof(*s));
    s->dev_type = WNET_DEV_NONE;
    s->wpad_err = -1;
}

static uint32_t wnet_total_mask(const struct wnet_sync* s) {
    return wnet_seat_mask_range(0u, s->map.total_players);
}

static uint32_t wnet_local_mask(const struct wnet_sync* s) {
    return wnet_seat_mask_range(s->map.local_start, s->map.local_count);
}

static uint32_t wnet_delay_seed(const struct wnet_sync* s) {
    return s->delay > 0u ? (uint32_t)s->delay - 1u : WNET_NO_FRAME;
}

static void wnet_peer_seed(struct wnet_peer* p, uint32_t mask, uint32_t seed) {
    p->seat_mask = (uint8_t)mask;
    p->active = 1u;
    p->pad[0] = 0u;
    p->pad[1] = 0u;
    p->ack_frame = seed;
    p->recv_frame = seed;
    p->last_sent_frame = seed;
}

void wnet_sync_init(struct wnet_sync* s, const struct wnet_seat_map* map, uint32_t delay,
                    uint32_t max_batch, uint32_t flags) {
    uint32_t i, seat, seed, remote;
    wnet_zero(s, sizeof(*s));
    s->map = *map;
    if (delay > WNET_MAX_DELAY) delay = WNET_MAX_DELAY;
    if (max_batch < 1u) max_batch = 1u;
    if (max_batch > WNET_MAX_BATCH) max_batch = WNET_MAX_BATCH;
    s->delay = (uint8_t)delay;
    s->max_batch = (uint8_t)max_batch;
    s->flags = (uint8_t)flags;
    seed = wnet_delay_seed(s);
    s->latest_local_frame = seed;
    s->last_sent_frame = seed;
    s->remote_recv_frame = seed;
    for (seat = 0u; seat < WNET_MAX_SEATS; ++seat) s->seat_recv[seat] = seed;
    remote = wnet_total_mask(s) & ~wnet_local_mask(s);
    if (remote != 0u) {
        wnet_peer_seed(&s->peers[0], remote, seed);
        s->peer_count = 1u;
    }

    for (i = 0u; i < WNET_RING_FRAMES; ++i) {
        struct wnet_frame_slot* sl = &s->ring[i];
        sl->frame = WNET_NO_FRAME;
        for (seat = 0u; seat < WNET_MAX_SEATS; ++seat) wnet_init_rest_seat(&sl->seats[seat]);
    }
    /* Seed startup frames 0..delay-1 deterministically on both consoles. */
    for (i = 0u; i < delay; ++i) {
        struct wnet_frame_slot* sl = &s->ring[i & (WNET_RING_FRAMES - 1u)];
        sl->frame = i;
        sl->local_ready = 1u;
        sl->remote_ready = 1u;
        /* Some games stop calling KPADRead when every probe reports disconnected.
         * Keep assigned seats neutral until their first delayed samples arrive. */
        for (seat = 0u; seat < map->total_players && seat < WNET_MAX_SEATS; ++seat) {
            sl->seats[seat].dev_type = WNET_DEV_CORE;
            sl->seats[seat].wpad_err = 0;
            sl->seats[seat].acc_y = -32;
        }
    }
}

int wnet_sync_set_peers(struct wnet_sync* s, const uint8_t seat_masks[WNET_MAX_PEERS], uint32_t count) {
    uint32_t i, union_mask = 0u;
    uint32_t remote;
    if (s == 0 || seat_masks == 0 || count == 0u || count > WNET_MAX_PEERS) return 0;
    remote = wnet_total_mask(s) & ~wnet_local_mask(s);
    for (i = 0u; i < count; ++i) {
        const uint32_t mask = (uint32_t)seat_masks[i] & 0x0Fu;
        if (mask == 0u || seat_masks[i] > 0x0Fu || (mask & ~remote) != 0u || (union_mask & mask) != 0u) return 0;
        union_mask |= mask;
    }
    if (union_mask != remote) return 0;
    for (i = 0u; i < WNET_MAX_PEERS; ++i) wnet_peer_seed(&s->peers[i], 0u, WNET_NO_FRAME);
    s->peer_count = 0u;
    for (i = 0u; i < count; ++i) {
        wnet_peer_seed(&s->peers[i], seat_masks[i], wnet_delay_seed(s));
        ++s->peer_count;
    }
    s->remote_recv_frame = s->peers[0].recv_frame;
    s->last_sent_frame = s->peers[0].last_sent_frame;
    return 1;
}

static uint8_t seat_diff_mask(const struct wnet_seat_input* cur, const struct wnet_seat_input* prev);

/* What differs in a seat's input and Motion Plus reading at `frame`, which is
 * in the ring, from the ones given. */
static __attribute__((noinline)) uint8_t wnet_seat_changes(const struct wnet_sync* s, uint32_t frame, uint32_t seat,
                                                           const struct wnet_seat_input* prev,
                                                           const struct wnet_motion* prev_motion) {
    const struct wnet_motion* const motion = wnet_motion_row(s, frame);
    const uint8_t mask = seat_diff_mask(&s->ring[frame & (WNET_RING_FRAMES - 1u)].seats[seat], prev);
    return motion != 0 && !wnet_motion_equal(&motion[seat], prev_motion) ? mask | WNET_CH_MOTION : mask;
}

int wnet_sync_record_local(struct wnet_sync* s, uint32_t target_frame,
                           const struct wnet_seat_input local_inputs[WNET_MAX_SEATS], uint32_t reads_completed) {
    struct wnet_frame_slot* sl;
    struct wnet_motion* motion;
    uint32_t i;
    if (s == 0) return 0;
    motion = wnet_motion_row(s, target_frame);
    sl = &s->ring[target_frame & (WNET_RING_FRAMES - 1u)];
    if (sl->frame != target_frame) {
        /* Clear stale slot fields when wrapping ring. */
        uint32_t k;
        sl->frame = target_frame;
        sl->local_ready = 0u;
        sl->remote_ready = 0u;
        sl->local_reads = 0u;
        sl->remote_reads = 0xFFFFFFFFu;
        for (k = 0u; k < WNET_MAX_SEATS; ++k) wnet_init_rest_seat(&sl->seats[k]);
        if (motion != 0) wnet_zero(motion, sizeof(*motion) * WNET_MAX_SEATS);
    }
    sl->local_reads = reads_completed;
    sl->local_ready = 1u;
    for (i = 0u; i < s->map.local_count; ++i) {
        const uint32_t seat = s->map.local_start + i;
        /* Every reading goes out every frame. Sending the pointer or the
         * accelerometer every other one saved under 1 KB/s and cost more: a
         * pointer at 30 steps a second, and shakes that never counted (New
         * Super Mario Bros. Wii wants the up-down reading to change by 0.28 g
         * or more four frames running). */
        wnet_copy_seat(&sl->seats[seat], &local_inputs[i]);
        if (motion != 0) wnet_copy_motion(&motion[seat], &s->motion_local[i]);
        s->seat_recv[seat] = target_frame;
    }
    if (s->peer_count == 0u) {
        /* Only watchers: no other console's input or reads to wait for. */
        sl->remote_ready = 1u;
        sl->remote_reads = reads_completed;
    }
    if (s->latest_local_frame == WNET_NO_FRAME || target_frame > s->latest_local_frame)
        s->latest_local_frame = target_frame;
    return 1;
}

const struct wnet_frame_slot* wnet_sync_get_slot(const struct wnet_sync* s, uint32_t frame) {
    const struct wnet_frame_slot* sl;
    if (frame == WNET_NO_FRAME) return 0;
    sl = &s->ring[frame & (WNET_RING_FRAMES - 1u)];
    return sl->frame == frame ? sl : 0;
}

int wnet_sync_frame_ready(const struct wnet_sync* s, uint32_t frame) {
    const struct wnet_frame_slot* sl = wnet_sync_get_slot(s, frame);
    if (sl == 0) return 0;
    return sl->local_ready != 0u && sl->remote_ready != 0u;
}

int wnet_sync_should_send(const struct wnet_sync* s, uint32_t target_frame, int has_ckpt) {
    uint32_t pending;
    const struct wnet_frame_slot* cur;
    const struct wnet_frame_slot* prev;
    uint32_t i;
    if (s->latest_local_frame == WNET_NO_FRAME) return 0;
    if ((s->flags & WNET_FLAG_LOW_BW) == 0u || has_ckpt) return 1;
    if (s->last_sent_frame == WNET_NO_FRAME || target_frame <= s->delay) return 1;
    if (target_frame <= s->last_sent_frame) return 0;
    pending = target_frame - s->last_sent_frame;
    if (pending >= s->max_batch) return 1;

    /* Flush immediately on input change (preserves minimum delay latency on presses).
     * Background disc read counts ride in the batched packet so audio streaming does
     * not raise the idle packet rate. */
    cur = wnet_sync_get_slot(s, target_frame);
    prev = wnet_sync_get_slot(s, target_frame - 1u);
    if (cur == 0 || prev == 0) return 1;
    {
        /* A host relaying other guests' inputs flushes when any seat it
         * carries changes, not only its own controllers. */
        const uint32_t mask = (s->map.role == WNET_ROLE_HOST && s->peer_count > 1u)
                                  ? wnet_total_mask(s)
                                  : wnet_local_mask(s);
        const struct wnet_motion* const before = wnet_motion_row(s, target_frame - 1u);
        for (i = 0u; i < WNET_MAX_SEATS; ++i) {
            if ((mask & (1u << i)) != 0u &&
                wnet_seat_changes(s, target_frame, i, &prev->seats[i], before != 0 ? before + i : 0) != 0u)
                return 1;
        }
    }
    return 0;
}

/* Whether two seats differ in the byte fields from `from` up to `to`. */
static __attribute__((noinline)) int wnet_bytes_differ(const struct wnet_seat_input* a, const struct wnet_seat_input* b,
                                                       uint32_t from, uint32_t to) {
    for (; from < to; ++from)
        if (((const uint8_t*)a)[from] != ((const uint8_t*)b)[from]) return 1;
    return 0;
}

static uint8_t seat_diff_mask(const struct wnet_seat_input* cur, const struct wnet_seat_input* prev) {
    const uint32_t acc = offsetof(struct wnet_seat_input, acc_x);
    uint8_t m = cur->moving ? WNET_CH_OLDER : 0u;
    if (cur->hold != prev->hold) m |= WNET_CH_BTN;
    if (cur->music != prev->music) m |= WNET_CH_MUSIC;
    if (cur->tilt != prev->tilt && cur->dpd_valid) m |= WNET_CH_TILT;
    if (cur->pos_x != prev->pos_x || cur->pos_y != prev->pos_y || cur->dpd_valid != prev->dpd_valid)
        m |= WNET_CH_POS;
    if (wnet_bytes_differ(cur, prev, acc, acc + WNET_READING_ACC)) m |= WNET_CH_ACC;
    /* Sticks, triggers, the device and its error; what a device doesn't have is zero. */
    if (cur->cl_hold != prev->cl_hold || wnet_bytes_differ(cur, prev, offsetof(struct wnet_seat_input, stick_x),
                                                           offsetof(struct wnet_seat_input, dpd_valid)))
        m |= WNET_CH_EXT;
    return m;
}

/* How much of a reading's acceleration is sent: the Nunchuk's half only with
 * a Nunchuk. The extension goes before it, so the reader knows. */
static uint32_t wnet_acc_used(const struct wnet_seat_input* seat) {
    return seat->dev_type == WNET_DEV_FREESTYLE ? WNET_READING_ACC : 3u;
}

/* What the accelerations `mask` names take in a packet: the newest reading,
 * and the two before it. */
static uint32_t wnet_acc_bytes(uint8_t mask, uint32_t used) {
    return ((mask & WNET_CH_ACC) ? used : 0u) + ((mask & WNET_CH_OLDER) ? 2u * used : 0u);
}

/* What a device adds to a seat in a packet: a Nunchuk's stick, or a Classic
 * Controller's buttons, sticks and triggers. */
static uint32_t wnet_ext_bytes(uint8_t dev_type) {
    if (dev_type == WNET_DEV_FREESTYLE) return 2u;
    return dev_type == WNET_DEV_CLASSIC ? 8u : 0u;
}

static size_t encode_seat_delta(uint8_t* out, size_t at, size_t cap, uint8_t mask, const struct wnet_seat_input* c,
                                const struct wnet_motion* motion) {
    if (at >= cap) return cap + 1u;
    out[at++] = mask;
    if (mask & WNET_CH_MUSIC) {
        if (at + 4u > cap) return cap + 1u;
        wnet_put_be32(out + at, c->music);
        at += 4u;
    }
    if (mask & WNET_CH_BTN) {
        if (at + 2u > cap) return cap + 1u;
        wnet_put_be16(out + at, c->hold);
        at += 2u;
    }
    if (mask & WNET_CH_POS) {
        /* Pack dpd_valid (2 bits) + signed 10-bit x + signed 10-bit y into 3 bytes (24 bits). */
        const uint32_t ux = (uint32_t)(c->pos_x & 0x3FF);
        const uint32_t uy = (uint32_t)(c->pos_y & 0x3FF);
        const uint32_t ud = (uint32_t)(c->dpd_valid & 0x3);
        const uint32_t packed = (ud << 20) | (ux << 10) | uy;
        if (at + 3u > cap) return cap + 1u;
        out[at++] = (uint8_t)(packed >> 16);
        out[at++] = (uint8_t)(packed >> 8);
        out[at++] = (uint8_t)packed;
    }
    if (mask & WNET_CH_TILT) {
        if (at >= cap) return cap + 1u;
        out[at++] = c->tilt;
    }
    if (mask & WNET_CH_EXT) {
        uint32_t ext = wnet_ext_bytes(c->dev_type);
        if (at + 2u + ext > cap) return cap + 1u;
        out[at++] = c->dev_type;
        out[at++] = (uint8_t)c->wpad_err;
        if (c->dev_type == WNET_DEV_CLASSIC) {
            wnet_put_be16(out + at, c->cl_hold);
            at += 2u;
            ext -= 2u;
        }
        at += wnet_copy_fields(out + at, (const uint8_t*)c + offsetof(struct wnet_seat_input, stick_x), ext);
    }
    if (mask & (WNET_CH_ACC | WNET_CH_OLDER)) {
        const uint32_t used = wnet_acc_used(c);
        if (at + wnet_acc_bytes(mask, used) > cap) return cap + 1u;
        if (mask & WNET_CH_ACC)
            at += wnet_copy_fields(out + at, (const uint8_t*)c + offsetof(struct wnet_seat_input, acc_x), used);
        if (mask & WNET_CH_OLDER) {
            at += wnet_copy_fields(out + at, c->older, used);
            at += wnet_copy_fields(out + at, c->older + WNET_READING_ACC, used);
        }
    }
    if (mask & WNET_CH_MOTION) {
        uint32_t i;
        if (at + WNET_MOTION_WIRE_BYTES > cap) return cap + 1u;
        out[at++] = motion->mode;
        for (i = 0u; i < WNET_MOTION_VALUES; ++i, at += 2u) wnet_put_be16(out + at, (uint16_t)motion->value[i]);
    }
    return at;
}

/* Both sticks and the two triggers, read and cleared in one go: the build
 * stops here if they ever stop lying in the wire's order, a byte each. */
#define WNET_STICKS_AT offsetof(struct wnet_seat_input, stick_x)
#define WNET_STICK_IS(field, place)                                  \
    (offsetof(struct wnet_seat_input, field) == WNET_STICKS_AT + (place) && \
     sizeof(((struct wnet_seat_input*)0)->field) == 1u)
typedef char wnet_sticks_layout[(WNET_STICK_IS(stick_x, 0u) && WNET_STICK_IS(stick_y, 1u) &&
                                 WNET_STICK_IS(rstick_x, 2u) && WNET_STICK_IS(rstick_y, 3u) &&
                                 WNET_STICK_IS(l_trig, 4u) && WNET_STICK_IS(r_trig, 5u)) ? 1 : -1];

/* `motion` is null for a game without Motion Plus: a packet with a reading
 * then comes from a console that found more in the game than this one. */
static size_t decode_seat_delta(const uint8_t* in, size_t at, size_t len, struct wnet_seat_input* c,
                                struct wnet_motion* motion) {
    uint8_t mask;
    if (at >= len) return len + 1u;
    mask = in[at++];
    if ((mask & WNET_CH_MOTION) != 0u && motion == 0) return len + 1u;
    if (mask & WNET_CH_MUSIC) {
        if (at + 4u > len) return len + 1u;
        c->music = wnet_be32(in + at);
        at += 4u;
    }
    if (mask & WNET_CH_BTN) {
        if (at + 2u > len) return len + 1u;
        c->hold = wnet_be16(in + at);
        at += 2u;
    }
    if (mask & WNET_CH_POS) {
        uint32_t packed;
        if (at + 3u > len) return len + 1u;
        packed = ((uint32_t)in[at] << 16) | ((uint32_t)in[at + 1u] << 8) | (uint32_t)in[at + 2u];
        at += 3u;
        c->dpd_valid = (int8_t)((packed >> 20) & 0x3u);
        if (c->dpd_valid > 2) return len + 1u;
        if (!c->dpd_valid) c->tilt = 0u;
        /* Ten signed bits each: moved to the word's top, then back down with
         * their sign, which is smaller in the game than testing for it. */
        c->pos_x = (int16_t)((int32_t)(packed << 12) >> 22);
        c->pos_y = (int16_t)((int32_t)(packed << 22) >> 22);
    }
    if (mask & WNET_CH_TILT) {
        if (at >= len || !c->dpd_valid) return len + 1u;
        c->tilt = in[at++];
    }
    if (mask & WNET_CH_EXT) {
        uint8_t* const sticks = (uint8_t*)c + offsetof(struct wnet_seat_input, stick_x);
        uint32_t ext;
        if (at + 2u > len) return len + 1u;
        c->dev_type = in[at++];
        c->wpad_err = (int8_t)in[at++];
        if (!wnet_known_device(c->dev_type, c->wpad_err)) return len + 1u;
        ext = wnet_ext_bytes(c->dev_type);
        if (at + ext > len) return len + 1u;
        /* An extension change carries a complete replacement, not just
         * the fields the new device happens to use: both sticks and the
         * triggers, which lie one after another as they do on the wire. */
        c->cl_hold = 0;
        wnet_zero(sticks, offsetof(struct wnet_seat_input, dev_type) - offsetof(struct wnet_seat_input, stick_x));
        if (c->dev_type != WNET_DEV_FREESTYLE) wnet_zero((uint8_t*)c + offsetof(struct wnet_seat_input, fs_acc_x), 3u);
        if (c->dev_type == WNET_DEV_CLASSIC) {
            c->cl_hold = wnet_be16(in + at);
            at += 2u;
            ext -= 2u;
        }
        at += wnet_copy_fields(sticks, in + at, ext);
    }
    if (mask & (WNET_CH_ACC | WNET_CH_OLDER)) {
        const uint32_t used = wnet_acc_used(c);
        if (at + wnet_acc_bytes(mask, used) > len) return len + 1u;
        if (mask & WNET_CH_ACC)
            at += wnet_copy_fields((uint8_t*)c + offsetof(struct wnet_seat_input, acc_x), in + at, used);
        if (mask & WNET_CH_OLDER) {
            at += wnet_copy_fields(c->older, in + at, used);
            at += wnet_copy_fields(c->older + WNET_READING_ACC, in + at, used);
            c->moving = 1u;
        }
    }
    if (mask & WNET_CH_MOTION) {
        uint32_t i;
        if (at + WNET_MOTION_WIRE_BYTES > len) return len + 1u;
        motion->mode = in[at++];
        for (i = 0u; i < WNET_MOTION_VALUES; ++i, at += 2u) motion->value[i] = (int16_t)wnet_be16(in + at);
    }
    return at;
}

static uint32_t wnet_encode_reads(const struct wnet_frame_slot* sl, int all_reads) {
    return all_reads ? wnet_agreed_reads(sl->local_reads, sl->remote_reads) : sl->local_reads;
}

static size_t wnet_encode_common(const struct wnet_sync* s, uint32_t base, uint32_t seat_mask,
                                 uint32_t ack_field, uint8_t* out, size_t cap,
                                 const struct wnet_ckpt* ckpt, uint32_t mode) {
    const int is_watch = (mode & 2u) != 0u;
    const int stop_flag = (mode & 1u) != 0u;
    const int all_reads = is_watch || (s->map.role == WNET_ROLE_HOST && s->peer_count > 1u);
    uint32_t max_frame = is_watch ? ack_field : 0u;
    uint32_t count, f, i, selected, sel_count = 0u, start = 0u, seat, avail;
    uint8_t sel[WNET_MAX_SEATS];
    uint8_t pkt_flags = 0u;
    size_t at = 16u;
    struct wnet_seat_input prev_seats[WNET_MAX_SEATS];
    struct wnet_motion prev_motion[WNET_MAX_SEATS];
    uint32_t prev_reads = 0u;
    int contiguous;

    wnet_zero(prev_motion, sizeof(prev_motion));

    selected = seat_mask & wnet_total_mask(s);
    avail = WNET_NO_FRAME;
    for (seat = 0u; seat < WNET_MAX_SEATS; ++seat) {
        if ((selected & (1u << seat)) != 0u) {
            if (sel_count == 0u) start = seat;
            sel[sel_count++] = (uint8_t)seat;
        }
        /* A relay's read word includes the recipient too. Wait for it
         * before encoding, or a late arrival changes the delta baseline. */
        if (!is_watch && ((selected & (1u << seat)) || (all_reads && seat < s->map.total_players))) {
            const uint32_t got = s->seat_recv[seat];
            if (got == WNET_NO_FRAME) return 0u;
            if (avail == WNET_NO_FRAME || got < avail) avail = got;
        }
    }
    if (sel_count == 0u) return 0u;
    if (!is_watch) {
        max_frame = avail;
        if (base > max_frame) base = max_frame;
        if (max_frame - base + 1u > WNET_RING_FRAMES - 1u) {
            base = max_frame - (WNET_RING_FRAMES - 2u);
        }
    }
    contiguous = selected == wnet_seat_mask_range(start, sel_count);
    count = (base > max_frame) ? 0u : (max_frame - base + 1u);
    if (count > WNET_MAX_BATCH + 8u) count = WNET_MAX_BATCH + 8u;

    if (ckpt != 0) pkt_flags |= WNET_PKT_CKPT;
    if (ckpt) pkt_flags |= (uint8_t)ckpt->change;
    if (stop_flag) pkt_flags |= WNET_PKT_STOP;
    if (!contiguous) pkt_flags |= WNET_PKT_SEAT_MASK;

    wnet_put_be32(out + 0u, WNET_MAGIC_INPUT);
    wnet_put_be32(out + 4u, ack_field);
    wnet_put_be32(out + 8u, base);
    out[12] = pkt_flags;
    if (contiguous) {
        out[13] = (uint8_t)start;
        out[14] = (uint8_t)sel_count;
    } else {
        out[13] = (uint8_t)selected;
        out[14] = 0u;
    }
    out[15] = (uint8_t)count;

    if (pkt_flags & WNET_PKT_CKPT) {
        if (at + 8u + WNET_CKPT_WORDS * 4u > cap) return 0u;
        wnet_put_be32(out + at, ckpt->frame);
        at += 4u;
        wnet_put_be32(out + at, ckpt->digest);
        at += 4u;
        for (i = 0u; i < WNET_CKPT_WORDS; ++i) {
            wnet_put_be32(out + at, ckpt->words[i]);
            at += 4u;
        }
    }

    /* Reference baseline: slot (base - 1), which the peer has already acked, or rest before 0. */
    if (count == 0u) {
        out[15] = 0u;
        return at;
    }
    if (base > 0u) {
        const struct wnet_frame_slot* ref = wnet_sync_get_slot(s, base - 1u);
        const int ref_ok = ref != 0 &&
                           (is_watch ? (ref->local_ready != 0u && ref->remote_ready != 0u)
                                     : (ref->local_ready != 0u));
        if (ref_ok) {
            prev_reads = wnet_encode_reads(ref, all_reads);
            for (i = 0u; i < sel_count; ++i) {
                wnet_copy_seat(&prev_seats[i], &ref->seats[sel[i]]);
                if (s->motion != 0) wnet_copy_motion(&prev_motion[i], &wnet_motion_row(s, base - 1u)[sel[i]]);
            }
        } else {
            if (is_watch) return 0u;
            for (i = 0u; i < sel_count; ++i) wnet_init_rest_seat(&prev_seats[i]);
        }
    } else {
        for (i = 0u; i < sel_count; ++i) wnet_init_rest_seat(&prev_seats[i]);
    }

    /* Frames that don't fit wait for the next packet: the peer acks what
     * arrived and the next packet starts after it. Giving up on the whole
     * packet instead would send nothing, ack nothing and stall both sides
     * once enough unacked frames piled up. */
    f = 0u;
    while (f < count) {
        const struct wnet_frame_slot* sl = wnet_sync_get_slot(s, base + f);
        const struct wnet_motion* const motion = wnet_motion_row(s, base + f);
        const size_t frame_at = at; /* where this frame's bytes start */
        int full = 0;
        uint32_t changed_seats = 0u;
        uint8_t changes[WNET_MAX_SEATS];
        uint32_t cur_reads;
        int reads_changed;
        if (sl == 0 || sl->local_ready == 0u || (is_watch && sl->remote_ready == 0u)) {
            if (is_watch) break;
            return 0u;
        }
        cur_reads = wnet_encode_reads(sl, all_reads);
        reads_changed = cur_reads != prev_reads;
        for (i = 0u; i < sel_count; ++i) {
            changes[i] = wnet_seat_changes(s, base + f, sel[i], &prev_seats[i], &prev_motion[i]);
            if (changes[i] != 0u) changed_seats |= 1u << i;
        }

        if (!is_watch && (s->flags & WNET_FLAG_LOW_BW) != 0u && changed_seats == 0u && !reads_changed) {
            uint32_t run = 1u;
            while (f + run < count && run < 64u) {
                const struct wnet_frame_slot* nx = wnet_sync_get_slot(s, base + f + run);
                uint32_t diff = 0u;
                if (nx == 0 || nx->local_ready == 0u) break;
                if (wnet_encode_reads(nx, all_reads) != prev_reads) break;
                for (i = 0u; i < sel_count; ++i) {
                    diff |= wnet_seat_changes(s, base + f + run, sel[i], &prev_seats[i], &prev_motion[i]);
                }
                if (diff) break;
                ++run;
            }
            if (at + 1u > cap) break;
            out[at++] = (uint8_t)(WNET_HDR_IDLE | (run - 1u));
            f += run;
        } else {
            uint8_t hdr = (uint8_t)(changed_seats & 0x0Fu);
            if (reads_changed) hdr |= WNET_HDR_READS;
            if (at + 1u + (reads_changed ? 4u : 0u) > cap) break;
            out[at++] = hdr;
            if (reads_changed) {
                wnet_put_be32(out + at, cur_reads);
                at += 4u;
                prev_reads = cur_reads;
            }
            for (i = 0u; i < sel_count; ++i) {
                if ((changed_seats & (1u << i)) != 0u) {
                    const struct wnet_seat_input* c = &sl->seats[sel[i]];
                    at = encode_seat_delta(out, at, cap, changes[i], c, motion != 0 ? motion + sel[i] : 0);
                    if (at > cap) {
                        full = 1;
                        break;
                    }
                    wnet_copy_seat(&prev_seats[i], c);
                    if (motion != 0) wnet_copy_motion(&prev_motion[i], &motion[sel[i]]);
                }
            }
            if (full) {
                at = frame_at;
                break;
            }
            ++f;
        }
    }

    if (f == 0u) return 0u;
    out[15] = (uint8_t)f;
    return at;
}

size_t wnet_encode_packet_peer(struct wnet_sync* s, uint32_t peer_index, uint8_t* out, size_t cap,
                               const struct wnet_ckpt* ckpt, int stop_flag) {
    uint32_t send_mask, base;
    size_t at;
    struct wnet_peer* peer;
    if (cap < 16u || peer_index >= s->peer_count) return 0u;
    peer = &s->peers[peer_index];
    if (!peer->active) return 0u;
    send_mask = wnet_total_mask(s) & ~(uint32_t)peer->seat_mask;
    if (send_mask == 0u) return 0u;
    base = (peer->ack_frame == WNET_NO_FRAME) ? 0u : (peer->ack_frame + 1u);
    at = wnet_encode_common(s, base, send_mask, peer->recv_frame, out, cap, ckpt,
                            stop_flag ? 1u : 0u);
    if (at == 0u) return 0u;
    peer->last_sent_frame = wnet_be32(out + 8u) + out[15] - 1u;
    if (peer_index == 0u) s->last_sent_frame = peer->last_sent_frame;
    return at;
}

/* Stores one decoded frame of one peer's seats. Frames already received
 * are skipped: a late or repeated packet carries nothing new, and its
 * oldest frames' ring slots may by now hold frames 64 newer, whose
 * local input rewriting them would erase. */
static void wnet_store_remote_frame(struct wnet_sync* s, uint32_t peer_index, struct wnet_peer* peer,
                                    uint32_t frame, uint32_t reads, const struct wnet_seat_input* seats,
                                    const struct wnet_motion* motion, const uint8_t* sel, uint32_t sel_count) {
    struct wnet_frame_slot* sl;
    struct wnet_motion* const row = wnet_motion_row(s, frame);
    uint32_t i;
    if (peer->recv_frame != WNET_NO_FRAME && frame <= peer->recv_frame) return;
    sl = &s->ring[frame & (WNET_RING_FRAMES - 1u)];
    if (sl->frame != frame) {
        sl->frame = frame;
        sl->local_ready = 0u;
        sl->remote_ready = 0u;
        sl->local_reads = 0u;
        sl->remote_reads = 0xFFFFFFFFu;
        if (row != 0) wnet_zero(row, sizeof(*row) * WNET_MAX_SEATS);
    }
    sl->peer_reads[peer_index] = reads;
    sl->remote_reads = wnet_agreed_reads(sl->remote_reads, reads);
    for (i = 0u; i < sel_count; ++i) {
        wnet_copy_seat(&sl->seats[sel[i]], &seats[i]);
        if (row != 0) wnet_copy_motion(&row[sel[i]], &motion[i]);
    }
    if (s->map.role == WNET_ROLE_WATCH) {
        sl->local_ready = 1u;
        sl->local_reads = reads;
    }
}

static int decode_packet(struct wnet_sync* s, uint32_t peer_index, const uint8_t* in, size_t len,
                         struct wnet_rx_info* info, int apply) {
    uint32_t ack_frame, base, f, i, packet_mask, sel_count = 0u;
    uint8_t pkt_flags, count, sel[WNET_MAX_SEATS];
    size_t at = 16u;
    struct wnet_seat_input cur_seats[WNET_MAX_SEATS];
    struct wnet_motion cur_motion[WNET_MAX_SEATS];
    uint32_t cur_reads = 0u;
    struct wnet_peer* peer;

    if (len < 16u || peer_index >= s->peer_count) return 0;
    if (wnet_be32(in + 0u) != WNET_MAGIC_INPUT) return 0;
    pkt_flags = in[12];
    count = in[15];
    if (pkt_flags & WNET_PKT_WATCH_ACK) return 0;
    if (pkt_flags & WNET_PKT_SEAT_MASK) {
        if (in[14] != 0u) return 0;
        packet_mask = (uint32_t)in[13] & 0x0Fu;
        if (packet_mask == 0u || in[13] != (uint8_t)packet_mask) return 0;
    } else {
        const uint32_t start = in[13];
        const uint32_t pcount = in[14];
        if (pcount == 0u || start + pcount > s->map.total_players) return 0;
        packet_mask = wnet_seat_mask_range(start, pcount);
    }
    peer = &s->peers[peer_index];
    if (!peer->active || packet_mask != (uint32_t)peer->seat_mask) return 0;
    for (i = 0u; i < WNET_MAX_SEATS; ++i) {
        if ((packet_mask & (1u << i)) != 0u) sel[sel_count++] = (uint8_t)i;
    }

    wnet_zero(info, sizeof(*info));
    ack_frame = wnet_be32(in + 4u);
    base = wnet_be32(in + 8u);

    if (count > WNET_MAX_BATCH + 8u || base > WNET_NO_FRAME - count) return 0;
    if (count == 0u && (s->map.role != WNET_ROLE_WATCH || (pkt_flags & WNET_PKT_STOP) == 0u)) return 0;

    if (pkt_flags & WNET_PKT_CKPT) {
        if (at + 8u + WNET_CKPT_WORDS * 4u > len) return 0;
        info->ckpt_valid = 1u;
        info->ckpt.change = pkt_flags & WNET_PKT_VOTE;
        info->ckpt.frame = wnet_be32(in + at);
        at += 4u;
        info->ckpt.digest = wnet_be32(in + at);
        at += 4u;
        for (i = 0u; i < WNET_CKPT_WORDS; ++i) {
            info->ckpt.words[i] = wnet_be32(in + at);
            at += 4u;
        }
    }
    info->stop_requested = (pkt_flags & WNET_PKT_STOP) ? 1u : 0u;

    if (count == 0u) {
        if (!apply) return at == len;
        return 1;
    }

    if (apply && ack_frame != WNET_NO_FRAME &&
        (peer->ack_frame == WNET_NO_FRAME || ack_frame > peer->ack_frame)) {
        peer->ack_frame = ack_frame;
    }

    wnet_zero(cur_motion, sizeof(cur_motion));
    /* Establish reference baseline from (base - 1). */
    if (base > 0u) {
        const struct wnet_frame_slot* ref = wnet_sync_get_slot(s, base - 1u);
        const int ref_ok = ref != 0 && peer->recv_frame != WNET_NO_FRAME && base - 1u <= peer->recv_frame;
        if (!ref_ok) {
            /* Do not apply if base exceeds contiguous received frames + 1. */
            if (peer->recv_frame == WNET_NO_FRAME || base > peer->recv_frame + 1u) return 0;
            for (i = 0u; i < sel_count; ++i) wnet_init_rest_seat(&cur_seats[i]);
        } else {
            cur_reads = ref->peer_reads[peer_index];
            for (i = 0u; i < sel_count; ++i) {
                wnet_copy_seat(&cur_seats[i], &ref->seats[sel[i]]);
                if (s->motion != 0) wnet_copy_motion(&cur_motion[i], &wnet_motion_row(s, base - 1u)[sel[i]]);
            }
        }
    } else {
        for (i = 0u; i < sel_count; ++i) wnet_init_rest_seat(&cur_seats[i]);
    }

    f = 0u;
    while (f < count) {
        uint8_t hdr;
        if (at >= len) return 0;
        hdr = in[at++];
        for (i = 0u; i < sel_count; ++i) wnet_hold_still(&cur_seats[i]);
        if (hdr & WNET_HDR_IDLE) {
            const uint32_t run = (uint32_t)(hdr & 0x3Fu) + 1u;
            uint32_t r;
            if (f + run > count) return 0;
            if (apply) {
                for (r = 0u; r < run; ++r)
                    wnet_store_remote_frame(s, peer_index, peer, base + f + r, cur_reads, cur_seats, cur_motion, sel,
                                            sel_count);
            }
            f += run;
        } else {
            if (hdr & WNET_HDR_READS) {
                if (at + 4u > len) return 0;
                cur_reads = wnet_be32(in + at);
                at += 4u;
            }
            for (i = 0u; i < sel_count; ++i) {
                if ((hdr & (1u << i)) != 0u) {
                    at = decode_seat_delta(in, at, len, &cur_seats[i], s->motion != 0 ? &cur_motion[i] : 0);
                    if (at > len) return 0;
                }
            }
            if (apply)
                wnet_store_remote_frame(s, peer_index, peer, base + f, cur_reads, cur_seats, cur_motion, sel, sel_count);
            ++f;
        }
    }

    if (!apply) return at == len;
    {
        const uint32_t old_recv = peer->recv_frame;
        const uint32_t end = base + count - 1u;
        if (old_recv == WNET_NO_FRAME || end > old_recv) {
            const uint32_t remote_mask = wnet_total_mask(s) & ~wnet_local_mask(s);
            uint32_t ready_to = end, seat, check, limit;
            peer->recv_frame = end;
            for (seat = 0u; seat < WNET_MAX_SEATS; ++seat) {
                if ((peer->seat_mask & (1u << seat)) != 0u) s->seat_recv[seat] = end;
                if ((remote_mask & (1u << seat)) != 0u) {
                    const uint32_t got = s->seat_recv[seat];
                    if (got == WNET_NO_FRAME) {
                        ready_to = WNET_NO_FRAME;
                        break;
                    }
                    if (got < ready_to) ready_to = got;
                }
            }
            check = old_recv + 1u;
            if (ready_to != WNET_NO_FRAME && ready_to >= check) {
                limit = ready_to < end ? ready_to : end;
                for (;;) {
                    struct wnet_frame_slot* sl = &s->ring[check & (WNET_RING_FRAMES - 1u)];
                    if (sl->frame == check) sl->remote_ready = 1u;
                    if (check == limit) break;
                    ++check;
                }
            }
        }
        if (peer_index == 0u) s->remote_recv_frame = peer->recv_frame;
    }
    return 1;
}

int wnet_decode_packet_peer(struct wnet_sync* s, uint32_t peer_index, const uint8_t* in, size_t len,
                            struct wnet_rx_info* info) {
    if (!decode_packet(s, peer_index, in, len, info, 0)) return 0;
    return decode_packet(s, peer_index, in, len, info, 1);
}

void wnet_watch_peer_init(struct wnet_watch_peer* w, uint32_t ip, uint16_t port, uint32_t delay) {
    uint32_t seed;
    wnet_zero(w, sizeof(*w));
    if (delay > WNET_MAX_DELAY) delay = WNET_MAX_DELAY;
    seed = (delay > 0u) ? (delay - 1u) : WNET_NO_FRAME;
    w->ip = ip;
    w->port = port;
    w->active = 1u;
    w->dropped = 0u;
    w->ack_frame = seed;
    w->last_sent_frame = seed;
}

int wnet_watch_should_send(const struct wnet_sync* s, struct wnet_watch_peer* w, uint32_t agreed_frame,
                           uint32_t now_tb, uint32_t ticks_per_frame) {
    if (!w->active || w->dropped || agreed_frame == WNET_NO_FRAME) return 0;
    if (w->ack_frame != WNET_NO_FRAME && w->ack_frame >= agreed_frame) return 0;
    /* A watcher answers every 4 updates. Nothing newer for 8: too much got
     * lost, or this is the start. Once more from there
     * (wnet_encode_watch_packet), as long as the history goes back that far.
     * Then time for that answer to come: with Motion Plus a packet holds so
     * few updates that starting over all the time would never get past them. */
    if ((int32_t)(now_tb - w->last_rx_tb) >= (int32_t)(8u * ticks_per_frame)) {
        if (wnet_sync_get_slot(s, w->ack_frame + 1u) != 0) {
            w->last_sent_frame = w->ack_frame;
            w->last_rx_tb = now_tb + 4u * ticks_per_frame;
        } else if (now_tb - w->last_rx_tb >= 256u * ticks_per_frame) {
            w->dropped = 1u; /* the last try had four seconds for its answer */
            return 0;
        }
    }
    return w->last_tx_tb == 0u || (uint32_t)(now_tb - w->last_tx_tb) >= wnet_watch_interval(s, ticks_per_frame);
}

size_t wnet_encode_watch_packet(const struct wnet_sync* s, struct wnet_watch_peer* w, uint32_t agreed_frame,
                                uint8_t* out, size_t cap, const struct wnet_ckpt* ckpt, int stop_flag) {
    uint32_t base;
    size_t at;

    if (!w->active || w->dropped || cap < 16u || agreed_frame == WNET_NO_FRAME) {
        return 0u;
    }
    if (s->map.total_players < 1u || s->map.total_players > WNET_MAX_SEATS) return 0u;

    base = (w->ack_frame == WNET_NO_FRAME) ? 0u : (w->ack_frame + 1u);
    /* On from what was sent last, not to repeat it until the answer is back
     * from far away. Once the watcher has caught up, as many of the newest
     * as fit: each then goes out three times, and a lost packet does no
     * harm. */
    {
        const uint32_t newest = agreed_frame - (s->motion != 0 ? 2u : 11u);
        uint32_t next = w->last_sent_frame + 1u;
        if ((int32_t)(newest - next) < 0) next = newest;
        if ((int32_t)(next - base) > 0) base = next;
    }
    /* A departing host may be waiting for a frame that never arrived.
     * Send a header-only stop rather than trying to encode missing input. */
    if (stop_flag) base = agreed_frame + 1u;
    else if (base > agreed_frame) return 0u;

    at = wnet_encode_common(s, base, wnet_total_mask(s), agreed_frame, out, cap, ckpt,
                            2u | (stop_flag ? 1u : 0u));
    if (at == 0u) {
        /* The watcher's oldest unconfirmed frame or its delta baseline has
         * left the 64-frame ring. An answer already on its way can still help
         * (wnet_watch_should_send); play goes on meanwhile. */
        return 0u;
    }
    if (base <= agreed_frame && out[15] > 0u) w->last_sent_frame = base + out[15] - 1u;
    return at;
}

int wnet_decode_watch_packet(struct wnet_sync* s, const uint8_t* in, size_t len, struct wnet_rx_info* info) {
    if (len < 16u) return 0;
    if ((in[12] & WNET_PKT_WATCH_ACK) != 0u) return 0;
    if (in[13] != 0u || in[14] != s->map.total_players) return 0;
    return wnet_decode_packet(s, in, len, info);
}

size_t wnet_encode_watch_ack(struct wnet_sync* s, uint16_t local_port, uint8_t* out, size_t cap) {
    if (cap < 16u) return 0u;
    wnet_put_be32(out + 0u, WNET_MAGIC_INPUT);
    wnet_put_be32(out + 4u, s->remote_recv_frame);
    wnet_put_be32(out + 8u, (uint32_t)local_port);
    out[12] = WNET_PKT_WATCH_ACK;
    out[13] = 0u;
    out[14] = 0u;
    out[15] = 0u;
    return 16u;
}

int wnet_decode_watch_ack(const uint8_t* in, size_t len, uint32_t* out_ack_frame, uint16_t* out_port) {
    if (len < 16u) return 0;
    if (wnet_be32(in + 0u) != WNET_MAGIC_INPUT) return 0;
    if ((in[12] & WNET_PKT_WATCH_ACK) == 0u || in[14] != 0u || in[15] != 0u) return 0;
    *out_ack_frame = wnet_be32(in + 4u);
    if (out_port != 0) *out_port = (uint16_t)wnet_be32(in + 8u);
    return 1;
}
