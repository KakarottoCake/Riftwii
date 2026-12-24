// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <map>
#include <iosfwd>
#include <string>
#include <vector>

namespace riftwii {

struct DiscIdentity {
    std::string id;
    std::uint8_t revision = 0;
    std::uint8_t number = 0;
    // The console's ID (ES device ID), for {$__ngid}; 0 when unknown.
    std::uint32_t console_id = 0;
};

struct DiscFilter {
    std::string game;
    std::string developer;
    std::vector<std::string> regions;
    int revision = -1;
    int number = -1;
    bool matches(const DiscIdentity& disc) const;
};

// A name/value pair used for {$name} substitution in paths. Params attach to
// options, choices, patch references and macro clones; later entries
// override earlier ones.
struct Param {
    std::string name;
    std::string value;
};

struct FilePatch {
    // Either an absolute disc path ("/dir/file.bin") or, when is_filename is
    // set, a bare file name to look up in the FST (any directory).
    std::string disc;
    std::string external;
    std::uint64_t offset = 0;
    std::uint64_t file_offset = 0;
    std::uint64_t length = 0;
    bool resize = true;
    bool create = false;
    bool is_filename = false;
};

struct FolderPatch {
    // Absolute disc directory, a bare directory name (is_name), or empty to
    // match files anywhere on the disc by name.
    std::string disc;
    std::string external;
    std::uint64_t length = 0;
    bool resize = true;
    bool create = false;
    bool recursive = true;
    bool is_name = false;
};

// Three documented variants share one node: plain write (offset + value),
// ocarina (search for `value`, branch to `offset`), search (find `original`,
// replace with `value`, `align` stride).
struct MemoryPatch {
    std::uint64_t offset = 0;
    bool has_offset = false;
    std::vector<std::uint8_t> value;
    std::string valuefile;  // used instead of `value` when non-empty
    std::vector<std::uint8_t> original;
    bool ocarina = false;
    bool search = false;
    std::uint64_t align = 1;
};

// <dlc external=…>: the game's downloadable content (the 00010005 title
// beside it) is read from `external`'s private/wii/data/<code> folder, as
// Riivolution serves it, instead of from the console's NAND. The title
// and the folder are the game's own, so the element only names the folder
// its content comes from.
struct DlcPatch {
    std::string external;
};

struct SavegamePatch {
    std::string external;
    bool clone = true;
};

// <shift source= destination=>: the destination disc file reads the
// source's data (as patched), as Riivolution does it by pointing the
// destination's FST entry at the source's. Both must be disc files.
struct ShiftPatch {
    std::string source;
    std::string destination;
};

enum class PatchKind { File, Folder, Memory, Savegame, Dlc, Shift };

// Document order across the per-kind vectors below, so later runtime work
// can honour "first entry wins / last entry wins" rules exactly as written.
struct PatchStep {
    PatchKind kind = PatchKind::File;
    std::size_t index = 0;
};

struct Patch {
    std::string root;
    std::vector<FilePatch> files;
    std::vector<FolderPatch> folders;
    std::vector<MemoryPatch> memory;
    std::vector<SavegamePatch> savegames;
    std::vector<DlcPatch> dlc;
    std::vector<ShiftPatch> shifts;
    std::vector<PatchStep> order;
    // RiftWii's own `riftwii-layout` (or the older `riftwii-gc-layout`) on a
    // <patch>: a layout file for the choices that pick this patch, written
    // like the <wiidisc> one (Package::gc_layout) and used over it, so one
    // option can pick a layout per choice (chosen_gc_layout). Empty for none.
    std::string gc_layout;
};

struct Choice {
    std::string name;
    std::vector<std::string> patches;
    std::vector<Param> params;
    // The <param>s inside each <patch id> reference, by the same index as
    // `patches` (it may be shorter: a missing entry has none).
    std::vector<std::vector<Param>> patch_params;
};

struct Option {
    std::string section;
    std::string id;
    std::string name;
    // The name Riivolution saves its choice under (riivolution/config):
    // the id, else the section's id (or name) followed by the option name.
    std::string config_id;
    std::size_t selected = 0;  // 0 = disabled, otherwise 1-based choice
    std::vector<Choice> choices;
    std::vector<Param> params;
};

// <network protocol="riifs" address="…" port="…"/>: a PC that serves
// packs over RiiFS. An empty address means "find one on the local
// network". Other protocols are recorded as warnings, not here.
struct NetworkServer {
    std::string address;
    std::uint16_t port = 1137;
};

struct Package {
    DiscFilter filter;
    // Where external paths start: the wiidisc root, taken from the XML's
    // folder when relative, or the folder itself when there is none.
    std::string root = "/riivolution";
    // Parsed from wiidisc shiftfiles but intentionally unused: every resized
    // or created file is relocated into the virtual window and the FST is
    // rewritten to point there, so on-disc shifting is never needed and a
    // package that forbids it still applies. Newer SMBW 1.30 sets it.
    bool shift_files = false;
    std::vector<Option> options;
    std::map<std::string, Patch> patches;
    std::vector<NetworkServer> networks;
    // RiftWii's own `riftwii-controllers` (or the older
    // `riftwii-gc-controllers`) on <wiidisc>: the stand-in form the pack's
    // controls expect ("classic", "nunchuk", "sideways", "pointing"), empty
    // for none. While the pack is on, a game whose own setting is Default
    // ("off") takes it (LaunchModel::pack_gc_controllers); other loaders
    // ignore the attribute.
    std::string gc_controllers;
    // RiftWii's own `riftwii-layout` (or the older `riftwii-gc-layout`) on
    // <wiidisc> (#658 step 5): the pack's layout file for the stand-in
    // (riftwii/padlayout.hpp), as the
    // pack wrote it: a path from the XML's own folder, or from the card's
    // root when it starts with '/'; empty for none. LaunchModel::pack_gc_layout
    // resolves it against the folder the XML was read from, and the player's
    // own layout file is read over it.
    std::string gc_layout;
    // True when the pack names a layout file anywhere: on <wiidisc>, or on
    // one of its patches, chosen or not (the mods list's badge; what a launch
    // uses is chosen_gc_layout).
    bool names_gc_layout() const {
        if (!gc_layout.empty()) return true;
        for (const auto& entry : patches)
            if (!entry.second.gc_layout.empty()) return true;
        return false;
    }
    // Non-fatal notes: unknown attributes/elements that were ignored, defaults
    // that were clamped. Parsing succeeds; a frontend should surface these.
    std::vector<std::string> warnings;
};

// Which patch kinds the caller's runtime can execute. Anything selected that
// is not allowed makes plan_package() fail with a message naming the option,
// choice, patch and feature - a mod is never launched partially applied.
struct PlanOptions {
    bool allow_folders = false;
    bool allow_memory = false;
    bool allow_savegames = false;
    // <dlc> needs a runtime that serves that folder: the resident runtime
    // does for an SD or disc launch, which sets this. Off, a pack that
    // selects it is refused (src/patching/patch.cpp), as for a network pack.
    bool allow_dlc = false;
    bool allow_filename_targets = false;
};

struct Plan {
    std::vector<FilePatch> files;
    std::vector<FolderPatch> folders;
    std::vector<MemoryPatch> memory;
    std::vector<SavegamePatch> savegames;
    std::vector<DlcPatch> dlc;
    std::vector<ShiftPatch> shifts;
    std::vector<PatchStep> order;
};

// The largest pack XML read (1 MiB).
constexpr std::size_t kMaxPackageXml = 1048576;

// Parses one XML document into a Package. Tolerates unknown attributes and
// elements (recorded in Package::warnings); rejects malformed values,
// DOCTYPE/entities, non-declaration processing instructions, duplicate
// attributes and the size/depth limits. Output is untouched on failure.
// `folder` is the absolute folder holding the XML ("/riivolution" or
// "/apps/riivolution"): a relative wiidisc root starts there, and it is
// the root when the XML names none.
bool parse_package(const std::string& xml, Package& output, std::string& error,
                   const std::string& folder = "/riivolution");
// The same from a stream, read up to kMaxPackageXml. Host only
// (src/patching/patchstream.cpp): the Wii build has no streams.
bool read_package(std::istream& input, Package& output, std::string& error,
                  const std::string& folder = "/riivolution");
// Well-formed XML whose root is not <wiidisc>: not a Riivolution pack at
// all (a Homebrew Channel meta.xml left in the folder, say). Riivolution
// skips those; the pack lists do too, rather than show them as broken.
bool is_foreign_xml(const std::string& xml);

// Joins `path` onto `root` (absolute paths replace the root), normalises "."
// and "..", and rejects escapes above "/" and characters that cannot be part
// of an SD/disc path. Placeholders must already be substituted.
bool resolve_path(const std::string& root, const std::string& path, std::string& output);

// Whether a resolved <savegame> folder ("/riivolution/save/x", any case) is
// one a game's saves may go to: not the card's root, nor in a folder that
// holds someone else's files (reservedfolders.hpp: RiftWii's and the one it
// was started from, the Homebrew Channel's, CTGP-R's, game images', other
// loaders'). A folder inside /riivolution or /saves is fine, those two
// themselves are not. Names are compared as FAT does. plan_package
// refuses a pack whose folder fails; a launch that moves the folder later
// (a pack's folder copied beside its XML) checks the new place the same way.
bool savegame_folder_allowed(const std::string& resolved);

// Replaces every {$name} with the built-ins __gameid (id[0..3)), __region
// (id[3]), __maker (id[4..6)) and __ngid (the console ID, 8 hex digits),
// else the matching param value; later params override earlier ones. An
// unknown name becomes the empty string, as in Riivolution. Unterminated
// or empty placeholders are errors.
bool substitute_params(const std::string& input, const std::vector<Param>& params,
                       const DiscIdentity& disc, std::string& output, std::string& error);

// Sets an option's selection by name, as a frontend or a config file
// would: `option` is "Option" or "Section/Option" (exact match first,
// then ASCII case-insensitive; an option `id` matches too), `choice` is a
// choice name (same matching), a 1-based number, or empty / "disabled" /
// "0" to turn the option off. Fails, leaving the package untouched, when
// the option or choice does not exist or the name is ambiguous.
bool select_choice(Package& package, const std::string& option, const std::string& choice, std::string& error);

// The layout file a pack names for what is chosen of it, as written: the
// first chosen patch (options in order) that names one of its own, else the
// one on <wiidisc>; empty for none. A patch id defined more than once is
// every definition. LaunchModel::pack_gc_layout resolves it to a path.
std::string chosen_gc_layout(const Package& package);

// The files a pack's chosen layout needs beside its XML, as paths from the
// same root as `pack_folder` (the folder the XML is in, "/riivolution"):
// the layout file and the `gestures` folder next to it, where the pack's own
// gestures are (wii/controllers/padlayoutstore.cpp). A network pack's copy
// has to bring them, as no patch names them. False, and both left empty,
// when nothing chosen names a layout or it isn't a file under the root
// (LaunchModel::pack_gc_layout skips the same).
bool chosen_gc_layout_files(const Package& package, const std::string& pack_folder, std::string& layout,
                            std::string& gestures_folder);

// Resolves the selected choices of `package` for `disc` into a Plan with all
// paths substituted and resolved. Returns an empty plan when the package's
// filter does not match the disc. Output is untouched on failure.
bool plan_package(const Package& package, const DiscIdentity& disc, const PlanOptions& options,
                  Plan& output, std::string& error);

}  // namespace riftwii
