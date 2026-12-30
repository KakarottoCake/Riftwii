/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-FileCopyrightText: 2008 Michael Wiedenbauer, Dave Murphy, Sven Peter, tueidj, rodries, Tantric (libogc) <https://github.com/devkitPro/libogc>
 * SPDX-FileCopyrightText: 2021-2022 Pablo Stebler, Palapeli (saoirse) <https://github.com/mkwcat/saoirse>
 * SPDX-License-Identifier: GPL-3.0-or-later */

/* A USB drive's sectors: SCSI commands in the bulk-only transport of USB mass
 * storage, sent with version 5 of IOS's USB requests. libogc, d2x's usb-module and
 * saoirse showed how IOS wants those; where they differ, what libogc does counts, since
 * RiftWii's menu reads the same drive that way.
 *
 * Every request but the open is asynchronous with a timer beside it. One that is not
 * answered in time is cancelled. If even that does not bring its answer, IOS may still
 * write to its memory: from then on nothing here is used again, and a stop does
 * not say that the drive was let go of, until the answer has come after all. */

#include "iosrt_usb.h"

#include "iosrt_card.h"
#include "iosrt_disc.h"
#include "iosrt_ios.h"

#define DEVICE "/dev/usb/ven"
#define USB_VERSION 0x00050001u
/* The device's requests. */
enum { GET_VERSION = 0, GET_DEVICES = 1, SHUT_DOWN = 2, GET_DESCRIPTORS = 3, DEVICES_TAKEN = 6, RESUME = 16,
       CANCEL = 17, CONTROL = 18, BULK = 21 };
#define DEVICES 32u
#define DEVICE_WORDS 3u /* id, vendor and product, interface */
#define DESCRIPTOR_BYTES 0xC0u
/* What the mass storage class and SCSI have, all of it that is used here. */
enum { TEST_READY = 0x00, ASK_SENSE = 0x03, READ_CAPACITY = 0x25, READ_SECTORS = 0x28 };
enum { NOT_READY = 2, BAD_MEDIUM = 3, BAD_HARDWARE = 4, NEWS = 6, STOPPED = 0xB }; /* what a drive's sense says */
#define NO_MEDIUM 0x3Au
#define SENSE_BYTES 18u
#define COMMAND_BYTES 31u
#define COMMAND_MARK 0x55534243u /* "USBC" */
#define STATUS_BYTES 13u
#define STATUS_MARK 0x55534253u
#define IN_ENDPOINT 0x80u
#define MOST_IN_ONE_TRANSFER 0x4000u

/* Milliseconds. A drive that has gone to sleep may take most of ten seconds. */
#define SOON 2000u
#define DRIVE_WAIT 10000u
#define CANCEL_WAIT 1000u
#define LIST_TRIES 10u /* half a second apart */
#define READY_TRIES 20u
#define READ_TRIES 3u
#define ALTERNATES 4u

#define ALONE __attribute__((aligned(32)))
/* One request at a time, and beside it one that calls it off. */
enum { WORK = 0, HELP = 1, NOTHING = 2 };
static struct {
    struct ios_request answer;
    uint32_t in[16];
    struct ios_vector vectors[2];
    uint32_t rest[4];
} requests[2] ALONE;
static uint32_t waiting[2]; /* IOS still owes the answer */
/* What the first one is, for what an answer that comes late means. */
static enum { OTHER, OPENING, CLOSING, LISTING, TRANSFER } work;

static uint32_t answers[DEVICES * DEVICE_WORDS] ALONE;
static uint32_t wrapper[8] ALONE; /* a command on its way out, a status on its way in */
static uint32_t command[3];
static uint32_t queue_room[8];
static int32_t queue, has_queue;
static uint32_t timer_number;

static int32_t handle;
static uint32_t has_handle; /* until a close that IOS says went well */
static struct { uint32_t id, interface, in, out; } device; /* id 0: none */
static uint32_t lun, last_sector, tag, needs_reset;
static uint32_t moved; /* bytes of data in the last command */

static int32_t failed(uint32_t error, int32_t answer, uint32_t detail) {
    iosrt_state.drive.error = error;
    iosrt_state.drive.answer = answer;
    iosrt_state.drive.detail = detail;
    return IOSRT_DRIVE_ERROR;
}

/* Without an answer in time nothing else has a chance either. */
static int is_silent(int32_t answer) {
    return answer == IOSRT_DRIVE_TIMED_OUT || answer == IOSRT_DRIVE_STUCK || answer == IOSRT_DRIVE_NO_TIMER;
}

