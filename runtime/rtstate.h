/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RTSTATE_H
#define RTSTATE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RTSTATE_CODE_BYTES 23040u
#define RTSTATE_SHARE_OFFSET 158720u
#define RTSTATE_RUNS_OFFSET (RTSTATE_SHARE_OFFSET - 32u)
struct rtstate_share {
    uint32_t context;
    uint32_t first;
    uint32_t end;
    uint32_t launch;
    uint32_t fingerprint_ms;
    uint32_t runs;  /* the state file's pieces on the card, at RTSTATE_RUNS_OFFSET */
};

/* Some games show a finished picture only once the next one is wanted, and
 * rest before that (New Super Mario Bros. Wii in Gecko). A short wait for
 * the better moment, then that one will do: the old picture shows once. */
#define RTSTATE_PICTURE_WAIT (RTSTATE_SECOND / 10u)
#define RTSTATE_WORK_BYTES 0x40000u
#define RTSTATE_JUMPS 5u  /* controller, idle, submit, register write and reply */
#define RTSTATE_MAGIC 0x52575436u
#define RTSTATE_TABLE_SECTOR 8u
#define RTSTATE_EXIT_OFFSET 163840u
#define RTSTATE_LOG_OFFSET 159744u
#define RTSTATE_LOG_SECTOR 5u
#define RTSTATE_OWNER_SECTOR 7u  /* the magic and the game's ID, from when the file was made */
#define RTSTATE_CIPHER_OFFSET 7680u  /* in the cleared 8 KiB area, after the slots, queue and controls */

struct rtstate_record {
    uint32_t action;
    uint32_t result;
    uint32_t wait_ms;
    uint32_t elapsed_ms;
};

struct rtstate_history {
    uint32_t magic;
    struct rtstate_record recent[8];
    uint32_t padding[95];
};

enum rtstate_log_result {
    RTSTATE_FAILED, RTSTATE_FINISHED, RTSTATE_BUSY, RTSTATE_MISMATCH,
    RTSTATE_REPLACING, RTSTATE_LOST_DATA, RTSTATE_FILES_CHANGED, RTSTATE_REMOTE_CHANGED,
    RTSTATE_REMOTE_RESTART, RTSTATE_REMOTE_PLAYERS, RTSTATE_REMOTE_SETTINGS,
    RTSTATE_LAUNCH_CHANGED, RTSTATE_FILE_REPLACED
};

/* The Bluetooth device stays live when the game is restored. A matching
 * connection number alone cannot identify a new extension session. */
struct rtstate_route {
    uint32_t route;       /* connection handle above the interrupt channel */
    uint32_t report;      /* byte count above the report number */
    uint32_t status;      /* observed flag, lights, infrared, speaker and extension */
};

struct rtstate_remote {
    struct rtstate_route links[4];
    uint32_t generation;
    uint32_t players;
    uint8_t types[4];     /* indexed by player, independent of packet order */
    uint32_t overflow;
};

/* What an extension does with its bytes, learned from the game's writes.
 * After a load in a new session the Nunchuk still uses the key of this
 * session, while the restored game reads with the key it had at the save.
 * Every byte is then changed from the one into the other on its way in. */
enum rtstate_cipher_mode {
    RTSTATE_CIPHER_UNKNOWN, RTSTATE_CIPHER_PLAIN, RTSTATE_CIPHER_ARMED, RTSTATE_CIPHER_KEYED,
    RTSTATE_CIPHER_FIXED, RTSTATE_CIPHER_FAILED
};

struct rtstate_key {
    uint8_t mode;         /* RTSTATE_CIPHER_* */
    uint8_t padding[3];
    uint8_t written[16];  /* as the game wrote it, 0xA40040 on */
    uint8_t xor_table[8];
    uint8_t add_table[8];
};

struct rtstate_cipher_link {
    uint32_t handle;      /* bit 16 set when in use */
    uint32_t parts;       /* which of the key's 16 bytes were written */
    uint8_t reading;      /* the last read asked for the extension's registers */
    uint8_t known;        /* the Remote's Bluetooth address was seen as it connected */
    uint8_t address[6];
    struct rtstate_key live;
    struct rtstate_key game;
};

struct rtstate_cipher {
    uintptr_t tables;     /* the lookup tables in the game's data, 0 for none */
    struct rtstate_cipher_link links[4];
};

/* Kept with the state, in the order of the saved routes. */
struct rtstate_saved_keys {
    uint8_t mode[4];
    uint8_t written[4][16];
    uint8_t address[4][6];  /* all zero when it was never seen */
};

