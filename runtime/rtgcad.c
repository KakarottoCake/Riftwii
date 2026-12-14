/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-FileCopyrightText: 2017 Alex Chadwick (wup-028-bslug) <https://github.com/Chadderz121/wup-028-bslug> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The WUP-028 driver (rtgcad.h). */
#include "rtgcad.h"

#define BIT(tag) (1u << (tag))
#define TAG_OF(value) ((value) & 15u)
#define GEN_OF(value) (((value) >> 4) & 0x00FFFFFFu)

/* What the USB pads (HID, Xbox 360, Switch Pro) add is reached only
 * through these fields. The adapter-only pad blob (GCAD_ADAPTER_ONLY,
 * runtime/pad, used when no other USB pad can be used in the game) reads
 * them as empty, so the compiler leaves all of that code out: the same
 * struct layout, about half the code (wiiu#45). Writes use the fields.
 * Pad links are reached through GCAD_PEER: a game's own layout packs them
 * GCAD_LINK_BYTES apart, a gcad_hub sizeof(gcad) apart (peer_stride). */
#ifdef GCAD_ADAPTER_ONLY
#define GCAD_PEERS(g) ((void)(g), (gcad*)0)
#define GCAD_NPEERS(g) ((void)(g), 0u)
#define GCAD_PEER(g, i) ((void)(g), (void)(i), (gcad*)0)
#define GCAD_MAPPING(g) ((void)(g), (const rthid_layout*)0)
#define GCAD_VEN(g) ((void)(g), 0)
#define GCAD_VEN_LIST(g) ((void)(g), (gcad*)0)
#define GCAD_CATALOG(g) ((void)(g), (const rthid_catalog*)0)
#define GCAD_XBOX(g) ((void)(g), (gcad_xbox_layout*)0)
#else
#define GCAD_PEERS(g) ((g)->peers)
#define GCAD_NPEERS(g) ((uint32_t)(g)->peer_count)
#define GCAD_PEER(g, i) ((gcad*)(void*)((uint8_t*)(g)->peers + (uint32_t)(i) * (g)->peer_stride))
#define GCAD_MAPPING(g) ((g)->mapping)
#define GCAD_VEN(g) ((g)->ven)
#define GCAD_VEN_LIST(g) ((g)->ven_list)
#define GCAD_CATALOG(g) ((g)->catalog)
#define GCAD_XBOX(g) ((g)->xbox)
#endif
/* The USB pads blob (GCAD_PADS_ONLY, runtime/pad): for a code build
 * started with USB pads plugged in but no adapter, Switch Pro Controller
 * or DualShock 3, the only ones it can then serve (#496). Without the
 * adapter's own code (its reports, start command, rumble and the hunt
 * for it in the device list) and the two pads' start-ups, about 6 KB less
 * of the game's memory than the full blob. */
/* And the lean blob (GCAD_NO_SPECIAL): for a code build started with the
 * adapter and other USB pads but no Switch Pro Controller or DualShock 3,
 * the full blob without those two's start-ups (about 3 KB). A large code
 * build with the adapter and a DualSense or an Xbox 360 pad can need it to
 * load a match (in Dolphin, 800 bytes spare and 1,312 short with the full
 * blob, 3,808 and 1,696 spare with this one). */
#ifdef GCAD_PADS_ONLY
#define ADAPTER_CODE 0
#define SPECIAL_PADS 0
#elif defined(GCAD_NO_SPECIAL)
#define ADAPTER_CODE 1
#define SPECIAL_PADS 0
#else
#define ADAPTER_CODE 1
#define SPECIAL_PADS 1
#endif

uint32_t gcad_get32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

void gcad_put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void zero(void* p, uint32_t n) {
    volatile uint8_t* b = (volatile uint8_t*)p;  /* volatile: not turned into a memset call */
    uint32_t i;
    for (i = 0; i < n; ++i) b[i] = 0;
}

static uint32_t elapsed(uint32_t now, uint32_t then) { return now - then; }

static uint32_t ms(const gcad* g, uint32_t n) { return n * g->ticks_per_ms; }

static int ps3(const gcad* g) {
    if (!SPECIAL_PADS) return 0;
    return GCAD_MAPPING(g) && GCAD_MAPPING(g)->vid == (GCAD_PS3_VID_PID >> 16) &&
           GCAD_MAPPING(g)->pid == (GCAD_PS3_VID_PID & 0xFFFFu);
}

static int switch_pro(const gcad* g) {
    if (!SPECIAL_PADS) return 0;
    return GCAD_MAPPING(g) && !GCAD_VEN(g) && GCAD_MAPPING(g)->vid == (GCAD_SWITCH_VID_PID >> 16) &&
           GCAD_MAPPING(g)->pid == (GCAD_SWITCH_VID_PID & 0xFFFFu);
}

/* The stick's dead zone and full reach, on the report's top byte: an
 * Xbox 360 stick at rest reads up to about 20 of 128 on worn pads, and a
 * GameCube stick reaches about 104 at its gate. */
#define XBOX_DEADZONE 24
#define XBOX_STICK_REACH 104
/* A trigger this far down (of 255) also presses the GameCube's L or R,
 * as the GameCube's own triggers click at the end of their travel. */
#define XBOX_TRIGGER_CLICK 230u

static int8_t xbox_axis(const uint8_t* p) {
    /* Signed 16-bit little endian, up positive as on the GameCube. */
    const int32_t raw = (int16_t)(uint16_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8));
    const int32_t value = raw >> 8;
    int32_t magnitude = value < 0 ? -value : value;
    if (magnitude <= XBOX_DEADZONE) return 0;
    magnitude = (magnitude - XBOX_DEADZONE) * XBOX_STICK_REACH / (128 - XBOX_DEADZONE);
    if (magnitude > 127) magnitude = 127;
    return (int8_t)(value < 0 ? -magnitude : magnitude);
}

/* Report type 0, at least 0x14 bytes long: buttons at 2 and 3, the
 * triggers at 4 and 5, then the two sticks. LED and rumble status
 * reports (types 1, 3, 8) carry no input. Beyond the GameCube shape
 * (gcad_pad.extra): LB and RB as L and R, the triggers as ZL and ZR, Back
 * as -, Guide as HOME. */
int gcad_xbox_decode(const uint8_t* report, uint32_t bytes, gcad_pad* out) {
    uint16_t buttons = 0;
    uint8_t dpad, face;
    uint32_t extra;
    if (!report || !out || bytes < GCAD_XBOX_REPORT_BYTES || report[0] != 0 || report[1] < 0x14) return 0;
    dpad = report[2];
    face = report[3];
    if (dpad & 0x01) buttons |= GCAD_PAD_UP;
    if (dpad & 0x02) buttons |= GCAD_PAD_DOWN;
    if (dpad & 0x04) buttons |= GCAD_PAD_LEFT;
    if (dpad & 0x08) buttons |= GCAD_PAD_RIGHT;
    if (dpad & 0x10) buttons |= GCAD_PAD_START;
    if (face & 0x03) buttons |= GCAD_PAD_Z;  /* either bumper */
    if (face & 0x10) buttons |= GCAD_PAD_A;
    if (face & 0x20) buttons |= GCAD_PAD_B;
    if (face & 0x40) buttons |= GCAD_PAD_X;
    if (face & 0x80) buttons |= GCAD_PAD_Y;
    out->trigger_l = report[4];
    out->trigger_r = report[5];
    if (report[4] >= XBOX_TRIGGER_CLICK) buttons |= GCAD_PAD_L;
    if (report[5] >= XBOX_TRIGGER_CLICK) buttons |= GCAD_PAD_R;
    /* As bit moves, not six tests (the bits as gcad_pad.extra has them):
     * LB 0x01 and RB 0x02 in place, Back 0x20 to 0x10, Guide 0x04 to 0x20;
     * ZL and ZR from the triggers, as the GameCube L and R above. */
    extra = GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_HAS_HOME | (face & 0x03u) | ((dpad & 0x20u) >> 1) | ((face & 0x04u) << 3) |
            ((buttons & GCAD_PAD_L) ? GCAD_EXTRA_ZL : 0u) | ((buttons & GCAD_PAD_R) ? GCAD_EXTRA_ZR : 0u);
    /* The Guide button, or Back with Start, holds the way back's
     * L+R+Z+Start, which no player reaches on this pad otherwise. */
    if ((face & 0x04) || (dpad & 0x30) == 0x30) {
        buttons |= GCAD_PAD_L | GCAD_PAD_R | GCAD_PAD_Z | GCAD_PAD_START;
    }
    out->buttons = buttons;
    out->stick_x = xbox_axis(report + 6);
    out->stick_y = xbox_axis(report + 8);
    out->substick_x = xbox_axis(report + 10);
    out->substick_y = xbox_axis(report + 12);
    out->wireless = 0;  /* wired: it has motors */
#if GCAD_EXTRAS
    out->extra = (uint8_t)extra;
#else
    (void)extra;
#endif
    return 1;
}

/* The built-in layout: no config file (rthid_layout_builtin);
 * gcad_xbox_decode reads the report. Rumble: both motors full, or both
 * off, one 8-byte message each (on, then off, after the layout). */
static void xbox_mapping(gcad_xbox_layout* x, uint32_t vid_pid) {
    rthid_layout* m = &x->layout;
    uint32_t i;
    rthid_layout_builtin(m, vid_pid, GCAD_XBOX_REPORT_BYTES);
    for (i = 0; i < sizeof(x->rumble); ++i) x->rumble[i] = 0;
    m->size = (uint16_t)RTHID_LAYOUT_BYTES(GCAD_XBOX_RUMBLE_BYTES);
    m->rumble_type = 1;
    m->rumble_bytes = GCAD_XBOX_RUMBLE_BYTES;
    m->rumble_transfer = GCAD_XBOX_RUMBLE_BYTES;
    m->rumble_count = 1;
    x->rumble[1] = 8;                          /* on: message 0, 8 bytes long */
    x->rumble[GCAD_XBOX_RUMBLE_BYTES + 1] = 8; /* off: the same */
    x->rumble[3] = 0xFF;                       /* the big motor */
    x->rumble[4] = 0xFF;                       /* the small one */
}

/* A Switch Pro stick's reach from its middle in its 12-bit units: about
 * 1,500 each way, the figure Linux's hid-nintendo falls back on when a
 * pad's own calibration can't be read (RiftWii doesn't read it). Scaled to
 * a GameCube stick's reach at its gate, as for the Xbox 360 pad. */
#define SWITCH_STICK_REACH 1500

static int switch_input(const uint8_t* report, uint32_t bytes) {
    return report && bytes >= GCAD_SWITCH_REPORT_BYTES && (report[0] == 0x30 || report[0] == 0x21);
}

/* Each stick is two 12-bit values in three bytes: x in the first byte and
 * the low half of the second, y in the second's high half and the third. */
static uint32_t switch_x(const uint8_t* stick) {
    return (uint32_t)stick[0] | ((uint32_t)(stick[1] & 0x0F) << 8);
}

static uint32_t switch_y(const uint8_t* stick) {
    return ((uint32_t)stick[1] >> 4) | ((uint32_t)stick[2] << 4);
}

static int8_t switch_axis(uint32_t raw, uint8_t origin) {
    /* The origin keeps the top 8 bits; its middle is half a step above. */
    const int32_t middle = ((int32_t)origin << 4) | 8;
    int32_t value = ((int32_t)raw - middle) * XBOX_STICK_REACH / SWITCH_STICK_REACH;
    if (value > 127) value = 127;
    if (value < -127) value = -127;
    return (int8_t)value;
}

int gcad_switch_sticks(const uint8_t* report, uint32_t bytes, uint8_t sticks[4]) {
    if (!sticks || !switch_input(report, bytes)) return 0;
    sticks[0] = (uint8_t)(switch_x(report + 6) >> 4);
    sticks[1] = (uint8_t)(switch_y(report + 6) >> 4);
    sticks[2] = (uint8_t)(switch_x(report + 9) >> 4);
    sticks[3] = (uint8_t)(switch_y(report + 9) >> 4);
    return 1;
}

/* Buttons at 3 (the right side's), 4 (the middle's) and 5 (the left
 * side's). A, B, X and Y keep their names; ZL and ZR are the GameCube's
 * L and R pressed all the way, R is Z and + is Start. Beyond the GameCube
 * shape (gcad_pad.extra): L, R, ZL and ZR as themselves, - and HOME;
 * Capture is left free. */
