/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-FileCopyrightText: 2008 Michael Wiedenbauer, Dave Murphy, Sven Peter (libogc) <https://github.com/devkitPro/libogc>
 * SPDX-License-Identifier: GPL-3.0-or-later */

/* The same steps as RiftWii's own driver on the PowerPC, wii/storage/sdio.cpp,
 * which explains them; d2x's cios-lib takes them from inside IOS too. Every wait
 * here ends: a card that does not answer as it should gives an error. */

#include "iosrt_card.h"

#include "iosrt_disc.h"
#include "iosrt_ios.h"

/* The device's requests. */
enum { WRITE_REGISTER = 1, READ_REGISTER = 2, RESET_CARD = 4, SET_CLOCK = 6, SEND_COMMAND = 7, GET_STATUS = 0x0B };
#define STATUS_INSERTED 0x1u
#define STATUS_READY 0x10000u
#define STATUS_HIGH_CAPACITY 0x100000u
#define SLOT_BITS (STATUS_INSERTED | STATUS_READY | STATUS_HIGH_CAPACITY)
/* The slot's registers. */
enum { HOST_CONTROL = 0x28, POWER = 0x29, CLOCK = 0x2C, TIMEOUT = 0x2E, RESET = 0x2F, EVENTS = 0x34, SIGNALS = 0x38 };
#define HOST_CONTROL_4_BIT 2u
/* The card's commands, and how IOS wants each described. */
enum { GO_IDLE = 0, ALL_SEND_ID = 2, SEND_ADDRESS = 3, SELECT = 7, SEND_VOLTAGE = 8, STOP = 0x0C, BLOCK_LENGTH = 0x10,
       SEND_STATUS = 0x0D, READ_BLOCKS = 0x12, WRITE_BLOCKS = 0x19, FOR_APP = 0x37, APP_BUS_WIDTH = 6, APP_CONDITIONS = 0x29 };
enum { TYPE_NONE = 0, TYPE_AC = 3 };
enum { REPLY_NONE = 0, REPLY_R1 = 1, REPLY_R1B = 2, REPLY_R2 = 3, REPLY_R3 = 4, REPLY_ADDRESS = 6, REPLY_VOLTAGE = 7 };
/* The bits of a reply that mean the command failed. */
#define R1_ERRORS 0xC0F80000u
/* For a write also: a block of the wrong length, a protected place, a locked card. */
#define WRITE_ERRORS (R1_ERRORS | 0x26000000u)
#define ADDRESS_ERRORS 0x0000E000u
#define VOLTAGE_CHECK 0x1AAu
#define WAITS 100u
#define READ_TRIES 3u
#define WRITE_TRIES 3u
/* The card's status: what it is doing, and that it can take data. */
#define STATUS_DOING 0x1E00u
#define DOING_NOTHING 0x0800u
#define RECEIVING 0x0C00u
#define READY_FOR_DATA 0x100u
/* Some cards do not answer for a while after a bigger write. To ask changes nothing, so
 * they are asked again: for more than the 250 ms a card may take for its flash. */
#define QUIET_TRIES 60u
#define QUIET_PAUSE 5000u
#define RECEIVE_WAITS 20u /* after a write that went well: the slot's own stop may be on its way */
#define WRITE_WAITS 1000u /* of a millisecond and more; a card may take 250 for its flash */
/* A card without high capacity is told the byte, in 32 bits. */
#define SMALL_CARD_SECTORS 0x800000u

struct command {
    uint32_t command, type, reply, argument, blocks, block_bytes;
    void *to;
    uint32_t uses_dma, unused;
};

/* Each alone in its cache lines: IOS and the slot read and write them. */
#define ALONE __attribute__((aligned(32)))
static struct { struct command it; uint32_t rest[7]; } request ALONE;
static uint32_t reply[8] ALONE;
static uint32_t word[8] ALONE;
static uint32_t registers[8] ALONE;
static struct ios_vector vectors[4] ALONE;
uint32_t iosrt_card_room[IOSRT_CARD_ROOM_SECTORS * IOSRT_SECTOR_BYTES / 4] ALONE;

static int32_t handle;
static uint32_t has_handle; /* until a close that IOS says went well */
static uint32_t address; /* the card's, in the top half */
static uint32_t timer_room[2];
static int32_t timer_queue, has_timer_queue;

static int32_t failed(uint32_t error, int32_t ios_answer, uint32_t detail) {
    iosrt_state.card.error = error;
    iosrt_state.card.answer = ios_answer;
    iosrt_state.card.detail = detail;
    return IOSRT_CARD_ERROR;
}

