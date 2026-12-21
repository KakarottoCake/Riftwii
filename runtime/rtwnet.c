/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Freestanding Wii netplay lockstep core, quantization, seat mapping, and packet codec. */
#include "rtwnet.h"

#define WNET_HDR_IDLE 0x80u
#define WNET_HDR_READS 0x40u

#define WNET_CH_BTN 0x01u
#define WNET_CH_POS 0x02u
#define WNET_CH_ACC 0x04u
#define WNET_CH_EXT 0x08u
#define WNET_CH_MUSIC 0x10u

#define WNET_FLOAT_ONE 0x3F800000u
#define WNET_FLOAT_MINUS_ONE 0xBF800000u

static void wnet_zero(void* dst, size_t n) {
    uint8_t* p = (uint8_t*)dst;
    size_t i;
    for (i = 0; i < n; ++i) p[i] = 0u;
}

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

/* n / d by shift and subtract: the same quotient as a 64-bit division,
 * without libgcc's __udivdi3 (about 1 KB of the in-game blob). */
static uint64_t wnet_div64_32(uint64_t n, uint32_t d) {
    uint64_t q = 0u, r = 0u;
    int i;
    for (i = 63; i >= 0; --i) {
        r = (r << 1) | ((n >> i) & 1u);
        q <<= 1;
        if (r >= d) {
            r -= d;
            q |= 1u;
        }
    }
    return q;
}

