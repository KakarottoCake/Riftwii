// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2020 DarkMatterCore (content.bin layout, as wad2bin and YABDM read and write it)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/nandchannel.hpp"
#include "riftwii/wadfile.hpp"

// Channels the Wii Menu moved to the SD card (Data Management > Channels >
// SD Card): sd:/private/wii/title/<code>/content.bin. The Wii keeps the
// title's ticket, TMD and save, and deletes its contents; to start one, the
// Wii Menu copies them back for the session. Plain data, host-tested;
// wii/storage/movedchannels.cpp reads the files and stages the contents.
//
// The layout, from the public descriptions in DarkMatterCore's wad2bin
// (which writes the format) and Yet Another BlueDump Mod (which reads it);
// no code taken from either. Every part starts on a 0x40-byte boundary:
//   A  0x640 bytes, the title's ID and banner header, encrypted with the
//      SD card key (RiftWii never needs it: the TMD below says the same);
//   B  the banner's icon, encrypted the same way, of a size only part A
//      gives;
//   C  the "Bk" header (0x70 bytes, padded to 0x80): the console's ID, the
//      TMD's size, the contents' and which of the TMD's contents follow;
//   D  the TMD, plain;
//   E  each included content in TMD order, AES-128-CBC with the console's
//      own PRNG key (OTP 0x68) and the IV its index as two big-endian
//      bytes then zeros, as a WAD's are with the title key;
//   F  the certificates and the signature over C to E.
// Part B's size is the only thing in the way of reading C to E without the
// SD key, so the "Bk" header is looked for past part A instead.
namespace riftwii {

// Where the Wii Menu puts one, below the card's root: "/private/wii/title/WBME/content.bin".
std::string content_bin_path(const std::string& code);

constexpr std::uint64_t kContentBinPartABytes = 0x640;
constexpr std::uint64_t kContentBinBkBytes = 0x80;
// The icon in part B is at most a few hundred KB; the "Bk" header is
// looked for in this much of the file's start.
constexpr std::size_t kContentBinSearchBytes = 1u << 20;

struct ContentBinLayout {
    std::uint64_t bk_offset = 0;
    std::uint32_t console_id = 0;  // the Wii that wrote it
    std::uint64_t tmd_offset = 0, tmd_size = 0;
    std::uint64_t data_offset = 0, data_size = 0;
    // Bit n (lowest first in each byte) is the TMD's nth content record.
    std::array<std::uint8_t, 0x40> included{};
};

// Finds the "Bk" header in `start`, the file's first bytes (up to
// kContentBinSearchBytes), and checks its sizes against the file's. False
// with `error` for anything that is not a moved channel's content.bin.
bool find_content_bin_layout(const std::uint8_t* start, std::size_t size, std::uint64_t file_size,
                             ContentBinLayout& out, std::string& error);

// The same search, one piece of the file at a time, so a reader can stop
// at the piece that holds the header instead of reading (and holding)
// the whole kContentBinSearchBytes first. The header is usually in the
// first 64 KiB, after an icon of a few KB.
enum class ContentBinPiece {
    kFound,        // `out` is the layout
    kKeepLooking,  // not in this piece: read on from `next_offset`
    kNotOne,       // `error` says why the file is not a moved channel's
};

// Looks at the `size` bytes `piece` holds, which are the file's bytes from
// `offset` on. Only a header wholly inside the piece is seen, so the next
// piece starts at `next_offset`, a little before this one's end, where the
// first header this piece could not see whole would begin. The first
// header found decides, as in find_content_bin_layout: one whose sizes do
// not fit the file is kNotOne, not a reason to look further. On
// kKeepLooking `error` says the header was not found, for a caller whose
// search ends with this piece.
ContentBinPiece search_content_bin_piece(const std::uint8_t* piece, std::size_t size, std::uint64_t offset,
                                         std::uint64_t file_size, ContentBinLayout& out,
                                         std::uint64_t& next_offset, std::string& error);

// Whether the TMD's content record at `position` is in the file.
bool content_bin_includes(const ContentBinLayout& layout, std::size_t position);

// Where each included content's encrypted bytes lie, in TMD order; the
// contents left out (shared ones, which stay on the Wii) are not listed.
// False when they run past the file's content data.
bool content_bin_places(const ContentBinLayout& layout, const TmdContents& tmd, std::vector<WadContentPlace>& out,
                        std::string& error);

// Whether a content.bin's TMD has the same content records (ID, index,
// type, size and hash, in the same order) as the TMD the Wii keeps for
// the title. A content.bin left from before the channel was updated, or
// made for another copy of it, does not: its contents are not the ones
// the Wii's TMD starts. False with `error` in a plain clause.
bool content_bin_matches_tmd(const TmdContents& moved, const TmdContents& installed, std::string& error);

// The title and content of a line in RiftWii's list of contents it copied
// to the Wii for a moved channel, when the line is exactly such a
// content's path (nand_content_path of a channel title type); false for
// anything else, so the list on the card cannot name another file to delete.
bool parse_staged_content_path(const std::string& path, std::uint64_t& title_id, std::uint32_t& content_id);

// What staging notes about the card's copy of a content it copied to the
// Wii and checked against the TMD's hash. That check passes or fails on
// these alone, and the note holds every one of them:
//   - the encrypted bytes: where they lie in the content.bin and a CRC-32
//     of them as they were read for that copy (the stored length, a whole
//     number of AES blocks, follows from the size);
//   - the key that decrypted them (its check value, never the key) and
//     the console that wrote the file, whose key it is;
//   - the content's index, which starts its decryption;
//   - its size, how much of the decrypted bytes the hash covers;
//   - its hash.
// The content (title and content ID) is the path's. At the next start, a
// note that matches the card's copy in every part stands for a check that
// passed on the same input, so the card's copy is known good without
// decrypting and hashing it all again; one that differs in any part sends
// cleanup back to that full check. Nothing in a note is used to read the
// card: its numbers are only compared with the card's own.
struct StagedCardCheck {
    std::string path;  // the copy on the Wii, as parse_staged_content_path takes it
    std::uint32_t console_id = 0;
    // The key's check value (content_key_check): which key, not the key.
    std::uint32_t key_check = 0;
    std::uint16_t index = 0;
    std::uint64_t offset = 0;  // in the content.bin
    std::uint64_t size = 0;    // the content's own, as its TMD record gives it
    std::uint32_t crc32 = 0;
    Sha1Digest sha1{};
};

// A key's check value: the first four bytes of a zero block encrypted
// with it, big-endian. It tells two keys apart without giving either away,
// so a note can say which key decrypted a content without the key leaving
// memory.
std::uint32_t content_key_check(const std::uint8_t key[16]);

// The length of a note's line, without its newline.
constexpr std::size_t kStagedCardCheckBytes = 140;

// One line of the notes file, without its newline; empty when a field does
// not fit (an offset past 4 GiB, a path staging never writes).
std::string format_staged_card_check(const StagedCardCheck& check);
// False for anything but a line format_staged_card_check writes, so a
// damaged notes file only costs a full check.
bool parse_staged_card_check(const std::string& line, StagedCardCheck& out);

// The key that decrypts a content.bin's contents, and the console it is
// of: a Wii decrypts only the files it wrote itself.
struct BackupKey {
    std::uint32_t console_id = 0;
    std::uint8_t prng[16] = {};
};

// Another Wii's key from its BootMii backup (keys.bin: a 0x100-byte
// header, then that Wii's OTP), for a card that came from it. False when
// `data` is too short or its OTP is blank (console ID 0). An all-zero
// PRNG key with a console ID is accepted: Dolphin's default console has one.
bool parse_bootmii_keys(const std::uint8_t* data, std::size_t size, BackupKey& out);

}  // namespace riftwii