static uint32_t swapped(uint32_t word) {
    return word << 24 | (word & 0xFF00) << 8 | (word >> 8 & 0xFF00) | word >> 24;
}

static void note(uint32_t message) {
    uint32_t i;
    for (i = 0; i < 2; ++i) {
        if (message != (uint32_t)&requests[i].answer) continue;
        waiting[i] = 0;
        if (i != WORK) continue;
        if (work == OPENING && requests[i].answer.result >= 0) {
            handle = requests[i].answer.result;
            has_handle = 1;
        }
        if (work == CLOSING && requests[i].answer.result >= 0) has_handle = 0;
    }
}

static int32_t start_timer(uint32_t milliseconds) {
    if (!has_queue) {
        queue = ios_create_queue(queue_room, 8);
        if (queue < 0) return IOSRT_DRIVE_NO_TIMER;
        has_queue = 1;
    }
    /* Never an answer's address, and not the last one's, which may still come. */
    timer_number = (timer_number & 0xFFFFFF) + 1;
    {
        const int32_t timer = ios_create_timer(milliseconds * 1000, 0, queue, timer_number);
        return timer < 0 ? IOSRT_DRIVE_NO_TIMER : timer;
    }
}

/* Until that request is answered or the time is over. */
static void wait_for(uint32_t which, int32_t timer) {
    uint32_t message;
    while (which == NOTHING || waiting[which]) {
        if (ios_receive(queue, &message, 0) < 0 || message == timer_number) break;
        note(message);
    }
    ios_destroy_timer(timer);
}

static int pause(uint32_t milliseconds) {
    const int32_t timer = start_timer(milliseconds);
    if (timer < 0) return 0;
    wait_for(NOTHING, timer);
    return 1;
}

int iosrt_drive_is_busy(void) {
    uint32_t message;
    while ((waiting[WORK] || waiting[HELP]) && ios_receive(queue, &message, IOS_DO_NOT_WAIT) >= 0) note(message);
    iosrt_state.drive.stuck = waiting[WORK] || waiting[HELP];
    return (int)iosrt_state.drive.stuck;
}

static int32_t begin(uint32_t which, uint32_t milliseconds) {
    uint32_t i;
    if (which == WORK ? iosrt_drive_is_busy() : waiting[HELP] != 0) return IOSRT_DRIVE_STUCK;
    for (i = 0; i < 16; ++i) requests[which].in[i] = 0;
    requests[which].in[0] = device.id;
    return start_timer(milliseconds);
}

static int32_t bring_back(void);

static int32_t finish(uint32_t which, int32_t timer, int32_t sent) {
    if (sent < 0) {
        ios_destroy_timer(timer);
        return sent;
    }
    waiting[which] = 1;
    wait_for(which, timer);
    if (!waiting[which]) return requests[which].answer.result;
    ++iosrt_state.drive.timeouts;
    return which == WORK ? bring_back() : IOSRT_DRIVE_STUCK;
}

/* What IOS or the drive reads, and what they write. The lines are written out,
 * so none of them lands on the answer later, and dropped, so nothing old is seen
 * after it. Not after the request: IOS may have written the answer with the
 * processor, through this same cache. */
static void hand_over(const void *data, uint32_t bytes) {
    if (bytes == 0) return;
    bytes = (bytes + 31) & ~31u;
    ios_sync_after_write(data, bytes);
    ios_sync_before_read(data, bytes);
}

/* A request with what is in `in` already, and its answer in `answers`. */
static int32_t send_simple(uint32_t which, int32_t timer, uint32_t number, uint32_t in_bytes, uint32_t out_bytes) {
    if (which == WORK) work = number == GET_DEVICES ? LISTING : OTHER;
    ios_sync_after_write(requests[which].in, sizeof(requests[which].in));
    hand_over(answers, out_bytes);
    return finish(which, timer,
                  ios_ioctl_async(handle, number, in_bytes != 0 ? requests[which].in : 0, in_bytes,
                                  out_bytes != 0 ? answers : 0, out_bytes, queue, &requests[which].answer));
}

static int32_t ask(uint32_t which, uint32_t number, uint32_t in_bytes, uint32_t third_word, uint32_t out_bytes,
                   uint32_t milliseconds) {
    const int32_t timer = begin(which, milliseconds);
    if (timer < 0) return timer;
    requests[which].in[2] = third_word;
    return send_simple(which, timer, number, in_bytes, out_bytes);
}