int gcad_switch_decode(const uint8_t* report, uint32_t bytes, const uint8_t origin[4], gcad_pad* out) {
    uint16_t buttons = 0;
    uint8_t right, middle, left;
    uint32_t extra;
    if (!out || !origin || !switch_input(report, bytes)) return 0;
    right = report[3];
    middle = report[4];
    left = report[5];
    if (right & 0x01) buttons |= GCAD_PAD_Y;
    if (right & 0x02) buttons |= GCAD_PAD_X;
    if (right & 0x04) buttons |= GCAD_PAD_B;
    if (right & 0x08) buttons |= GCAD_PAD_A;
    if (right & 0x40) buttons |= GCAD_PAD_Z;      /* R */
    if (right & 0x80) buttons |= GCAD_PAD_R;      /* ZR */
    if (middle & 0x02) buttons |= GCAD_PAD_START; /* + */
    if (left & 0x01) buttons |= GCAD_PAD_DOWN;
    if (left & 0x02) buttons |= GCAD_PAD_UP;
    if (left & 0x04) buttons |= GCAD_PAD_RIGHT;
    if (left & 0x08) buttons |= GCAD_PAD_LEFT;
    if (left & 0x80) buttons |= GCAD_PAD_L;       /* ZL */
    /* As bit moves, not six tests (the bits as gcad_pad.extra has them):
     * L (left 0x40) to 0x01, R (right 0x40) to 0x02, ZL (left 0x80) to
     * 0x04, ZR (right 0x80) to 0x08, - (middle 0x01) to 0x10, HOME
     * (middle 0x10) to 0x20. */
    extra = GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_HAS_HOME | ((left & 0x40u) >> 6) | ((right & 0x40u) >> 5) | ((left & 0x80u) >> 5) |
            ((right & 0x80u) >> 4) | ((middle & 0x01u) << 4) | ((middle & 0x10u) << 1);
    out->buttons = buttons;
    out->trigger_l = (left & 0x80) ? 255 : 0;
    out->trigger_r = (right & 0x80) ? 255 : 0;
    out->stick_x = switch_axis(switch_x(report + 6), origin[0]);
    out->stick_y = switch_axis(switch_y(report + 6), origin[1]);
    out->substick_x = switch_axis(switch_x(report + 9), origin[2]);
    out->substick_y = switch_axis(switch_y(report + 9), origin[3]);
    out->wireless = 1;  /* no motor: rumble isn't sent to it */
#if GCAD_EXTRAS
    out->extra = (uint8_t)extra;
#else
    (void)extra;
#endif
    return 1;
}

/* The list a pad link's device came from. */
static gcad* list_owner(gcad* g) {
    return GCAD_VEN(g) && g->owner && GCAD_VEN_LIST(g->owner) ? GCAD_VEN_LIST(g->owner) : g->owner;
}

/* Retained for game reports, and emitted once per plugged-in pad/step.
 * Retries must not fill the menu queue or the game's trace with repeats. */
static void hid_diagnostic(gcad* g, uint32_t step, uint32_t detail, int32_t result) {
    if (!GCAD_MAPPING(g) || (g->diagnostic_seen & BIT(step))) return;
    g->diagnostic_seen |= BIT(step);
    g->diagnostic_detail[step] = detail;
    g->diagnostic_result[step] = result;
    gcad_env_event(g, GCAD_EV_HID_DIAG, step | (detail << 8), result);
}

static uint32_t diagnostic_step(uint32_t step) {
    if (step == GCAD_STEP_RESUME) return GCAD_HID_RESUME;
    if (step == GCAD_STEP_INFO) return GCAD_HID_INFO;
    if (step == GCAD_STEP_CTRL) return GCAD_HID_WAKE;
    if (step == GCAD_STEP_INIT) return GCAD_HID_OUTPUT;
    if (step == GCAD_STEP_RUMBLE) return GCAD_HID_RUMBLE;
    return GCAD_HID_POLL;
}

int32_t gcad_find_v4(const uint8_t* list, uint32_t list_bytes) {
    /* Entries: [total size][device id][descriptors...], sizes counted in
     * bytes and padded to 4; 0xFFFFFFFF ends the list. The device
     * descriptor's third word holds VID and PID (wiibrew). */
    uint32_t at = 0;
    while (at + 20 <= list_bytes) {
        const uint32_t size = gcad_get32(list + at);
        if (size == 0xFFFFFFFFu || size < 20 || (size & 3) != 0 || size > list_bytes - at) break;
        if (gcad_get32(list + at + 16) == GCAD_VID_PID) return (int32_t)gcad_get32(list + at + 4);
        at += size;
    }
    return -1;
}

int32_t gcad_find_v5(const uint8_t* list, uint32_t count) {
    /* Entries of 12 bytes: device id, VID, PID, ... (wiibrew). */
    uint32_t i;
    if (count > 32) count = 32;
    for (i = 0; i < count; ++i) {
        const uint8_t* e = list + i * 12;
        if (gcad_get32(e + 4) == GCAD_VID_PID) return (int32_t)gcad_get32(e);
    }
    return -1;
}

static int8_t relative(uint8_t raw, uint8_t origin) {
    const int32_t v = (int32_t)raw - (int32_t)origin;
    return (int8_t)(v < -128 ? -128 : v > 127 ? 127 : v);
}

static uint8_t above(uint8_t raw, uint8_t origin) { return raw > origin ? (uint8_t)(raw - origin) : 0; }

int gcad_decode(const uint8_t raw[9], const uint8_t origin[6], gcad_pad* out) {
    /* Status: bit 4 wired, bit 5 wireless (Dolphin's GCAdapter.cpp). */
    const uint8_t status = raw[0], b1 = raw[1], b2 = raw[2];
    uint16_t buttons = 0;
    if ((status & 0x30) == 0) return 0;
    if (b1 & 0x01) buttons |= GCAD_PAD_A;
    if (b1 & 0x02) buttons |= GCAD_PAD_B;
    if (b1 & 0x04) buttons |= GCAD_PAD_X;
    if (b1 & 0x08) buttons |= GCAD_PAD_Y;
    if (b1 & 0x10) buttons |= GCAD_PAD_LEFT;
    if (b1 & 0x20) buttons |= GCAD_PAD_RIGHT;
    if (b1 & 0x40) buttons |= GCAD_PAD_DOWN;
    if (b1 & 0x80) buttons |= GCAD_PAD_UP;
    if (b2 & 0x01) buttons |= GCAD_PAD_START;
    if (b2 & 0x02) buttons |= GCAD_PAD_Z;
    if (b2 & 0x04) buttons |= GCAD_PAD_R;
    if (b2 & 0x08) buttons |= GCAD_PAD_L;
    out->buttons = buttons;
    /* The SDK reports sticks and triggers against the origin the pad
     * sent when it was plugged in; the adapter sends raw values
     * (sticks centred near 128). */
    out->stick_x = relative(raw[3], origin[0]);
    out->stick_y = relative(raw[4], origin[1]);
    out->substick_x = relative(raw[5], origin[2]);
    out->substick_y = relative(raw[6], origin[3]);
    out->trigger_l = above(raw[7], origin[4]);
    out->trigger_r = above(raw[8], origin[5]);
    out->wireless = (status & 0x10) == 0;
#if GCAD_EXTRAS
    out->extra = 0;  /* a GameCube controller has nothing beyond its own buttons */
#endif
    return 1;
}

int gcad_pad_moved(const gcad_pad* before, const gcad_pad* now) {
    /* Newer SDKs take 10 steps for a GameCube controller's sticks and
     * triggers, older ones a change of 9 in the value squared; 10 is the
     * newer rule, and the same for every game. One loop over the six
     * axes keeps the in-game blob small. */
    const int32_t was[6] = {before->stick_x,    before->stick_y,   before->substick_x,
                            before->substick_y, before->trigger_l, before->trigger_r};
    const int32_t is[6] = {now->stick_x, now->stick_y, now->substick_x, now->substick_y, now->trigger_l, now->trigger_r};
    uint32_t axis;
    if (now->buttons != before->buttons) return 1;
#if GCAD_EXTRAS
    /* A USB pad's L, R, ZL, ZR, - or HOME alone is a press too. */
    if (now->extra != before->extra) return 1;
#endif
    for (axis = 0; axis < 6; ++axis) {
        const int32_t distance = is[axis] > was[axis] ? is[axis] - was[axis] : was[axis] - is[axis];
        if (distance >= GCAD_ACTIVE_STEP) return 1;
    }
    return 0;
}

static uint32_t tag_value(gcad* g, uint32_t tag) {
    return tag | ((g->generation & 0x00FFFFFFu) << 4) | (g->slot << 28);
}

static void failed(gcad* g, uint32_t step, int32_t result) {
    ++g->errors;
    g->last_error = result;
    g->last_error_step = step;
}

/* Submissions: set the slot busy, undo it when IOS refused at once. */
static int ioctl_(gcad* g, uint32_t tag, uint32_t step, uint32_t cmd, void* in, uint32_t in_len, void* out,
                  uint32_t out_len) {
    int32_t r;
    g->busy |= BIT(tag);
    r = gcad_env_ioctl(g, tag_value(g, tag), cmd, in, in_len, out, out_len);
    if (r < 0) {
        g->busy &= ~BIT(tag);
        failed(g, step, r);
        gcad_env_event(g, GCAD_EV_SUBMIT_FAIL, tag | (step << 8), r);
        /* A cancel has no start-up step of its own to name (it would read
         * as the first poll, and keep the real one out of the log). */
        if (step != GCAD_STEP_CANCEL)
            hid_diagnostic(g, ps3(g) && tag == GCAD_TAG_OUT ? g->output_step : diagnostic_step(step), 1, r);
        return 0;
    }
    return 1;
}

static int ioctlv_(gcad* g, uint32_t tag, uint32_t step, uint32_t cmd, void* msg, void* data, uint32_t data_len,
                   int data_in) {
    int32_t r;
    g->busy |= BIT(tag);
    r = gcad_env_ioctlv(g, tag_value(g, tag), cmd, msg, 0x40, data, data_len, data_in);
    if (r < 0) {
        g->busy &= ~BIT(tag);
        failed(g, step, r);
        gcad_env_event(g, GCAD_EV_SUBMIT_FAIL, tag | (step << 8), r);
        /* A cancel has no start-up step of its own to name (it would read
         * as the first poll, and keep the real one out of the log). */
        if (step != GCAD_STEP_CANCEL)
            hid_diagnostic(g, ps3(g) && tag == GCAD_TAG_OUT ? g->output_step : diagnostic_step(step), 1, r);
        return 0;
    }
    return 1;
}

static void set_stale(gcad* g) {
    uint32_t i;
    g->stale = 1;
    for (i = 0; i < g->port_count; ++i) {
        g->port[i].raw[0] = 0;
        g->port[i].origin_valid = 0;
        g->port[i].recal_active = 0;
        g->port[i].rumble_want = 0;
    }
}

/* Whether one of a report's six analog bytes (stick x, y, substick x, y,
 * L, R) reads as a pad at rest: a stick near the middle, a trigger let
 * go. */
static int axis_at_rest(uint32_t axis, uint8_t value) {
    if (axis >= 4) return value <= GCAD_ORIGIN_TRIGGER_MAX;
    return value >= 128 - GCAD_ORIGIN_SPREAD && value <= 128 + GCAD_ORIGIN_SPREAD;
}

static int pad_at_rest(const uint8_t analog[6]) {
    uint32_t axis;
    for (axis = 0; axis < 6; ++axis) {
        if (!axis_at_rest(axis, analog[axis])) return 0;
    }
    return 1;
}

/* Counts each axis's readings at rest in a row, each within
 * GCAD_ORIGIN_STEADY_STEP of the one before; whether all six have reached
 * GCAD_ORIGIN_STEADY_READS. */
static int count_steady(gcad* g, uint32_t port, const uint8_t analog[6]) {
    uint32_t axis;
    int all = 1;
    for (axis = 0; axis < 6; ++axis) {
        uint8_t* reads = &g->port[port].steady_reads[axis];
        const int d = (int)analog[axis] - (int)g->port[port].steady[axis];
        if (!axis_at_rest(axis, analog[axis])) {
            *reads = 0;
        } else if (*reads != 0 && d <= GCAD_ORIGIN_STEADY_STEP && d >= -GCAD_ORIGIN_STEADY_STEP) {
            if (*reads < GCAD_ORIGIN_STEADY_READS) ++*reads;
        } else {
            *reads = 1;
        }
        g->port[port].steady[axis] = analog[axis];
        if (*reads < GCAD_ORIGIN_STEADY_READS) all = 0;
    }
    return all;
}

static void origin_event(gcad* g, uint32_t port, uint32_t how, const uint8_t analog[6]) {
    const uint32_t triggers = (uint32_t)analog[4] << 16 | (uint32_t)analog[5] << 24;
    const uint32_t sticks =
        (uint32_t)analog[0] << 24 | (uint32_t)analog[1] << 16 | (uint32_t)analog[2] << 8 | analog[3];
    gcad_env_event(g, GCAD_EV_ORIGIN, port | how << 8 | triggers, (int32_t)sticks);
}