uint32_t wnet_fixed_to_float_bits(int32_t q, uint32_t scale) {
    uint32_t sign = 0u;
    uint32_t u;
    uint64_t q64;
    int32_t b;
    uint32_t exp;
    uint32_t mant;
    if (q == 0 || scale == 0u) return 0u;
    if (q < 0) {
        sign = 0x80000000u;
        u = (uint32_t)(-q);
    } else {
        u = (uint32_t)q;
    }
    if (u == scale) return sign | WNET_FLOAT_ONE;
    /* val * 2^40 fits in 50 bits for u <= 1024; 24+ bits precision for mantissa. */
    q64 = wnet_div64_32(((uint64_t)u << 40) + (scale >> 1), scale);
    if (q64 == 0ULL) return 0u;
    b = 55;
    while (b > 0 && ((q64 >> b) & 1ULL) == 0ULL) --b;
    exp = (uint32_t)(127 + (b - 40));
    if (b >= 23) {
        const int32_t drop = b - 23;
        uint64_t rounded = (drop > 0) ? ((q64 + (1ULL << (drop - 1))) >> drop) : q64;
        if ((rounded >> 24) != 0ULL) {
            rounded >>= 1;
            ++exp;
        }
        mant = (uint32_t)(rounded & 0x7FFFFFu);
    } else {
        mant = (uint32_t)((q64 << (23 - b)) & 0x7FFFFFu);
    }
    return sign | (exp << 23) | mant;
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
    if (total_players < 2u || total_players > WNET_MAX_SEATS) return 0;
    if (role == WNET_ROLE_WATCH) {
        if (local_count != 0u || local_start != 0u) return 0;
    } else {
        if (role != WNET_ROLE_HOST && role != WNET_ROLE_GUEST) return 0;
        if (local_count < 1u || local_count > total_players) return 0;
        if (local_start + local_count > total_players) return 0;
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

int wnet_phys_is_allowed(const struct wnet_seat_map* map, uint32_t phys_chan) {
    if (map == 0) return 0;
    return phys_chan < map->local_count;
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

void wnet_kpad_to_input(const uint8_t* kpad_status, uint32_t kpad_status_bytes, int32_t kpad_result,
                        int32_t probe_res, uint32_t probe_dev, struct wnet_seat_input* out) {
    uint8_t dev;
    uint32_t ex;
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
    out->pos_x = wnet_quantize_pos(wnet_be32(kpad_status + WNET_KPAD_POS_X));
    out->pos_y = wnet_quantize_pos(wnet_be32(kpad_status + WNET_KPAD_POS_Y));
    out->acc_x = wnet_quantize_acc(wnet_be32(kpad_status + WNET_KPAD_ACC_X));
    out->acc_y = wnet_quantize_acc(wnet_be32(kpad_status + WNET_KPAD_ACC_Y));
    out->acc_z = wnet_quantize_acc(wnet_be32(kpad_status + WNET_KPAD_ACC_Z));

    ex = wnet_ex_offset(kpad_status_bytes);
    if (dev == WNET_DEV_FREESTYLE) {
        out->stick_x = wnet_quantize_stick(wnet_be32(kpad_status + ex + WNET_KPAD_FS_STICK_X));
        out->stick_y = wnet_quantize_stick(wnet_be32(kpad_status + ex + WNET_KPAD_FS_STICK_Y));
    } else if (dev == WNET_DEV_CLASSIC) {
        out->cl_hold = (uint16_t)(wnet_be32(kpad_status + ex + WNET_KPAD_CL_HOLD) & 0xFFFFu);
        out->stick_x = wnet_quantize_stick(wnet_be32(kpad_status + ex + WNET_KPAD_CL_AXES));
        out->stick_y = wnet_quantize_stick(wnet_be32(kpad_status + ex + WNET_KPAD_CL_AXES + 4u));
        out->rstick_x = wnet_quantize_stick(wnet_be32(kpad_status + ex + WNET_KPAD_CL_AXES + 8u));
        out->rstick_y = wnet_quantize_stick(wnet_be32(kpad_status + ex + WNET_KPAD_CL_AXES + 12u));
        out->l_trig = wnet_quantize_trig(wnet_be32(kpad_status + ex + WNET_KPAD_CL_AXES + 16u));
        out->r_trig = wnet_quantize_trig(wnet_be32(kpad_status + ex + WNET_KPAD_CL_AXES + 20u));
    }
}

static uint8_t wnet_data_format_for(uint8_t dev_type, int8_t dpd_valid) {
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

int32_t wnet_input_to_kpad(const struct wnet_seat_input* cur, const struct wnet_seat_input* prev,
                           uint8_t* kpad_status, uint32_t kpad_status_bytes, int32_t* out_err) {
    uint32_t i;
    uint32_t ex;
    uint32_t prev_hold = 0u;
    uint32_t prev_cl = 0u;
    int32_t dx = 0, dy = 0, dz = 0;
    uint32_t mag2, mag256, spd2, spd256;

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

    if (prev != 0 && prev->dev_type != WNET_DEV_NONE && prev->wpad_err == 0) {
        prev_hold = prev->hold;
        prev_cl = prev->cl_hold;
        dx = (int32_t)cur->acc_x - (int32_t)prev->acc_x;
        dy = (int32_t)cur->acc_y - (int32_t)prev->acc_y;
        dz = (int32_t)cur->acc_z - (int32_t)prev->acc_z;
    }

    wnet_put_be32(kpad_status + WNET_KPAD_HOLD, (uint32_t)cur->hold);
    wnet_put_be32(kpad_status + WNET_KPAD_TRIG, (uint32_t)cur->hold & ~prev_hold);
    wnet_put_be32(kpad_status + WNET_KPAD_RELEASE, prev_hold & ~(uint32_t)cur->hold);

    wnet_put_be32(kpad_status + WNET_KPAD_ACC_X, wnet_dequantize_acc(cur->acc_x));
    wnet_put_be32(kpad_status + WNET_KPAD_ACC_Y, wnet_dequantize_acc(cur->acc_y));
    wnet_put_be32(kpad_status + WNET_KPAD_ACC_Z, wnet_dequantize_acc(cur->acc_z));

    mag2 = (uint32_t)((int32_t)cur->acc_x * cur->acc_x + (int32_t)cur->acc_y * cur->acc_y +
                      (int32_t)cur->acc_z * cur->acc_z);
    mag256 = wnet_isqrt32(mag2 * 64u);
    wnet_put_be32(kpad_status + WNET_KPAD_ACC_VALUE, wnet_fixed_to_float_bits((int32_t)mag256, 256u));

    spd2 = (uint32_t)(dx * dx + dy * dy + dz * dz);
    spd256 = wnet_isqrt32(spd2 * 64u);
    wnet_put_be32(kpad_status + WNET_KPAD_ACC_SPEED, wnet_fixed_to_float_bits((int32_t)spd256, 256u));

    wnet_put_be32(kpad_status + WNET_KPAD_POS_X, wnet_dequantize_pos(cur->pos_x));
    wnet_put_be32(kpad_status + WNET_KPAD_POS_Y, wnet_dequantize_pos(cur->pos_y));

    /* Horizon and distance describe the sensor bar, not gravity. We send
     * pointer position only, so use KPAD's no-bar defaults (SMNE01). */
    wnet_put_be32(kpad_status + WNET_KPAD_HORIZON_X, WNET_FLOAT_ONE);
    wnet_put_be32(kpad_status + WNET_KPAD_DIST, WNET_FLOAT_ONE);

    if (mag256 > 0u) {
        /* KPAD's settled pitch uses the whole XY projection, even when
         * rolled onto an edge. Raising the remote's nose gives negative Y. */
        const uint32_t planar2 = mag2 - (uint32_t)((int32_t)cur->acc_z * cur->acc_z);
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
        wnet_put_be32(kpad_status + ex + WNET_KPAD_FS_STICK_X, wnet_dequantize_stick(cur->stick_x));
        wnet_put_be32(kpad_status + ex + WNET_KPAD_FS_STICK_Y, wnet_dequantize_stick(cur->stick_y));
        wnet_put_be32(kpad_status + ex + WNET_KPAD_FS_ACC_Y, WNET_FLOAT_MINUS_ONE);
        wnet_put_be32(kpad_status + ex + WNET_KPAD_FS_ACC_VALUE, WNET_FLOAT_ONE);
    } else if (cur->dev_type == WNET_DEV_CLASSIC) {
        wnet_put_be32(kpad_status + ex + WNET_KPAD_CL_HOLD, (uint32_t)cur->cl_hold);
        wnet_put_be32(kpad_status + ex + WNET_KPAD_CL_TRIG, (uint32_t)cur->cl_hold & ~prev_cl);
        wnet_put_be32(kpad_status + ex + WNET_KPAD_CL_RELEASE, prev_cl & ~(uint32_t)cur->cl_hold);
        wnet_put_be32(kpad_status + ex + WNET_KPAD_CL_AXES, wnet_dequantize_stick(cur->stick_x));
        wnet_put_be32(kpad_status + ex + WNET_KPAD_CL_AXES + 4u, wnet_dequantize_stick(cur->stick_y));
        wnet_put_be32(kpad_status + ex + WNET_KPAD_CL_AXES + 8u, wnet_dequantize_stick(cur->rstick_x));
        wnet_put_be32(kpad_status + ex + WNET_KPAD_CL_AXES + 12u, wnet_dequantize_stick(cur->rstick_y));
        wnet_put_be32(kpad_status + ex + WNET_KPAD_CL_AXES + 16u, wnet_dequantize_trig(cur->l_trig));
        wnet_put_be32(kpad_status + ex + WNET_KPAD_CL_AXES + 20u, wnet_dequantize_trig(cur->r_trig));
    }

    if (out_err != 0) *out_err = 0;
    return 1;
}

static uint32_t wnet_seat_mask_range(uint32_t start, uint32_t count) {
    uint32_t m = 0u, i;
    for (i = 0u; i < count; ++i) m |= 1u << (start + i);
    return m;
}

static void wnet_init_rest_seat(struct wnet_seat_input* s) {
    wnet_zero(s, sizeof(*s));
    s->dev_type = WNET_DEV_NONE;
    s->wpad_err = -1;
}

void wnet_sync_init(struct wnet_sync* s, const struct wnet_seat_map* map, uint32_t delay,
                    uint32_t max_batch, uint32_t flags) {
    uint32_t i, seat;
    wnet_zero(s, sizeof(*s));
    s->map = *map;
    if (delay > WNET_MAX_DELAY) delay = WNET_MAX_DELAY;
    if (max_batch < 1u) max_batch = 1u;
    if (max_batch > WNET_MAX_BATCH) max_batch = WNET_MAX_BATCH;
    s->delay = (uint8_t)delay;
    s->max_batch = (uint8_t)max_batch;
    s->flags = (uint8_t)flags;
    s->latest_local_frame = WNET_NO_FRAME;
    s->last_sent_frame = WNET_NO_FRAME;
    s->peer_ack_frame = WNET_NO_FRAME;
    s->remote_recv_frame = WNET_NO_FRAME;

    for (i = 0u; i < WNET_RING_FRAMES; ++i) {
        s->ring[i].frame = WNET_NO_FRAME;
        for (seat = 0u; seat < WNET_MAX_SEATS; ++seat) wnet_init_rest_seat(&s->ring[i].seats[seat]);
    }
    /* Seed startup frames 0..delay-1 deterministically on both consoles. */
    for (i = 0u; i < delay; ++i) {
        struct wnet_frame_slot* sl = &s->ring[i & (WNET_RING_FRAMES - 1u)];
        sl->frame = i;
        sl->local_ready = 1u;
        sl->remote_ready = 1u;
        sl->local_reads = 0u;
        sl->remote_reads = 0u;
        /* Some games stop calling KPADRead when every probe reports disconnected.
         * Keep assigned seats neutral until their first delayed samples arrive. */
        for (seat = 0u; seat < map->total_players && seat < WNET_MAX_SEATS; ++seat) {
            sl->seats[seat].dev_type = WNET_DEV_CORE;
            sl->seats[seat].wpad_err = 0;
            sl->seats[seat].acc_y = -32;
        }
    }
    if (delay > 0u) {
        s->latest_local_frame = delay - 1u;
        s->last_sent_frame = delay - 1u;
        s->peer_ack_frame = delay - 1u;
        s->remote_recv_frame = delay - 1u;
    }
}

static uint8_t seat_diff_mask(const struct wnet_seat_input* cur, const struct wnet_seat_input* prev);

static int wnet_seat_equal(const struct wnet_seat_input* a, const struct wnet_seat_input* b) {
    return seat_diff_mask(a, b) == 0u;
}

int wnet_sync_record_local(struct wnet_sync* s, uint32_t target_frame,
                           const struct wnet_seat_input local_inputs[WNET_MAX_SEATS], uint32_t reads_completed) {
    struct wnet_frame_slot* sl;
    const struct wnet_frame_slot* prev_sl = 0;
    uint32_t i;
    if (s == 0) return 0;
    if (target_frame > 0u) prev_sl = wnet_sync_get_slot(s, target_frame - 1u);
    sl = &s->ring[target_frame & (WNET_RING_FRAMES - 1u)];
    if (sl->frame != target_frame) {
        /* Clear stale slot fields when wrapping ring. */
        uint32_t k;
        sl->frame = target_frame;
        sl->local_ready = 0u;
        sl->remote_ready = 0u;
        sl->local_reads = 0u;
        sl->remote_reads = 0u;
        for (k = 0u; k < WNET_MAX_SEATS; ++k) wnet_init_rest_seat(&sl->seats[k]);
    }
    sl->local_reads = reads_completed;
    sl->local_ready = 1u;
    for (i = 0u; i < s->map.local_count; ++i) {
        const uint32_t seat = s->map.local_start + i;
        struct wnet_seat_input q = local_inputs[i];
        /* Low-traffic mode sends the pointer every 2nd frame: odd frames repeat
         * the previous frame's quantized pointer (sender and receiver both see
         * the identical values). The accelerometer goes every frame: games
         * detect a shake from its change between frames, and a repeated frame
         * shows no change. New Super Mario Bros. Wii wants the up-down reading
         * to change by 0.28 g or more four frames running, so with every
         * other frame repeated a shake never counted (testers, two real Wiis). */
        if ((s->flags & WNET_FLAG_LOW_BW) != 0u && (target_frame & 1u) != 0u && prev_sl != 0 &&
            prev_sl->local_ready != 0u && q.dev_type == prev_sl->seats[seat].dev_type &&
            q.wpad_err == prev_sl->seats[seat].wpad_err) {
            q.pos_x = prev_sl->seats[seat].pos_x;
            q.pos_y = prev_sl->seats[seat].pos_y;
            q.dpd_valid = prev_sl->seats[seat].dpd_valid;
        }
        sl->seats[seat] = q;
    }
    s->latest_local_reads = reads_completed;
    if (s->latest_local_frame == WNET_NO_FRAME || target_frame > s->latest_local_frame)
        s->latest_local_frame = target_frame;
    return 1;
}

const struct wnet_frame_slot* wnet_sync_get_slot(const struct wnet_sync* s, uint32_t frame) {
    const struct wnet_frame_slot* sl;
    if (s == 0 || frame == WNET_NO_FRAME) return 0;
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
    if (s == 0 || s->latest_local_frame == WNET_NO_FRAME) return 0;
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
    for (i = 0u; i < s->map.local_count; ++i) {
        const uint32_t seat = s->map.local_start + i;
        if (!wnet_seat_equal(&cur->seats[seat], &prev->seats[seat])) return 1;
    }
    return 0;
}

static uint8_t seat_diff_mask(const struct wnet_seat_input* cur, const struct wnet_seat_input* prev) {
    uint8_t m = 0u;
    if (cur->hold != prev->hold) m |= WNET_CH_BTN;
    if (cur->music != prev->music) m |= WNET_CH_MUSIC;
    if (cur->pos_x != prev->pos_x || cur->pos_y != prev->pos_y || cur->dpd_valid != prev->dpd_valid)
        m |= WNET_CH_POS;
    if (cur->acc_x != prev->acc_x || cur->acc_y != prev->acc_y || cur->acc_z != prev->acc_z) m |= WNET_CH_ACC;
    if (cur->dev_type != prev->dev_type || cur->wpad_err != prev->wpad_err ||
        (cur->dev_type == WNET_DEV_FREESTYLE &&
         (cur->stick_x != prev->stick_x || cur->stick_y != prev->stick_y)) ||
        (cur->dev_type == WNET_DEV_CLASSIC &&
         (cur->cl_hold != prev->cl_hold || cur->stick_x != prev->stick_x || cur->stick_y != prev->stick_y ||
          cur->rstick_x != prev->rstick_x || cur->rstick_y != prev->rstick_y ||
          cur->l_trig != prev->l_trig || cur->r_trig != prev->r_trig))) {
        m |= WNET_CH_EXT;
    }
    return m;
}

static size_t encode_seat_delta(uint8_t* out, size_t at, size_t cap, uint8_t mask, const struct wnet_seat_input* c) {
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
    if (mask & WNET_CH_ACC) {
        if (at + 3u > cap) return cap + 1u;
        out[at++] = (uint8_t)c->acc_x;
        out[at++] = (uint8_t)c->acc_y;
        out[at++] = (uint8_t)c->acc_z;
    }
    if (mask & WNET_CH_EXT) {
        if (at + 2u > cap) return cap + 1u;
        out[at++] = c->dev_type;
        out[at++] = (uint8_t)c->wpad_err;
        if (c->dev_type == WNET_DEV_FREESTYLE) {
            if (at + 2u > cap) return cap + 1u;
            out[at++] = (uint8_t)c->stick_x;
            out[at++] = (uint8_t)c->stick_y;
        } else if (c->dev_type == WNET_DEV_CLASSIC) {
            if (at + 8u > cap) return cap + 1u;
            wnet_put_be16(out + at, c->cl_hold);
            at += 2u;
            out[at++] = (uint8_t)c->stick_x;
            out[at++] = (uint8_t)c->stick_y;
            out[at++] = (uint8_t)c->rstick_x;
            out[at++] = (uint8_t)c->rstick_y;
            out[at++] = c->l_trig;
            out[at++] = c->r_trig;
        }
    }
    return at;
}

static size_t decode_seat_delta(const uint8_t* in, size_t at, size_t len, struct wnet_seat_input* c) {
    uint8_t mask;
    if (at >= len) return len + 1u;
    mask = in[at++];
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
        int16_t px, py;
        if (at + 3u > len) return len + 1u;
        packed = ((uint32_t)in[at] << 16) | ((uint32_t)in[at + 1u] << 8) | (uint32_t)in[at + 2u];
        at += 3u;
        c->dpd_valid = (int8_t)((packed >> 20) & 0x3u);
        px = (int16_t)((packed >> 10) & 0x3FFu);
        py = (int16_t)(packed & 0x3FFu);
        if (px & 0x200) px |= (int16_t)~0x3FF;
        if (py & 0x200) py |= (int16_t)~0x3FF;
        c->pos_x = px;
        c->pos_y = py;
    }
    if (mask & WNET_CH_ACC) {
        if (at + 3u > len) return len + 1u;
        c->acc_x = (int8_t)in[at++];
        c->acc_y = (int8_t)in[at++];
        c->acc_z = (int8_t)in[at++];
    }
    if (mask & WNET_CH_EXT) {
        if (at + 2u > len) return len + 1u;
        c->dev_type = in[at++];
        c->wpad_err = (int8_t)in[at++];
        /* An extension change carries a complete replacement, not just
         * the fields the new device happens to use. */
        c->cl_hold = 0;
        c->stick_x = 0;
        c->stick_y = 0;
        c->rstick_x = 0;
        c->rstick_y = 0;
        c->l_trig = 0;
        c->r_trig = 0;
        if (c->dev_type == WNET_DEV_FREESTYLE) {
            if (at + 2u > len) return len + 1u;
            c->stick_x = (int8_t)in[at++];
            c->stick_y = (int8_t)in[at++];
        } else if (c->dev_type == WNET_DEV_CLASSIC) {
            if (at + 8u > len) return len + 1u;
            c->cl_hold = wnet_be16(in + at);
            at += 2u;
            c->stick_x = (int8_t)in[at++];
            c->stick_y = (int8_t)in[at++];
            c->rstick_x = (int8_t)in[at++];
            c->rstick_y = (int8_t)in[at++];
            c->l_trig = in[at++];
            c->r_trig = in[at++];
        }
    }
    return at;
}

static size_t wnet_encode_common(const struct wnet_sync* s, uint32_t base, uint32_t max_frame, uint8_t* out,
                                 size_t cap, const struct wnet_ckpt* ckpt, uint32_t mode) {
    const int is_watch = (mode & 2u) != 0u;
    const int stop_flag = (mode & 1u) != 0u;
    const uint32_t ack_field = is_watch ? max_frame : s->remote_recv_frame;
    const uint32_t seat_start = is_watch ? 0u : (uint32_t)s->map.local_start;
    const uint32_t seat_count = is_watch ? (uint32_t)s->map.total_players : (uint32_t)s->map.local_count;
    uint32_t count, f, i;
    uint8_t pkt_flags = 0u;
    size_t at = 16u;
    struct wnet_seat_input prev_seats[WNET_MAX_SEATS];
    uint32_t prev_reads = 0u;

    count = (base > max_frame) ? 0u : (max_frame - base + 1u);
    if (count > WNET_MAX_BATCH + 8u) count = WNET_MAX_BATCH + 8u;

    if (ckpt != 0) pkt_flags |= WNET_PKT_CKPT;
    if (stop_flag) pkt_flags |= WNET_PKT_STOP;

    wnet_put_be32(out + 0u, WNET_MAGIC_INPUT);
    wnet_put_be32(out + 4u, ack_field);
    wnet_put_be32(out + 8u, base);
    out[12] = pkt_flags;
    out[13] = (uint8_t)seat_start;
    out[14] = (uint8_t)seat_count;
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
        const int ref_ok = ref != 0 && ref->local_ready != 0u && (!is_watch || ref->remote_ready != 0u);
        if (ref_ok) {
            prev_reads = is_watch ? wnet_agreed_reads(ref->local_reads, ref->remote_reads) : ref->local_reads;
            for (i = 0u; i < seat_count; ++i) prev_seats[i] = ref->seats[seat_start + i];
        } else {
            if (is_watch) return 0u;
            for (i = 0u; i < seat_count; ++i) wnet_init_rest_seat(&prev_seats[i]);
        }
    } else {
        for (i = 0u; i < seat_count; ++i) wnet_init_rest_seat(&prev_seats[i]);
    }

    /* Frames that don't fit wait for the next packet: the peer acks what
     * arrived and the next packet starts after it. Giving up on the whole
     * packet instead would send nothing, ack nothing and stall both sides
     * once enough unacked frames piled up. */
    f = 0u;
    while (f < count) {
        const struct wnet_frame_slot* sl = wnet_sync_get_slot(s, base + f);
        const size_t frame_at = at; /* where this frame's bytes start */
        int full = 0;
        uint32_t changed_seats = 0u;
        uint32_t cur_reads;
        int reads_changed;
        if (sl == 0 || sl->local_ready == 0u || (is_watch && sl->remote_ready == 0u)) {
            if (is_watch) break;
            return 0u;
        }
        cur_reads = is_watch ? wnet_agreed_reads(sl->local_reads, sl->remote_reads) : sl->local_reads;
        reads_changed = cur_reads != prev_reads;
        for (i = 0u; i < seat_count; ++i) {
            if (!wnet_seat_equal(&sl->seats[seat_start + i], &prev_seats[i])) changed_seats |= 1u << i;
        }

        if (!is_watch && (s->flags & WNET_FLAG_LOW_BW) != 0u && changed_seats == 0u && !reads_changed) {
            uint32_t run = 1u;
            while (f + run < count && run < 64u) {
                const struct wnet_frame_slot* nx = wnet_sync_get_slot(s, base + f + run);
                uint32_t diff = 0u;
                if (nx == 0 || nx->local_ready == 0u || nx->local_reads != prev_reads) break;
                for (i = 0u; i < seat_count; ++i) {
                    if (!wnet_seat_equal(&nx->seats[seat_start + i], &prev_seats[i])) diff = 1u;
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
            for (i = 0u; i < seat_count; ++i) {
                if (changed_seats & (1u << i)) {
                    const struct wnet_seat_input* c = &sl->seats[seat_start + i];
                    const uint8_t m = seat_diff_mask(c, &prev_seats[i]);
                    at = encode_seat_delta(out, at, cap, m, c);
                    if (at > cap) {
                        full = 1;
                        break;
                    }
                    prev_seats[i] = *c;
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

size_t wnet_encode_packet(struct wnet_sync* s, uint8_t* out, size_t cap,
                          const struct wnet_ckpt* ckpt, int stop_flag) {
    uint32_t base;
    size_t at;
    if (s == 0 || out == 0 || cap < 16u || s->latest_local_frame == WNET_NO_FRAME) return 0u;

    base = (s->peer_ack_frame == WNET_NO_FRAME) ? 0u : (s->peer_ack_frame + 1u);
    if (base > s->latest_local_frame) base = s->latest_local_frame;
    if (s->latest_local_frame - base + 1u > WNET_RING_FRAMES - 1u) {
        base = s->latest_local_frame - (WNET_RING_FRAMES - 2u);
    }

    at = wnet_encode_common(s, base, s->latest_local_frame, out, cap, ckpt, stop_flag ? 1u : 0u);
    if (at == 0u) return 0u;
    s->last_sent_frame = base + out[15] - 1u;
    return at;
}

/* Stores one decoded frame of the peer's seats. Frames already received
 * are skipped: a late or repeated packet carries nothing new, and its
 * oldest frames' ring slots may by now hold frames 64 newer, whose
 * local input rewriting them would erase. */
static void wnet_store_remote_frame(struct wnet_sync* s, uint32_t frame, uint32_t reads,
                               const struct wnet_seat_input* seats, uint32_t peer_start, uint32_t peer_count) {
    struct wnet_frame_slot* sl = &s->ring[frame & (WNET_RING_FRAMES - 1u)];
    uint32_t i;
    if (s->remote_recv_frame != WNET_NO_FRAME && frame <= s->remote_recv_frame) return;
    if (sl->frame != frame) {
        sl->frame = frame;
        sl->local_ready = 0u;
        sl->local_reads = 0u;
    }
    sl->remote_ready = 1u;
    sl->remote_reads = reads;
    if (s->map.role == WNET_ROLE_WATCH) {
        sl->local_ready = 1u;
        sl->local_reads = reads;
    }
    for (i = 0u; i < peer_count; ++i) sl->seats[peer_start + i] = seats[i];
}

static int decode_packet(struct wnet_sync* s, const uint8_t* in, size_t len, struct wnet_rx_info* info, int apply) {
    uint32_t ack_frame, base, f, i;
    uint8_t pkt_flags, peer_start, peer_count, count;
    size_t at = 16u;
    struct wnet_seat_input cur_seats[WNET_MAX_SEATS];
    uint32_t cur_reads = 0u;

    if (s == 0 || in == 0 || len < 16u || info == 0) return 0;
    if (wnet_be32(in + 0u) != WNET_MAGIC_INPUT) return 0;

    wnet_zero(info, sizeof(*info));
    ack_frame = wnet_be32(in + 4u);
    base = wnet_be32(in + 8u);
    pkt_flags = in[12];
    peer_start = in[13];
    peer_count = in[14];
    count = in[15];

    if (peer_count == 0u || (uint32_t)peer_start + peer_count > s->map.total_players) return 0;
    if (count > WNET_MAX_BATCH + 8u || base > WNET_NO_FRAME - count) return 0;
    if (count == 0u && (s->map.role != WNET_ROLE_WATCH || (pkt_flags & WNET_PKT_STOP) == 0u)) return 0;
    /* A player packet must carry every seat the other console owns, not
     * just part of them: a missing seat would be marked ready with neutral
     * input and could not be repaired once the frame is consumed. A
     * watcher instead receives all seats in one packet. */
    if (s->map.role == WNET_ROLE_WATCH) {
        if (peer_start != 0u || peer_count != s->map.total_players) return 0;
    } else {
        const uint32_t remote_count = (uint32_t)s->map.total_players - s->map.local_count;
        const uint32_t remote_start = s->map.local_start == 0u ? (uint32_t)s->map.local_count : 0u;
        if (peer_start != remote_start || peer_count != remote_count) return 0;
    }
    /* Ignore sender packets from our own seat range. */
    if (wnet_seat_mask_range(peer_start, peer_count) &
        wnet_seat_mask_range(s->map.local_start, s->map.local_count)) {
        return 0;
    }

    if (pkt_flags & WNET_PKT_CKPT) {
        if (at + 8u + WNET_CKPT_WORDS * 4u > len) return 0;
        info->ckpt_valid = 1u;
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
    info->flags = pkt_flags;
    info->ack_frame = ack_frame;
    info->base_frame = base;
    info->end_frame = count > 0u ? (base + count - 1u) : base;

    if (count == 0u) {
        if (!apply) return at == len;
        ++s->rx_packets;
        s->rx_bytes += (uint32_t)len;
        return 1;
    }

    if (apply && ack_frame != WNET_NO_FRAME &&
        (s->peer_ack_frame == WNET_NO_FRAME || ack_frame > s->peer_ack_frame)) {
        s->peer_ack_frame = ack_frame;
    }

    /* Establish reference baseline from (base - 1). */
    if (base > 0u) {
        const struct wnet_frame_slot* ref = wnet_sync_get_slot(s, base - 1u);
        if (ref == 0 || ref->remote_ready == 0u) {
            /* Do not apply if base exceeds contiguous received frames + 1. */
            if (s->remote_recv_frame == WNET_NO_FRAME || base > s->remote_recv_frame + 1u) return 0;
            for (i = 0u; i < peer_count; ++i) wnet_init_rest_seat(&cur_seats[i]);
        } else {
            cur_reads = ref->remote_reads;
            for (i = 0u; i < peer_count; ++i) cur_seats[i] = ref->seats[peer_start + i];
        }
    } else {
        for (i = 0u; i < peer_count; ++i) wnet_init_rest_seat(&cur_seats[i]);
    }

    f = 0u;
    while (f < count) {
        uint8_t hdr;
        if (at >= len) return 0;
        hdr = in[at++];
        if (hdr & WNET_HDR_IDLE) {
            const uint32_t run = (uint32_t)(hdr & 0x3Fu) + 1u;
            uint32_t r;
            if (f + run > count) return 0;
            if (apply) {
                for (r = 0u; r < run; ++r)
                    wnet_store_remote_frame(s, base + f + r, cur_reads, cur_seats, peer_start, peer_count);
            }
            f += run;
        } else {
            if (hdr & WNET_HDR_READS) {
                if (at + 4u > len) return 0;
                cur_reads = wnet_be32(in + at);
                at += 4u;
            }
            for (i = 0u; i < peer_count; ++i) {
                if (hdr & (1u << i)) {
                    at = decode_seat_delta(in, at, len, &cur_seats[i]);
                    if (at > len) return 0;
                }
            }
            if (apply) wnet_store_remote_frame(s, base + f, cur_reads, cur_seats, peer_start, peer_count);
            ++f;
        }
    }

    if (!apply) return at == len;
    if (s->remote_recv_frame == WNET_NO_FRAME || info->end_frame > s->remote_recv_frame) {
        while (1) {
            const uint32_t next = (s->remote_recv_frame == WNET_NO_FRAME) ? 0u : (s->remote_recv_frame + 1u);
            const struct wnet_frame_slot* sl = wnet_sync_get_slot(s, next);
            if (sl == 0 || sl->remote_ready == 0u) break;
            s->remote_recv_frame = next;
        }
    }
    if ((cur_reads & WNET_READS_MASK) > s->peer_reads_completed) s->peer_reads_completed = cur_reads & WNET_READS_MASK;
    info->remote_reads = cur_reads;
    ++s->rx_packets;
    s->rx_bytes += (uint32_t)len;
    return 1;
}

int wnet_decode_packet(struct wnet_sync* s, const uint8_t* in, size_t len, struct wnet_rx_info* info) {
    /* Validate before writing any ring slot. Replaying the bounded packet
     * costs much less stack than keeping a second ring in the game. */
    if (!decode_packet(s, in, len, info, 0)) return 0;
    return decode_packet(s, in, len, info, 1);
}

void wnet_watch_peer_init(struct wnet_watch_peer* w, uint32_t ip, uint16_t port, uint32_t delay) {
    uint32_t seed;
    if (w == 0) return;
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

int wnet_watch_should_send(const struct wnet_sync* s, const struct wnet_watch_peer* w, uint32_t agreed_frame,
                           uint32_t now_tb, uint32_t ticks_per_frame) {
    if (s == 0 || w == 0 || !w->active || w->dropped || agreed_frame == WNET_NO_FRAME) return 0;
    if (w->ack_frame != WNET_NO_FRAME && w->ack_frame >= agreed_frame) return 0;
    return w->last_tx_tb == 0u || (uint32_t)(now_tb - w->last_tx_tb) >= (ticks_per_frame * 4u);
}

size_t wnet_encode_watch_packet(const struct wnet_sync* s, struct wnet_watch_peer* w, uint32_t agreed_frame,
                                uint8_t* out, size_t cap, const struct wnet_ckpt* ckpt, int stop_flag) {
    uint32_t base;
    size_t at;

    if (s == 0 || w == 0 || !w->active || w->dropped || out == 0 || cap < 16u || agreed_frame == WNET_NO_FRAME) {
        return 0u;
    }
    if (s->map.total_players < 2u || s->map.total_players > WNET_MAX_SEATS) return 0u;

    base = (w->ack_frame == WNET_NO_FRAME) ? 0u : (w->ack_frame + 1u);
    /* A departing host may be waiting for a frame that never arrived.
     * Send a header-only stop rather than trying to encode missing input. */
    if (stop_flag) base = agreed_frame + 1u;
    else if (base > agreed_frame) return 0u;

    at = wnet_encode_common(s, base, agreed_frame, out, cap, ckpt, 2u | (stop_flag ? 1u : 0u));
    if (at == 0u) {
        /* If the watcher's oldest unconfirmed frame (or its delta baseline) wrapped out
         * of the 64-frame ring, drop the watcher without blocking play. */
        if (base <= agreed_frame && cap >= 128u) w->dropped = 1u;
        return 0u;
    }
    if (base <= agreed_frame && out[15] > 0u) w->last_sent_frame = base + out[15] - 1u;
    return at;
}

int wnet_decode_watch_packet(struct wnet_sync* s, const uint8_t* in, size_t len, struct wnet_rx_info* info) {
    if (s == 0 || in == 0 || len < 16u || info == 0) return 0;
    if ((in[12] & WNET_PKT_WATCH_ACK) != 0u) return 0;
    if (in[13] != 0u || in[14] != s->map.total_players) return 0;
    return wnet_decode_packet(s, in, len, info);
}

size_t wnet_encode_watch_ack(struct wnet_sync* s, uint16_t local_port, uint8_t* out, size_t cap) {
    if (s == 0 || out == 0 || cap < 16u) return 0u;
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
    if (in == 0 || len < 16u || out_ack_frame == 0) return 0;
    if (wnet_be32(in + 0u) != WNET_MAGIC_INPUT) return 0;
    if ((in[12] & WNET_PKT_WATCH_ACK) == 0u || in[14] != 0u || in[15] != 0u) return 0;
    *out_ack_frame = wnet_be32(in + 4u);
    if (out_port != 0) *out_port = (uint16_t)wnet_be32(in + 8u);
    return 1;
}
