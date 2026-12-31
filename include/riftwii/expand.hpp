// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

#include "riftwii/apply.hpp"
#include "riftwii/fst.hpp"
#include "riftwii/patch.hpp"

namespace riftwii {

enum class MissingModInputKind { File, Memory, Folder };

struct MissingModInput {
    std::string pack;      // XML path, so equally named packs remain distinguishable
    std::string external;
    MissingModInputKind kind = MissingModInputKind::File;
};

// Missing external files only matter when their selected patch replaces a
// file on this disc. Other-region targets remain ordinary skips, and so does
// a file the patch would only add (create="true" with nothing on the disc
// there): Riivolution skips it without a word, and packs list such files for
// content they don't ship, like Retro Rewind's Korean font.
bool file_patch_replaces_disc_file(const FilePatch& patch, const Fst& fst);
// "not on the USB drive" for a path on usb:, "not on the card" for any
// other (the SD card), for the notes on a pack's missing files and folders.
std::string not_on_device(const std::string& external);
// Whether a note says a pack's file or folder was missing (not_on_device's
// words), so the caller can point at what the card or drive holds instead.
bool note_names_missing(const std::string& note);

// Keeps one entry per pack/path/kind. Returns false if the list cannot grow.
bool record_missing_mod_input(std::vector<MissingModInput>& out, const std::string& pack,
                              const std::string& external, MissingModInputKind kind);

// Takes out the missing folders of a pack that misses nothing else. A copy
// that stopped part way also loses files, and then its folders are named
// with them; a folder alone is one the pack's XML lists but its download
// does not ship (Mario Kart Wii Deluxe's /mkwdx/Race/Kart), which
// Riivolution skips without a word. The log's notes still name it.
void drop_lone_missing_folders(std::vector<MissingModInput>& missing);

// Log which disc file won a by-name search with several matches.
std::string multiple_matches_note(const std::string& name, const std::string& path);
// Whether a note is one of those: a long log leaves out the routine notes only.
bool is_multiple_matches_note(const std::string& note);

// Turns a plan's <folder> patches into <file> patches against a disc's FST,
// keeping document order with the plan's own <file> patches (memory,
// savegame and DLC steps are left to their own runtimes). Semantics, from the
// public patch-format documentation:
//   - A rooted `disc` ("/Stage") pairs every file of the external folder
//     with the disc file of the same name in that directory, matched
//     case-insensitively and reported with the disc's own spelling; with
//     `recursive` (the default) subfolders that exist on the disc are
//     walked the same way. A file with no disc counterpart is skipped, or
//     with `create` becomes a created file (and its missing directories
//     with it). A rooted disc folder that does not exist is skipped unless
//     `create` is set; multi-region packages use this for other regions.
//   - An empty `disc` is a filename search: every file of the external
//     folder replaces the first disc file of that name in table order,
//     ignoring ASCII case, as in Dolphin's RiivolutionPatcher.cpp;
//     `recursive` includes subfolders. A bare name (not rooted) works the
//     same way, since the documentation gives it no folder meaning.
//   - `resize` and `length` carry over to each file patch.
//   - An external folder that is not on the card skips the patch (as
//     Riivolution does) with a note; any other listing failure is an error.
// External entries are visited in name order (ASCII case folded) so the
// result does not depend on the card's directory order. `notes` receives
// one summary per folder and the chosen path for each ambiguous name.
// `missing_folders`, when given, lists missing external folders whose
// files this disc would take (the disc folder exists, or it is a by-name
// search): a folder for another region's directory, or one that would only
// add files (it creates its disc folder, or creates into one that holds no
// file it could replace), is not counted, as file_patch_replaces_disc_file
// leaves out such files.
bool expand_plan(const Plan& plan, const Fst& fst, ContentProvider& provider, std::vector<FilePatch>& out,
                 std::vector<std::string>& notes, std::string& error,
                 std::vector<std::string>* missing_folders = nullptr);

// User-visible diagnosis for a package whose plan produced nothing at all.
// `folder_notes` are the notes expand_plan appended for this package: a
// summary line per folder ("<folder ..>: R replaced, C created, S skipped").
// The other kind, multiple_matches_note, only comes with a replaced file. A plan
// with no steps means no choice was on; folders that matched nothing name
// themselves so a misplaced external folder or a missing create="true" is
// fixable instead of looking like a wrong-game refusal.
std::string describe_empty_plan(const std::string& xml_sd_path, const std::string& game_id, const Plan& plan,
                                const std::vector<std::string>& folder_notes);

// Regions as the letters 'E', 'P', 'J' and 'K', once each.
struct PackRegions {
    std::string named;     // every region the pack's files and folders are named for
    std::string made_for;  // those where the disc has the same name for another region ("en_EU" for "en_US")
};

// Which regions a pack's folders are for, to tell a player who copied another
// region's files. Only for a pack that matched nothing on this disc: it lists
// the pack's folders again. Names no region when it can't look at the whole
// pack: one of thousands of files, or a folder that can't be read.
PackRegions find_pack_regions(const Plan& plan, const Fst& fst, ContentProvider& provider);

// The region a game ID's fourth letter stands for, as one of PackRegions'
// letters ('P' for every European one, 'W' for Taiwan); 0 when it is unknown.
char region_of_game_id(const std::string& game_id);

}  // namespace riftwii