/* `how` is GCAD_ORIGIN_*: with GCAD_ORIGIN_MIDDLE an axis not at rest
 * takes the middle (a trigger 0) instead of its reading. */
static void set_origin(gcad* g, uint32_t port, const uint8_t analog[6], uint32_t how) {
    uint32_t axis;
    uint8_t* origin = g->port[port].origin;
    for (axis = 0; axis < 6; ++axis) {
        const uint8_t middle = axis < 4 ? 128 : 0;
        /* At the end of the wait an axis that never settled at rest
         * takes the middle, not whatever it reads at that moment. */
        const int off = how == GCAD_ORIGIN_MIDDLE && g->port[port].steady_reads[axis] < GCAD_ORIGIN_STEADY_READS;
        origin[axis] = off ? middle : analog[axis];
    }
    g->port[port].origin_valid = 1;
    origin_event(g, port, how, origin);
}

/* While a port has no origin: takes one from steady readings at rest, or
 * the middle for the axes still off after GCAD_ORIGIN_WAIT_MS (take_report
 * says why). `appearing`: the port's first reading since it was empty. */
static void wait_for_origin(gcad* g, uint32_t port, int appearing, const uint8_t analog[6], uint32_t now) {
    uint32_t axis;
    if (appearing) {
        g->port[port].origin_since = now;
        for (axis = 0; axis < 6; ++axis) g->port[port].steady_reads[axis] = 0;
        /* Once per wait, so a log shows what was passed over. */
        if (!pad_at_rest(analog)) origin_event(g, port, GCAD_ORIGIN_PASSED, analog);
    }
    if (count_steady(g, port, analog)) {
        set_origin(g, port, analog, GCAD_ORIGIN_RESTING);
    } else if (elapsed(now, g->port[port].origin_since) >= ms(g, GCAD_ORIGIN_WAIT_MS)) {
        set_origin(g, port, analog, GCAD_ORIGIN_MIDDLE);
    }
}

/* X+Y+Start `held` for GCAD_RECAL_MS: a new origin, as the GameCube pad
 * itself does, once per hold. */
static void hold_to_recalibrate(gcad* g, uint32_t port, int held, const uint8_t analog[6], uint32_t now) {
    if (!held) {
        g->port[port].recal_active = 0;
    } else if (!g->port[port].recal_active) {
        g->port[port].recal_active = 1;
        g->port[port].recal_since = now;
    } else if (g->port[port].recal_active == 1 && elapsed(now, g->port[port].recal_since) >= ms(g, GCAD_RECAL_MS)) {
        set_origin(g, port, analog, GCAD_ORIGIN_RECAL);
        g->port[port].recal_active = 2;
    }
}

/* A discovery record for the configured pads: `answered` 0 when the list
 * was asked for, 1 when it came back. Each kind repeats only with a new
 * result. */
static void discovery_event(gcad* g, uint32_t answered, int32_t result) {
    const uint8_t seen = (uint8_t)(1u << answered);
    if (!GCAD_CATALOG(g) || !GCAD_CATALOG(g)->count) return;
    if ((g->discovery_seen & seen) && g->discovery_result[answered] == result) return;
    g->discovery_seen |= seen;
    g->discovery_result[answered] = result;
    gcad_env_event(g, GCAD_EV_HID_LIST, GCAD_HID_DISCOVERY | (answered << 8), result);
}

static void submit_change(gcad* g, uint32_t now) {
    g->change_step = GCAD_STEP_CHANGE;
    g->change_time = now;
    if (g->version == 4) {
        if (!ioctl_(g, GCAD_TAG_CHANGE, GCAD_STEP_CHANGE, GCAD_V4_GET_DEVICE_CHANGE, 0, 0, g->change, 0x600)) {
            g->change_failed = 1;
        }
    } else if (!ioctl_(g, GCAD_TAG_CHANGE, GCAD_STEP_CHANGE, GCAD_V5_GET_DEVICE_CHANGE, 0, 0, g->change, 0x180)) {
        g->change_failed = 1;
    }
    discovery_event(g, 0, (g->busy & BIT(GCAD_TAG_CHANGE)) ? 0 : g->last_error);
}

static int setup_waiting(const gcad* g) {
    uint32_t i;
    if (g->link == GCAD_LINK_SETTLE || g->link == GCAD_LINK_SETUP) return 1;
    if (GCAD_PEERS(g)) {
        for (i = 0; i < GCAD_NPEERS(g); ++i) {
            const gcad* peer = GCAD_PEER(g, i);
            if (peer->link == GCAD_LINK_SETTLE || peer->link == GCAD_LINK_SETUP) return 1;
        }
    }
    return 0;
}

static void submit_finish(gcad* g, uint32_t now) {
    if (setup_waiting(g)) {
        g->finish_pending = 1;
        return;
    }
    g->finish_pending = 0;
    g->change_step = GCAD_STEP_FINISH;
    if (!ioctl_(g, GCAD_TAG_CHANGE, GCAD_STEP_FINISH, GCAD_V5_ATTACH_FINISH, 0, 0, 0, 0)) {
        /* Nothing more to do on this list; list again. */
        submit_change(g, now);
    }
}

/* v5 setup: resume, then the device's parameters. No Attach: IOS 58
 * lists the adapter as attached already, and neither libogc's
 * USB_OpenDevice nor Nintendont's HID driver sends one. */
static void submit_setup(gcad* g, uint32_t step) {
    zero(g->setup_in, sizeof(g->setup_in));
    gcad_put32(g->setup_in, (uint32_t)g->dev_id);
    g->setup_step = (uint8_t)step;
    if (step == GCAD_STEP_RESUME) {
        gcad_put32(g->setup_in + 8, 1);  /* byte 11: resume */
        ioctl_(g, GCAD_TAG_SETUP, step, GCAD_V5_SUSPEND_RESUME, g->setup_in, 0x20, 0, 0);
    } else {
        /* ven checks for exactly 0xC0 bytes, hid for 0x60. ven's in
         * buffer has the alternate setting at 8: 0, the gamepad's. */
        zero(g->setup_out, sizeof(g->setup_out));
        ioctl_(g, GCAD_TAG_SETUP, step, GCAD_V5_GET_DEVICE_INFO, g->setup_in, 0x20, g->setup_out,
               GCAD_VEN(g) ? GCAD_VEN_INFO_BYTES : 0x60);
    }
}

/* The v4 request block: 16 bytes of padding, device, then the fields. */
static void v4_request(gcad* g, uint8_t* msg, uint32_t endpoint, void* data, uint32_t len) {
    zero(msg, 0x40);
    gcad_put32(msg + 16, (uint32_t)g->dev_id);
    gcad_put32(msg + 20, endpoint);
    gcad_put32(msg + 24, len);
    gcad_put32(msg + 28, gcad_env_address(g, data));
}

static void v5_message(gcad* g, uint8_t* msg, uint32_t out) {
    zero(msg, 0x40);
    gcad_put32(msg, (uint32_t)g->dev_id);
    if (GCAD_VEN(g)) {
        msg[14] = (uint8_t)(out ? g->endpoint_out : g->endpoint_in);  /* ven: the endpoint itself */
    } else {
        gcad_put32(msg + 8, out);  /* non-zero: the interrupt OUT endpoint */
    }
}

static int send_out(gcad* g, uint32_t step, uint32_t len) {
    gcad_env_flush(g, g->out_data, sizeof(g->out_data));
    if (g->version == 4) {
        v4_request(g, g->out_msg, g->endpoint_out, g->out_data, len);
        return ioctl_(g, GCAD_TAG_OUT, step, GCAD_V4_INTERRUPT_OUT, g->out_msg, 32, 0, 0);
    }
    v5_message(g, g->out_msg, 1);
    return ioctlv_(g, GCAD_TAG_OUT, step, GCAD_V5_INTERRUPT, g->out_msg, g->out_data, len, 1);
}

static void link_failed(gcad* g, uint32_t now, uint32_t link) {
    hid_diagnostic(g, GCAD_HID_BLOCKED, g->link, g->last_error);
    g->link = (uint8_t)link;
    g->link_time = now;
    set_stale(g);
}

/* Cancels the transfer in flight on the IN or OUT tag's endpoint, on the
 * STOP slot; that transfer then comes back with an error. */
static int cancel_transfer(gcad* g, uint32_t tag) {
    const int out = tag == GCAD_TAG_OUT;
    zero(g->stop_msg, sizeof(g->stop_msg));
    gcad_put32(g->stop_msg, (uint32_t)g->dev_id);
    if (g->version == 4) {
        g->stop_msg[4] = out ? g->endpoint_out : g->endpoint_in;
        return ioctl_(g, GCAD_TAG_STOP, GCAD_STEP_CANCEL, GCAD_V4_CANCEL_INTERRUPT, g->stop_msg, 8, 0, 0);
    }
    /* hid: 1 for IN, 2 for OUT; ven: the endpoint */
    g->stop_msg[8] = GCAD_VEN(g) ? (out ? g->endpoint_out : g->endpoint_in) : (out ? 2 : 1);
    return ioctl_(g, GCAD_TAG_STOP, GCAD_STEP_CANCEL, GCAD_V5_CANCEL_ENDPOINT, g->stop_msg, 0x20, 0, 0);
}

/* Class requests use separate messages on each request slot. This is
 * also Polltype=0's PS3 input path; it never shares the rumble buffer. */
static int control(gcad* g, uint32_t tag, uint32_t step, uint8_t* msg,
                   uint8_t* data, uint32_t bytes, uint8_t type, uint8_t request, uint16_t value) {
    zero(msg, 0x40);
    gcad_env_flush(g, data, bytes);
    if (g->version == 4) {
        gcad_put32(msg + 16, (uint32_t)g->dev_id);
        msg[20] = type;
        msg[21] = request;
        msg[22] = (uint8_t)(value >> 8);
        msg[23] = (uint8_t)value;
        msg[25] = g->interface_number;
        msg[26] = (uint8_t)(bytes >> 8);
        msg[27] = (uint8_t)bytes;
        gcad_put32(msg + 28, gcad_env_address(g, data));
        return ioctl_(g, tag, step, GCAD_V4_CONTROL, msg, 32, 0, 0);
    }
    gcad_put32(msg, (uint32_t)g->dev_id);
    msg[8] = type;
    msg[9] = request;
    msg[10] = (uint8_t)(value >> 8);
    msg[11] = (uint8_t)value;
    msg[13] = g->interface_number;
    return ioctlv_(g, tag, step, GCAD_V5_CONTROL, msg, data, bytes, (type & 0x80) == 0);
}

static void submit_poll(gcad* g);

static void reports_started(gcad* g, uint32_t now) {
    uint32_t i;
    g->link = GCAD_LINK_POLL;
    ++g->links;
    g->data_time = now;
    if (!GCAD_MAPPING(g)) gcad_env_event(g, GCAD_EV_LINKED, (uint32_t)g->dev_id, 0);
    for (i = 0; i < g->port_count; ++i) g->port[i].rumble_sent = 0xFF;
    /* A Switch Pro start-up read can still be out: its reply is the first poll's. */
    if (!(g->busy & BIT(GCAD_TAG_IN))) submit_poll(g);
    if (g->busy & BIT(GCAD_TAG_IN)) hid_diagnostic(g, GCAD_HID_POLL, 0, 0);
    if (!(g->busy & BIT(GCAD_TAG_IN))) link_failed(g, now, GCAD_LINK_FAILED);
}

/* The wired Switch Pro Controller's start-up, one message at a time on
 * its interrupt OUT endpoint, in the order Linux's and SDL's drivers
 * use: its status (80 01), the handshake (80 02), the faster link between
 * the pad's USB chip and the rest of the pad (80 03), the handshake again
 * (80 02), USB only with no time-out (80 04; without it the pad goes back
 * to Bluetooth), then full input reports (subcommand 03 with 30). The
 * first four are answered on the IN endpoint (81 01, 81 02, 81 03,
 * 81 02), and each answer is read before the next message goes. On the
 * console a 100 ms wait saw no answer to the handshake, and Linux waits
 * about a second, so each answer gets GCAD_SWITCH_ANSWER_MS with reads
 * going on the whole time, and an unanswered handshake is sent once more.
 * A pad already started (by the menu, before a game) sends input reports
 * instead: after SWITCH_READS of them the next message goes. If input
 * reports already flow, the last messages change nothing. */
#define SWITCH_STATUS 0u
#define SWITCH_HANDSHAKE 1u
#define SWITCH_HIGH_SPEED 2u
#define SWITCH_HANDSHAKE_AGAIN 3u
#define SWITCH_USB_ONLY 4u
#define SWITCH_FULL_REPORTS 5u
#define SWITCH_STEPS 6u
#define SWITCH_READS 8u
/* Start-up reads logged per plug-in: the start-up runs again every
 * GCAD_RESCAN_MS while the pad stays silent, and that must not fill the
 * menu's log or a game's trace. */
