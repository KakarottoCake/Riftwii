// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

// Cheat files: the plain-text Gecko code format the GeckoCodes archive
// serves and other loaders read (sd:/riftwii/cheats/<ID>.txt here):
//
//   SB4E01                      the game ID
//   Super Mario Galaxy 2        its name
//                               (blank line)
//   Infinite health [author]    a cheat's name
//   043CA24C 60000000           its code, one 8+8 hex pair per line
//   Any other line is a note.   (optional)
//                               (blank line before the next cheat)
//
// Codes that must be edited before use carry placeholders (X, Y, Z...)
// in place of hex digits; they are listed but cannot be turned on until
// their values are filled in (on a computer, or in RiftWii, which keeps
// the codes as they were in "Template: 28XXXXXX YYYY0000" lines, so the
// values can be changed again). The code handler reads the enabled codes as a GCT:
// 00D0C0DE 00D0C0DE, the codes, F0000000 00000000.
//
// A file may hold codes for several releases of the game, each under a
// heading line of its own (Super Smash Bros. Melee's has "Version 1.0" and
// "Version 1.1"; the addresses differ between them):
//
//   Version 1.0                 a heading: a line alone between blank lines
//                               (blank line)
//   Some cheat [author]         this release's codes, up to the next heading
//   ...
//
// A heading names the disc's revision, the byte at offset 7 of its header
// (boot.bin): "Version 1.0", "Version 1.00", "v1.0", "NTSC 1.00" are
// revision 0; "1.1" and "1.01" revision 1; "1.02" revision 2; "Rev 1" and
// "Revision 1" revision 1. Given the disc's revision, the functions below
// see only the cheats under its heading and the ones before any heading;
// a file without headings is read whole, as before.
namespace riftwii {

constexpr std::size_t kMaxCheatFiles = 64;
constexpr std::size_t kMaxCheatFileName = 128;
constexpr std::size_t kMaxCheatText = 1u << 20;
// A megabyte of code lines has under 60,000 lines, and the largest lists for
// one game have one or two thousand cheats. A file past either is not read.
constexpr std::size_t kMaxCheatLines = 100000;
constexpr std::size_t kMaxCheatsInFile = 4096;

// Only direct children of the three cheat folders on SD or mounted USB.
bool valid_cheat_source(const std::string& path);
bool cheat_file_name(const std::string& game_id, const std::string& name);
std::vector<std::string> sort_cheat_sources(const std::string& game_id,
                                           const std::vector<std::string>& paths);
// No saved choice means the main file. A vanished choice also falls back
// there, even when another file happens to be present; when the main file
// is gone too, to the first file that is there (paths' order), so a game
// whose chosen main file was deleted still finds its other file.
std::string resolve_cheat_source(const std::string& game_id, const std::string& saved,
                                 const std::vector<std::string>& paths, bool& missing);

struct GameSettings;
std::string serialize_cheat_choices(const GameSettings& game);
bool restore_cheat_choice(GameSettings& game, const std::string& key, const std::string& value);

struct CheatCodeLine {
    std::size_t offset = 0;  // first digit's byte in the original text
    std::string text;
};

struct Cheat {
    std::string name;
    std::vector<std::uint32_t> words;  // two per code line
    std::vector<std::string> notes;
    bool needs_values = false;         // placeholders left in: edit the file first
    bool has_template = false;         // values filled in by RiftWii: they can be changed
    std::vector<CheatCodeLine> code_lines;  // only when locate_codes was requested
};

// A placeholder of a cheat's codes: its letter, how many hex digits it
// takes, and its value now (empty while it is still a placeholder).
struct CheatField {
    char letter = 0;
    std::size_t digits = 0;
    std::string value;
};

constexpr const char* kCheatTemplateNote = "Template: ";

// Every revision: no heading is skipped.
constexpr int kAnyRevision = -1;

struct CheatFile {
    std::string game_id;
    std::string title;
    std::vector<Cheat> cheats;
    // Cheats left out because they are for another revision.
    std::size_t other_revision_cheats = 0;
};

// The revision a heading line names (see above), or -1 when the line is
// not a heading.
int cheat_revision_heading(const std::string& line);

// Lenient: lines it cannot place become notes. Fails only when the text
// holds no cheats at all (for `revision`, when not kAnyRevision: the disc
// header's revision byte).
bool parse_cheat_text(const std::string& text, CheatFile& out, std::string& error,
                       int revision = kAnyRevision, bool locate_codes = false);

// Changes only the selected cheat's 17-byte code pairs. Changed lines
// must be 8+8 hex digits; unchanged placeholders are kept as they were.
// Nothing changes on failure, including when the line count differs.
bool replace_cheat_code_lines(std::string& text, const std::string& name,
                               const std::vector<std::string>& lines, std::string& error,
                               int revision = kAnyRevision);

// The words of a cheat search: what the player typed, split at spaces.
std::vector<std::string> cheat_search_words(const std::string& typed);

// Whether every word is somewhere in the cheat's name, ASCII case ignored
// (other bytes must be the same). No words match every name.
bool cheat_name_matches(const std::string& name, const std::vector<std::string>& words);

// The characters of the search keyboard that still find a cheat when typed
// after `typed`: lower case letters, digits, - ' . and the space.
std::string cheat_search_next(const std::vector<Cheat>& cheats, const std::string& typed);

// The GCT of the cheats named in `enabled` (cheats that need values are
// skipped). count is how many went in. If requested, incomplete names
// the first pick whose block extends past its end. This is advisory only.
std::vector<std::uint8_t> build_gct(const CheatFile& file, const std::set<std::string>& enabled, std::size_t& count,
                                    std::string* incomplete = nullptr);

// A fresh download (`fresh`) put together with the file it replaces
// (`old`), so a download never loses the player's own work: cheats in
// `old` that the download does not have (added by hand) go at the end,
// and a cheat whose placeholders were filled in by hand in `old` stays
// filled in. A cheat the player has turned on (`enabled`, names as
// parse_cheat_text gives them) keeps its own code when the download's
// differs: an enabled cheat runs at the next start, and a download must not
// change what it does behind the player's back (SEC-02). Everything else is
// the download's. `kept` is how many of `old`'s cheats were kept, `held`
// how many of those were enabled ones whose code the download changed.
// Names are numbered across the file ("Name (2)"), so a download that adds
// a cheat of an enabled one's name ahead of it would make that name run the
// download's code: then the download is not taken, `old` comes back as it
// was and `kept_old` is set (FU-02). The same, with `too_big` set, when the
// two together make a file that would not be read back: over kMaxCheatText,
// or one parse_cheat_text refuses (kMaxCheatLines, kMaxCheatsInFile, memory).
// Text in, text out ("\n" lines). Cheats are matched by name within the
// same revision heading.
std::string merge_cheat_text(const std::string& fresh, const std::string& old, std::size_t& kept,
                             const std::set<std::string>& enabled = {}, std::size_t* held = nullptr,
                             bool* kept_old = nullptr, bool* too_big = nullptr);

// The placeholders of cheat `name` (as parse_cheat_text names it) in
// `text`, in the order they first come. Empty when it has none (or no
// such cheat).
std::vector<CheatField> cheat_fields(const std::string& text, const std::string& name,
                                     int revision = kAnyRevision);

// Puts `fields`' values (hex, at most each one's digits; padded with
// zeros in front) in place of cheat `name`'s placeholders, keeping its
// codes as they were in template lines. False, with `error`, when a value
// is missing or not hex, or there is no such cheat.
bool fill_cheat_values(std::string& text, const std::string& name, const std::vector<CheatField>& fields,
                       std::string& error, int revision = kAnyRevision);

// Whether `gct` is a code list: the 00D0C0DE header, whole codes (8 bytes
// each) and the F0000000 00000000 end.
bool valid_gct(const std::vector<std::uint8_t>& gct);

// One list running `first`'s codes, then `second`'s (both valid; either
// may be empty, meaning none).
std::vector<std::uint8_t> join_gct(const std::vector<std::uint8_t>& first, const std::vector<std::uint8_t>& second);

// Whether every code in `gct` may run once before the game starts, when
// nothing of the game is set up yet: writes (00, 02, 04, 06) on fixed
// addresses, inserted instructions (C2) and E0 or E2 (which set the base
// address), every write inside MEM1 or MEM2 and none anywhere from
// `keep_out_start` to `keep_out_end` (the loader, still running; given as
// cached addresses, the uncached ones are checked as the same memory).
// Not a condition (20 to 2E: it would read memory the game hasn't set up,
// and a write it let through by chance would stay), a code that runs
// instructions itself (C0), works through a pointer the game sets up (po
// codes, the 4x loads), searches memory and keeps what it found (F6), or
// anything else. False for a list that is not valid.
bool gct_runs_before_start(const std::vector<std::uint8_t>& gct, std::uint32_t keep_out_start,
                           std::uint32_t keep_out_end);

// A code that was switched off by switch_off_slot_b_codes: where its
// instructions went and how many lines they took.
struct SlotBCode {
    std::uint32_t address = 0;
    std::uint32_t lines = 0;
};

// Switches off every code in `gct` whose own instructions (C0, C2 and C4
// codes, and D0, D2 and D4 through the pointer) reach memory card slot B's bus (EXI channel 1, registers
// 0xCC006814-0xCC006827 and their 0xCD00xxxx mirror), for a Wii U's vWii,
// which has no memory card slots. A USB Gecko log there (REX's
// USBGecko.asm) waits for every byte to be acknowledged with no timeout,
// and on a vWii nothing ever acknowledges, so the game hangs on a black
// screen (grantendo/wiiu#37). Slot B's channel carries nothing else, so
// nothing a vWii has can need such a code; slot A's channel also serves
// the console's clock and is left alone. Each code keeps its length: its
// first line becomes a goto over its instructions (66200NNN 00000000), so
// gotos elsewhere in the list still land where they did. The walk stops
// at a code type it can't size, leaving the rest as it is; `scan`, when
// given, says so, and whether anything after that point still reaches
// slot B (looked through word by word, since it can't be switched off
// safely). A code counts when its instructions build a slot B address
// (register values followed in order: base plus offset, indexed, mr), or load
// the hardware's high half and use a slot B register's low half. Returns
// the codes switched off, for boot.log: the list's room is tried for first
// (checkedalloc.hpp), and a code it has no room for is still switched off,
// only counted in `scan->unlisted`. `gct` is unchanged when it is not a
// valid list.
struct SlotBScan {
    bool valid = true;              // a whole list (header, whole lines, the end code); if not, nothing was looked at
    bool complete = true;           // every code was looked at
    std::size_t stopped_line = 0;   // else: the line it stopped at (1 = the first after the header)
    std::uint32_t stopped_type = 0; // and that line's code type
    bool slot_b_after_stop = false; // something after it still seems to reach slot B
    std::size_t unlisted = 0;       // codes switched off with no memory to list them
};
std::vector<SlotBCode> switch_off_slot_b_codes(std::vector<std::uint8_t>& gct, SlotBScan* scan = nullptr);

// A code that writes into a kept-out range, found by
// codes_writing_into: where its line is and how far a goto over it goes.
struct KeptOutCode {
    std::size_t line = 0;       // its first line (1 = the first after the header; at byte 8 * line)
    std::uint32_t lines = 0;    // the lines after its first (a string's, a C2's instructions)
    std::uint32_t address = 0;  // where it writes (0 when `unknown`)
    bool unknown = false;       // it writes where the list alone can't say (only returned `with_unknown`)
};

// What codes_writing_into could and couldn't look at.
struct KeptOutScan {
    bool valid = true;               // a whole list; if not, nothing was looked at
    bool complete = true;            // every code was looked at
    std::size_t stopped_line = 0;    // else: the line it stopped at (1 = the first after the header)
    std::uint32_t stopped_type = 0;  // and that line's code type
    std::size_t unknown = 0;         // codes that write where the list alone can't say
    bool more = false;               // more codes write into the range than the max_found returned
    std::size_t too_long = 0;        // codes that write into the range but are too long for one goto (not returned)
    bool out_of_memory = false;      // no room to note the list's jumps or the codes found: none returned
    std::size_t jump_out_line = 0;   // a goto or gosub here may land past the list's end code: not complete
};

// The codes in `gct` whose writes land anywhere from `keep_out_start` up
// to, not including, `keep_out_end` (so the end is the address after the
// last byte to protect; cached addresses, the uncached ones count as the
// same memory), for the one run of the handler before the game starts, while
// RiftWii's loader still runs there: a code build's codes (Project+)
// write into memory the game only fills later, which is the loader's
// code, data and stack until the jump, and a write there changed code
// RiftWii still had to run. Each can be switched off for that run with
// a goto of its own length (goto_over), so gotos elsewhere in the list
// still land where they did; the game gets every code from its first
// frame, when the handler writes them again. Counted: the writes whose
// address is in the list (00 to 08 on the base address, C2, C4, C6 and F2
// branches; words aligned down as the handler writes them; a Gecko
// register stored at an address in the list, 84 and 94 without Y, a copy
// to the base, 8A, 8C and 8E with M = 0xF, and the base or pointer stored
// past the base, 44 and 4C). Where the
// handler may run lines again within one run (a repeat, a return, a
// gosub or a goto back), a write there is checked against every base
// that stretch may have. Not: codes that write through the pointer or to
// an address a Gecko register holds, run instructions (C0) or follow a
// base address the
// list loads from memory; those are only counted in `scan->unknown`. The
// walk stops at a code type it can't size, as switch_off_slot_b_codes does,
// and a goto or gosub that may land past the list's end code (as this
// handler takes it) leaves the scan incomplete, as what it runs there isn't
// in `gct`: `scan->jump_out_line` says which.
// Its note of the list's jumps and its list of the codes found try for their memory
// first (checkedalloc.hpp): with no room, nothing is returned and `scan->out_of_memory` says so.
// Reads the `size` bytes of a list at `gct`, read where they are
// (the list as installed, with no copy to make), returning at most
// `max_found` codes (`scan->more` says when there were more), so the
// result's memory doesn't grow with the list. `with_unknown` returns the
// codes counted in `scan->unknown` too, marked `unknown`, so they can be
// left out of the run along with the rest (one too long for one goto is
// counted in `scan->too_long` instead).
std::vector<KeptOutCode> codes_writing_into(const std::uint8_t* gct, std::size_t size, std::uint32_t keep_out_start,
                                            std::uint32_t keep_out_end, KeptOutScan* scan = nullptr,
                                            std::size_t max_found = SIZE_MAX, bool with_unknown = false);

// Whether a code in the `size` bytes at `gct` writes over the word at `address` (a hook of ours,
// say), as codes_writing_into tells; also when it couldn't look at the whole
// list (KeptOutScan). A code that writes through a pointer or runs
// instructions doesn't count: most lists have some, and they change the
// game's data, not the start of one of its functions.
bool codes_write_over(const std::uint8_t* gct, std::size_t size, std::uint32_t address);

// The most codes a code build's run before the game can leave out: the
// size of wii/launch/boot.cpp's plan (8 bytes a code, in the loader's own
// MEM1, nothing in game), and the `max_found` it scans with. A list with
// more codes that write into the loader, or whose target the list can't
// tell, gets no run before the game, and Project M 3.6 can't start without
// it: it has 457 and 155 (612), and at 512 it stopped at a black screen at
// Super Smash Bros. Brawl's scBoot scene.
constexpr std::size_t kMaxLeftOutCodes = 1024;

// The first line of a code switched off by a goto over its `lines`
// lines after the first (66200NNN, its value 0): goto, always, NNN lines
// forward. A one-line code becomes a goto of none, which does nothing.
// Up to 0x7FFF lines (the goto's count is a signed 16-bit number).
constexpr std::uint32_t kMaxGotoLines = 0x7FFF;
constexpr std::uint32_t goto_over(std::uint32_t lines) { return 0x66200000u | lines; }

}  // namespace riftwii