void rtstate_cipher_sent(struct rtstate_cipher* cipher, const uint8_t* data, uint32_t bytes);
void rtstate_cipher_reply(struct rtstate_cipher* cipher, uint32_t slot, uint8_t* data, uint32_t bytes);
void rtstate_cipher_save(const struct rtstate_cipher* cipher, const struct rtstate_remote* remote,
                         struct rtstate_saved_keys* saved);
/* After a restart: whether the very same Remotes answer on the connections
 * the restored game knows its players by. */
int rtstate_same_remotes(const struct rtstate_cipher* cipher, const struct rtstate_remote* saved_remote,
                         const struct rtstate_saved_keys* saved);
/* Whether every saved extension can be read by the restored game, in the
 * same session or after a restart, and, with `apply`, the switch to doing so. */
int rtstate_cipher_load(struct rtstate_cipher* cipher, const struct rtstate_remote* saved_remote,
                        const struct rtstate_saved_keys* saved, int restarted, int apply);

void rtstate_remote_reply(struct rtstate_remote* remote, uint32_t slot, const uint8_t* data, uint32_t bytes);
enum rtstate_log_result rtstate_remote_check(const struct rtstate_remote* live,
                                              const struct rtstate_remote* saved, int restarted, int keys_match,
                                              int same_remotes);

void rtstate_log(struct rtstate_history* history, const struct rtstate_record* record, int update);

struct rtstate_layout {
    uint32_t code;
    uint32_t work;
    uint32_t arena_low;
};

/* The caller supplies only unused slots in the existing MEM1 jump area. */
int rtstate_place(struct rtstate_layout* layout, uint32_t low, uint32_t high,
                  uint32_t code_bytes, uint32_t free_jumps);

#define RTSTATE_SECOND 60750000u

enum rtstate_action { RTSTATE_NONE, RTSTATE_SAVE, RTSTATE_LOAD };

/* Keep one per channel and device. A disconnected device reports zero. */
struct rtstate_hold {
    uint32_t start;
    int held;
    int fired;
};

enum rtstate_action rtstate_buttons(struct rtstate_hold* hold, uint32_t now, uint32_t buttons, int classic);

enum rtstate_result { RTSTATE_WAIT, RTSTATE_READY, RTSTATE_TIMEOUT };

struct rtstate_wait {
    uint32_t started;
    uint32_t quiet_since;
    int quiet;
};

/* Sample only the upper mailbox halves. Reading the low half consumes mail.
 * Poll within one uninterrupted idle visit. Clear quiet when leaving it. */
struct rtstate_sample {
    uint32_t now;
    uint32_t dsp_control;
    uint32_t audio_control;
    uint32_t mail_to;
    uint32_t mail_from;
    uint32_t playing;
    uint32_t left;
    int disc_idle;
    int graphics_idle;
    int requests_ready;
    const uint8_t* ring;
    uint32_t ring_bytes;
    uint32_t read;
};

enum rtstate_result rtstate_moment(struct rtstate_wait* wait, const struct rtstate_sample* sample);

#define RTSTATE_REQUESTS 3u
#define RTSTATE_REPLY_BYTES 2048u
#define RTSTATE_SYSTEM 0u
#define RTSTATE_EVENT 1u
#define RTSTATE_DATA 2u

/* Physical addresses in the game's saved memory. Never use these as IOS
 * targets. The submission hook must give IOS private storage instead. */
struct rtstate_request {
    uint32_t fd;
    uint32_t header;
    uint32_t output;
    uint32_t bytes;
};

/* Half-open physical ranges selected by the launch, excluding the runtime
 * and IOS. The SDK request area may be separate from the two game heaps. */
struct rtstate_range {
    uint32_t start;
    uint32_t end;
};

struct rtstate_pending {
    struct rtstate_range writable[3];
    struct rtstate_request request[RTSTATE_REQUESTS];
    uint32_t open;
    uint32_t other;
    uint32_t held;
    uint32_t order[RTSTATE_REQUESTS];
    uint32_t count;
    uint32_t result[RTSTATE_REQUESTS];
    uint8_t data[RTSTATE_REQUESTS][RTSTATE_REPLY_BYTES];
};

/* Classify only validated Bluetooth input endpoints and the system wait.
 * All other submissions, including duplicates, count against the gate. */
int rtstate_submit(struct rtstate_pending* p, uint32_t command, uint32_t number,
                   const struct rtstate_request* request, int bluetooth_input);
/* Match completions by their submitted address before retiring a request. */
int rtstate_other_done(struct rtstate_pending* p);

/* The SDK has up to 64 pending game blocks. Keep the order IOS used,
 * including any unrecognized answer, until the SDK reads each one. */