#define SWITCH_LOGS 16u

/* The 80 xx message a step sends, which its 81 xx answer repeats; 0 for
 * the full-report subcommand. */
static uint8_t switch_command(uint32_t step) {
    if (step == SWITCH_STATUS) return 0x01;
    if (step == SWITCH_HANDSHAKE || step == SWITCH_HANDSHAKE_AGAIN) return 0x02;
    if (step == SWITCH_HIGH_SPEED) return 0x03;
    if (step == SWITCH_USB_ONLY) return 0x04;
    return 0;
}

/* The message sent last waits for its answer. */
static int switch_waits(const gcad* g) {
    return g->switch_step < SWITCH_USB_ONLY;
}

static int switch_answered(const gcad* g) {
    return (g->switch_answers & BIT(g->switch_step)) != 0;
}

static void switch_send(gcad* g, uint32_t now) {
    uint32_t bytes = 2;
    zero(g->out_data, sizeof(g->out_data));
    g->link_time = now;
    g->switch_reads = 0;
    if (g->switch_step == SWITCH_FULL_REPORTS) {
        /* 01: a subcommand, after a counter and both motors' resting
         * rumble state (00 01 40 40 each). */
        g->out_data[0] = 0x01;
        g->out_data[3] = 0x01;
        g->out_data[4] = 0x40;
        g->out_data[5] = 0x40;
        g->out_data[7] = 0x01;
        g->out_data[8] = 0x40;
        g->out_data[9] = 0x40;
        g->out_data[10] = 0x03;
        g->out_data[11] = 0x30;
        bytes = 12;
    } else {
        g->out_data[0] = 0x80;
        g->out_data[1] = switch_command(g->switch_step);
    }
    if (!send_out(g, GCAD_STEP_INIT, bytes)) link_failed(g, now, GCAD_LINK_FAILED);
}

/* The next message, or input once all are sent. */
static void switch_next(gcad* g, uint32_t now) {
    uint32_t detail;
    ++g->switch_step;
    if (g->switch_step < SWITCH_STEPS) {
        switch_send(g, now);
        return;
    }
    detail = g->switch_answers | (uint32_t)g->switch_retried << 4;
    hid_diagnostic(g, GCAD_HID_SWITCH, detail, 0);
    reports_started(g, now);
}

static void switch_start(gcad* g, uint32_t now) {
    g->link = GCAD_LINK_INIT;
    g->switch_step = SWITCH_STATUS;
    g->switch_answers = 0;
    g->switch_retried = 0;
    switch_send(g, now);
}

/* A start-up message went out. */
static void switch_sent(gcad* g, uint32_t now) {
    /* Already answered while the message was still going out: a handshake
     * sent again (the first try's answer), or a read left out from before. */
    if (!switch_waits(g) || switch_answered(g)) {
        switch_next(g, now);
        return;
    }
    g->link_time = now;  /* the answer's time starts now */
    /* A read still out from an earlier message brings the answer too. */
    if (!(g->busy & BIT(GCAD_TAG_IN))) submit_poll(g);
}

/* GCAD_SWITCH_ANSWER_MS without an answer: a handshake goes once more,
 * as SDL's driver retries it; anything else moves on (a pad already
 * started, or a look-alike). */
static void switch_unanswered(gcad* g, uint32_t now) {
    const int handshake = g->switch_step == SWITCH_HANDSHAKE || g->switch_step == SWITCH_HANDSHAKE_AGAIN;
    if (handshake && !(g->switch_retried & BIT(g->switch_step))) {
        g->switch_retried |= (uint8_t)BIT(g->switch_step);
        switch_send(g, now);
        return;
    }
    switch_next(g, now);
}

/* What a start-up read brought, for the log (GCAD_HID_SWITCH_READ), so a
 * failing console run shows what the pad said. Not hid_diagnostic: that
 * keeps one record per step, and this is one per read, up to SWITCH_LOGS. */
static void switch_log_read(gcad* g, int32_t result) {
    const uint32_t length = result > 255 ? 255u : (uint32_t)result;
    const uint32_t detail = switch_command(g->switch_step) | length << 8 | (uint32_t)g->in_data[4] << 16;
    if (g->switch_logs >= SWITCH_LOGS) return;
    ++g->switch_logs;
    gcad_env_event(g, GCAD_EV_HID_DIAG, GCAD_HID_SWITCH_READ | detail << 8, (int32_t)gcad_get32(g->in_data));
}

/* A read during the start-up. */
static void switch_read(gcad* g, int32_t result, uint32_t now) {
    int answer, input;
    if (result < 0) {
        failed(g, GCAD_STEP_POLL, result);
        hid_diagnostic(g, GCAD_HID_POLL_ERROR, 0, result);
        link_failed(g, now, GCAD_LINK_FAILED);
        return;
    }
    gcad_env_invalidate(g, g->in_data, sizeof(g->in_data));
    switch_log_read(g, result);
    /* 80 04 or the subcommand is going out: the first poll goes once the
     * last message is out. */
    if (!switch_waits(g)) return;
    answer = g->in_data[0] == 0x81 && g->in_data[1] == switch_command(g->switch_step);
    input = g->in_data[0] == 0x30 || g->in_data[0] == 0x21;
    if (answer) {
        g->switch_answers |= (uint8_t)BIT(g->switch_step);
        /* Its message still going out: the next follows once it is
         * (switch_sent). */
        if (!(g->busy & BIT(GCAD_TAG_OUT))) switch_next(g, now);
        return;
    }
    /* Input from a pad already started counts towards moving on; anything
     * else (a late answer to an earlier message) is read past. */
    if (input && !(g->busy & BIT(GCAD_TAG_OUT)) && ++g->switch_reads >= SWITCH_READS) {
        switch_next(g, now);
        return;
    }
    submit_poll(g);
}

/* A Switch Pro report in play: 1 with the pad in g->hid_pad, 2 while its
 * sticks' origin is still being taken (the pad stays out of the ports
 * until then), 0 for a report without input. Its origin is taken as the
 * adapter's pads' are, on port 0's slots of this link, and X+Y+Start
 * held takes a new one. */
static int switch_report(gcad* g, uint32_t bytes, uint32_t now) {
    uint8_t analog[6];
    int appearing;
    uint16_t held;
    if (!gcad_switch_sticks(g->in_data, bytes, analog)) return 0;
    analog[4] = 0;  /* no analog triggers: always at rest */
    analog[5] = 0;
    /* raw[0][0]: seen since the link last went stale (set_stale clears it). */
    appearing = g->port[0].raw[0] == 0;
    g->port[0].raw[0] = 1;
    if (!g->port[0].origin_valid) wait_for_origin(g, 0, appearing, analog, now);
    if (!g->port[0].origin_valid) return 2;
    gcad_switch_decode(g->in_data, bytes, g->port[0].origin, &g->hid_pad);
    held = g->hid_pad.buttons & (GCAD_PAD_X | GCAD_PAD_Y | GCAD_PAD_START);
    hold_to_recalibrate(g, 0, held == (GCAD_PAD_X | GCAD_PAD_Y | GCAD_PAD_START), analog, now);
    return 1;
}

/* Build the DS3 output protocol in place: motors off, LED 1 steady.
 * Its four LED timing groups use the device's full duty-cycle pattern.
 * No address-dependent constant table is embedded in the game blob. */
static int ps3_output(gcad* g, uint32_t step) {
    uint32_t led;
    zero(g->out_data, sizeof(g->out_data));
    g->out_data[0] = 1;
    g->out_data[2] = g->out_data[4] = 255;
    if (g->port[0].rumble_flight) g->out_data[3] = 1;
    g->out_data[10] = 2;
    for (led = 11; led < 31; led += 5) {
        g->out_data[led] = 255;
        g->out_data[led + 1] = 0x27;
        g->out_data[led + 2] = 0x10;
        g->out_data[led + 4] = 0x32;
    }
    g->output_step = (uint8_t)step;
    if (!g->endpoint_out) {
        hid_diagnostic(g, step, 1, -4);
        return 0;
    }
    return send_out(g, step == GCAD_HID_OUTPUT ? GCAD_STEP_INIT : GCAD_STEP_RUMBLE, 49);
}

static void start_init(gcad* g, uint32_t now) {
    if (ps3(g)) {
        g->link = GCAD_LINK_INIT;
        g->link_time = now;
        if (!ps3_output(g, GCAD_HID_OUTPUT)) link_failed(g, now, GCAD_LINK_FAILED);
        return;
    }
    if (GCAD_MAPPING(g) || !ADAPTER_CODE) {
        reports_started(g, now);
        return;
    }
    g->link = GCAD_LINK_INIT;
    zero(g->out_data, sizeof(g->out_data));
    g->out_data[0] = 0x13;
    if (!send_out(g, GCAD_STEP_INIT, 1)) link_failed(g, now, GCAD_LINK_FAILED);
}

/* HID SET_PROTOCOL(report) before the init command, as Nintendont and
 * Dolphin send it: some clones need it, and Mayflash adapters refuse it,
 * which is fine: the answer is not looked at. It goes on the SETUP slot;
 * init follows its reply, or GCAD_CTRL_MS without one. */
static void start_ctrl(gcad* g, uint32_t now) {
    int sent;
    g->link = GCAD_LINK_CTRL;
    g->link_time = now;
    g->setup_step = GCAD_STEP_CTRL;
    if (GCAD_MAPPING(g)) {
        /* Only PS3 needs a feature-report wakeup, and the Switch Pro its
         * start-up messages. Other pads already speak reports; do not
         * send the adapter's init command to them. */
        if (ps3(g)) {
            sent = control(g, GCAD_TAG_SETUP, GCAD_STEP_CTRL, g->out_msg,
                           g->out_data, 17, 0xA1, 1, 0x03F2);
            if (!sent) link_failed(g, now, GCAD_LINK_FAILED);
        } else if (switch_pro(g)) {
            switch_start(g, now);
        } else {
            reports_started(g, now);
        }
        return;
    }
    if (!ADAPTER_CODE) return;
    if (g->version == 4) {
        zero(g->setup_in, sizeof(g->setup_in));
        gcad_put32(g->setup_in + 16, (uint32_t)g->dev_id);
        g->setup_in[20] = 0x21;  /* class request to the interface */
        g->setup_in[21] = 0x0B;  /* SET_PROTOCOL */
        g->setup_in[23] = 0x01;  /* report protocol */
        sent = ioctl_(g, GCAD_TAG_SETUP, GCAD_STEP_CTRL, GCAD_V4_CONTROL, g->setup_in, 32, 0, 0);
    } else {
        zero(g->setup_out, sizeof(g->setup_out));
        gcad_put32(g->setup_out, (uint32_t)g->dev_id);
        g->setup_out[8] = 0x21;
        g->setup_out[9] = 0x0B;
        g->setup_out[11] = 0x01;
        sent = ioctlv_(g, GCAD_TAG_SETUP, GCAD_STEP_CTRL, GCAD_V5_CONTROL, g->setup_out, g->out_data, 0, 1);
    }
    if (!sent) start_init(g, now);
}

/* Starts (or restarts) the link to g->dev_id. */
static void start_link(gcad* g, uint32_t now) {
    if (GCAD_MAPPING(g) && g->version == 4 && !g->input_bytes) {
        link_failed(g, now, GCAD_LINK_FAILED);
        return;
    }
    /* A cancel still out (a Switch Pro's stuck start-up) waits too: IOS may
     * still be cancelling on the endpoint the new link would read. */
    if (g->busy & (BIT(GCAD_TAG_SETUP) | BIT(GCAD_TAG_IN) | BIT(GCAD_TAG_OUT) | BIT(GCAD_TAG_STOP))) {
        /* The old link's requests are still coming back: later. */
        link_failed(g, now, GCAD_LINK_FAILED);
        return;
    }
    ++g->generation;
    g->link_time = now;
    g->ps3_led = 0;
    g->led_port = 255;
    g->port[0].rumble_flight = 0;
    if (g->version == 5) {
        g->link = GCAD_LINK_SETUP;
        submit_setup(g, GCAD_STEP_RESUME);
        if (!(g->busy & BIT(GCAD_TAG_SETUP))) link_failed(g, now, GCAD_LINK_FAILED);
    } else {
        start_ctrl(g, now);
    }
}

static void drop_link(gcad* g) {
    if (GCAD_MAPPING(g)) {
        const uint32_t id = ((uint32_t)GCAD_MAPPING(g)->vid << 16) | GCAD_MAPPING(g)->pid;
        gcad_env_event(g, GCAD_EV_HID_LOST, id, 0);
    } else {
        gcad_env_event(g, GCAD_EV_LOST, (uint32_t)g->dev_id, 0);
    }
    g->dev_id = -1;
    g->link = GCAD_LINK_NONE;
    ++g->generation;  /* what the old link still has in flight is ignored */
    set_stale(g);
    g->announced_port = 255;
}