/* libogc names the endpoints by kind, 0 to 2, saoirse by their address. One that
 * has nothing to cancel gives an error, which does no harm. */
static void cancel_transfers(void) {
    const uint32_t which[] = {0, 1, 2, device.in, device.out};
    uint32_t i;
    if (device.id == 0) return;
    for (i = 0; i < 5; ++i)
        if (ask(HELP, CANCEL, 32, which[i] << 24, 0, CANCEL_WAIT) == IOSRT_DRIVE_STUCK) return;
}

static int32_t bring_back(void) {
    int32_t timer;
    if (work == TRANSFER) cancel_transfers();
    else if (work == LISTING) ask(HELP, SHUT_DOWN, 0, 0, 0, CANCEL_WAIT);
    if (waiting[WORK] && (timer = start_timer(CANCEL_WAIT)) >= 0) wait_for(WORK, timer);
    return iosrt_drive_is_busy() ? IOSRT_DRIVE_STUCK : IOSRT_DRIVE_TIMED_OUT;
}

static int32_t send_transfer(int32_t timer, uint32_t number, void *data, uint32_t bytes, uint32_t in) {
    struct ios_vector *const vectors = requests[WORK].vectors;
    work = TRANSFER;
    vectors[0].data = requests[WORK].in;
    vectors[0].bytes = sizeof(requests[WORK].in);
    vectors[1].data = data;
    vectors[1].bytes = bytes;
    ios_sync_after_write(requests[WORK].in, sizeof(requests[WORK].in) + sizeof(requests[WORK].vectors));
    hand_over(data, bytes);
    return finish(WORK, timer,
                  ios_ioctlv_async(handle, number, in ? 1 : 2, in ? 1 : 0, vectors, queue, &requests[WORK].answer));
}

/* The answer to one that reads is in `answers`. */
static int32_t control(uint32_t type, uint32_t number, uint32_t value, uint32_t index, uint32_t bytes) {
    void *const data = bytes != 0 ? answers : 0;
    const int32_t timer = begin(WORK, SOON);
    if (timer < 0) return timer;
    requests[WORK].in[2] = type << 24 | number << 16 | value;
    requests[WORK].in[3] = index << 16 | bytes;
    requests[WORK].in[4] = (uint32_t)data;
    return send_transfer(timer, CONTROL, data, bytes, (type & IN_ENDPOINT) != 0);
}

static int32_t bulk(uint32_t endpoint, void *data, uint32_t bytes) {
    const int32_t timer = begin(WORK, DRIVE_WAIT);
    int32_t answer;
    if (timer < 0) return timer;
    requests[WORK].in[2] = (uint32_t)data;
    requests[WORK].in[3] = bytes << 16;
    requests[WORK].in[4] = endpoint << 8;
    answer = send_transfer(timer, BULK, data, bytes, (endpoint & IN_ENDPOINT) != 0);
    return answer > (int32_t)bytes ? IOSRT_DRIVE_BAD_ANSWER : answer;
}