/* The slot's handle is only ever opened and closed by these two. */
static int32_t let_go(void) {
    int32_t answer;
    if (!has_handle) return 0;
    answer = ios_close(handle);
    if (answer < 0) return failed(IOSRT_CARD_OPEN, answer, 2);
    has_handle = 0;
    return 0;
}

/* Only with none open. */
static int32_t open_slot(uint32_t detail) {
    const int32_t opened = ios_open("/dev/sdio/slot0", 1);
    if (opened < 0) return failed(IOSRT_CARD_OPEN, opened, detail);
    handle = opened;
    has_handle = 1;
    return 0;
}

/* False when IOS gives no timer: then no wait may be tried again. */
static int pause(uint32_t microseconds) {
    uint32_t message;
    int32_t timer, received;
    if (!has_timer_queue) {
        timer_queue = ios_create_queue(timer_room, 2);
        if (timer_queue < 0) return 0;
        has_timer_queue = 1;
    }
    timer = ios_create_timer(microseconds, 0, timer_queue, 1);
    if (timer < 0) return 0;
    received = ios_receive(timer_queue, &message, 0);
    ios_destroy_timer(timer);
    return received >= 0;
}

/* The driver's answer goes to whole cache lines of its own, which are written out and
 * dropped before the request, so nothing old is seen after it. Not after the request:
 * the driver runs on this processor, and its answer may be in this same cache alone. */
static void hand_over(const void *answer, uint32_t bytes) {
    ios_sync_after_write(answer, bytes);
    ios_sync_before_read(answer, bytes);
}

static int32_t send(uint32_t command, uint32_t type, uint32_t reply_kind, uint32_t argument, uint32_t blocks,
                    uint32_t *to) {
    const uint32_t bytes = blocks * IOSRT_SECTOR_BYTES;
    int32_t answer;
    request.it.command = command;
    request.it.type = type;
    request.it.reply = reply_kind;
    request.it.argument = argument;
    request.it.blocks = blocks;
    request.it.block_bytes = blocks != 0 ? IOSRT_SECTOR_BYTES : 0;
    /* The program's memory and the game's are at the same address for the hardware. */
    request.it.to = to;
    request.it.uses_dma = blocks != 0;
    request.it.unused = 0;
    reply[0] = reply[1] = reply[2] = reply[3] = 0;
    ios_sync_after_write(&request, sizeof(request));
    hand_over(reply, sizeof(reply));
    /* No old line may be written over what the card puts there. */
    if (blocks != 0) ios_sync_after_write(to, bytes);
    if (blocks != 0 || iosrt_state.card.high_capacity) {
        vectors[0].data = &request.it;
        vectors[0].bytes = sizeof(request.it);
        vectors[1].data = request.it.to;
        vectors[1].bytes = bytes;
        vectors[2].data = reply;
        vectors[2].bytes = 16;
        ios_sync_after_write(vectors, sizeof(vectors));
        answer = ios_ioctlv(handle, SEND_COMMAND, 2, 1, vectors);
    } else {
        answer = ios_ioctl(handle, SEND_COMMAND, &request.it, sizeof(request.it), reply, 16);
    }
    /* The card's sectors come from the slot itself, behind the cache. */
    if (blocks != 0 && command == READ_BLOCKS) ios_sync_before_read(to, bytes);
    return answer;
}

/* The same, and what the card itself says of it. */
static int32_t send_checked(uint32_t command, uint32_t type, uint32_t reply_kind, uint32_t argument, uint32_t blocks,
                            uint32_t *to) {
    const int32_t answer = send(command, type, reply_kind, argument, blocks, to);
    if (answer < 0) return answer;
    if ((reply_kind == REPLY_R1 || reply_kind == REPLY_R1B) &&
        (reply[0] & (command == WRITE_BLOCKS ? WRITE_ERRORS : R1_ERRORS)) != 0)
        return -1;
    if (reply_kind == REPLY_ADDRESS && (reply[0] & ADDRESS_ERRORS) != 0) return -1;
    return 0;
}

static int32_t ask_word(uint32_t command, const void *in, uint32_t in_bytes) {
    word[0] = 0;
    hand_over(word, sizeof(word));
    return ios_ioctl(handle, command, in, in_bytes, word, 4);
}