/* IOS returns USB descriptors with each descriptor padded to a word and
 * its 16-bit fields in CPU byte order. v5 prefixes them with 36 bytes;
 * v4 starts them after its size and id. Never walk beyond that reply. */
static int read_descriptors(gcad_descriptor* info, const uint8_t* bytes, uint32_t length, uint32_t offset) {
    uint8_t input = 0, output = 0, interface_number = 0;
    uint16_t packet = 0;
    int hid_interface = 0;
    while (offset + 2 <= length) {
        const uint32_t size = bytes[offset];
        const uint32_t type = bytes[offset + 1];
        if (size < 2 || size > length - offset) break;
        if (type == 4 && size >= 9) {
            if (input) break; /* keep one HID interface's endpoints together */
            interface_number = bytes[offset + 2];
            info->interface_seen = 1;
            info->interface_class = bytes[offset + 5];
            hid_interface = bytes[offset + 5] == 3;
        }
        if (type == 5 && size >= 7 && hid_interface && (bytes[offset + 3] & 3u) == 3u) {
            const uint8_t endpoint = bytes[offset + 2];
            if ((endpoint & 0x80) && !input) {
                input = endpoint;
                packet = (uint16_t)(((uint16_t)bytes[offset + 4] << 8) | bytes[offset + 5]);
            } else if (!(endpoint & 0x80)) {
                output = endpoint;
            }
        }
        offset += (size + 3u) & ~3u;
    }
    info->endpoint_in = input;
    info->endpoint_out = output;
    info->interface_number = interface_number;
    info->packet_bytes = packet;
    return input && packet && packet <= RTHID_REPORT_MAX;
}

/* ven's GetDeviceInfo: the interface descriptor at 52, then its
 * endpoint descriptors from 64, 8 bytes apart, 16-bit fields in CPU
 * byte order. At most 16 endpoints fit in the 0xC0 bytes. */
static void read_ven_info(gcad_descriptor* info, const uint8_t* bytes) {
    const uint8_t* interface = bytes + 52;
    uint32_t i, endpoints = interface[4];
    if (endpoints > 16) endpoints = 16;
    info->interface_seen = interface[1] == 4;
    info->interface_number = interface[2];
    info->interface_class = interface[5];
    info->interface_subclass = interface[6];
    info->interface_protocol = interface[7];
    for (i = 0; i < endpoints; ++i) {
        const uint8_t* endpoint = bytes + 64 + 8 * i;
        if (endpoint[1] != 5 || (endpoint[3] & 3u) != 3u) continue;  /* interrupt endpoints only */
        if ((endpoint[2] & 0x80) && !info->endpoint_in) {
            info->endpoint_in = endpoint[2];
            info->packet_bytes = (uint16_t)(((uint16_t)endpoint[4] << 8) | endpoint[5]);
        } else if (!(endpoint[2] & 0x80) && !info->endpoint_out) {
            info->endpoint_out = endpoint[2];
        }
    }
}

static int xbox_interface(const gcad_descriptor* info) {
    return info->interface_seen && info->interface_class == GCAD_XBOX_CLASS &&
           info->interface_subclass == GCAD_XBOX_SUBCLASS && info->interface_protocol == GCAD_XBOX_PROTOCOL;
}

static int use_descriptors(gcad* g, const gcad_descriptor* info) {
    const int usable = info->endpoint_in && info->packet_bytes >= GCAD_MAPPING(g)->report_bytes &&
                       info->packet_bytes <= RTHID_REPORT_MAX;
    const uint32_t detail = (uint32_t)info->endpoint_in << 16 |
                           (uint32_t)info->packet_bytes << 8 | GCAD_MAPPING(g)->report_bytes;
    hid_diagnostic(g, GCAD_HID_DESCRIPTORS, detail, usable ? 0 : -4);
    if (!usable) {
        g->input_bytes = 0;
        return 0;
    }
    g->endpoint_in = info->endpoint_in;
    g->endpoint_out = info->endpoint_out;
    g->interface_number = info->interface_number;
    g->input_bytes = GCAD_MAPPING(g)->polltype ? info->packet_bytes : 49;
    return g->input_bytes >= GCAD_MAPPING(g)->report_bytes;
}

static uint32_t mapping_id(const gcad* g) {
    return ((uint32_t)GCAD_MAPPING(g)->vid << 16) | GCAD_MAPPING(g)->pid;
}

/* Remember rejected interfaces on the list owner, rather than retaining
 * a pad slot for each audio interface of a composite controller. */
static void exclude_interface(gcad* g, const gcad_descriptor* info) {
    gcad* owner = list_owner(g);
    if (owner && owner->excluded_count < RTHID_DEVICE_MAX) {
        owner->excluded[owner->excluded_count++] = g->dev_id;
    }
    hid_diagnostic(g, GCAD_HID_INTERFACE, info->interface_number, info->interface_class);
    drop_link(g);
}

static void hid_devices(gcad* g, const rthid_device* devices, uint32_t count, uint32_t now) {
    uint32_t i, j, previous_count;
    int32_t previous[RTHID_DEVICE_MAX];
    if (!GCAD_PEERS(g) || (!GCAD_VEN(g) && !GCAD_CATALOG(g)) || (GCAD_VEN(g) && !GCAD_XBOX(g)) || count > RTHID_DEVICE_MAX) return;
    /* An unplug forgets the rejection, allowing a new device with a
     * recycled IOS id to be checked normally. */
    for (i = 0; i < g->excluded_count;) {
        for (j = 0; j < count; ++j) if (devices[j].id == g->excluded[i]) break;
        if (j == count) g->excluded[i] = g->excluded[--g->excluded_count];
        else ++i;
    }
    previous_count = g->ignored_count;
    for (i = 0; i < previous_count; ++i) previous[i] = g->ignored[i];
    g->ignored_count = 0;
    for (i = 0; i < GCAD_NPEERS(g); ++i) {
        gcad* peer = GCAD_PEER(g, i);
        /* The other list's pads are that list's to drop. */
        if (peer->dev_id == GCAD_NO_DEVICE || GCAD_VEN(peer) != GCAD_VEN(g)) continue;
        for (j = 0; j < count; ++j) {
            if (devices[j].id == peer->dev_id && devices[j].vid_pid == mapping_id(peer)) break;
        }
        if (j == count) drop_link(peer);
    }
    for (i = 0; i < count; ++i) {
        const rthid_layout* mapping;
        gcad* peer = 0;
        if (devices[i].vid_pid == GCAD_VID_PID || devices[i].id == GCAD_NO_DEVICE) continue;
        for (j = 0; j < g->excluded_count; ++j) if (g->excluded[j] == devices[i].id) break;
        if (j < g->excluded_count) continue;
        /* ven lists every device that is not HID, USB drives too: only an
         * Xbox 360 maker's are asked for their interface. */
        if (GCAD_VEN(g) && !gcad_xbox_vendor(devices[i].vid_pid >> 16)) continue;
        mapping = GCAD_VEN(g) ? &GCAD_XBOX(g)->layout : rthid_find(GCAD_CATALOG(g), devices[i].vid_pid);
        if (!mapping) {
            for (j = 0; j < previous_count; ++j) if (previous[j] == devices[i].id) break;
            if (j == previous_count) gcad_env_event(g, GCAD_EV_HID_MISSING, devices[i].vid_pid, 0);
            g->ignored[g->ignored_count++] = devices[i].id;
            continue;
        }
        for (j = 0; j < GCAD_NPEERS(g); ++j) {
            if (GCAD_PEER(g, j)->dev_id == devices[i].id && GCAD_PEER(g, j)->ven == GCAD_VEN(g)) break;
            if (!peer && GCAD_PEER(g, j)->dev_id == GCAD_NO_DEVICE && !GCAD_PEER(g, j)->busy) peer = GCAD_PEER(g, j);
        }
        if (j < GCAD_NPEERS(g) || !peer) continue;
        if (GCAD_VEN(g)) {
            /* Its own copy, for its VID and PID in the logs. */
            gcad_xbox_layout* own = &GCAD_XBOX(g)[peer->slot - 1u];
            xbox_mapping(own, devices[i].vid_pid);
            mapping = &own->layout;
        }
        peer->ven = GCAD_VEN(g);
        peer->fd = g->fd;
        peer->version = g->version;
        peer->mapping = mapping;
        peer->diagnostic_seen = 0;
        peer->switch_logs = 0;
        peer->reports = 0;
        peer->ctrl_result = 0;
        peer->dev_id = devices[i].id;
        peer->announced_port = 255;
        peer->link = GCAD_LINK_SETTLE;
        peer->link_time = now;
        peer->stale = 1;
        gcad_env_event(peer, GCAD_EV_HID_FOUND, devices[i].vid_pid, devices[i].id);
    }
}

static void submit_poll(gcad* g) {
    zero(g->in_data, sizeof(g->in_data));
    gcad_env_flush(g, g->in_data, sizeof(g->in_data));
    if (GCAD_MAPPING(g) && !GCAD_MAPPING(g)->polltype) {
        control(g, GCAD_TAG_IN, GCAD_STEP_POLL, g->in_msg,
                g->in_data, g->input_bytes, 0xA1, 1, 0x0101);
        return;
    }
    if (g->version == 4) {
        v4_request(g, g->in_msg, g->endpoint_in, g->in_data, g->input_bytes);
        ioctl_(g, GCAD_TAG_IN, GCAD_STEP_POLL, GCAD_V4_INTERRUPT_IN, g->in_msg, 32, 0, 0);
    } else {
        v5_message(g, g->in_msg, 0);
        ioctlv_(g, GCAD_TAG_IN, GCAD_STEP_POLL, GCAD_V5_INTERRUPT, g->in_msg, g->in_data, g->input_bytes, 0);
    }
}

static void hid_rumble_transfer(gcad* g) {
    const rthid_layout* m = GCAD_MAPPING(g);
    const uint8_t* data = g->port[0].rumble_flight ? RTHID_RUMBLE_ON(m) : RTHID_RUMBLE_OFF(m);
    uint32_t i;
    /* Interrupt rumble advances through the payload; control rumble
     * repeats its first transfer, matching Nintendont's file semantics. */
    const uint32_t offset = m->rumble_type ? g->rumble_index * m->rumble_transfer : 0;
    for (i = 0; i < m->rumble_transfer; ++i) g->out_data[i] = data[offset + i];
    if (m->rumble_type) {
        if (g->endpoint_out) send_out(g, GCAD_STEP_RUMBLE, m->rumble_transfer);
    } else {
        control(g, GCAD_TAG_OUT, GCAD_STEP_RUMBLE, g->out_msg,
                g->out_data, m->rumble_transfer, 0x21, 9, 0x0201);
    }
}

static void pump_rumble(gcad* g) {
    uint32_t i, differ = 0;
    if (g->busy & BIT(GCAD_TAG_OUT)) return;
    if (ps3(g)) {
        if (g->ps3_led != 1 && g->port[0].rumble_want == g->port[0].rumble_sent) return;
        g->port[0].rumble_flight = g->port[0].rumble_want;
        if (ps3_output(g, GCAD_HID_LED)) g->ps3_led = 2;
        return;
    }
    if (GCAD_VEN(g) && g->endpoint_out && g->announced_port < GCAD_PORTS && g->led_port != g->announced_port) {
        /* An Xbox 360 pad's ring shows its GameCube port: message 1, 3
         * bytes long, 6 to 9 for the first to the fourth light lit. */
        zero(g->out_data, sizeof(g->out_data));
        g->out_data[0] = 1;
        g->out_data[1] = 3;
        g->out_data[2] = (uint8_t)(6u + g->announced_port);
        g->led_port = g->announced_port;
        send_out(g, GCAD_STEP_RUMBLE, 3);
        return;
    }
    if (GCAD_MAPPING(g)) {
        if (!GCAD_MAPPING(g)->rumble_bytes || (GCAD_MAPPING(g)->rumble_type && !g->endpoint_out) ||
            g->port[0].rumble_want == g->port[0].rumble_sent) return;
        g->port[0].rumble_flight = g->port[0].rumble_want;
        g->rumble_index = 0;
        hid_rumble_transfer(g);
        return;
    }
    if (!ADAPTER_CODE) return;
    for (i = 0; i < g->port_count; ++i) differ |= (uint32_t)(g->port[i].rumble_want != g->port[i].rumble_sent);
    if (!differ) return;
    zero(g->out_data, sizeof(g->out_data));
    g->out_data[0] = 0x11;
    for (i = 0; i < g->port_count; ++i) {
        g->port[i].rumble_flight = g->port[i].rumble_want;
        g->out_data[1 + i] = g->port[i].rumble_want;
    }
    send_out(g, GCAD_STEP_RUMBLE, 5);
}

