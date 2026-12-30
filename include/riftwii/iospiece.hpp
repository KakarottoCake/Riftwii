// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Adding a piece of RiftWii's own to a copy of an IOS's boot content
// (docs/OWN_IOS.md): the program in runtime/ios. It registers a device that the
// PowerPC asks, and can look in on what goes to the disc drive.
//
// IOS starts its own pieces from two lists at the start of the image: the
// table of pieces says what goes where in memory and who may use it, and the
// notes behind it name each process to start (its number, entry, priority and
// stack). A piece needs an entry in both. Nothing else of the image changes,
// except that what follows the two lists moves back to make room for them, and
// that the kernel's word for what it calls after loading a module names the
// piece when it is to look at the disc drive's program, and two instructions when the
// copy is to take any signature.
//
// The piece runs on the ARM. Its words are in src/patching/iosrt_words.inc,
// which Makefile.iosrt builds from the source; tests/iospiece_tests.cpp runs
// those very words.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "../../runtime/ios/iosrt.h"
#include "../../runtime/rtable.h"
#include "riftwii/dol.hpp"
#include "riftwii/fat32.hpp"
#include "riftwii/iosdisc.hpp"
#include "riftwii/iosimage.hpp"
#include "riftwii/usbgame.hpp"

namespace riftwii {
struct PadResetLaunch;  // osrestart.hpp

namespace ios_piece {
// A part of IOS's MEM2, at the same address for the ARM's programs and the
// hardware. d2x's own memory for plugins is here on the ten base IOS versions
// it supports, so nothing of those uses it; ios_piece_problem checks the rest.
constexpr std::uint32_t kAddress = IOSRT_ADDRESS;
constexpr std::uint32_t kMemoryBytes = IOSRT_MEMORY_BYTES;
// Where d2x's modules end on those.
static_assert(kAddress + kMemoryBytes <= 0x13780000, "the piece stays in d2x's part");
// Where a controller driver like Pro2vWii's goes; always left free.
constexpr std::uint32_t kDriverFrom = 0x136C0000, kDriverTo = 0x136DA000;
constexpr std::uint32_t kDriverHookFrom = 0x13A7C000, kDriverHookTo = 0x13A7D000;
static_assert(kAddress + kMemoryBytes <= kDriverFrom || kAddress >= kDriverTo, "the driver's memory stays free");
static_assert(kAddress + kMemoryBytes <= kDriverHookFrom || kAddress >= kDriverHookTo,
              "the driver's hook's memory stays free");

// IOS has numbers for 20 processes, one for each of its own. The piece shares
// the one of the USB driver OH0, as all of d2x's modules do.
constexpr std::uint32_t kProcess = 4;
constexpr std::uint32_t kPriority = 0x48;  // d2x's modules' too

constexpr char kDeviceName[] = IOSRT_DEVICE;
constexpr std::uint32_t kMagic = IOSRT_MAGIC;
constexpr std::uint32_t kVersion = IOSRT_VERSION;
// The longest list of a game's image it takes.
constexpr std::size_t kDiscListBytes = sizeof(iosrt_disc_list) + IOSRT_DISC_PIECES * sizeof(iosrt_disc_piece);
}  // namespace ios_piece

// Whether the piece may have a device (`start` and `stop` are the requests for it),
// from what it was asked and answered since RiftWii let go of it. Two drivers must
// never have it at once, so anything not surely over counts as the piece's.
class IosPieceTurn {
public:
    IosPieceTurn(std::uint32_t start, std::uint32_t stop) : start_(start), stop_(stop) {}
    // RiftWii has just let go of the device, and the piece was not asked yet.
    void begin() {
        question_ = 0;
        waiting_ = taken_ = false;
    }
    // Before each request to the piece, and once its answer is there.
    void asked(std::uint32_t question) {
        question_ = question;
        waiting_ = true;
        if (question == start_) taken_ = true;
    }
    void answered(std::int32_t answer) {
        waiting_ = false;
        // 0 only once the piece has closed it; after a failed try it tries again.
        if (question_ == stop_ && answer == 0) taken_ = false;
    }
    // Its device is not there: another IOS runs.
    void no_device() { begin(); }
    // RiftWii may use the device again.
    bool is_over() const { return !taken_ && !waiting_; }

private:
    std::uint32_t start_, stop_, question_ = 0;
    bool waiting_ = false, taken_ = false;
};
class IosCardTurn : public IosPieceTurn {
public:
    IosCardTurn() : IosPieceTurn(IOSRT_CARD_START, IOSRT_CARD_STOP) {}
};
class IosDriveTurn : public IosPieceTurn {
public:
    IosDriveTurn() : IosPieceTurn(IOSRT_DRIVE_START, IOSRT_DRIVE_STOP) {}
};

// A part of the memory the kernel itself sets up, whoever uses it then.
struct IosMemoryRegion {
    std::uint32_t physical_address = 0;
    std::uint32_t virtual_address = 0;
    std::uint32_t size = 0;
    std::uint32_t domain = 0;
};

// The kernel's own list of those, read from the image. False when it is not
// where every known kernel has it or lacks what it must hold.
bool ios_kernel_memory(const std::uint8_t* data, const IosImage& image, std::vector<IosMemoryRegion>& out,
                       std::string& error);

// Why the piece can't be added to this IOS, or empty. `image` is the parsed
// `data`; `modules` holds the pieces of all the other files of that IOS, which
// it loads once it runs.
std::string ios_piece_problem(const std::uint8_t* data, std::size_t size, const IosImage& image,
                              const std::vector<IosSegment>& modules);

// The part of that which is about the piece's memory alone, for the log of an
// IOS that is refused for something else already.
std::string ios_piece_memory_problem(const std::uint8_t* data, std::size_t size, const IosImage& image,
                                     const std::vector<IosSegment>& modules);

// How many processes the image's own list has the kernel start.
std::uint32_t ios_process_count(const IosImage& image);

// The size of the image with the piece in it.
std::uint32_t ios_piece_image_bytes(const IosImage& image);

// Where the image's code gives the answer "wrong" of a check of a signature: in the
// file, for each of the two checks. False, with the reason, unless both are surely there.
constexpr std::size_t kIosSignatureChecks = 2;
bool find_ios_signature_checks(const std::uint8_t* data, std::size_t size, const IosImage& image,
                               std::uint32_t (&file_at)[kIosSignatureChecks], std::string& error);

// What the piece is given for one start.
struct IosPieceOptions {
    // What it answers to IOSRT_ASK_START_NUMBER, so an answer can only come from
    // this very copy.
    std::uint32_t start_number = 0;
    // The IOS's disc drive program, for the piece to find it when the kernel
    // loads it. Null leaves the kernel's call as it is.
    const IosDiscModule* disc = nullptr;
    // Also put the detours in; otherwise it is only looked at.
    bool put_detours = false;
    // Have this copy of IOS take any signature, as d2x does, so that a game image
    // somebody changed can be opened. put_ios_piece fails when
    // find_ios_signature_checks does.
    bool take_any_signature = false;
};

// Writes that image to `out`, which holds `out_size` bytes, exactly
// ios_piece_image_bytes. False, with the reason, when ios_piece_problem or
// ios_disc_problem has one or the size is wrong; `out` is then not to be used.
bool put_ios_piece(const std::uint8_t* data, std::size_t size, const IosImage& image,
                   const std::vector<IosSegment>& modules, const IosPieceOptions& options, std::uint8_t* out,
                   std::size_t out_size, std::string& error);

// Why a game can't be played with the piece, or empty: one that is known to load
// another IOS, which has no piece and so no disc for it.
std::string ios_piece_game_problem(const std::string& game_id);

// Why no launch may start while the piece may still have the card or the drive from an
// earlier one (`card`, `drive`: RiftWii stays off it), or empty. That launch would pass
// for one that reads the device, and two programs could use it at once.
std::string ios_piece_held_problem(bool card, bool drive);

// What a launch through the piece would keep on the card, and whether the words that let it
// write there were said (kPieceSaveConsent, wii/launch/piecewrite.hpp).
struct PieceSaves {
    bool allowed = false;
    bool game_on_usb = false;  // an RVZ too, though its headers are on the card
    bool folder = false;       // the game's saves in a folder instead of the Wii's own memory
    bool folder_on_usb = false, whole_nand = false;  // that folder is on the drive, is all of a NAND
    bool savegame = false, dlc = false;              // a pack has <savegame>, <dlc>
};
// Why that can't be, or empty. Beside a game on a USB drive nothing is ever written, so the
// words alone are refused there.
std::string piece_saves_problem(const PieceSaves& asked);

// Whether the bytes name the card slot's device, as the SDK's own SD card driver
// does. Such a game would be a second driver of the card the piece has.
bool names_sd_slot(const std::uint8_t* bytes, std::size_t size);

// Whether any part of the game's program does. `bytes_of` says where a section's bytes
// are now, which is not always its own address.
bool names_sd_slot(const DolHeader& dol, const std::function<const std::uint8_t*(const DolSection&)>& bytes_of);

// The list of a game's image for IOSRT_DISC_SET: the one d2x gets, with a piece
// of zeroes in each of its gaps. `device` is IOSRT_ON_CARD or IOSRT_ON_DRIVE. `out` has room for `room` bytes, at most
// ios_piece::kDiscListBytes; `bytes` is what was filled. False, with the reason, for a list
// that is not in order, does not fit, or is not of one disc.
bool put_ios_disc_list(const D2xFragmentList& map, std::uint32_t device, std::uint8_t* out, std::size_t room, std::size_t& bytes,
                       std::string& error);

// Every sector of the card that a pack's compiled entries read from: its files, as far as
// the game sees them.
std::vector<Fragment> card_places(const std::vector<rt_entry>& entries);

// The game's own Reset (riftwii/osrestart.hpp) leads back to a RiftWii on the console's own
// IOS. One line in its request says that the game played through the piece, with writes to
// the card allowed, and names the game and the card (its volume's serial number), so that the
// next start can ask whether to do the same. A RiftWii that does not know the line refuses
// the whole request.
struct PieceRequest {
    std::string game;        // six characters
    std::uint32_t card = 0;  // never 0
};
// The game is the one that the request's own `game=` names. False, and nothing changed, when
// that is no whole ID, the card has no serial number, or the request is not a Reset's of a
// game on the SD card with its path.
bool add_piece_request(std::vector<std::string>& args, std::uint32_t card);
bool has_piece_request(const std::vector<std::string>& args);
// Takes the line out of a request that was found on the card with that serial number. False,
// with the reason, unless it is whole, alone, and for that card and the game that the request
// starts from the SD card after its own Reset.
bool take_piece_request(std::vector<std::string>& args, std::uint32_t card, PieceRequest& out, std::string& error);
// The serial number in a FAT32 volume's first sector, 0 for none.
std::uint32_t fat32_serial(const std::uint8_t* boot_sector);
// The same from the card. False when that sector can't be read, which says nothing of the number.
bool read_fat32_serial(const BlockReader& card, const Fat32Volume& volume, std::uint32_t& serial);

// The question about such a request at RiftWii's start.
enum class PieceRequestFound {
    None,
    Whole,
    Refused,  // one that can't be taken up
    Unclear,  // restart.txt can't be read or understood, so nobody knows
};
// Looks for one in the start of restart.txt, and puts the launch's lines in `args`. Whole here
// only means that take_piece_request can look at it. Most of the time the file holds a
// request that waits for the game's Reset, which is none, as is an empty file.
PieceRequestFound find_piece_request(const std::string& text, std::vector<std::string>& args, std::string& why);
constexpr const char* kPieceRequestOnCard = "/riftwii/restart.txt";
// Whether the card is surely FAT12 or FAT16. No request is ever made on one: a launch that may write
// needs a FAT32 card (FindPieceWritePlaces). False for one with a FAT32 volume on it too, and
// when a sector that says so can't be read.
bool is_small_fat_card(const BlockReader& card);
// Of a file on the card, as one reader has it. Unknown when the card can't be read that far.
enum class PieceFileSeen { Absent, Present, Unknown };
// restart.txt, as the card's own folders have it.
PieceFileSeen piece_request_on(const BlockReader& card);
// The same after the delete. A FAT12 or FAT16 card has only libfat to ask, mounted afresh.
bool piece_request_gone(const BlockReader& card, const std::function<bool()>& libfat_misses_it);
// For a restart.txt that libfat could not read: None only when it is absent to libfat and to the card's
// own folders too, or the card is a FAT12 or FAT16 one.
PieceRequestFound unread_piece_request(PieceFileSeen libfat, const BlockReader& card, std::string& why);
// Whether the image that a request names, a file `name` on the card (of a split WBFS the first), still
// is that game, by the disc's own header in it. Empty, or why not.
std::string piece_image_problem(const ByteSource& image, const std::string& name, const std::string& game);
// The question, for `game` as the player knows it; `why` for one without Start.
std::string piece_question_text(PieceRequestFound found, const std::string& game, const std::string& why);
enum class PieceAnswer {
    None,   // not yet; counts as Leave when nobody is asked any more
    Start,  // the game again, with writes allowed
    Menu,   // the request goes, and RiftWii starts as ever
    Leave,  // nothing is written, and the next start asks again
};
// One controller's buttons. Two answers at once are none. A refused request has no Start.
PieceAnswer piece_buttons_answer(bool a, bool b, bool home, bool may_start);
// A test card's file: just `yes`, `menu` or `leave`, or `fail` (yes, with a made-up failure after it).
// Only in Dolphin.
PieceAnswer piece_file_answer(const std::string& text, bool in_dolphin, bool may_start);

// What piece_again needs of the card and the player.
class PieceAgainCard {
public:
    virtual ~PieceAgainCard() = default;
    // Each lets go of a mount from before first.
    virtual bool mount_to_read() = 0;
    virtual bool mount_to_write() = 0;
    virtual void unmount() = 0;
    // `why` for Refused and Unclear.
    virtual PieceRequestFound look(std::string& why) = 0;
    virtual PieceAnswer ask(PieceRequestFound found, const std::string& why) = 0;
    // Whether libfat says that the request's file is gone.
    virtual bool remove_request() = 0;
    // Whether the card itself says so, without libfat.
    virtual bool request_is_gone() = 0;
    // Whether any write to the card failed since RiftWii's start, one of an unmount too.
    virtual bool write_failed() = 0;
    // While on, a write that fails is itself the last one: libfat goes on to its next, and
    // tries the failed one again, before anybody here hears of it.
    virtual void first_failure_ends_writes(bool on) = 0;
    // From here on nothing at all is written, not even what libfat still holds.
    virtual void write_nothing_more() = 0;
};
enum class PieceAgain {
    NoCard,
    NoRequest,  // the card is mounted to write, and RiftWii starts as ever
    Start,      // the same, and the request is off the card, which was read back
    Menu,       // the same
    Leave,      // nothing was written, and the card is only mounted to read
    Failed,     // the request could not be taken off, for the reason in `why`: RiftWii must leave
};
// The card is only mounted to write once there is no request or the player has answered.
PieceAgain piece_again(PieceAgainCard& card, std::string& why);
// The same for a card that comes while nobody can be asked (RiftWii's menu is open): mounted to
// write only without a request on it, else left alone.
enum class PieceLateCard {
    NotMounted,  // it could not be
    Mounted,
    LeftAlone,  // the next start asks: no use in trying again
};
PieceLateCard piece_mount_without_asking(PieceAgainCard& card);
// A text for the console, which itself breaks lines in the middle of a word: broken at spaces
// so that no line is longer than `columns`, all with `margin` spaces before them. Behind a key
// ("A     Start"), which has two spaces or more after it, a line goes on below its text.
std::string console_text(const std::string& text, std::size_t columns, std::size_t margin);

// The files a game on the card is in: an ISO, a WBFS file with the .wbf1 and so on beside
// it (`siblings` are the names in its folder), or an RVZ with the headers and the group
// table that RiftWii made for it in `made_dir`.
bool piece_game_paths(const std::string& path, UsbImageFormat format, const std::string& game_id,
                      const std::string& made_dir, const std::vector<std::string>& siblings,
                      std::vector<std::string>& out, std::string& error);

// Where the piece may write while a game plays: from the sector after the volume's first one
// to the end of its last cluster, without the game's files, the packs' files that are only
// read, and the volume's reserved sectors but the one of FSInfo. Nothing without a place of the game's.
struct PieceWritePlaces {
    std::uint32_t first = 0, count = 0;
    std::uint32_t behind = 0;  // sectors of the volume behind those
    std::vector<Fragment> keep_out;
    // The piece may write in this launch. Stays when the list is given back.
    bool allowed = false;
    std::uint32_t card = 0;  // the volume's serial number, 0 for none
    void give_back_list() { std::vector<Fragment>().swap(keep_out); }
};
// Why a game's own Reset can't leave its request on the card while the piece has it, or nullptr.
const char* piece_reset_problem(const PieceWritePlaces& places);
// For a launch: whether its saves go to the card through the piece.
bool piece_keeps_saves(bool piece_has_card, const PieceWritePlaces& places);
// Gets the Reset's request ready for the piece, or says why that can't be, with `args` as they were.
bool piece_takes_reset(const PieceWritePlaces& places, std::vector<std::string>& args, std::string& why);
// Why the pad hook doesn't take the Reset (pad_hook_takes_reset's `why`) in a launch whose card the
// piece has: where the card is the reason, it names the piece and not d2x.
const char* piece_pad_reset_blocked(const PadResetLaunch& launch, const char* why);
bool piece_write_places(const Fat32Geometry& volume, const std::vector<Fragment>& game,
                        const std::vector<Fragment>& packs, PieceWritePlaces& out, std::string& error);

// The list for IOSRT_WRITES_ALLOW, to `out`, which has room for `room` bytes; `bytes` is what
// was filled. Puts `keep_out` in order, and joins what touches. False, with the reason, when
// there is nothing to keep out of, a place no card has, or more than fit.
bool put_ios_write_list(std::uint32_t first, std::uint32_t count, std::vector<Fragment>& keep_out, std::uint8_t* out,
                        std::size_t room, std::size_t& bytes, std::string& error);
// Its longest.
std::size_t ios_write_list_bytes(std::size_t places);

// How many places the piece takes at most beside a disc's list of `disc_pieces`: they
// share its room.
std::uint32_t ios_write_places(std::uint32_t disc_pieces);

// What of those files the disc's list doesn't have: a WBFS file's header and table, and
// its blocks without data. In the order of the card.
std::vector<Fragment> outside_of_disc(std::vector<Fragment> files, const D2xFragmentList& map);

}  // namespace riftwii
