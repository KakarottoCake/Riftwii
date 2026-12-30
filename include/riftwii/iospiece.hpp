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
// the card allowed, so that the next start does the same. A RiftWii that does not know the
// line refuses the whole request.
void add_piece_request(std::vector<std::string>& args);
// Takes the line out again. False, and nothing changed, when it is not there.
bool take_piece_request(std::vector<std::string>& args);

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
    bool any() const { return !keep_out.empty(); }
};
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