static void take_report(gcad* g, uint32_t now) {
    uint32_t i, j;
    if (g->reports == 0) {
        uint32_t ports = 0;
        for (i = 0; i < GCAD_PORTS; ++i) ports = (ports << 8) | g->in_data[1 + i * 9];
        gcad_env_event(g, GCAD_EV_FIRST_REPORT, (uint32_t)g->dev_id, (int32_t)ports);
    }
    for (i = 0; i < g->port_count; ++i) {
        const uint8_t* src = g->in_data + 1 + i * 9;
        const uint8_t was = g->port[i].raw[0] & 0x30, is = src[0] & 0x30;
        for (j = 0; j < 9; ++j) g->port[i].raw[j] = src[j];
        if (was != is) gcad_env_event(g, GCAD_EV_PORT, i, src[0]);
        if (!is) {
            g->port[i].origin_valid = 0;
            g->port[i].recal_active = 0;
            /* The game may never send a stop to an unplugged port. */
            g->port[i].rumble_want = 0;
            continue;
        }
        /* The gray plug pulled while a motor runs: told to stop (#506). */
        if (!(src[0] & GCAD_STATUS_RUMBLE_POWER)) g->port[i].rumble_want = 0;
        /* The origin comes only from the pad at rest, and steady: a
         * reading far off taken as the origin pinned the stick to a
         * corner until the adapter was replugged (seen at RiftWii's
         * start on a Wii U, 2610-541). For a moment after it appears a
         * pad can also send readings that jump about while sitting
         * still (233,147 then 99,83 on a Wii U, 2610-603), so one at
         * rest counts only after GCAD_ORIGIN_STEADY_READS in a row,
         * each within GCAD_ORIGIN_STEADY_STEP of the last; the port
         * stays empty while it waits. A pad held off the middle for
         * GCAD_ORIGIN_WAIT_MS gets the middle for those axes, where its
         * own origin would make the stick drift once let go. The wait
         * starts as the pad appears: every way an origin is dropped (the
         * port emptied, the link lost) also empties the port, so the next
         * report shows it appearing again. */
        if (!g->port[i].origin_valid) wait_for_origin(g, i, !was, src + 3, now);
        hold_to_recalibrate(g, i, (src[1] & 0x0C) == 0x0C && (src[2] & 0x01), src + 3, now);
    }
    g->data_time = now;
    g->stale = 0;
    ++g->reports;
}

/* `bytes`: sizeof(gcad), GCAD_OWNER_BYTES or GCAD_DORMANT_BYTES, or
 * GCAD_LINK_BYTES for a pad link that stops short of the list owner's
 * fields and holds one port of the four. */
static void init_bytes(gcad* g, uint32_t bytes, void* env_ctx, int32_t fd, uint32_t version, uint32_t ticks_per_ms) {
    uint32_t i;
    zero(g, bytes);
    g->env_ctx = env_ctx;
    g->fd = fd;
    g->version = version;
    g->ticks_per_ms = ticks_per_ms ? ticks_per_ms : 1;
    g->dev_id = -1;
    g->stale = 1;
    g->input_bytes = GCAD_REPORT_BYTES;
    g->endpoint_in = 0x81;
    g->endpoint_out = 0x02;
    g->announced_port = 255;
    g->led_port = 255;
    g->port_count = (uint8_t)(bytes >= GCAD_DORMANT_BYTES ? GCAD_PORTS : 1u);
    for (i = 0; i < GCAD_PORTS; ++i) g->port_source[i] = (uint8_t)i;
    for (i = 0; i < g->port_count; ++i) g->port[i].rumble_sent = 0xFF;  /* unknown: the first poll turns rumble off */
}

void gcad_init(gcad* g, void* env_ctx, int32_t fd, uint32_t version, uint32_t ticks_per_ms) {
    init_bytes(g, (uint32_t)sizeof(*g), env_ctx, fd, version, ticks_per_ms);
}

void gcad_init_bytes(gcad* g, uint32_t bytes, void* env_ctx, int32_t fd, uint32_t version, uint32_t ticks_per_ms) {
    init_bytes(g, bytes, env_ctx, fd, version, ticks_per_ms);
}

void gcad_hub_init(gcad_hub* hub, void* env_ctx, int32_t fd, uint32_t version, uint32_t ticks_per_ms) {
    gcad_links_init(&hub->adapter, hub->pads, GCAD_HID_PADS, (uint32_t)sizeof(gcad), &hub->catalog, env_ctx, fd,
                    version, ticks_per_ms);
}

void gcad_links_init(gcad* g, gcad* pads, uint32_t count, uint32_t stride, rthid_catalog* catalog,
                     void* env_ctx, int32_t fd, uint32_t version, uint32_t ticks_per_ms) {
    gcad_links_init_ex(g, (uint32_t)sizeof(gcad), 0, pads, count, stride, catalog, env_ctx, fd, version, ticks_per_ms);
}

void gcad_links_init_ex(gcad* g, uint32_t owner_bytes, int dormant, gcad* pads, uint32_t count, uint32_t stride,
                        rthid_catalog* catalog, void* env_ctx, int32_t fd, uint32_t version, uint32_t ticks_per_ms) {
    uint32_t i;
    init_bytes(g, owner_bytes, env_ctx, fd, version, ticks_per_ms);
    if (count > GCAD_HID_PADS) count = GCAD_HID_PADS;
    if (!rthid_catalog_valid(catalog)) {
        catalog->count = 0;
        catalog->known_count = 0;
        catalog->ven_known_count = 0;
        catalog->adapter_disabled = 0;
    }
    g->catalog = catalog;
    g->adapter_disabled = (uint8_t)catalog->adapter_disabled;
    g->peers = count ? pads : 0;
    g->peer_count = (uint8_t)count;
    g->peer_stride = (uint16_t)stride;
    for (i = 0; i < GCAD_NPEERS(g); ++i) {
        gcad* peer = GCAD_PEER(g, i);
        init_bytes(peer, stride, env_ctx, fd, version, ticks_per_ms);
        peer->owner = g;
        peer->slot = i + 1;
        peer->started = 1; /* only the owner requests a device list */
    }
    if (dormant) {
        /* Nothing of its own to look for: no list requests, no adapter. */
        g->started = 1;
        g->adapter_disabled = 1;
        return;
    }
    if (version == 5) {
        hid_devices(g, catalog->known, catalog->known_count, 0);
        for (i = 0; i < catalog->known_count; ++i) {
            if (!g->adapter_disabled && catalog->known[i].vid_pid == GCAD_VID_PID) g->dev_id = catalog->known[i].id;
        }
    }
}

void gcad_ven_init(gcad* g, gcad* ven, gcad_xbox_layout* xbox, void* env_ctx, int32_t fd,
                   uint32_t ticks_per_ms) {
    gcad_ven_init_ex(g, ven, (uint32_t)sizeof(gcad), xbox, env_ctx, fd, ticks_per_ms);
}

void gcad_ven_init_ex(gcad* g, gcad* ven, uint32_t ven_bytes, gcad_xbox_layout* xbox, void* env_ctx, int32_t fd,
                      uint32_t ticks_per_ms) {
    /* fd may be -1 where the environment serves the list itself (the
     * menu, through libogc's handles). */
    init_bytes(ven, ven_bytes, env_ctx, fd, 5, ticks_per_ms);
    if (!GCAD_PEERS(g)) return;
    ven->ven = 1;
    ven->slot = GCAD_VEN_SLOT;
    ven->peers = GCAD_PEERS(g);
    ven->peer_count = g->peer_count;
    ven->peer_stride = g->peer_stride;
    ven->xbox = xbox;
    /* An adapter on this list too (Dolphin lists every device on ven)
     * is the /dev/usb/hid list's. */
    ven->adapter_disabled = 1;
    g->ven_list = ven;
    /* The list read before the launch, as for the HID pads: a pad left
     * plugged in is no new device change, so the game's list request
     * would not hear of it. */
    if (g->catalog) hid_devices(ven, g->catalog->ven_known, g->catalog->ven_known_count, 0);
}

void gcad_expect(gcad* g, int32_t dev_id) {
    if (!g->adapter_disabled) g->dev_id = dev_id;
}

void gcad_tick(gcad* g, uint32_t now) {
    uint32_t i;
    const uint32_t rescan = ms(g, GCAD_RESCAN_MS);
    if (g->stopping || (g->version != 4 && g->version != 5)) return;
    if (GCAD_PEERS(g)) {
        /* The /dev/usb/hid list owner drives the pad links and the ven list. */
        if (!GCAD_VEN(g)) {
            for (i = 0; i < GCAD_NPEERS(g); ++i) gcad_tick(GCAD_PEER(g, i), now);
            if (GCAD_VEN_LIST(g)) gcad_tick(GCAD_VEN_LIST(g), now);
        }
        if (g->finish_pending && !(g->busy & BIT(GCAD_TAG_SETUP)) && !setup_waiting(g)) submit_finish(g, now);
    }
    if (!g->started) {
        g->started = 1;
        g->data_time = now;
        submit_change(g, now);
        if (g->dev_id != GCAD_NO_DEVICE) {
            gcad_env_event(g, GCAD_EV_FOUND, (uint32_t)g->dev_id, 0);
            start_link(g, now);
        }
        return;
    }
    if (g->change_failed && !(g->busy & BIT(GCAD_TAG_CHANGE)) &&
        elapsed(now, g->change_time) >= rescan) {
        g->change_failed = 0;
        submit_change(g, now);
    }
    if (g->dev_id != GCAD_NO_DEVICE && (g->link == GCAD_LINK_FAILED || g->link == GCAD_LINK_BUSY) &&
        !(g->busy & (BIT(GCAD_TAG_SETUP) | BIT(GCAD_TAG_IN) | BIT(GCAD_TAG_OUT) | BIT(GCAD_TAG_STOP))) &&
        elapsed(now, g->link_time) >= ms(g, g->link == GCAD_LINK_BUSY ? GCAD_RESCAN_MS : GCAD_RELINK_MS)) {
        start_link(g, now);
    }
    if (g->link == GCAD_LINK_SETTLE && elapsed(now, g->link_time) >= ms(g, GCAD_SETTLE_MS)) {
        if (!g->owner) g->finish_pending = g->version == 5;
        /* v5 descriptor setup is serial across the shared list. */
        if (g->owner) {
            if (g->owner->link == GCAD_LINK_SETUP || (g->owner->busy & BIT(GCAD_TAG_SETUP))) return;
            for (i = 0; i < GCAD_NPEERS(g->owner); ++i) {
                if (GCAD_PEER(g->owner, i)->link == GCAD_LINK_SETUP) return;
            }
        }
        start_link(g, now);
        if (!(g->busy & BIT(GCAD_TAG_SETUP)) && g->finish_pending) submit_finish(g, now);
    }
    if (g->link == GCAD_LINK_CTRL && elapsed(now, g->link_time) >= ms(g, GCAD_CTRL_MS)) {
        if (GCAD_MAPPING(g)) {
            hid_diagnostic(g, GCAD_HID_TIMEOUT, GCAD_STEP_CTRL, -1);
            link_failed(g, now, GCAD_LINK_FAILED);
        }
        else start_init(g, now);
    }
    if (switch_pro(g) && g->link == GCAD_LINK_INIT && switch_waits(g) && !(g->busy & BIT(GCAD_TAG_OUT)) &&
        elapsed(now, g->link_time) >= ms(g, GCAD_SWITCH_ANSWER_MS)) {
        switch_unanswered(g, now);
    }
    if (GCAD_MAPPING(g) && (g->link == GCAD_LINK_SETUP || g->link == GCAD_LINK_INIT) &&
        elapsed(now, g->link_time) >= rescan) {
        hid_diagnostic(g, GCAD_HID_TIMEOUT,
                       g->link == GCAD_LINK_SETUP ? g->setup_step : GCAD_STEP_INIT, -1);
    }
    /* A Switch Pro start-up message still going out GCAD_RESCAN_MS after
     * it was sent (the pad takes nothing, though still listed) is
     * cancelled; its error fails the link. Then what is still out on the
     * failed link (a message, then a read), which holds back the next
     * start (it waits for every transfer), is cancelled after
     * GCAD_RELINK_MS, a read that failed first included. Each is asked again
     * after the same wait while its transfer stays out: the cancel may be
     * refused or fail, and a message that went out after all leaves
     * nothing behind. One cancel at a time, on the STOP slot. */
    if (switch_pro(g) && !(g->busy & BIT(GCAD_TAG_STOP))) {
        if (g->link == GCAD_LINK_INIT && (g->busy & BIT(GCAD_TAG_OUT)) &&
            elapsed(now, g->link_time) >= rescan) {
            g->link_time = now;
            cancel_transfer(g, GCAD_TAG_OUT);
        } else if (g->link == GCAD_LINK_FAILED && g->dev_id != GCAD_NO_DEVICE && !(g->busy & BIT(GCAD_TAG_SETUP)) &&
                   (g->busy & (BIT(GCAD_TAG_IN) | BIT(GCAD_TAG_OUT))) &&
                   elapsed(now, g->link_time) >= ms(g, GCAD_RELINK_MS)) {
            g->link_time = now;
            cancel_transfer(g, (g->busy & BIT(GCAD_TAG_OUT)) ? GCAD_TAG_OUT : GCAD_TAG_IN);
        }
    }
    if (GCAD_MAPPING(g) && g->link == GCAD_LINK_POLL &&
        elapsed(now, g->data_time) >= rescan) {
        hid_diagnostic(g, GCAD_HID_SILENT, (g->reports != 0) | (ps3(g) ? 2u : 0u), g->ctrl_result);
    }
    /* A Switch Pro in full-report mode reports even untouched, so silence
     * means its start-up didn't take (it moved on without answers): start
     * it again, every GCAD_RESCAN_MS while silent. The read still out
     * stays and serves the new start-up. */
    if (switch_pro(g) && g->link == GCAD_LINK_POLL && !(g->busy & BIT(GCAD_TAG_OUT)) &&
        elapsed(now, g->data_time) >= rescan) {
        switch_start(g, now);
    }
    if (!g->stale && elapsed(now, g->data_time) >= ms(g, GCAD_TIMEOUT_MS)) set_stale(g);
}