static void set_register(uint32_t which, uint32_t bytes, uint32_t value) {
    registers[0] = which;
    registers[1] = registers[2] = registers[5] = 0;
    registers[3] = bytes;
    registers[4] = value;
    ios_sync_after_write(registers, sizeof(registers));
}

static int32_t read_register(uint32_t which, uint32_t bytes) {
    set_register(which, bytes, 0);
    return ask_word(READ_REGISTER, registers, 24);
}

static int32_t write_register(uint32_t which, uint32_t bytes, uint32_t value) {
    set_register(which, bytes, value);
    return ios_ioctl(handle, WRITE_REGISTER, registers, 24, 0, 0);
}

static int32_t wait_register(uint32_t which, uint32_t bytes, uint32_t mask, uint32_t wanted) {
    uint32_t tries;
    for (tries = 0; tries < WAITS; ++tries) {
        const int32_t answer = read_register(which, bytes);
        if (answer < 0) return answer;
        if ((word[0] & mask) == wanted) return 0;
        if (!pause(1000)) break;
    }
    return -1;
}

static int32_t identify(uint32_t command, uint32_t type, uint32_t reply_kind, uint32_t argument) {
    const int32_t answer = send_checked(command, type, reply_kind, argument, 0, 0);
    return answer < 0 ? failed(IOSRT_CARD_IDENTIFY, answer, command) : 0;
}

/* For an IOS whose driver did not bring the card up itself. */
static int32_t bring_up(void) {
    static const struct { uint8_t which, bytes, wait; uint32_t value; } steps[] = {
        {RESET, 1, 0, 7},          {EVENTS, 4, 0, 0x13F00C3}, {SIGNALS, 4, 0, 0x13F00C3}, {POWER, 1, 0, 0x0E},
        {POWER, 1, 0, 0x0F},       {CLOCK, 2, 0, 0},          {CLOCK, 2, 2, 0x101},       {CLOCK, 2, 0, 0x107},
        {TIMEOUT, 1, 0, 0x0E},
    };
    uint32_t i;
    int32_t answer;
    if (let_go() != 0 || open_slot(1) != 0) return IOSRT_CARD_ERROR;
    address = 0;
    iosrt_state.card.high_capacity = 1; /* until the card says otherwise */
    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        answer = write_register(steps[i].which, steps[i].bytes, steps[i].value);
        if (answer >= 0 && steps[i].which == RESET) answer = wait_register(RESET, 1, 7, 0);
        if (answer >= 0 && steps[i].wait != 0)
            answer = wait_register(steps[i].which, steps[i].bytes, steps[i].wait, steps[i].wait);
        if (answer < 0) return failed(IOSRT_CARD_CONTROLLER, answer, steps[i].which);
    }
    if (identify(GO_IDLE, TYPE_NONE, REPLY_NONE, 0) != 0 ||
        identify(SEND_VOLTAGE, TYPE_NONE, REPLY_VOLTAGE, VOLTAGE_CHECK) != 0)
        return IOSRT_CARD_ERROR;
    if ((reply[0] & 0xFFF) != VOLTAGE_CHECK) return failed(IOSRT_CARD_IDENTIFY, 0, SEND_VOLTAGE);
    for (i = 0;; ++i) {
        if (identify(FOR_APP, TYPE_AC, REPLY_R1, 0) != 0 ||
            identify(APP_CONDITIONS, TYPE_NONE, REPLY_R3, 0x40300000) != 0)
            return IOSRT_CARD_ERROR;
        if ((reply[0] & 0x80000000u) != 0) break;
        if (i >= WAITS || !pause(10000)) return failed(IOSRT_CARD_IDENTIFY, 0, APP_CONDITIONS);
    }
    iosrt_state.card.high_capacity = (reply[0] >> 30) & 1;
    if (identify(ALL_SEND_ID, TYPE_NONE, REPLY_R2, 0) != 0 ||
        identify(SEND_ADDRESS, TYPE_NONE, REPLY_ADDRESS, 0) != 0)
        return IOSRT_CARD_ERROR;
    address = reply[0] & 0xFFFF0000u;
    return address != 0 ? 0 : failed(IOSRT_CARD_IDENTIFY, 0, SEND_ADDRESS);
}

