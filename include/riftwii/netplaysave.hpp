// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// A Wii game's save, packed into one bundle for Wii netplay
// (docs/WIINETPLAY.md, section 6). Two consoles with different saves split
// as soon as the game reads them (New Super Mario Bros. Wii goes to the
// world map on one and to a new game's opening on the other), so the host
// sends the save its own game is about to use, and every guest plays on a
// throwaway copy of it, as GameCube netplay does with the host's memory
// card. A guest's own save is never written.
//
// The bundle holds one game's data folder (`/title/<type>/<id>/data` on
// the Wii): its subfolders and files, with paths relative to that folder.
// Its fingerprint (net_save_print) lets a console that already has the same
// save skip the transfer.
//
// Only the format lives here, so the host tests cover it: reading the save
// from the Wii or the SD card, sending it and writing it out are the
// launcher's (wii/hooks/wiinethook.cpp). A guest writes what a bundle names
// onto its SD card, so net_save_check refuses anything but plain names
// inside the save folder before a single file is written.
namespace riftwii {

// "RWSV", a version byte, flags (none yet), two bytes kept at zero, the
// entry count (4 bytes), then the entries in save order (net_save_before).
// An entry is its kind (a byte), its path (a length byte and the path), and
// for a file its size (4 bytes) and bytes. Words are most significant byte
// first.
constexpr std::uint32_t kNetSaveMagic = 0x52575356u;  // "RWSV"
constexpr std::uint8_t kNetSaveVersion = 1;
constexpr std::size_t kNetSaveHeaderBytes = 12;

enum class NetSaveKind : std::uint8_t {
    Folder = 1,
    File = 2,
};

// A name in a path: at most 12 bytes, the NAND's own limit. A path: at
// most 64 bytes, names joined by '/'.
constexpr std::size_t kNetSaveNameBytes = 12;
constexpr std::size_t kNetSavePathBytes = 64;
// Far beyond any game's save (Mario Kart Wii's is about 2.8 MB in one
// file), and small enough for the launcher to hold in MEM2.
constexpr std::size_t kNetSaveMaxEntries = 1024;
constexpr std::size_t kNetSaveMaxBytes = 16u * 1024 * 1024;

// True for a name the NAND could hold and an SD card can take: 1 to 12
// bytes, not "." or "..", printable ASCII without '/', '\\', ':', '*', '?',
// '"', '<', '>' or '|'.
bool net_save_name_ok(std::string_view name);
// True for a path of such names joined by single '/', with no '/' at
// either end, at most kNetSavePathBytes.
bool net_save_path_ok(std::string_view path);
// The save order: name by name, each compared by its bytes, a folder
// before what it holds ("a" < "a/b" < "a.x"). It is the order of a walk
// that lists each folder's names sorted, so both consoles pack the same
// save alike and get the same fingerprint.
bool net_save_before(std::string_view a, std::string_view b);

// Builds a bundle. Entries must come in save order; add() is false (and
// the bundle unchanged) for one that doesn't, for a bad path, for a file
// whose folder was not added first, or past the limits; `error` says why
// in plain words.
class NetSaveWriter {
public:
    NetSaveWriter();
    bool add_folder(std::string_view path, std::string& error);
    bool add_file(std::string_view path, const void* bytes, std::size_t size, std::string& error);
    std::size_t entries() const { return entries_; }
    // The finished bundle; the writer can't be added to afterwards.
    std::vector<std::uint8_t> finish();

private:
    bool add(NetSaveKind kind, std::string_view path, std::size_t size, std::string& error);

    std::vector<std::uint8_t> out_;
    std::string last_;
    NetSaveKind last_kind_ = NetSaveKind::Folder;
    std::size_t entries_ = 0;
};

// A save folder to pack, read through the console's own calls: the SD
// card or the Wii's NAND (wii/storage/netsavepack.cpp), or a test's files.
// Paths are relative to the save folder, "" for the folder itself.
class NetSaveSource {
public:
    virtual ~NetSaveSource() = default;
    struct Name {
        std::string name;
        bool folder = false;
    };
    // What `path` holds, in any order. A source leaves out what the game
    // can't see (FAT's hidden entries). False with `why` when it can't be
    // listed.
    virtual bool list(const std::string& path, std::vector<Name>& names, std::string& why) = 0;
    // A file's bytes. False with `why` when it can't be read.
    virtual bool read(const std::string& path, std::vector<std::uint8_t>& bytes, std::string& why) = 0;
};

// The whole save folder of `source`, packed in save order: each folder's
// names sorted by their bytes, a folder before what it holds. A name that
// no NAND could hold (net_save_name_ok) is left out, since the game could
// never have made it, and counted in `skipped` so the caller can log it.
// False with `why` when the folder can't be read or doesn't fit a bundle.
bool net_save_pack(NetSaveSource& source, std::vector<std::uint8_t>& bundle, unsigned& skipped, std::string& why);

// One entry, read back from a bundle; it points into the bundle.
struct NetSaveEntry {
    NetSaveKind kind = NetSaveKind::Folder;
    std::string_view path;
    const std::uint8_t* data = nullptr;  // a file's bytes
    std::uint32_t size = 0;
};

// The whole bundle checked before any of it is used: header, entry count,
// every path (net_save_path_ok), save order with no path twice, every file
// inside a folder listed before it, sizes within the bundle, and nothing
// after the last entry. False with `error` in plain words.
bool net_save_check(const std::uint8_t* bytes, std::size_t size, std::string& error);

// Walks a bundle that passed net_save_check: `at` starts at
// net_save_first(bytes) and moves past each entry read. False at `end`.
const std::uint8_t* net_save_first(const std::uint8_t* bytes);
bool net_save_read(const std::uint8_t*& at, const std::uint8_t* end, NetSaveEntry& entry);

// The bundle's fingerprint (FNV-1a over all of its bytes, as the pack
// check's net_pack_hash).
std::uint32_t net_save_print(const std::uint8_t* bytes, std::size_t size);
inline std::uint32_t net_save_print(const std::vector<std::uint8_t>& bundle) {
    return net_save_print(bundle.data(), bundle.size());
}

}  // namespace riftwii