/* One command, its data and its status, as the three go over the bus. */
static int32_t transport(uint32_t *to, uint32_t bytes, uint32_t least) {
    uint8_t *const out = (uint8_t *)wrapper;
    const uint8_t *const from = (const uint8_t *)command;
    uint32_t i;
    int32_t answer, stalled = 0;
    moved = 0;
    for (i = 0; i < 8; ++i) wrapper[i] = 0;
    if (++tag == 0) ++tag;
    wrapper[0] = COMMAND_MARK;
    wrapper[1] = swapped(tag);
    wrapper[2] = swapped(bytes);
    out[12] = IN_ENDPOINT; /* no command here sends anything */
    out[13] = (uint8_t)lun;
    out[14] = from[0] >= READ_CAPACITY ? 10 : 6;
    for (i = 0; i < 10; ++i) out[15 + i] = from[i];
    answer = bulk(device.out, wrapper, COMMAND_BYTES);
    if (answer < 0) return answer;
    if (answer != (int32_t)COMMAND_BYTES) return IOSRT_DRIVE_SHORT;
    while (moved < bytes) {
        const uint32_t now = bytes - moved < MOST_IN_ONE_TRANSFER ? bytes - moved : MOST_IN_ONE_TRANSFER;
        answer = bulk(device.in, to + moved / 4, now);
        if (is_silent(answer) || answer == IOSRT_DRIVE_BAD_ANSWER) return answer;
        if (answer < 0) {
            /* How a drive says that there is no data. It has its status ready. */
            stalled = answer;
            cancel_transfers();
            break;
        }
        moved += (uint32_t)answer;
        if (answer != (int32_t)now) break;
    }
    for (i = 0; i < 8; ++i) wrapper[i] = 0;
    answer = bulk(device.in, wrapper, STATUS_BYTES);
    if (answer < 0 && !is_silent(answer) && answer != IOSRT_DRIVE_BAD_ANSWER) {
        /* The class wants a stalled status asked for once more, before any reset. */
        cancel_transfers();
        answer = bulk(device.in, wrapper, STATUS_BYTES);
    }
    if (answer < 0) return answer;
    if (answer != (int32_t)STATUS_BYTES) return IOSRT_DRIVE_SHORT;
    if (wrapper[0] != STATUS_MARK || wrapper[1] != swapped(tag)) return IOSRT_DRIVE_BAD_ANSWER;
    if (out[12] == 1) return IOSRT_DRIVE_REFUSED;
    if (out[12] != 0) return IOSRT_DRIVE_BAD_ANSWER;
    if (stalled != 0) return stalled;
    if (moved < least) return IOSRT_DRIVE_SHORT;
    /* Some drives get this wrong for other commands, and nothing depends on it. */
    if (from[0] == READ_SECTORS && wrapper[2] != 0) return IOSRT_DRIVE_SHORT;
    return 0;
}

/* The class's own reset, between libogc's two rounds of cancelling. */
static int32_t reset_drive(void) {
    int32_t answer;
    ++iosrt_state.drive.resets;
    cancel_transfers();
    answer = control(0x21, 0xFF, 0, device.interface, 0);
    /* An error alone decides nothing: the next command shows whether it helped. */
    if (is_silent(answer)) return answer;
    if (!pause(60)) return IOSRT_DRIVE_NO_TIMER;
    cancel_transfers();
    needs_reset = 0;
    return 0;
}

/* A drive that did not go through with it is reset and asked once more. */
static int32_t run_command(uint32_t *to, uint32_t bytes, uint32_t least) {
    uint32_t tries;
    int32_t answer;
    for (tries = 0;; ++tries) {
        if (needs_reset) {
            answer = reset_drive();
            if (answer < 0) return answer;
        }
        answer = transport(to, bytes, least);
        if (answer == 0 || answer == IOSRT_DRIVE_REFUSED) return answer;
        needs_reset = 1;
        if (tries != 0) return answer;
    }
}

static void set_command(uint32_t number, uint32_t first, uint32_t second, uint32_t third) {
    command[0] = number << 24 | lun << 21 | first;
    command[1] = second;
    command[2] = third;
}

/* Why the drive refused, into iosrt_state.drive.sense. */
static int32_t ask_sense(void) {
    const uint8_t *const from = (const uint8_t *)answers;
    int32_t answer;
    set_command(ASK_SENSE, 0, SENSE_BYTES << 24, 0);
    answer = run_command(answers, SENSE_BYTES, 4);
    if (answer != 0) return answer;
    iosrt_state.drive.sense = (from[0] & 0x7E) == 0x72
                                  ? (uint32_t)(from[1] & 15) << 16 | (uint32_t)from[2] << 8 | from[3]
                                  : (uint32_t)(from[2] & 15) << 16;
    /* What a short answer leaves out is not in there: it would be an older one's. */
    if ((from[0] & 0x7E) != 0x72 && moved >= 14)
        iosrt_state.drive.sense |= (uint32_t)from[12] << 8 | from[13];
    return 0;
}

static int32_t wait_ready(void) {
    uint32_t i;
    for (i = 0; i < READY_TRIES; ++i) {
        uint32_t why;
        int32_t answer;
        set_command(TEST_READY, 0, 0, 0);
        answer = run_command(0, 0, 0);
        if (answer != IOSRT_DRIVE_REFUSED) return answer;
        answer = ask_sense();
        if (answer != 0) return answer;
        why = iosrt_state.drive.sense >> 16;
        if (why == BAD_MEDIUM || why == BAD_HARDWARE || (iosrt_state.drive.sense >> 8 & 0xFF) == NO_MEDIUM) break;
        if (why != NEWS && !pause(500)) return IOSRT_DRIVE_NO_TIMER;
    }
    return IOSRT_DRIVE_REFUSED;
}