static int32_t start(void) {
    int32_t answer, told;
    uint32_t status;
    if (let_go() != 0 || open_slot(0) != 0) return IOSRT_CARD_ERROR;
    address = 0;
    iosrt_state.card.high_capacity = 0;
    answer = ask_word(RESET_CARD, 0, 0);
    if (answer >= 0) address = word[0] & 0xFFFF0000u;
    /* Both refused says nothing of the card, so bring_up has a try then. */
    status = STATUS_INSERTED;
    told = ask_word(GET_STATUS, 0, 0);
    if (told >= 0) status = word[0];
    else if (answer >= 0) return failed(IOSRT_CARD_STATUS, told, 0);
    if ((status & STATUS_INSERTED) == 0) return failed(IOSRT_CARD_MISSING, 0, status);
    if ((status & STATUS_READY) == 0 || address == 0) {
        if (bring_up() != 0) return IOSRT_CARD_ERROR;
    } else {
        iosrt_state.card.high_capacity = (status & STATUS_HIGH_CAPACITY) != 0;
    }
    answer = send_checked(SELECT, TYPE_AC, REPLY_R1B, address, 0, 0);
    if (answer < 0) return failed(IOSRT_CARD_SELECT, answer, 0);
    answer = send_checked(BLOCK_LENGTH, TYPE_AC, REPLY_R1, IOSRT_SECTOR_BYTES, 0, 0);
    if (answer >= 0) answer = send_checked(FOR_APP, TYPE_AC, REPLY_R1, address, 0, 0);
    if (answer >= 0) answer = send_checked(APP_BUS_WIDTH, TYPE_AC, REPLY_R1, 2, 0, 0);
    if (answer >= 0) answer = read_register(HOST_CONTROL, 1);
    if (answer >= 0) answer = write_register(HOST_CONTROL, 1, (word[0] & 0xFF) | HOST_CONTROL_4_BIT);
    if (answer >= 0) {
        word[0] = 1;
        ios_sync_after_write(word, sizeof(word));
        answer = ios_ioctl(handle, SET_CLOCK, word, 4, 0, 0);
    }
    if (answer < 0) return failed(IOSRT_CARD_SETTINGS, answer, 0);
    iosrt_state.card.slot = ask_word(GET_STATUS, 0, 0) >= 0 ? word[0] & SLOT_BITS : 0;
    return 0;
}

int32_t iosrt_card_start(void) {
    struct iosrt_card_state why;
    if (iosrt_state.card.started) return 0;
    iosrt_state.card.error = IOSRT_CARD_FINE;
    iosrt_state.card.answer = 0;
    iosrt_state.card.detail = 0;
    iosrt_state.card.writes_stopped = 0;
    if (start() == 0) {
        iosrt_state.card.started = 1;
        return 0;
    }
    /* The reason stays the start's. A close that fails is tried again by a stop. */
    why = iosrt_state.card;
    let_go();
    iosrt_state.card = why;
    return IOSRT_CARD_ERROR;
}

int32_t iosrt_card_stop(void) {
    if (iosrt_state.card.started) send(SELECT, TYPE_AC, REPLY_R1B, 0, 0, 0); /* none: the card is let go of */
    iosrt_state.card.started = 0;
    return let_go();
}

int32_t iosrt_card_check(uint32_t sector, uint32_t count) {
    if (!iosrt_state.card.started) return failed(IOSRT_CARD_NOT_STARTED, 0, sector);
    if (count == 0 || count - 1 > 0xFFFFFFFFu - sector ||
        (!iosrt_state.card.high_capacity && sector + (count - 1) >= SMALL_CARD_SECTORS))
        return failed(IOSRT_CARD_RANGE, 0, sector);
    return 0;
}

int32_t iosrt_card_read(uint32_t sector, uint32_t count, uint32_t room_at) {
    if (iosrt_card_check(sector, count) != 0) return IOSRT_CARD_ERROR;
    if (room_at >= IOSRT_CARD_ROOM_SECTORS || count > IOSRT_CARD_ROOM_SECTORS - room_at)
        return failed(IOSRT_CARD_RANGE, 0, sector);
    return iosrt_card_read_to(sector, count, iosrt_card_room + room_at * (IOSRT_SECTOR_BYTES / 4));
}

int32_t iosrt_card_read_to(uint32_t sector, uint32_t count, uint32_t *to) {
    const uint32_t argument = iosrt_state.card.high_capacity ? sector : sector * IOSRT_SECTOR_BYTES;
    uint32_t tries;
    int32_t answer;
    if (iosrt_card_check(sector, count) != 0) return IOSRT_CARD_ERROR;
    for (tries = 0;;) {
        ++iosrt_state.card.reads;
        answer = send_checked(READ_BLOCKS, TYPE_AC, REPLY_R1, argument, count, to);
        if (answer >= 0) {
            iosrt_state.card.sectors += count;
            return 0;
        }
        ++iosrt_state.card.read_errors;
        failed(IOSRT_CARD_READ, answer, sector);
        if (++tries >= READ_TRIES || !pause(1000)) return IOSRT_CARD_ERROR;
    }
}

