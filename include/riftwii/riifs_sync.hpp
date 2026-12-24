// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "riftwii/riifs.hpp"

// Mirrors files from a RiiFS server into a local folder (on the Wii, a
// cache on the SD card), so a pack served from a PC boots exactly like one
// on the card. A server path "/riivolution/x/a.arc" lands at
// `local_root + "/riivolution/x/a.arc"`.
//
// RiiFS reports a file's size but no modification time, so a local copy of
// the same size is taken as current unless `force` is set. Local files the
// server no longer has are removed from a mirrored folder, so a folder
// patch never picks up a stale file. `keep` protects folders (save
// folders): one the card already has is left alone, one it lacks is copied
// once, so a save starts from the PC's and lives on the card after. The
// card remembers them (remember_saves), so a folder that ever held a pack's
// saves stays protected when another pack, or a newer version of the same
// one, copies the folder around it.
namespace riftwii::riifs {

struct LocalEntry {
    std::string name;
    bool is_directory = false;
};

// The local side, absolute paths ("sd:/riftwii/riifs/…" on the Wii).
class LocalStore {
public:
    virtual ~LocalStore() = default;
    virtual bool file_size(const std::string& path, std::uint64_t& size, bool& exists) = 0;
    // A folder that isn't there is true with `exists` false; false only for
    // one that is there but can't be read (the copy then fails).
    virtual bool list(const std::string& dir, std::vector<LocalEntry>& out, bool& exists) = 0;
    virtual bool make_dirs(const std::string& dir) = 0;       // with parents; fine when present
    virtual bool begin_file(const std::string& path) = 0;     // create or truncate
    virtual bool write(const std::uint8_t* data, std::size_t length) = 0;
    virtual bool end_file(bool keep) = 0;                     // close; delete when !keep
    virtual bool remove(const std::string& path) = 0;         // a file, or a folder and all it holds; true when absent
    // A small file's bytes; false when it is there but can't be read, or is
    // bigger than `cap`. One that isn't there is true with `exists` false.
    virtual bool read_file(const std::string& path, std::size_t cap, std::string& out, bool& exists) = 0;
    virtual bool append_file(const std::string& path, const std::string& text) = 0;  // created when missing
    // Bytes the card has room for; UINT64_MAX when it cannot say.
    virtual std::uint64_t free_bytes() { return UINT64_MAX; }
};

struct SyncItem {
    std::string path;          // absolute server path
    bool folder = false;
    bool recursive = true;     // folders: subfolders too
    std::string suffix;        // folders: only names ending in this (ASCII case-insensitive); empty = all
};

struct SyncStats {
    std::uint32_t checked = 0;     // files compared
    std::uint32_t copied = 0;
    std::uint64_t bytes = 0;       // copied bytes
    std::uint32_t removed = 0;     // local entries the server no longer has
    std::uint32_t missing = 0;     // items the server does not have
    std::uint32_t too_big = 0;     // files past SyncOptions::max_file_bytes
    std::uint32_t too_many = 0;    // files past SyncOptions::max_files
    std::uint32_t kept = 0;        // files and folders left alone for being the card's saves
};

struct SyncOptions {
    bool force = false;
    // Server folders copied only while the card lacks them, besides those
    // remember_saves noted.
    std::vector<std::string> keep;
    // For what the folders list (0: no limit): a file bigger than this, and
    // every file after this many, is left on the PC, and the card's copy of
    // it goes as if the PC didn't have it. The copy goes on.
    std::uint64_t max_file_bytes = 0;
    std::uint32_t max_files = 0;
    // After every file; `current` is its server path. Return false to stop.
    std::function<bool(const SyncStats&, const std::string& current)> progress;
    // After the listing of a folder (a server path) that has names the card
    // can't take (name_ok), with how many. Those files and folders are left
    // on the PC, as if it didn't have them; the copy goes on.
    std::function<void(const std::string& folder, std::size_t names)> left_out;
};

// The list of the folders under `local_root` that packs keep saves in, one
// server path a line: a file beside `local_root`, not in it, so no server
// path names it. Only RiftWii writes it.
std::string saves_list_path(const std::string& local_root);
constexpr std::size_t kMaxSavesList = 64 * 1024;  // bytes
// Adds the save folders of a launch (server paths) to that list, before
// anything is copied and also when the server can't be reached: the game
// saves on the card either way. A folder savegame_folder_allowed refuses
// holds no saves and is left out. False when the card couldn't take them.
bool remember_saves(LocalStore& local, const std::string& local_root, const std::vector<std::string>& folders,
                    std::string& error);

// Copies `items` from the server to `local_root`. `stats` is added to, never
// reset, so calls in a row add up.
bool sync(Client& client, LocalStore& local, const std::string& local_root, const std::vector<SyncItem>& items,
          const SyncOptions& options, SyncStats& stats, std::string& error);

// A network pack's controls: its layout file and the gestures it names, from
// the `gestures` folder beside it (docs/CONTROLLER_OVERRIDE.md). They're kept
// in a folder of their own, apart from the packs' patches and saves, each
// layout's set in a folder of its own (controls_set_folder): the layout as
// <local_root><set folder>/<kControlsLayoutName>, its gestures in the
// `gestures` folder beside that.
constexpr const char* kControlsLayoutName = "layout.txt";
// The folder a layout's set is kept in, one level under the server's
// controls folder: "/<the layout's file name>-<16 hex digits from its whole
// path, case ignored>", so no set is ever inside another, whatever the PC's
// folders become (CodeRabbit on GitHub, 17 Dec). False for a path outside
// the PC's shared folder.
bool controls_set_folder(const std::string& layout, std::string& folder);
struct ControlsRequest {
    std::string layout;    // server path: "/layouts/x/layout.txt"
    std::string gestures;  // server path of the folder beside it: "/layouts/x/gestures"
    std::uint32_t layout_cap = 0;   // bytes the loader takes; the PC's bigger file is refused
    std::uint32_t gesture_cap = 0;  // the same for each gesture
    std::uint32_t max_gestures = 0; // names past this many (different ones) are skipped, not asked for
    // The gesture names (without ".txt") the layout's text gives.
    std::function<std::vector<std::string>(const std::string& layout_text)> names;
};
struct ControlsResult {
    bool layout_missing = false;       // the PC no longer has the layout: nor does the card now
    std::vector<std::string> skipped;  // gestures named but not copied: not on the PC, too big, or a bad name
    std::uint32_t gestures = 0;        // gestures written
    std::uint64_t bytes = 0;           // bytes written, the layout's included
};
// Fetches the layout and the gestures it names into memory, then replaces
// that layout's set under `local_root` (a folder only controls are kept in)
// in one go, the layout written last. A PC that can't be read, a layout past
// its cap, no memory or a card without room changes nothing on the card; one
// that fails while writing leaves no layout, so a later launch never pairs a
// layout with part of its gestures.
bool copy_controls(Client& client, LocalStore& local, const std::string& local_root, const ControlsRequest& request,
                   ControlsResult& result, std::string& error);

}  // namespace riftwii::riifs