static void on_change(gcad* g, int32_t result, uint32_t now) {
    int32_t found;
    int start = 0;
    uint32_t i, count = 0;
    /* Read straight into the list kept for gcad_refresh_hid (#506). */
    rthid_device* devices = g->devices;
    if (g->change_step == GCAD_STEP_FINISH) {
        submit_change(g, now);
        return;
    }
    discovery_event(g, 1, result);
    if (result < 0) {
        failed(g, GCAD_STEP_CHANGE, result);
        g->change_failed = 1;
        g->change_time = now;
        return;
    }
    ++g->changes;
    gcad_env_invalidate(g, g->change, g->version == 4 ? 0x600u : 0x180u);
    if (g->version == 4) {
        uint32_t at = 0;
        g->listed = 0;
        while (at + 20 <= 0x600) {
            const uint32_t size = gcad_get32(g->change + at);
            if (size == 0xFFFFFFFFu || size < 20 || (size & 3) != 0 || size > 0x600 - at) break;
            gcad_env_event(g, GCAD_EV_DEVICE, gcad_get32(g->change + at + 4), (int32_t)gcad_get32(g->change + at + 16));
            if (count < RTHID_DEVICE_MAX) {
                devices[count].id = (int32_t)gcad_get32(g->change + at + 4);
                zero(&g->descriptors[count], sizeof(gcad_descriptor));
                read_descriptors(&g->descriptors[count], g->change + at, size, 8);
                devices[count++].vid_pid = gcad_get32(g->change + at + 16);
            }
            ++g->listed;
            at += size;
        }
        found = gcad_find_v4(g->change, 0x600);
    } else {
        g->listed = (uint32_t)result > 32 ? 32 : (uint32_t)result;
        for (i = 0; i < g->listed; ++i) {
            gcad_env_event(g, GCAD_EV_DEVICE, gcad_get32(g->change + i * 12),
                           (int32_t)gcad_get32(g->change + i * 12 + 4));
            devices[count].id = (int32_t)gcad_get32(g->change + i * 12);
            devices[count++].vid_pid = gcad_get32(g->change + i * 12 + 4);
        }
        found = gcad_find_v5(g->change, g->listed);
    }
    /* Two adapters: the one in use stays while it is still listed, and
     * another is taken only once it's gone. Taking the first listed one
     * dropped the second adapter, controllers and all, when the first
     * was plugged back in (grantendo/wiiu#5; libwup028 fixed the same). */
    if (found != GCAD_NO_DEVICE && g->dev_id != GCAD_NO_DEVICE) {
        for (i = 0; i < count; ++i) {
            if (devices[i].id == g->dev_id && devices[i].vid_pid == GCAD_VID_PID) found = g->dev_id;
        }
    }
    if (g->adapter_disabled || !ADAPTER_CODE) found = -1;
    g->device_count = count;
    gcad_refresh_hid(g, now);
    if (g->dev_id != GCAD_NO_DEVICE && found != g->dev_id) drop_link(g);
    if (found != GCAD_NO_DEVICE && g->dev_id == GCAD_NO_DEVICE) {
        g->dev_id = found;
        gcad_env_event(g, GCAD_EV_FOUND, (uint32_t)found, 0);
        start = 1;
    } else if (found != GCAD_NO_DEVICE && (g->link == GCAD_LINK_BUSY || g->link == GCAD_LINK_FAILED)) {
        start = 1;  /* a change may mean the owner let it go */
    }
    if (g->version == 5) {
        if (start) {
            /* Given a moment to finish attaching before it is used, as
             * Nintendont waits after a change; gcad_tick goes on. */
            g->link = GCAD_LINK_SETTLE;
            g->link_time = now;
        } else {
            submit_finish(g, now);
        }
    } else {
        if (start) start_link(g, now);
        submit_change(g, now);
    }
}

void gcad_refresh_hid(gcad* g, uint32_t now) {
    uint32_t i, j, excluded;
    if (GCAD_VEN_LIST(g)) gcad_refresh_hid(GCAD_VEN_LIST(g), now);
    if (!GCAD_PEERS(g) || !g->changes || g->stopping) return;
    /* An interface the v4 check leaves out gives its link back, and the
     * list is gone through again: a composite controller's gamepad listed
     * after its audio interfaces gets a link in this same change, however
     * few links the launch reserved (CodeRabbit). So does a HID interface
     * whose packets can't carry the mapping's report: the list's
     * descriptors don't change while it stays plugged in (CodeRabbit).
     * Each pass leaves out one more interface or ends it. */
    do {
        hid_devices(g, g->devices, g->device_count, now);
        if (g->version != 4) return;
        excluded = g->excluded_count;
        for (i = 0; i < GCAD_NPEERS(g); ++i) {
            gcad* peer = GCAD_PEER(g, i);
            if (peer->link != GCAD_LINK_SETTLE || GCAD_VEN(peer)) continue;
            for (j = 0; j < g->device_count; ++j) {
                const gcad_descriptor* info = &g->descriptors[j];
                if (g->devices[j].id != peer->dev_id) continue;
                if ((info->interface_seen && info->interface_class != 3) || !use_descriptors(peer, info))
                    exclude_interface(peer, info);
            }
        }
    } while (g->excluded_count != excluded);
}

static void on_setup(gcad* g, int32_t result, int current, uint32_t now) {
    if (g->setup_step == GCAD_STEP_CTRL) {
        g->ctrl_result = result;
        if (current) hid_diagnostic(g, GCAD_HID_WAKE, 0, result);
        if (GCAD_MAPPING(g) && result < 0 && current) {
            link_failed(g, now, GCAD_LINK_FAILED);
            return;
        }
        if (current && g->link == GCAD_LINK_CTRL && !g->stopping) start_init(g, now);
        return;
    }
    if (current && g->link == GCAD_LINK_SETUP) {
        if (g->setup_step == GCAD_STEP_RESUME) {
            /* -4 when it is already resumed (the state must change). */
            g->resume_result = result;
            hid_diagnostic(g, GCAD_HID_RESUME, 0, result);
            submit_setup(g, GCAD_STEP_INFO);
        } else {
            g->info_result = result;
            hid_diagnostic(g, GCAD_HID_INFO, 0, result);
            if (result >= 0) {
                gcad_descriptor info;
                gcad_env_invalidate(g, g->setup_out, sizeof(g->setup_out));
                zero(&info, sizeof(info));
                if (GCAD_MAPPING(g) && GCAD_VEN(g)) read_ven_info(&info, g->setup_out);
                else if (GCAD_MAPPING(g)) read_descriptors(&info, g->setup_out, 0x60, 36);
                if (GCAD_MAPPING(g) && GCAD_VEN(g) && !xbox_interface(&info)) {
                    /* The pad's headset or security interface, or another
                     * device of the same maker: left alone until unplugged. */
                    exclude_interface(g, &info);
                } else if (GCAD_MAPPING(g) && !GCAD_VEN(g) && info.interface_seen && info.interface_class != 3) {
                    exclude_interface(g, &info);
                } else if (!GCAD_MAPPING(g) || use_descriptors(g, &info)) {
                    g->link = GCAD_LINK_INIT;
                } else {
                    failed(g, GCAD_STEP_INFO, -4);
                    link_failed(g, now, GCAD_LINK_BUSY);
                }
            } else {
                failed(g, GCAD_STEP_INFO, result);
                link_failed(g, now, GCAD_LINK_BUSY);
            }
        }
        if (g->link == GCAD_LINK_SETUP && !(g->busy & BIT(GCAD_TAG_SETUP))) link_failed(g, now, GCAD_LINK_FAILED);
    }
    if (g->busy & BIT(GCAD_TAG_SETUP)) return;  /* the chain goes on */
    if (g->finish_pending && !g->stopping) submit_finish(g, now);
    if (current && g->link == GCAD_LINK_INIT && !g->stopping) start_ctrl(g, now);
}

static void on_out(gcad* g, int32_t result, int current, uint32_t now) {
    uint32_t i;
    if (!current || g->stopping) return;
    if (ps3(g)) hid_diagnostic(g, g->output_step, 0, result);
    if (g->link == GCAD_LINK_INIT) {
        g->init_result = result;
        if (result < 0) {
            failed(g, GCAD_STEP_INIT, result);
            if (switch_pro(g)) hid_diagnostic(g, GCAD_HID_OUTPUT, 0, result);
            link_failed(g, now, GCAD_LINK_FAILED);
            return;
        }
        if (switch_pro(g)) switch_sent(g, now);
        else reports_started(g, now);
        return;
    }
    if (result < 0) {
        failed(g, GCAD_STEP_RUMBLE, result);
        hid_diagnostic(g, GCAD_HID_RUMBLE, 0, result);
        return;
    }
    if (GCAD_MAPPING(g) && !ps3(g) && ++g->rumble_index < GCAD_MAPPING(g)->rumble_count) {
        hid_rumble_transfer(g);
        return;
    }
    for (i = 0; i < g->port_count; ++i) g->port[i].rumble_sent = g->port[i].rumble_flight;
}

/* Whether a configured pad's report is one that should carry input. Some
 * carry none by design: an Xbox 360 pad's LED and rumble status (types 1,
 * 3, 8), a Switch Pro's answers to its start-up messages (0x81). */
static int input_shaped(const gcad* g) {
    if (GCAD_VEN(g)) return g->in_data[0] == 0;
    if (switch_pro(g)) return g->in_data[0] == 0x30 || g->in_data[0] == 0x21;
    return 1;
}

static void on_in(gcad* g, int32_t result, int current, uint32_t now) {
    if (current && !g->stopping && g->link == GCAD_LINK_INIT && switch_pro(g)) {
        switch_read(g, result, now);
        return;
    }
    if (!current || g->stopping || g->link != GCAD_LINK_POLL) return;
    if (result < 0) {
        /* -7022 when unplugged; the device list follows. */
        failed(g, GCAD_STEP_POLL, result);
        hid_diagnostic(g, GCAD_HID_POLL_ERROR, 0, result);
        link_failed(g, now, GCAD_LINK_FAILED);
        return;
    }
    gcad_env_invalidate(g, g->in_data, sizeof(g->in_data));
    if (GCAD_MAPPING(g)) {
        const uint32_t bytes = result == 0 ? g->input_bytes : (uint32_t)result;
        int decoded = 0;
        if (bytes < GCAD_MAPPING(g)->report_bytes && input_shaped(g)) {
            hid_diagnostic(g, GCAD_HID_SHORT, GCAD_MAPPING(g)->report_bytes, (int32_t)bytes);
        }
        if (bytes <= g->input_bytes) {
            if (GCAD_VEN(g)) decoded = gcad_xbox_decode(g->in_data, bytes, &g->hid_pad);
            else if (switch_pro(g)) decoded = switch_report(g, bytes, now);
            else decoded = rthid_decode(GCAD_MAPPING(g), g->in_data, bytes, &g->hid_pad);
        }
        /* A Switch Pro report while its origin is still taken: it is
         * reporting (no start-up again), but stays out of the ports. */
        if (decoded == 2) g->data_time = now;
        if (decoded == 1) {
            if (ps3(g)) g->hid_pad.wireless = 0;
            if (GCAD_MAPPING(g)->rumble_type && !g->endpoint_out) g->hid_pad.wireless = 1;
            g->data_time = now;
            g->stale = 0;
            ++g->reports;
            hid_diagnostic(g, GCAD_HID_INPUT, 0, (int32_t)bytes);
            if (ps3(g) && !g->ps3_led) g->ps3_led = 1;
        } else if (!decoded && input_shaped(g)) {
            ++g->bad_reports;
        }
    } else if (ADAPTER_CODE && g->in_data[0] == 0x21 && (result == 0 || (uint32_t)result >= GCAD_REPORT_BYTES)) {
        take_report(g, now);
    } else {
        ++g->bad_reports;
        gcad_env_event(g, GCAD_EV_BAD_REPORT, g->in_data[0], result);
    }
    pump_rumble(g);  /* between polls, never alongside another command */
    submit_poll(g);
    if (!(g->busy & BIT(GCAD_TAG_IN))) link_failed(g, now, GCAD_LINK_FAILED);
}