/* Once, whatever comes of it: that shows when the drive is asked if it is ready.
 * Below 0 only when it did not answer at all. */
static int32_t wake_drive(void) {
    static const uint32_t wake[3] = IOSRT_WAKE_DRIVE;
    int32_t answer;
    if (needs_reset && (answer = reset_drive()) < 0) return answer;
    command[0] = wake[0];
    command[1] = wake[1];
    command[2] = wake[2];
    ++iosrt_state.drive.wakes;
    answer = transport(0, 0, 0);
    if (answer != 0 && answer != IOSRT_DRIVE_REFUSED) needs_reset = 1;
    return is_silent(answer) ? answer : 0;
}

/* `may_wake`: only a drive that is known to be the wanted one is told to start. */
static int32_t read_sectors(uint32_t sector, uint32_t count, uint32_t *room, uint32_t may_wake) {
    uint32_t tries, why, woken = 0;
    int32_t answer;
    for (tries = 0;;) {
        ++iosrt_state.drive.reads;
        set_command(READ_SECTORS, sector >> 16, sector << 16 | count >> 8, count << 24);
        answer = run_command(room, count * IOSRT_SECTOR_BYTES, count * IOSRT_SECTOR_BYTES);
        if (answer == 0) {
            iosrt_state.drive.sectors += count;
            return 0;
        }
        ++iosrt_state.drive.read_errors;
        failed(IOSRT_DRIVE_READ, answer, sector);
        /* Only what was answered at once is tried any more. */
        if (++tries >= READ_TRIES || is_silent(answer) || answer == IOSRT_DRIVE_SHORT ||
            answer == IOSRT_DRIVE_BAD_ANSWER)
            return IOSRT_DRIVE_ERROR;
        if (answer == IOSRT_DRIVE_REFUSED) {
            if (ask_sense() != 0) return IOSRT_DRIVE_ERROR;
            why = iosrt_state.drive.sense >> 16;
            if (why != NOT_READY && why != NEWS && why != STOPPED) return IOSRT_DRIVE_ERROR;
            if (may_wake && iosrt_state.drive.sense == IOSRT_WAITS_TO_START && !woken++ && wake_drive() != 0)
                return IOSRT_DRIVE_ERROR;
        }
        /* IOS's own error may hide a drive that had to wake up first. */
        if (wait_ready() != 0) return IOSRT_DRIVE_ERROR;
    }
}

/* The interface for mass storage in what `answers` has of the device. */
static int find_endpoints(uint32_t *configuration) {
    /* Descriptors one after the other, each in whole words. */
    const uint8_t *const all = (const uint8_t *)answers;
    const uint8_t *const interface = all + 52;
    uint32_t at = 64, left;
    device.in = device.out = 0;
    if (all[41] != 2 || interface[1] != 4 || interface[5] != 8 || interface[7] != 0x50) return 0;
    *configuration = all[45];
    device.interface = interface[2];
    for (left = interface[4]; left != 0 && at + 8 <= DESCRIPTOR_BYTES && all[at] != 0; at += (all[at] + 3u) & ~3u) {
        if (all[at + 1] != 5) continue;
        --left;
        if ((all[at + 3] & 3) != 2) continue;
        if ((all[at + 2] & IN_ENDPOINT) != 0) device.in = all[at + 2];
        else device.out = all[at + 2];
    }
    return device.in != 0 && device.out != 0;
}

/* 1 for the drive that is wanted, 0 for something else, or a negative number. In
 * both of the last two cases with the reason. */