struct rtstate_replies {
    uint32_t count;
    uint32_t unknown;
    uint32_t peak;
    uint32_t blocks[64];
};

/* The block for rtstate_nudge, in the card request's page. */
#define RTSTATE_NUDGE_OFFSET 768u

/* Take the oldest kept reply to the game, or 0. `unknown` counts the
 * unrecognized ones since the queue was last empty. */
uint32_t rtstate_next_reply(struct rtstate_replies* queue);

/* Does this answer belong to a request of ours? `card` is the card request's
 * physical address. */
int rtstate_own_answer(uint32_t card, uint32_t answer);
int rtstate_hold_reply(struct rtstate_pending* p, uint32_t slot, int32_t result, const uint8_t* data);
int rtstate_pairs(const struct rtstate_pending* p, const struct rtstate_request* saved);
int rtstate_retarget(struct rtstate_pending* p, const struct rtstate_request* saved);
int rtstate_deliver(struct rtstate_pending* p, uint32_t* header, uint8_t* output, uint32_t room);

#define RTSTATE_FILES_OFFSET 155648u
#define RTSTATE_FILES 32u
#define RTSTATE_PATH 64u

struct rtstate_file {
    uint32_t mode;
    uint32_t position;
    uint32_t opened; /* 0 closed, 1 play log, 2 /dev/fs, 3 device, otherwise open generation */
    char path[RTSTATE_PATH];
};

struct rtstate_open_save {
    uint32_t generation;
    uint32_t first_cluster;
    uint32_t size;
};

struct rtstate_files {
    struct rtstate_file file[RTSTATE_FILES];

    uint32_t next_open;
    uint32_t lost;
    struct rtstate_open_save resident[8];
};

/* Two five-sector images and one request per SDK queue slot fit between
 * the shared launch record and the private reply buffers. */
struct rtstate_file_io {
    uint32_t address;
    uint32_t command;
    uint32_t fd;
    uint32_t argument;
    char path[RTSTATE_PATH];
};

struct rtstate_tracker {
    union {
        struct rtstate_files files;
        uint32_t words[640];
    } live, saved;
    struct rtstate_file_io pending[64];
};

/* Call on completion with the command and path recorded at submission.
 * Failed requests have no effect. Unknown file operations lose tracking. */
void rtstate_file_reply(struct rtstate_files* files, uint32_t command, uint32_t fd, int32_t result,
                        const char* path, uint32_t mode);
int rtstate_same_files(const struct rtstate_files* live, const struct rtstate_files* saved);

#define RTSTATE_FILE_BYTES (80u * 1024u * 1024u)
#define RTSTATE_HEADER_BYTES 4096u
#define RTSTATE_BLOCKS 1249u
#define RTSTATE_RUNS 256u

struct rtstate_run {
    uint32_t sector;
    uint32_t count;
};

/* Require a complete allocation, without overlapping runs. */
int rtstate_map(const struct rtstate_run* runs, uint32_t count, uint32_t card_sectors);
uint32_t rtstate_transfer(const struct rtstate_run* runs, uint32_t count, uint32_t logical,
                          uint32_t wanted, uint32_t* sector);

struct rtstate_identity {
    uint32_t launch[8];  /* game, patches, layout and file history */
    struct rtstate_files files;
    struct rtstate_request request[RTSTATE_REQUESTS];
};

struct rtstate_io {
    void* context;
    int (*card)(void* context, int writing, uint32_t offset, void* buffer, uint32_t bytes);
    int (*memory)(void* context, int replacing, uint32_t offset, uint32_t* buffer, uint32_t bytes);
    /* Recheck live destinations and the three open requests after the first pass. */
    int (*ready)(void* context, const struct rtstate_request* saved);
};

struct rtstate_scratch;
uint32_t rtstate_scratch_bytes(void);
enum rtstate_status { RTSTATE_REFUSED, RTSTATE_DONE, RTSTATE_INTERRUPTED };
enum rtstate_status rtstate_stream(struct rtstate_scratch* work, const struct rtstate_io* io,
                                   const struct rtstate_identity* live, uint32_t bytes, int saving);

/* A byte stream over a preallocated, validated map. The caller supplies a
 * cache-line aligned 32 KiB transfer buffer and synchronous sector I/O. */
struct rtstate_card {
    const struct rtstate_run* runs;
    uint32_t count;
    uint8_t* buffer;
    void* context;
    int (*sectors)(void* context, int writing, uint32_t first, uint32_t count, uint8_t* buffer);
};

int rtstate_card_bytes(struct rtstate_card* card, int writing, uint32_t offset, void* data, uint32_t bytes);

#ifdef __cplusplus
}
#endif
#endif