static void stop_next(gcad* g);

void gcad_on_reply(gcad* g, uint32_t tag_value_, int32_t result, uint32_t now) {
    const uint32_t tag = TAG_OF(tag_value_);
    int current;
    uint32_t step = 0;
    if (!g->owner && !GCAD_VEN(g) && GCAD_SLOT(tag_value_)) {
        const uint32_t slot = GCAD_SLOT(tag_value_);
        if (GCAD_PEERS(g) && slot <= GCAD_NPEERS(g)) gcad_on_reply(GCAD_PEER(g, slot - 1), tag_value_, result, now);
        else if (slot == GCAD_VEN_SLOT && GCAD_VEN_LIST(g)) gcad_on_reply(GCAD_VEN_LIST(g), tag_value_, result, now);
        if (!g->stopping) gcad_refresh_hid(g, now);
        return;
    }
    if (GCAD_SLOT(tag_value_) != g->slot) return;
    current = GEN_OF(tag_value_) == (g->generation & 0x00FFFFFFu);
    if (tag == 0 || tag >= GCAD_TAGS) return;
    g->busy &= ~BIT(tag);
    if (tag == GCAD_TAG_CHANGE) step = g->change_step;
    else if (tag == GCAD_TAG_SETUP) step = g->setup_step;
    else if (tag == GCAD_TAG_OUT) step = g->link == GCAD_LINK_INIT ? GCAD_STEP_INIT : GCAD_STEP_RUMBLE;
    else if (tag == GCAD_TAG_IN) step = GCAD_STEP_POLL;
    else step = GCAD_STEP_CANCEL;
    if (tag != GCAD_TAG_IN || result < 0) gcad_env_event(g, GCAD_EV_REPLY, tag | (step << 8), result);
    if (g->stopping) {
        if (tag == GCAD_TAG_SETUP && g->finish_pending) {
            g->finish_pending = 0;
            ioctl_(g, GCAD_TAG_CHANGE, GCAD_STEP_FINISH, GCAD_V5_ATTACH_FINISH, 0, 0, 0, 0);
            g->change_step = GCAD_STEP_FINISH;
        }
        stop_next(g);
        return;
    }
    if (tag == GCAD_TAG_CHANGE) on_change(g, result, now);
    else if (tag == GCAD_TAG_SETUP) on_setup(g, result, current, now);
    else if (tag == GCAD_TAG_OUT) on_out(g, result, current, now);
    else if (tag == GCAD_TAG_IN) on_in(g, result, current, now);
}

static int adapter_port(gcad* g, uint32_t port, gcad_pad* out, uint32_t now) {
    if (!ADAPTER_CODE) return 0;
    if (port >= GCAD_PORTS || g->link != GCAD_LINK_POLL || g->stale || g->stopping) return 0;
    if (elapsed(now, g->data_time) >= ms(g, GCAD_TIMEOUT_MS)) {
        set_stale(g);
        return 0;
    }
    if (!g->port[port].origin_valid) return 0;
    return gcad_decode(g->port[port].raw, g->port[port].origin, out);
}

static uint32_t assign_port(gcad* g, gcad_pad out[GCAD_PORTS], uint32_t port,
                           const gcad_pad* pad, uint32_t source) {
    const rtpadcal_pad* calibration = 0;
    out[port] = *pad;
    g->port_source[port] = (uint8_t)source;
    if (source < GCAD_PORTS && g->cal) calibration = &g->cal->adapter[source];
    if (source >= GCAD_PORTS) {
        gcad* peer = GCAD_PEER(g, source - GCAD_PORTS);
        if (g->cal) calibration = rtpadcal_usb(g->cal, mapping_id(peer));
        if (peer->announced_port != port) {
            peer->announced_port = (uint8_t)port;
            gcad_env_event(peer, GCAD_EV_HID_PORT, mapping_id(peer), (int32_t)port);
        }
    }
    /* The game's copy only: the driver keeps what the controller sent. The
     * six analog bytes from stick_x are laid out as a PADStatus's. */
    rtpadcal_apply(calibration, (uint8_t*)&out[port].stick_x);
    return BIT(port);
}

static uint32_t free_port(uint32_t taken) {
    uint32_t port;
    for (port = 0; port < GCAD_PORTS; ++port) {
        if (!(taken & BIT(port))) break;
    }
    return port;
}

/* A controller that no longer plays the port it played (`was`, the last
 * read's routing) stops rumbling: a controller in the Wii's own port took
 * that port, or the routing moved it. The game's motor calls name ports,
 * so a stop for the old port now reaches whatever plays there, or nothing,
 * and the moved controller would rumble on until its new port is told
 * (CodeRabbit on #680). The game's next motor call for its new port starts
 * it again where the game wants it. */
static void stop_moved_rumble(gcad* g, const uint8_t was[GCAD_PORTS]) {
    uint32_t port;
    for (port = 0; port < GCAD_PORTS; ++port) {
        const uint32_t source = was[port];
        if (source == 255 || g->port_source[port] == source) continue;
        if (source < GCAD_PORTS) {
            g->port[source].rumble_want = 0;
        } else if (GCAD_PEERS(g) && source - GCAD_PORTS < GCAD_NPEERS(g)) {
            GCAD_PEER(g, source - GCAD_PORTS)->port[0].rumble_want = 0;
        }
    }
}

uint32_t gcad_read_ports(gcad* g, uint32_t taken, gcad_pad out[GCAD_PORTS], uint32_t now) {
    gcad_pad adapter_pads[GCAD_PORTS];
    uint8_t was[GCAD_PORTS];
    uint32_t i, port, displaced = 0, filled = 0;
    for (i = 0; i < GCAD_PORTS; ++i) {
        was[i] = g->port_source[i];
        g->port_source[i] = 255;
    }

    /* Reserve free own-numbered ports before a displaced pad can take one. */
    for (i = 0; i < GCAD_PORTS; ++i) {
        if (!adapter_port(g, i, &adapter_pads[i], now)) continue;
        if (taken & BIT(i)) {
            displaced |= BIT(i);
        } else {
            filled |= assign_port(g, out, i, &adapter_pads[i], i);
        }
    }
    for (i = 0; i < GCAD_PORTS; ++i) {
        if (!(displaced & BIT(i))) continue;
        port = free_port(taken | filled);
        if (port == GCAD_PORTS) break;
        filled |= assign_port(g, out, port, &adapter_pads[i], i);
    }
    for (i = 0; GCAD_PEERS(g) && i < GCAD_NPEERS(g); ++i) {
        gcad* peer = GCAD_PEER(g, i);
        if (!GCAD_MAPPING(peer) || peer->link != GCAD_LINK_POLL || peer->stale || peer->stopping ||
            elapsed(now, peer->data_time) >= ms(peer, GCAD_TIMEOUT_MS)) continue;
        port = free_port(taken | filled);
        if (port == GCAD_PORTS) break;
        filled |= assign_port(g, out, port, &peer->hid_pad, GCAD_PORTS + i);
    }
    stop_moved_rumble(g, was);
    return filled;
}

int gcad_port(gcad* g, uint32_t port, gcad_pad* out, uint32_t now) {
    gcad_pad pads[GCAD_PORTS];
    uint32_t filled;
    if (port >= GCAD_PORTS) return 0;
    if (!GCAD_PEERS(g)) return adapter_port(g, port, out, now);
    filled = gcad_read_ports(g, 0, pads, now);
    if (!(filled & BIT(port))) return 0;
    *out = pads[port];
    return 1;
}

void gcad_rumble(gcad* g, uint32_t port, uint32_t command) {
    uint32_t source;
    if (port >= GCAD_PORTS) return;
    /* The controller the game sees in this port (gcad_read_ports' routing),
     * with or without USB pads: an adapter controller moved off its own
     * number by one in the Wii's own port rumbles where the game sees it,
     * not the adapter port of that number. Before any read the routing is
     * each adapter port to itself (gcad_init), as gcad_port's callers use. */
    source = g->port_source[port];
    if (GCAD_PEERS(g) && source >= GCAD_PORTS && source < GCAD_PORTS + GCAD_NPEERS(g)) {
        gcad* peer = GCAD_PEER(g, source - GCAD_PORTS);
        peer->port[0].rumble_want = (uint8_t)(command == 1 && GCAD_MAPPING(peer) && (GCAD_MAPPING(peer)->rumble_bytes || ps3(peer)));
        return;
    }
    if (source >= GCAD_PORTS) return;
    port = source;
    /* A WaveBird has no motor (Dolphin skips it too). Nor rumble without
     * the adapter's gray plug, which powers the motors: four running from
     * one USB port's power could make the adapter drop off USB (#506,
     * KakarottoCake's OK; libwup028 does the same). */
    g->port[port].rumble_want = (uint8_t)(command == 1 && (g->port[port].raw[0] & 0x10) &&
                                     (g->port[port].raw[0] & GCAD_STATUS_RUMBLE_POWER) ? 1 : 0);
}

/* gcad_stop's cancels, one at a time on the STOP slot. */
static void stop_next(gcad* g) {
    if (g->busy & BIT(GCAD_TAG_STOP)) return;
    if (g->version == 4) {
        if ((g->busy & BIT(GCAD_TAG_CHANGE)) && !(g->stopping & 2)) {
            g->stopping |= 2;
            ioctl_(g, GCAD_TAG_STOP, GCAD_STEP_CANCEL, GCAD_V4_SHUTDOWN, 0, 0, 0, 0);
            return;
        }
        if ((g->busy & BIT(GCAD_TAG_IN)) && g->dev_id != GCAD_NO_DEVICE && !(g->stopping & 4)) {
            g->stopping |= 4;
            cancel_transfer(g, GCAD_TAG_IN);
            return;
        }
        if ((g->busy & BIT(GCAD_TAG_OUT)) && g->dev_id != GCAD_NO_DEVICE && !(g->stopping & 8)) {
            g->stopping |= 8;
            cancel_transfer(g, GCAD_TAG_OUT);
        }
        return;
    }
    if ((g->busy & BIT(GCAD_TAG_CHANGE)) && g->change_step == GCAD_STEP_CHANGE && !(g->stopping & 2)) {
        g->stopping |= 2;
        ioctl_(g, GCAD_TAG_STOP, GCAD_STEP_CANCEL, GCAD_V5_SHUTDOWN, 0, 0, 0, 0);
        return;
    }
    if ((g->busy & BIT(GCAD_TAG_IN)) && g->dev_id != GCAD_NO_DEVICE && !(g->stopping & 4)) {
        g->stopping |= 4;
        cancel_transfer(g, GCAD_TAG_IN);
        return;
    }
    if ((g->busy & BIT(GCAD_TAG_OUT)) && g->dev_id != GCAD_NO_DEVICE && !(g->stopping & 8)) {
        g->stopping |= 8;
        cancel_transfer(g, GCAD_TAG_OUT);
    }
    /* Nothing to release: without an Attach the device was never taken. */
}

void gcad_stop(gcad* g, uint32_t now) {
    uint32_t i;
    if (g->stopping) return;
    g->stopping = 1;
    set_stale(g);
    if (GCAD_PEERS(g)) {
        for (i = 0; i < GCAD_NPEERS(g); ++i) gcad_stop(GCAD_PEER(g, i), now);
    }
    if (GCAD_VEN_LIST(g)) gcad_stop(GCAD_VEN_LIST(g), now);
    stop_next(g);
}

int gcad_idle(const gcad* g) {
    uint32_t i;
    if (g->busy) return 0;
    if (GCAD_PEERS(g)) {
        for (i = 0; i < GCAD_NPEERS(g); ++i) if (GCAD_PEER(g, i)->busy) return 0;
    }
    if (GCAD_VEN_LIST(g) && GCAD_VEN_LIST(g)->busy) return 0;
    return 1;
}

void gcad_release(gcad* g) { (void)g; }