static int32_t is_wanted(const struct iosrt_drive *wanted, uint32_t id, uint32_t alternates) {
    struct iosrt_sum sum = {0, 0};
    uint32_t alternate, setting, configuration = 0, i, tries;
    int32_t answer;
    device.id = id;
    device.in = device.out = 0;
    needs_reset = 0;
    /* An error is what a device gives that runs already. */
    answer = ask(WORK, RESUME, 32, 1, 0, SOON);
    if (is_silent(answer)) return failed(IOSRT_DRIVE_DESCRIPTORS, answer, RESUME);
    for (alternate = 0;; ++alternate) {
        if (alternate >= alternates || alternate >= ALTERNATES) {
            failed(IOSRT_DRIVE_NO_STORAGE, 0, id);
            return 0;
        }
        answer = ask(WORK, GET_DESCRIPTORS, 32, alternate << 24, DESCRIPTOR_BYTES, SOON);
        if (answer < 0) return failed(IOSRT_DRIVE_DESCRIPTORS, answer, alternate);
        if (find_endpoints(&configuration)) break;
    }
    /* Whether IOS counts them or goes by their numbers: this is the one it gave. */
    setting = ((const uint8_t *)answers)[55];
    /* Both have been set by whoever had the drive before. */
    answer = control(0x80, 8, 0, 0, 1);
    if (is_silent(answer)) return failed(IOSRT_DRIVE_DESCRIPTORS, answer, 0x100);
    if (answer >= 0 && answers[0] >> 24 != configuration) {
        answer = control(0, 9, configuration, 0, 0);
        if (answer < 0) return failed(IOSRT_DRIVE_DESCRIPTORS, answer, 0x101);
    }
    if (setting != 0) {
        answer = control(1, 11, setting, device.interface, 0);
        if (answer < 0) return failed(IOSRT_DRIVE_DESCRIPTORS, answer, 0x102);
    }
    for (tries = 0;;) {
        answer = wait_ready();
        if (answer != 0) return failed(IOSRT_DRIVE_NOT_READY, answer, iosrt_state.drive.sense);
        set_command(READ_CAPACITY, 0, 0, 0);
        answer = run_command(answers, 8, 8);
        if (answer == 0) break;
        /* After a reset the first command is refused, once. */
        if (++tries >= READ_TRIES || answer != IOSRT_DRIVE_REFUSED)
            return failed(IOSRT_DRIVE_CAPACITY, answer, iosrt_state.drive.sense);
    }
    last_sector = answers[0];
    if (answers[1] != IOSRT_SECTOR_BYTES) {
        failed(IOSRT_DRIVE_SECTOR_BYTES, 0, answers[1]);
        return 0;
    }
    if (last_sector != wanted->last_sector) {
        failed(IOSRT_DRIVE_OTHER, 1, last_sector);
        return 0;
    }
    if (read_sectors(0, 1, iosrt_card_room, 0) != 0) return IOSRT_DRIVE_ERROR;
    for (i = 0; i < IOSRT_SECTOR_BYTES / 4; ++i) iosrt_sum_word(&sum, iosrt_card_room[i]);
    if (sum.words != wanted->first_sector.words || sum.order != wanted->first_sector.order) {
        failed(IOSRT_DRIVE_OTHER, 2, sum.words);
        return 0;
    }
    return 1;
}

static int32_t let_go(void) {
    int32_t answer, timer;
    if (iosrt_drive_is_busy()) bring_back();
    if (iosrt_drive_is_busy()) return failed(IOSRT_DRIVE_CLOSE, IOSRT_DRIVE_STUCK, 0);
    device.id = 0;
    if (!has_handle) return 0;
    answer = timer = begin(WORK, SOON);
    if (timer >= 0) {
        work = CLOSING;
        answer = finish(WORK, timer, ios_close_async(handle, queue, &requests[WORK].answer));
    }
    /* A close that was only slow has done its work all the same. */
    return has_handle ? failed(IOSRT_DRIVE_CLOSE, answer, 1) : 0;
}

/* The first list on a new handle comes at once; the next only when something is
 * plugged in or out, so it is never asked for here. */
static int32_t open_and_list(void) {
    int32_t answer, timer;
    if (let_go() != 0) return IOSRT_DRIVE_ERROR;
    answer = timer = begin(WORK, SOON);
    if (timer >= 0) {
        work = OPENING;
        answer = finish(WORK, timer, ios_open_async(DEVICE, 0, queue, &requests[WORK].answer));
    }
    if (answer < 0) return failed(IOSRT_DRIVE_OPEN, answer, 0);
    answer = ask(WORK, GET_VERSION, 0, 0, 32, SOON);
    if (answer < 0 || answers[0] != USB_VERSION) return failed(IOSRT_DRIVE_VERSION, answer, answers[0]);
    answer = ask(WORK, GET_DEVICES, 0, 0, sizeof(answers), SOON);
    if (answer > (int32_t)DEVICES) answer = IOSRT_DRIVE_BAD_ANSWER;
    return answer < 0 ? failed(IOSRT_DRIVE_LIST, answer, 0) : answer;
}

