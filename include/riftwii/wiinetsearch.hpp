// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstring>
#include <vector>

#include "riftwii/fst.hpp"
#include "riftwii/hbmsearch.hpp"

namespace riftwii {

struct WiinetGameSymbols {
    std::uint32_t os_get_tick = 0;
    std::uint32_t os_get_system_time = 0;
    std::uint32_t os_get_time = 0;
    std::uint32_t gx_reset_start = 0;      // GXAbortFrame and its twin in the graphics shutdown,
    std::uint32_t gx_reset_bytes = 0;      // 0 when not found
    std::uint32_t ipc_log_read = 0;        // where the IPC library's call log gets the time back, 0: no log
    std::uint32_t retrace_count_addr = 0;
    std::uint32_t retrace_queue_addr = 0;  // the thread queue VIWaitForRetrace sleeps on
    std::uint32_t retrace_call = 0;  // call that wakes the queue after storing the count
    std::uint32_t retrace_word = 0;
    std::uint32_t os_sleep_thread = 0;     // set with the two above
    std::uint32_t draw_queue_addr = 0;     // the thread queue GXDrawDone sleeps on, 0 when not found
    std::uint32_t rng_seed = 0;            // the random numbers the consoles compare, 0: none found
    std::uint32_t rng_other = 0;           // a second one the game has besides, compared too
    std::uint32_t sc_find_byte_array = 0;
    std::uint32_t small_data_base = 0;     // what r13 holds, 0 when not found
};

// Finds OSGetTick, __OSGetSystemTime, OSGetTime, the code that holds the
// graphics chip in reset while it waits on the plain clock read
// (os_get_system_time), the return address of the clock read in the IPC
// library's call log (newer SDKs), VI's sdata retraceCount
// word with the queue VIWaitForRetrace sleeps on (and OSSleepThread), the
// queue GXDrawDone sleeps on until the graphics chip has drawn everything, the
// game RNG seed and the SDK's SCFindByteArrayItem by Revolution SDK
// instruction structure.
WiinetGameSymbols find_wiinet_game_symbols(const std::vector<CodeRange>& text,
                                           const std::vector<CodeRange>& all,
                                           std::uint32_t dol_entry);

// The "is this background job done" check of the engine behind Super Mario
// Galaxy and Super Mario Galaxy 2 (FunctionAsyncExecutor::isEnd), found by
// its instruction shape (checked on both games' US releases). 0 when
// the shape is missing or appears more than once.
std::uint32_t find_async_end(const std::vector<CodeRange>& text);

// Wii Sports' scene loop, just before it polls the loader's message queue.
// Only a unique loop with a null-safe receive helper is usable.
std::uint32_t find_scene_poll(const std::vector<CodeRange>& text);

// The step where New Super Mario Bros. Wii's loader thread marks a load
// finished (its disc library's command done), found by its shape (checked
// on the US release). 0 when the shape is missing or appears more than once.
std::uint32_t find_load_done(const std::vector<CodeRange>& text);

// The one seed a game keeps in small data and hands to the MSL C library's
// rand_r (Mario Party 9, Hudson's `addi r3, r13, seed; bl rand_r`). 0 when
// the function is missing or the callers use more than one.
std::uint32_t find_rand_state_seed(const std::vector<CodeRange>& text, std::uint32_t r13_base);

// The state word of a multiply-by-16807 generator the game has of its own
// (Wii Party). 0 when there is none, or more than one.
std::uint32_t find_schrage_rng_seed(const std::vector<CodeRange>& text, std::uint32_t r13_base);

// The end of the SDK's DVDFastOpen: the check for a folder, the "no such
// file" answer and the lines that fill in the file's place and length.
constexpr std::size_t kFileOpenWords = 17;
struct FileOpenEnd {
    std::uint32_t address = 0;  // 0: not found, or more than one
    std::uint32_t before[kFileOpenWords] = {};
    std::uint32_t after[kFileOpenWords] = {};
};

// DVDFastOpen leaves the file's place and length alone when there is no such
// file, and Wii Play: Motion never looks at the answer: its missing
// /RFL/debug_rsd.bin was read from wherever the stack's leftovers pointed. Each
// console has its own leftovers, and one whose length was 0 skipped the read
// and reached the title about 15 updates early. `after` does the same work as
// `before` in the same space and leaves a missing file at 0 with 0 bytes.
FileOpenEnd find_file_open_end(const std::vector<CodeRange>& text);

// Where the game takes over the music's beat (New Super Mario Bros. Wii: its
// small-data offsets) or its playing position (Wii Play: Motion: no offsets,
// the position is the function's result).
struct MusicBeatSite {
    std::uint32_t store = 0;
    std::int16_t tempo_offset = 0;
    std::int16_t beat_offset = 0;
};

MusicBeatSite find_music_beat(const std::vector<CodeRange>& text);
MusicBeatSite find_music_position(const std::vector<CodeRange>& text);

// Read from the assembled file, not necessarily from one external source.
constexpr std::size_t kWiinetHeaderBytes = 12;
inline bool wiinet_stream_header(const std::uint8_t* header, std::size_t available, std::uint64_t file_size) {
    if (available < kWiinetHeaderBytes || file_size < kWiinetHeaderBytes) return false;
    if (std::memcmp(header, "RSTM", 4) == 0) {
        if (header[4] != 0xFE || header[5] != 0xFF) return false;
        std::uint32_t declared = 0;
        for (unsigned index = 8; index < 12; ++index) declared = (declared << 8) | header[index];
        return declared >= 0x40 && declared <= file_size;
    }
    // Kirby's Return to Dream Land uses MOC5. Two letters alone also match ordinary text.
    return std::memcmp(header, "THP\0", 4) == 0 || std::memcmp(header, "BIK", 3) == 0 ||
           std::memcmp(header, "MOC5", 4) == 0;
}

struct WiinetPackFile {
    std::uint32_t start_word;
    bool stream;
};

// A stretch of the disc that holds only files streamed at the sound and video
// hardware's pace: music (.brstm) and movies (Mobiclip .mo, THP, Bink .bik).
struct WiinetStreamSpan {
    std::uint32_t start_word = 0;  // disc offsets are in words
    std::uint32_t bytes = 0;
};

// The function every IOS call of the SDK ends in (__ios_Ipc2): it sends the
// finished request, whose callback is already in it. Found from
// IOS_IoctlAsync as the call after `lwz r3, 8(r1)`, the request on its
// stack, which the library's other calls make too. 0 when it isn't clear.
std::uint32_t find_ipc_send(const std::vector<CodeRange>& text, std::uint32_t ioctl_async);

// The loop of game_loads_in_small_reads' game that loads one file at once:
// it calls the loader until the file is there. The address of its first
// instruction, 0 when it isn't found once.
std::uint32_t find_force_load_loop(const std::vector<CodeRange>& text);

// Mario Party 8's wait before it reads its first controller: 120 retraces
// from the start, whatever it has loaded by then. The address of the
// instruction with the 120, 0 when it isn't found once. The function then
// sets the retrace callback that reads the controllers, whose address the
// two instructions kRetraceWorkAddress bytes further make.
constexpr std::uint32_t kRetraceWorkAddress = 32;

// The SDK's DVDGetCommandBlockStatus: whether a read is done. The same game
// waits for its files in loops that ask it. Found as what those loops call,
// just after it has saved its return address; 0 when there is none or they
// differ.
std::uint32_t find_read_status(const std::vector<CodeRange>& text);

// What that function calls for the first read that waits in the drive's queue
// (0 for none): its only call whose answer it compares with 0. `status` is
// find_read_status; 0 when it isn't found once.
std::uint32_t find_first_waiting_read(const std::vector<CodeRange>& text, std::uint32_t status);

// What to change in the same game's movie player so that a movie takes the same
// number of retraces on every console. All found, or `pace` is 0.
struct MoviePlayer {
    // Where it asks, at every retrace, whether the sound has used up a buffer,
    // and only then shows the next picture.
    static constexpr std::size_t kPaceWords = 10;
    std::uint32_t pace = 0;
    std::uint32_t pace_words[kPaceWords] = {};
    // In the loop of the thread that decodes, between two pictures: room for a
    // call that waits for the read it began, and the word that says one is on
    // its way (after the one that says it failed).
    static constexpr std::size_t kLoopWords = 6;
    std::uint32_t loop = 0;
    std::uint32_t reading = 0;
    // The calls that let a frame pass while the first reads run.
    std::uint32_t yields[2] = {};
    // Its other player, for the short previews on a minigame's screen, reads a
    // file bit by bit while a thread shows it, and counts retraces in a loop
    // without a pause: single words to change.
    struct Word {
        std::uint32_t address, word;
    };
    static constexpr std::size_t kPreviewWords = 11;
    Word preview[kPreviewWords] = {};
};
MoviePlayer find_movie_player(const std::vector<CodeRange>& text);

// Wii Party's look at whether a tune it told to stop is gone. Its scripts ask
// once an update before they go on: a tune that already plays fades first,
// one that still waits for its music from the disc is gone at once. Each
// console reads music at its own speed, so the scripts went on, and drew
// their random numbers, updates apart. The changed function ends a fading
// tune and says it is gone. `address` 0 when it isn't found once.
struct TuneGone {
    static constexpr std::size_t kWords = 17;
    std::uint32_t address = 0;  // of the first word to change
    std::uint32_t words[kWords] = {};
};
TuneGone find_tune_gone(const std::vector<CodeRange>& text);

// The C++ library's operator new in Wii Party. When memory comes back it goes
// on to its end. The four words before that end are one never reached and
// three that end the game when a new handler throws anything but
// std::bad_alloc; running out of memory throws that as before and doesn't
// come here. The changed function goes through them and sets the timer for a
// board character's next idle move to 0: the word at 876 of an object of 884
// bytes, which the character's own start never sets (game_leaves_timer_unset).
// Answers where the function begins, 0 when it isn't there once. Checked on
// the US release only.
constexpr std::uint32_t kNewGoesOnAt = 0x34;            // bne to the end
constexpr std::uint32_t kNewGoesOnWord = 0x40820044u;   // bne to the four words
constexpr std::uint32_t kNewSpareAt = 0x78;
constexpr std::uint32_t kNewSpareWords[4] = {
    0x2C1E0374u,  // cmpwi r30, 884: its size
    0x4082000Cu,  // bne the end
    0x38000000u,  // li r0, 0
    0x9003036Cu,  // stw r0, 876(r3)
};
std::uint32_t find_operator_new(const std::vector<CodeRange>& text);

// Poserobics takes -1 to mean that the music position is unknown. If
// playback has ended it skips the getter and releases an empty handle.
// Check both functions, including the padding used by the replacement.
std::uint32_t find_sequence_position(const std::vector<CodeRange>& text);
constexpr std::uint32_t kSequenceDetachOffset = 0x300;
struct SequencePatch {
    std::uint32_t position[8];
    std::uint32_t detach[16];
};
SequencePatch sequence_patch(std::uint32_t position);

// Mario Strikers Charged's wait for the graphics chip to finish a frame. It
// asks the clock (os_get_tick) over and over, and after a second takes the
// chip for hung, throws away what it still has to draw and resets it.
// Answers the address of the first of its two clock reads (the calls), 0 when
// the wait isn't there once or reads another clock. The second read is
// kDrawWaitSecondRead further on. Checked on the US release only.
constexpr std::uint32_t kDrawWaitSecondRead = 0x14;
std::uint32_t find_draw_wait(const std::vector<CodeRange>& text, std::uint32_t os_get_tick);
// Mario & Sonic at the London 2012 Olympic Games asks on another thread how
// long the graphics chip has worked on a frame, and after 0.4 seconds throws
// the frame away and resets the chip. Answers the address of the branch taken
// while it isn't that late; kChipNeverHung there takes it always. 0 when the
// check isn't there once. Checked on the US release only.
constexpr std::uint32_t kChipNeverHung = 0x4800009Cu;  // b, over the reset
std::uint32_t find_hung_chip_check(const std::vector<CodeRange>& text);
std::uint32_t find_controller_start_wait(const std::vector<CodeRange>& text);

// The SDK's WPADGetAccGravityUnit(channel, extension, counts[3]): a
// controller's own calibration, how many counts of its raw samples are one g.
// Told by its shape: it stores three halves twice, for the Wii Remote and
// for the Nunchuk. 0 when no function or more than one looks like it.
std::uint32_t find_acc_gravity_unit(const std::vector<CodeRange>& text);

// The disc's streamed files, sorted, with files that touch joined into one
// span: Mario Party 9 has 709 of them in nine places. `limit` spans at most;
// `full` says whether a file was left out.
// Pack files are sorted by final disc address, so shifts follow their source's contents.
std::vector<WiinetStreamSpan> find_wiinet_streams(const Fst& fst, std::size_t limit, bool& full,
                                                 const std::vector<WiinetPackFile>& pack_files = {});

}  // namespace riftwii