/* Until the card has put a write away. False when it does not say so in time;
 * `errors` has what it said against the write.
 * A card that still waits for more blocks has to be told to stop, or it takes no other
 * command that matters. After a write that went well IOS's side has ended it as a rule,
 * so it is only told when it goes on waiting; after one that `went_wrong` at once. That
 * command is not one for a card that is busy or done, which would call it an error. */
static int is_done(int went_wrong, uint32_t *errors) {
    uint32_t tries, quiet = 0;
    int told = 0;
    *errors = 0;
    for (tries = 0; tries < WRITE_WAITS; ++tries) {
        int tell, answers = 1;
        if (send(SEND_STATUS, TYPE_AC, REPLY_R1, address, 0, 0) >= 0) {
            const uint32_t doing = reply[0] & STATUS_DOING;
            *errors |= reply[0] & WRITE_ERRORS;
            if (doing == DOING_NOTHING && (reply[0] & READY_FOR_DATA) != 0) return 1;
            tell = doing == RECEIVING && (went_wrong || tries >= RECEIVE_WAITS);
        } else {
            /* After a write that went wrong it may be one that waits for more. */
            tell = went_wrong;
            answers = 0;
            ++iosrt_state.card.quiet;
            if (++quiet >= QUIET_TRIES) return 0;
        }
        if (tell && !told) {
            told = 1;
            if (!went_wrong) ++iosrt_state.card.good_stops;
            /* Some errors are gone once the card has named them, so the next status may
             * not have what this answer says. */
            send(STOP, TYPE_AC, REPLY_R1B, 0, 0, 0);
            *errors |= reply[0] & WRITE_ERRORS;
        }
        if (!pause(answers ? 1000 : QUIET_PAUSE)) return 0;
    }
    return 0;
}

/* Whether the slot still has the card that was started, as it was then. One that was out,
 * if only for a moment, is not selected any more and has lost its address, so it does not
 * answer to that; and a card that nobody selected takes no write at all. */
static int is_same_card(void) {
    uint32_t tries;
    if (iosrt_state.card.slot == 0 || ask_word(GET_STATUS, 0, 0) < 0 ||
        (word[0] & SLOT_BITS) != iosrt_state.card.slot)
        return 0;
    for (tries = 0; tries < QUIET_TRIES; ++tries) {
        if (send(SEND_STATUS, TYPE_AC, REPLY_R1, address, 0, 0) >= 0)
            return (reply[0] & STATUS_DOING) == DOING_NOTHING;
        ++iosrt_state.card.quiet;
        if (!pause(QUIET_PAUSE)) break;
    }
    return 0;
}

int32_t iosrt_card_write_from(uint32_t sector, uint32_t count, uint32_t *from) {
    const uint32_t argument = iosrt_state.card.high_capacity ? sector : sector * IOSRT_SECTOR_BYTES;
    uint32_t tries, errors;
    if (iosrt_card_check(sector, count) != 0) return IOSRT_CARD_ERROR;
    /* What is known of the write that stopped them stays. */
    if (iosrt_state.card.writes_stopped) return IOSRT_CARD_ERROR;
    if (!is_same_card()) {
        iosrt_state.card.writes_stopped = 1;
        return failed(IOSRT_CARD_CHANGED, 0, word[0]);
    }
    /* Each try is the same data to the same sectors. */
    for (tries = 0; tries < WRITE_TRIES; ++tries) {
        int32_t answer;
        int done;
        /* What this processor's cache has of it may be older than the memory. */
        ios_sync_before_read(from, count * IOSRT_SECTOR_BYTES);
        answer = send_checked(WRITE_BLOCKS, TYPE_AC, REPLY_R1, argument, count, from);
        done = is_done(answer < 0, &errors);
        if (answer >= 0 && done && errors == 0) return 0;
        ++iosrt_state.card.write_errors;
        failed(IOSRT_CARD_WRITE, answer < 0 ? answer : (int32_t)errors, sector);
        if (!done) break;
    }
    iosrt_state.card.writes_stopped = 1;
    return IOSRT_CARD_ERROR;
}