static int32_t start(const struct iosrt_drive *wanted) {
    static uint32_t found[DEVICES][2];
    uint32_t tries, count, matching, i, right = 0;
    struct { uint32_t id, interface, in, out; } kept = {0, 0, 0, 0};
    uint32_t alternates;
    int32_t answer;
    for (tries = 1;; ++tries) {
        const int32_t listed = open_and_list();
        /* Only a list that did not come is worth another try. */
        if (listed < 0 && (iosrt_state.drive.error != IOSRT_DRIVE_LIST || iosrt_state.drive.stuck || tries >= LIST_TRIES))
            return IOSRT_DRIVE_ERROR;
        count = listed < 0 ? 0 : (uint32_t)listed;
        matching = 0;
        for (i = 0; i < count; ++i) {
            if (answers[i * DEVICE_WORDS + 1] != wanted->vendor_product) continue;
            found[matching][0] = answers[i * DEVICE_WORDS];
            found[matching++][1] = answers[i * DEVICE_WORDS + 2] & 0xFF;
        }
        if (listed >= 0) {
            answer = ask(WORK, DEVICES_TAKEN, 0, 0, 0, SOON);
            if (answer < 0) return failed(IOSRT_DRIVE_LIST, answer, DEVICES_TAKEN);
        }
        if (matching != 0) break;
        /* Drives are found one after the other once IOS's USB starts. */
        if (tries >= LIST_TRIES || !pause(500)) return failed(IOSRT_DRIVE_MISSING, 0, count);
    }
    /* A drive is there once for each of its interfaces, so all are looked at. */
    for (i = 0; i < matching; ++i) {
        alternates = found[i][1] != 0 ? found[i][1] : 1;
        answer = is_wanted(wanted, found[i][0], alternates);
        if (answer < 0) return answer;
        if (answer == 0) continue;
        if (right++ != 0) return failed(IOSRT_DRIVE_SEVERAL, 0, matching);
        kept.id = device.id;
        kept.interface = device.interface;
        kept.in = device.in;
        kept.out = device.out;
    }
    if (right == 0) return IOSRT_DRIVE_ERROR;
    device.id = kept.id;
    device.interface = kept.interface;
    device.in = kept.in;
    device.out = kept.out;
    last_sector = wanted->last_sector;
    needs_reset = 0;
    return 0;
}

int32_t iosrt_drive_start(const struct iosrt_drive *wanted) {
    struct iosrt_drive_state *const state = &iosrt_state.drive;
    const struct iosrt_drive copy = *wanted; /* the caller's memory may change */
    if (state->started || copy.lun > 7 || copy.last_sector == 0) return IOSRT_BAD_REQUEST;
    state->error = IOSRT_DRIVE_FINE;
    state->answer = 0;
    state->detail = state->sense = 0;
    lun = copy.lun;
    if (start(&copy) == 0) {
        state->error = IOSRT_DRIVE_FINE;
        state->answer = 0;
        state->detail = 0;
        state->started = 1;
        return 0;
    }
    {
        /* The reason stays the start's. What does not close now, a stop closes. */
        const uint32_t error = state->error, detail = state->detail;
        const int32_t answer = state->answer;
        let_go();
        return failed(error, answer, detail);
    }
}

int32_t iosrt_drive_stop(void) {
    iosrt_state.drive.started = 0;
    return let_go();
}

int32_t iosrt_drive_check(uint32_t sector, uint32_t count) {
    if (!iosrt_state.drive.started) return failed(IOSRT_DRIVE_NOT_STARTED, 0, sector);
    if (count == 0 || sector > last_sector || count - 1 > last_sector - sector)
        return failed(IOSRT_DRIVE_RANGE, 0, sector);
    return 0;
}

int32_t iosrt_drive_read(uint32_t sector, uint32_t count, uint32_t room_at) {
    if (iosrt_drive_check(sector, count) != 0) return IOSRT_DRIVE_ERROR;
    if (room_at >= IOSRT_CARD_ROOM_SECTORS || count > IOSRT_CARD_ROOM_SECTORS - room_at)
        return failed(IOSRT_DRIVE_RANGE, 0, sector);
    return read_sectors(sector, count, iosrt_card_room + room_at * (IOSRT_SECTOR_BYTES / 4), 1);
}

int32_t iosrt_drive_read_own(uint32_t sector, uint32_t count, uint32_t *room) {
    return iosrt_drive_check(sector, count) != 0 ? IOSRT_DRIVE_ERROR : read_sectors(sector, count, room, 1);
}

uint32_t iosrt_drive_last_sector(void) { return last_sector; }
