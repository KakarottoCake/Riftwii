// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "emunandmanage.hpp"

#include <gccore.h>
#include <malloc.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>

#include "log.hpp"
#include "nandpermissions.hpp"
#include "nanduse.hpp"
#include "sharednandfind.hpp"
#include "usbcatalog.hpp"
#include "usbnand.hpp"
#include "riftwii/bnr.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/emunand.hpp"
#include "riftwii/miidb.hpp"
#include "riftwii/nandchannel.hpp"
#include "riftwii/nandlist.hpp"
#include "riftwii/nandspace.hpp"
#include "riftwii/nandwrite.hpp"
#include "riftwii/sha1.hpp"
#include "riftwii/sharednand.hpp"
#include "riftwii/wadfile.hpp"

namespace riftwii::wii {
namespace {

constexpr std::size_t kChunk = 32 * 1024;
constexpr unsigned kMaxTitles = 1024;
constexpr unsigned kMaxFolders = 64;

struct NandSession {
    bool open = NandOpen() >= 0;
    NandPermissionSession permissions{"Emulated NAND manager"};
    ~NandSession() { if (open) NandClose(); }
};

struct CardRoot {
    std::string path;
    bool mounted = false;

    bool Open(const std::string& configured, std::string& error) {
        if (!emunand_root(configured, path)) {
            error = "the emulated NAND folder is not safe to use";
            return false;
        }
        if (shared_nand_on_usb(path)) {
            std::string writable;
            if (!mount_usb_nand_folder(path, writable, error)) return false;
            mounted = true;
            path = writable;
        }
        return true;
    }
    ~CardRoot() { if (mounted) unmount_usb_nand_folder(); }
};

// A path as IOS takes it; empty when it is too long.
struct NandPath {
    char text[64] ATTRIBUTE_ALIGN(32) = {};
    explicit NandPath(const std::string& path) {
        if (path.size() < sizeof(text)) std::memcpy(text, path.c_str(), path.size() + 1);
    }
};

struct Location {
    bool real = false;
    std::string path;
};

enum class Kind { Missing, File, Directory, Failed };

using Attributes = NandAttributes;

// IOS's "that is not a path (or a handle) of mine".
constexpr s32 kNandInvalid = -101;

// The Wii's memory, for write_nand_file and set_nand_attributes. A path too
// long for IOS is refused here as IOS would.
class WiiNand final : public NandFiles {
public:
    std::int32_t create_file(const std::string& path, const Attributes& attributes) override {
        const NandPath name(path);
        if (!name.text[0]) return kNandInvalid;
        return ISFS_CreateFile(name.text, attributes.flags, attributes.owner_perm, attributes.group_perm,
                               attributes.other_perm);
    }
    std::int32_t get_attributes(const std::string& path, Attributes& attributes) override {
        const NandPath name(path);
        if (!name.text[0]) return kNandInvalid;
        u32 owner = 0;
        u16 group = 0;
        const s32 result = ISFS_GetAttr(name.text, &owner, &group, &attributes.flags, &attributes.owner_perm,
                                        &attributes.group_perm, &attributes.other_perm);
        attributes.owner = owner;
        attributes.group = group;
        return result;
    }
    std::int32_t set_attributes(const std::string& path, const Attributes& attributes) override {
        const NandPath name(path);
        if (!name.text[0]) return kNandInvalid;
        return ISFS_SetAttr(name.text, attributes.owner, attributes.group, attributes.flags, attributes.owner_perm,
                            attributes.group_perm, attributes.other_perm);
    }
    std::int32_t open(const std::string& path, bool for_writing) override {
        const NandPath name(path);
        return name.text[0] ? ISFS_Open(name.text, for_writing ? ISFS_OPEN_WRITE : ISFS_OPEN_READ) : kNandInvalid;
    }
    std::int32_t read(std::int32_t file, void* data, std::uint32_t bytes) override { return ISFS_Read(file, data, bytes); }
    std::int32_t write(std::int32_t file, const void* data, std::uint32_t bytes) override {
        return ISFS_Write(file, data, bytes);
    }
    std::int32_t close(std::int32_t file) override { return ISFS_Close(file); }
    std::int32_t remove(const std::string& path) override {
        const NandPath name(path);
        return name.text[0] ? ISFS_Delete(name.text) : kNandInvalid;
    }
    std::int32_t rename(const std::string& from, const std::string& to) override {
        // Separate buffers for the two arguments of ISFS_Rename.
        const NandPath old_name(from);
        const NandPath new_name(to);
        return old_name.text[0] && new_name.text[0] ? ISFS_Rename(old_name.text, new_name.text) : kNandInvalid;
    }
};

// `why`, when given, gets the call IOS refused and its answer, for a Failed
// in the Wii's memory; it is left empty otherwise.
Kind inspect(const Location& location, std::uint64_t& size, std::string* why = nullptr) {
    size = 0;
    if (why) why->clear();
    if (!location.real) {
        struct stat info = {};
        if (lstat(location.path.c_str(), &info) != 0) return errno == ENOENT ? Kind::Missing : Kind::Failed;
        if (S_ISDIR(info.st_mode)) return Kind::Directory;
        if (!S_ISREG(info.st_mode) || info.st_size < 0) return Kind::Failed;
        size = static_cast<std::uint64_t>(info.st_size);
        return Kind::File;
    }
    const auto failed = [why](const std::string& reason) {
        if (why) *why = reason;
        return Kind::Failed;
    };
    const NandPath path(location.path);
    if (!path.text[0]) return failed(" (the path is too long for the Wii)");
    u32 count = 0;
    const s32 listed = ISFS_ReadDir(path.text, nullptr, &count);
    if (listed >= 0) return Kind::Directory;
    const s32 file = ISFS_Open(path.text, ISFS_OPEN_READ);
    if (file == kNandNotFound && listed == kNandNotFound) return Kind::Missing;
    if (file < 0) {
        // IOS lists no file (-101): the refusal is then the open's.
        if (listed != kNandInvalid && listed != kNandNotFound) return failed(nand_call_error("ISFS_ReadDir", listed));
        return failed(nand_call_error("ISFS_Open", file));
    }
    fstats stats ATTRIBUTE_ALIGN(32) = {};
    const s32 measured = ISFS_GetFileStats(file, &stats);
    const s32 closed = ISFS_Close(file);
    size = stats.file_length;
    if (measured < 0) return failed(nand_call_error("ISFS_GetFileStats", measured));
    if (closed < 0) return failed(nand_call_error("ISFS_Close", closed));
    return Kind::File;
}

std::int32_t read_directory(void* context, char* list, std::uint32_t* count) {
    u32 found = *count;
    const s32 result = ISFS_ReadDir(static_cast<NandPath*>(context)->text, list, &found);
    *count = found;
    return result;
}

void* allocate_list(std::size_t size) { return memalign(32, size); }

// `nand_error`, when given, gets IOS's answer for a folder in the Wii's
// memory (0 when it was not a refusal).
bool directory_names(const Location& location, std::vector<std::string>& names, s32* nand_error = nullptr) {
    names.clear();
    if (location.real) {
        NandPath path(location.path);
        std::uint32_t count = 0;
        std::int32_t error = 0;
        const bool listed = path.text[0] && list_nand_strict_with(read_directory, &path, allocate_list, std::free,
            names, count, error) == NandList::Ok;
        if (nand_error) *nand_error = error;
        return listed;
    }
    DIR* directory = opendir(location.path.c_str());
    if (!directory) return false;
    bool ok = true;
    errno = 0;
    while (const dirent* entry = readdir(directory)) {
        const std::string name = entry->d_name;
        if (name == "." || name == "..") continue;
        if (names.size() >= kEmuNandMaxNodes || !try_push_back(names, name)) {
            ok = false;
            break;
        }
        errno = 0;
    }
    if (errno != 0) ok = false;
    if (closedir(directory) != 0) ok = false;
    return ok;
}

Location child(const Location& root, const std::string& relative) {
    return {root.real, root.path + (relative.empty() ? "" : "/" + relative)};
}

struct Node {
    std::string relative;
    bool directory = false;
    std::uint64_t size = 0;
};

struct Tree {
    std::vector<Node> nodes;
    std::uint64_t bytes = 0;
};

// Finish the whole walk before deleting or writing anything. Names from a
// damaged card cannot escape the chosen root or become truncated ISFS paths.
bool scan_tree(const Location& root, const std::string& relative, unsigned depth,
               bool save, std::uint64_t title, Tree& tree, std::string& error) {
    const Location at = child(root, relative);
    std::uint64_t size = 0;
    std::string why;
    const Kind kind = inspect(at, size, &why);
    if (kind != Kind::Directory && kind != Kind::File) {
        error = "could not read " + at.path + why;
        return false;
    }
    const std::uint64_t file_limit = save ? kEmuNandMaxSaveFile : 512ULL * 1024 * 1024;
    const std::uint64_t total_limit = save ? kEmuNandMaxSaveBytes : 4ULL * 1024 * 1024 * 1024;
    if (depth > kEmuNandMaxDepth || tree.nodes.size() >= kEmuNandMaxNodes ||
        size > file_limit || size > total_limit - tree.bytes) {
        error = "the folder has too many files, too many subfolders or too much data";
        return false;
    }
    if (save) {
        std::string nand_path;
        if (!emunand_save_path(title, relative, nand_path)) {
            error = "a save filename cannot be used on the Wii";
            return false;
        }
    }
    tree.bytes += size;
    if (!try_push_back(tree.nodes, Node{relative, kind == Kind::Directory, size})) {
        error = "there is not enough memory to list the folder";
        return false;
    }
    if (kind == Kind::File) return true;
    std::vector<std::string> names;
    s32 listed = 0;
    if (!directory_names(at, names, &listed)) {
        error = "could not list " + at.path + (listed < 0 ? nand_call_error("ISFS_ReadDir", listed) : "");
        return false;
    }
    for (const std::string& name : names) {
        // The WAD installer keeps this marker alongside its contents.
        const bool marker = !save && name == ".riftwii-wad";
        if (!marker && !emunand_file_name(name)) {
            error = "the folder contains an unsafe filename";
            return false;
        }
        const std::string next = relative.empty() ? name : relative + "/" + name;
        if (!scan_tree(root, next, depth + 1, save, title, tree, error)) return false;
    }
    return true;
}

bool make_card_dirs(const std::string& path) {
    const std::size_t root = path.find(":/");
    if (root == std::string::npos) return false;
    for (std::size_t end = path.find('/', root + 2); ; end = path.find('/', end + 1)) {
        const std::string part = end == std::string::npos ? path : path.substr(0, end);
        std::uint64_t ignored = 0;
        const Kind kind = inspect({false, part}, ignored);
        if (kind != Kind::Directory && (kind != Kind::Missing || mkdir(part.c_str(), 0777) != 0)) return false;
        if (end == std::string::npos) return true;
    }
}

// `changed`, here and in the copies below, is set once something at the
// destination is, or may be, other than it was.
bool make_directory(const Location& location, const Attributes& attributes, bool& changed, std::string& error) {
    std::uint64_t ignored = 0;
    std::string why;
    const Kind kind = inspect(location, ignored, &why);
    WiiNand nand;
    const std::string what = "the folder " + location.path;
    if (kind == Kind::Directory) {
        if (!location.real) return true;
        // In the Wii's memory a folder already there (one a failed copy
        // left) must have the title's owner too, or is put right first.
        Attributes existing;
        const s32 read = nand.get_attributes(location.path, existing);
        if (read < 0) {
            error = "the owner of " + what + " could not be read" + nand_call_error("ISFS_GetAttr", read);
            return false;
        }
        Attributes wanted = existing;
        wanted.owner = attributes.owner;
        wanted.group = attributes.group;
        if (existing == wanted) return true;
        logf("Emulated NAND: %s has another owner; setting it back to the title's.\n", location.path.c_str());
        if (!set_nand_attributes(nand, location.path, what, existing, wanted, error)) return false;
        changed = true;
        return true;
    }
    if (kind != Kind::Missing) {
        error = kind == Kind::File ? "there is a file where " + what + " should be" : what + " could not be read" + why;
        return false;
    }
    if (!location.real) {
        changed = true;
        if (make_card_dirs(location.path)) return true;
        error = "could not create " + location.path;
        return false;
    }
    const NandPath path(location.path);
    const s32 made = path.text[0] ? ISFS_CreateDir(path.text, attributes.flags, attributes.owner_perm,
        attributes.group_perm, attributes.other_perm) : kNandInvalid;
    if (made < 0) {
        error = what + " could not be created" + nand_call_error("ISFS_CreateDir", made);
        return false;
    }
    Attributes created;
    const s32 read = nand.get_attributes(location.path, created);
    if (read < 0) error = "the owner of " + what + " could not be read" + nand_call_error("ISFS_GetAttr", read);
    else if (set_nand_attributes(nand, location.path, what, created, attributes, error)) {
        changed = true;
        return true;
    }
    // Not left behind with the wrong owner.
    const s32 removed = nand.remove(location.path);
    if (removed < 0) {
        changed = true;
        error += "; the new folder could not be removed" + nand_call_error("ISFS_Delete", removed);
    }
    return false;
}

bool remove_one(const Location& location, bool directory) {
    if (!location.real) return (directory ? rmdir(location.path.c_str()) : std::remove(location.path.c_str())) == 0;
    const NandPath path(location.path);
    return path.text[0] && ISFS_Delete(path.text) >= 0;
}

bool rename_on_card(const Location& from, const Location& to) {
    return std::rename(from.path.c_str(), to.path.c_str()) == 0;
}

bool unused_path(const Location& base, const std::string& suffix, Location& result) {
    for (unsigned index = 0; index < 10000; ++index) {
        result = {base.real, base.path + suffix + std::to_string(index)};
        std::uint64_t ignored = 0;
        const Kind kind = inspect(result, ignored);
        if (kind == Kind::Missing) return true;
        if (kind == Kind::Failed) return false;
    }
    return false;
}

// A temporary file on the card, in the folder its copy goes to, with a
// twelve-byte name and no overwrite.
bool temporary_path(const Location& root, const std::string& destination, Location& result) {
    for (unsigned index = 0; index < 10000; ++index) {
        char name[13];
        std::snprintf(name, sizeof(name), "rw%06u.tmp", index);
        result = child(root, name);
        if (result.path == destination) continue;
        std::uint64_t ignored = 0;
        const Kind kind = inspect(result, ignored);
        if (kind == Kind::Missing) return true;
        if (kind == Kind::Failed) return false;
    }
    return false;
}

// Where a file for the Wii's memory is written first. IOS moves a file only
// to a folder where it keeps its name, and such a move takes the place of
// the file there in one step: so the copy waits in RiftWii's own folder in
// /tmp under its final name. What a copy cut short left there goes first.
constexpr const char* kNandStaging = "/tmp/riftwii";
constexpr s32 kNandExists = -105;

bool nand_staging_path(const Location& to, Location& result, std::string& error) {
    const Location folder{true, kNandStaging};
    const std::string what = "the Wii's folder for temporary files, " + folder.path + ",";
    const NandPath path(folder.path);
    const s32 made = ISFS_CreateDir(path.text, 0, 3, 3, 3);
    if (made < 0 && made != kNandExists) {
        error = what + " could not be created" + nand_call_error("ISFS_CreateDir", made);
        return false;
    }
    std::vector<std::string> left;
    s32 listed = 0;
    if (!directory_names(folder, left, &listed)) {
        error = what + " could not be listed" + (listed < 0 ? nand_call_error("ISFS_ReadDir", listed) : "");
        return false;
    }
    WiiNand nand;
    for (const std::string& name : left) {
        const s32 removed = nand.remove(child(folder, name).path);
        if (removed < 0) {
            error = what + " could not be emptied of " + name + nand_call_error("ISFS_Delete", removed);
            return false;
        }
    }
    result = child(folder, to.path.substr(to.path.find_last_of('/') + 1));
    if (result.path.size() < sizeof(NandPath::text)) return true;
    error = "the path " + result.path + " is too long for the Wii";
    return false;
}

// Before anything is backed up or changed in the Wii's memory: whether IOS
// lets RiftWii give new files the attributes they will need. Which user IOS
// runs RiftWii as depends on how it was started, and the answer on that. The
// log has the facts either way. Each set of attributes is tried once.
// `failure` becomes Refused only when IOS refused the attributes themselves;
// a test file that can't be made, read or removed is another reason.
bool wii_takes_files(const std::vector<Attributes>& wanted, EmuNandFailure& failure, std::string& error) {
    failure = EmuNandFailure::Unchanged;
    for (auto at = wanted.begin(); at != wanted.end(); ++at) {
        if (std::find(wanted.begin(), at, *at) != at) continue;
        Location temp;
        if (!nand_staging_path({true, "/rwowner.tmp"}, temp, error)) return false;
        WiiNand nand;
        NandOwnerTrial trial;
        const bool ok = try_nand_owner(nand, temp.path, *at, trial, error);
        if (ok || trial.asked) logf("Emulated NAND: %s.\n", describe_nand_owner_trial(trial).c_str());
        if (ok) continue;
        if (trial.asked && trial.result < 0) failure = EmuNandFailure::Refused;
        error += "; nothing was changed";
        return false;
    }
    return true;
}

// Gives `temp` its final name on the card. The file there is moved aside
// first, to `old`, which the caller deletes.
bool publish_temp(const Location& temp, const Location& to, const Location& temp_root,
                  Kind existing, Location& old, bool log_restore_failure) {
    if (existing != Kind::Missing && existing != Kind::File) return false;
    if (existing == Kind::Missing) return rename_on_card(temp, to);
    if (!temporary_path(temp_root, to.path, old) || !rename_on_card(to, old)) return false;
    if (rename_on_card(temp, to)) return true;
    if (!rename_on_card(old, to) && log_restore_failure) {
        logf("Emulated NAND: the old file could not be put back; it remains at %s.\n", old.path.c_str());
    }
    return false;
}

bool read_card_file(void* context, void* data, std::uint32_t bytes) {
    return std::fread(data, 1, bytes, static_cast<FILE*>(context)) == bytes;
}

// A file from the card into the Wii's memory (write_nand_file has the
// steps). Every call is inside the caller's NandSession: once the new file
// is the title's, RiftWii writes and reads it only by that session's
// opened permission check.
bool copy_file_to_wii(const Location& from, const Location& to, std::uint64_t size,
                      const Attributes& attributes, u8* buffer, bool& changed, std::string& error) {
    Location temp;
    if (!nand_staging_path(to, temp, error)) return false;
    FILE* input = std::fopen(from.path.c_str(), "rb");
    if (!input) {
        error = "could not open " + from.path;
        return false;
    }
    NandFileWrite file;
    file.temporary = temp.path;
    file.destination = to.path;
    file.wanted = attributes;
    file.size = size;
    file.read_source = read_card_file;
    file.source = input;
    file.buffer = buffer;
    file.buffer_bytes = kChunk;
    WiiNand nand;
    const bool ok = write_nand_file(nand, file, changed, error);
    std::fclose(input);  // only read from: what it says changes nothing
    return ok;
}

// Both endpoints are already bounded by the manifest. Copy in small aligned
// pieces, close successfully, then publish with rename. Never delete the old
// file to make room for the new one: on the card it is moved aside (a rename
// there does not overwrite), in the Wii's memory the rename replaces it, so
// the final name always has a whole file.
bool copy_file(const Location& from, const Location& to, std::uint64_t size,
               const Location& temp_root, const Attributes& inherited, bool& changed, std::string& error) {
    std::uint64_t current_size = 0;
    std::string why;
    if (inspect(from, current_size, &why) != Kind::File || current_size != size) {
        error = "the source file changed or could not be read: " + from.path + why;
        return false;
    }
    const Kind destination_kind = inspect(to, current_size, &why);
    if (destination_kind != Kind::Missing && destination_kind != Kind::File) {
        error = destination_kind == Kind::Directory ? "there is a folder where the file " + to.path + " should be"
                                                    : "the destination file could not be read: " + to.path + why;
        return false;
    }
    Attributes attributes = inherited;
    if (to.real && destination_kind == Kind::File) {
        const s32 read = WiiNand().get_attributes(to.path, attributes);
        if (read < 0) {
            error = "could not read the permissions of " + to.path + nand_call_error("ISFS_GetAttr", read);
            return false;
        }
    }
    using Buffer = std::unique_ptr<u8, decltype(&std::free)>;
    Buffer buffer(static_cast<u8*>(memalign(32, kChunk)), &std::free);
    if (!buffer) {
        error = "there is not enough memory to copy a file";
        return false;
    }
    if (to.real) return copy_file_to_wii(from, to, size, attributes, buffer.get(), changed, error);
    Location temp;
    if (!temporary_path(temp_root, to.path, temp)) {
        error = "there is no unused temporary filename";
        return false;
    }
    const NandPath source_path(from.path);
    const s32 input_nand = from.real ? ISFS_Open(source_path.text, ISFS_OPEN_READ) : -1;
    FILE* input_card = from.real ? nullptr : std::fopen(from.path.c_str(), "rb");
    FILE* output = nullptr;
    if (from.real ? input_nand >= 0 : input_card != nullptr) output = std::fopen(temp.path.c_str(), "wb");
    const bool created = output != nullptr;
    bool ok = created;
    std::uint64_t done = 0;
    while (ok && done < size) {
        const u32 bytes = static_cast<u32>(std::min<std::uint64_t>(kChunk, size - done));
        ok = from.real ? ISFS_Read(input_nand, buffer.get(), bytes) == static_cast<s32>(bytes)
                       : std::fread(buffer.get(), 1, bytes, input_card) == bytes;
        if (ok) ok = std::fwrite(buffer.get(), 1, bytes, output) == bytes;
        done += bytes;
    }
    if (input_nand >= 0 && ISFS_Close(input_nand) < 0) ok = false;
    if (input_card && std::fclose(input_card) != 0) ok = false;
    if (output && std::fclose(output) != 0) ok = false;

    Location old;
    if (ok) changed = true;
    if (!ok || !publish_temp(temp, to, temp_root, destination_kind, old, true)) {
        if (created) remove_one(temp, false);
        error = "could not finish copying " + from.path + " to " + to.path;
        return false;
    }
    if (destination_kind == Kind::File && !remove_one(old, false)) {
        error = "the copy finished, but an old temporary file could not be removed: " + old.path;
        return false;
    }
    return true;
}

bool copy_tree(const Location& from, const Location& to, const Tree& tree,
               const Attributes& attributes, bool& changed, std::string& error) {
    for (const Node& node : tree.nodes) {
        const Location destination = child(to, node.relative);
        if (node.directory) {
            if (!make_directory(destination, attributes, changed, error)) return false;
        } else if (!copy_file(child(from, node.relative), destination, node.size, to, attributes, changed, error)) {
            return false;
        }
    }
    return true;
}

// Whether the Wii's memory has room for `incoming` over `previous`, with a
// megabyte left for the Wii itself. Asked before the first file changes: a
// memory that fills up halfway leaves a mix of both saves.
bool room_on_wii(const Tree& incoming, const Tree& previous, std::string& error) {
    NandSpaceNeed need;
    need.folder();  // kNandStaging
    for (const Node& node : incoming.nodes) {
        const auto old = std::find_if(previous.nodes.begin(), previous.nodes.end(),
            [&](const Node& entry) { return entry.relative == node.relative; });
        const bool there = old != previous.nodes.end();
        if (node.directory) {
            if (!there) need.folder();
        } else if (there) {
            need.file_over(node.size, old->size);
        } else {
            need.file(node.size);
        }
    }
    u32 words[7] ATTRIBUTE_ALIGN(32) = {};
    NandSpace free;
    const s32 asked = ISFS_GetStats(words);
    if (asked < 0 || !nand_space(words, free)) {
        error = "the free space in the Wii's memory could not be read" +
                (asked < 0 ? nand_call_error("ISFS_GetStats", asked) : " (IOS's numbers make no sense)") +
                ", so nothing was changed";
        return false;
    }
    logf("Emulated NAND: the save needs %d clusters and %d entries of the Wii's memory at most; %u and %u are free.\n",
         static_cast<int>(need.clusters()), static_cast<int>(need.entries()), static_cast<unsigned>(free.clusters),
         static_cast<unsigned>(free.entries));
    constexpr std::uint32_t kSpareClusters = 64, kSpareEntries = 8;
    if (need.fits(free, kSpareClusters, kSpareEntries)) return true;
    error = "the Wii's memory has too little free space for this save, so nothing was changed";
    return false;
}

bool delete_tree(const Location& root, const Tree& tree, std::string& error) {
    for (auto node = tree.nodes.rbegin(); node != tree.nodes.rend(); ++node) {
        const Location at = child(root, node->relative);
        if (!remove_one(at, node->directory)) {
            error = "could not delete " + at.path + "; some files may already have been removed";
            return false;
        }
    }
    return true;
}

bool backup_tree(const Location& source, const Tree& tree, const std::string& base, std::string& error) {
    Location backup;
    bool changed = false;  // the backup's own folder: not what the request changes
    if (!unused_path({false, base}, ".bak", backup) ||
        !copy_tree(source, backup, tree, Attributes{}, changed, error)) {
        if (error.empty()) error = "could not create a backup";
        return false;
    }
    logf("Emulated NAND: kept a backup of %s at %s.\n", source.path.c_str(), backup.path.c_str());
    return true;
}

bool backup_file(const Location& source, std::uint64_t size, const std::string& base, std::string& error) {
    Location backup;
    if (!unused_path({false, base}, ".bak", backup)) {
        error = "could not choose a backup filename";
        return false;
    }
    const Location parent{false, backup.path.substr(0, backup.path.find_last_of('/'))};
    bool changed = false;  // the backup itself: not what the request changes
    if (!make_card_dirs(parent.path) || !copy_file(source, backup, size, parent, Attributes{}, changed, error)) return false;
    logf("Emulated NAND: kept a backup of %s at %s.\n", source.path.c_str(), backup.path.c_str());
    return true;
}

bool read_small(const Location& source, std::size_t limit, std::vector<std::uint8_t>& bytes) {
    std::uint64_t size = 0;
    if (inspect(source, size) != Kind::File || size > limit || !try_resize(bytes, static_cast<std::size_t>(size))) return false;
    if (!source.real) {
        FILE* file = std::fopen(source.path.c_str(), "rb");
        if (!file) return false;
        const bool ok = std::fread(bytes.data(), 1, bytes.size(), file) == bytes.size();
        return std::fclose(file) == 0 && ok;
    }
    const NandPath path(source.path);
    const s32 file = ISFS_Open(path.text, ISFS_OPEN_READ);
    if (file < 0) return false;
    void* buffer = memalign(32, (static_cast<std::size_t>(size) + 31) & ~std::size_t(31));
    const bool ok = buffer && ISFS_Read(file, buffer, static_cast<u32>(size)) == static_cast<s32>(size);
    if (ok) std::memcpy(bytes.data(), buffer, bytes.size());
    std::free(buffer);
    return ISFS_Close(file) >= 0 && ok;
}

// True when the card file reads back whole with `size` bytes and the SHA-1
// the title's TMD names: only then is a shared content already in the
// destination used instead of a fresh copy.
bool card_file_matches(const std::string& path, std::uint64_t size, const Sha1Digest& expected) {
    std::uint64_t listed_size = 0;
    if (inspect({false, path}, listed_size) != Kind::File || listed_size != size) return false;
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return false;
    std::unique_ptr<std::uint8_t[]> buffer(new (std::nothrow) std::uint8_t[kChunk]);
    Sha1 hash;
    std::uint64_t read_total = 0;
    bool ok = buffer != nullptr;
    while (ok && read_total < size) {
        const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(kChunk, size - read_total));
        ok = std::fread(buffer.get(), 1, want, file) == want;
        if (ok) hash.update(buffer.get(), want);
        read_total += want;
    }
    const bool closed = std::fclose(file) == 0;
    return ok && closed && hash.finish() == expected;
}

// Installation is checked through ES again at write time. The ownership of
// a newly created data folder comes from this Wii's uid.sys, never the card.
bool real_title_attributes(std::uint64_t title, Attributes& attributes, std::string& error) {
    error = "this title is not installed on the Wii, or its save permissions could not be read";
    u32 size = 0;
    if (!emunand_manageable_title(title) || ES_GetStoredTMDSize(title, &size) < 0 || size < 0x1E4 || size > 0x10000) return false;
    void* buffer = memalign(32, (size + 31) & ~31u);
    if (!buffer) return false;
    TmdContents tmd;
    std::string why;
    const bool installed = ES_GetStoredTMD(title, static_cast<signed_blob*>(buffer), size) >= 0 &&
        parse_tmd_contents(static_cast<const u8*>(buffer), size, tmd, why) && tmd.title_id == title;
    const auto* tmd_bytes = static_cast<const u8*>(buffer);
    const u16 group = installed ? (static_cast<u16>(tmd_bytes[0x198]) << 8) | tmd_bytes[0x199] : 0;
    std::free(buffer);
    if (!installed) return false;
    // The owner always comes from this Wii's uid.sys, never from a folder
    // already there: one left by a failed import could have another.
    std::vector<std::uint8_t> uids;
    if (!read_small({true, "/sys/uid.sys"}, 12 * 8192, uids) || uids.size() % 12 != 0) return false;
    u32 owner = 0;
    for (std::size_t at = 0; at < uids.size() && owner == 0; at += 12) {
        std::uint64_t entry = 0;
        for (unsigned i = 0; i < 8; ++i) entry = (entry << 8) | uids[at + i];
        if (entry != title) continue;
        for (unsigned i = 8; i < 12; ++i) owner = (owner << 8) | uids[at + i];
    }
    if (owner < 0x1000) return false;
    EmuNandTitlePaths paths;
    emunand_title_paths(title, paths);
    Attributes existing;
    WiiNand nand;
    if (nand.get_attributes(paths.data, existing) >= 0) {
        // The folder's own permissions, the title's owner and group: the
        // copy puts the folder right first when they differ.
        attributes = existing;
    } else {
        attributes = {};
    }
    attributes.owner = owner;
    attributes.group = group;
    return true;
}

std::string title_name(const Location& root, std::uint64_t title) {
    const std::string code = emunand_title_code(title);
    // The game-name list keys disc games by their 6-char ID (RSBE01): a
    // save's 4-char code finds its game there too.
    const TitleTable* names = LoadedTitles();
    if (names == nullptr) {
        // Not read yet (the manager opened before anything else asked for
        // a name): one lookup reads the list, as the game pages do.
        std::string ignored;
        GameTitleListed(code, ignored);
        names = LoadedTitles();
    }
    const std::string* listed = names ? names->find_code(code) : nullptr;
    if (listed && !listed->empty()) return *listed + " (" + code + ")";
    // Disc saves and add-on data have no channel banner. Avoid opening a
    // TMD and content file for every save in a large copied NAND.
    const std::uint32_t type = title >> 32;
    if (type == 0x00010000 || type == 0x00010005) return code;

    EmuNandTitlePaths paths;
    if (!emunand_title_paths(title, paths)) return code;
    std::vector<std::uint8_t> bytes;
    TmdContents tmd;
    std::string why;
    if (read_small(child(root, paths.title.substr(1) + "/content/title.tmd"), 0x10000, bytes) &&
        parse_tmd_contents(bytes.data(), bytes.size(), tmd, why) && tmd.title_id == title) {
        const TmdContent* banner = tmd_content_by_index(tmd, 0);
        if (banner) {
            const Location content = child(root, nand_content_path(title, banner->id).substr(1));
            std::uint8_t head[0x700] ATTRIBUTE_ALIGN(32);
            std::size_t got = 0;
            if (content.real) {
                const NandPath path(content.path);
                const s32 file = ISFS_Open(path.text, ISFS_OPEN_READ);
                if (file >= 0) {
                    const s32 read = ISFS_Read(file, head, sizeof(head));
                    if (read > 0) got = static_cast<std::size_t>(read);
                    ISFS_Close(file);
                }
            } else if (FILE* file = std::fopen(content.path.c_str(), "rb")) {
                got = std::fread(head, 1, sizeof(head), file);
                std::fclose(file);
            }
            std::array<std::string, kBnrLanguages> names;
            if (parse_banner_names(head, got, names)) {
                if (!names[1].empty()) return names[1];  // English, as the channel reader's fallback.
                for (const std::string& name : names) if (!name.empty()) return name;
            }
        }
    }
    return code;
}

bool read_mii_db(const Location& file, std::vector<std::uint8_t>& db, bool& missing, std::string& error);

// `failure` says, when it returns false, how far it came.
bool perform(const std::string& root, EmuNandAction action, std::uint64_t title, EmuNandFailure& failure,
             std::string& error) {
    failure = EmuNandFailure::Unchanged;
    EmuNandTitlePaths paths;
    const bool title_action = action == EmuNandAction::DeleteTitle || action == EmuNandAction::DeleteSave ||
        action == EmuNandAction::SaveToEmulated || action == EmuNandAction::SaveToWii;
    if (title_action && !emunand_title_paths(title, paths)) {
        error = "system titles and unknown title types cannot be changed";
        return false;
    }
    if (action == EmuNandAction::DeleteTitle || action == EmuNandAction::DeleteSave) {
        if (emunand_delete_protected(title)) {
            error = "system titles cannot be deleted";
            return false;
        }
        const Location source{false, root + (action == EmuNandAction::DeleteTitle ? paths.title : paths.data)};
        if (action == EmuNandAction::DeleteTitle) {
            // An earlier delete that removed the title but not its ticket:
            // with the title folder surely gone, the ticket file goes now.
            std::uint64_t ignored = 0;
            const Location ticket{false, root + paths.ticket};
            if (inspect(source, ignored) == Kind::Missing && inspect(ticket, ignored) == Kind::File) {
                if (remove_one(ticket, false)) return true;
                failure = EmuNandFailure::Started;
                error = "the title's ticket could not be removed";
                return false;
            }
        }
        Tree tree;
        if (!scan_tree(source, "", 0, action == EmuNandAction::DeleteSave, title, tree, error)) return false;
        // Check the ticket before deleting the title, so a directory posing
        // as a ticket cannot trigger recursive deletion outside the title.
        const Location ticket{false, root + paths.ticket};
        std::uint64_t size = 0;
        const Kind ticket_kind = inspect(ticket, size);
        if (action == EmuNandAction::DeleteTitle && ticket_kind != Kind::File && ticket_kind != Kind::Missing) {
            error = "the title's ticket could not be read";
            return false;
        }
        failure = EmuNandFailure::Started;
        if (!delete_tree(source, tree, error)) return false;
        if (action == EmuNandAction::DeleteTitle && ticket_kind == Kind::File && !remove_one(ticket, false)) {
            error = "the title was deleted, but its ticket could not be removed";
            return false;
        }
        return true;
    }
    if (action == EmuNandAction::SaveToEmulated || action == EmuNandAction::SaveToWii) {
        const bool into_wii = action == EmuNandAction::SaveToWii;
        const Location source{!into_wii, (into_wii ? root : "") + paths.data};
        const Location destination{into_wii, (into_wii ? "" : root) + paths.data};
        Attributes attributes;
        if (into_wii && !real_title_attributes(title, attributes, error)) return false;
        error.clear();
        Tree incoming;
        if (!scan_tree(source, "", 0, true, title, incoming, error) || incoming.nodes.empty() || !incoming.nodes[0].directory) {
            if (error.empty()) error = "the source is not a save folder";
            return false;
        }
        if (into_wii) {
            // RiftWii's clone marker is bookkeeping, not part of the game's
            // save. A folder containing only that marker is no save to import.
            incoming.nodes.erase(std::remove_if(incoming.nodes.begin(), incoming.nodes.end(), [](const Node& node) {
                return node.relative == "riftwii.cln";
            }), incoming.nodes.end());
        }
        const bool has_save = std::any_of(incoming.nodes.begin(), incoming.nodes.end(), [](const Node& node) {
            return !node.directory;
        });
        if (!has_save) {
            error = "the source folder contains no save files";
            return false;
        }
        std::uint64_t ignored = 0;
        std::string why;
        const Kind existing = inspect(destination, ignored, &why);
        Tree previous;
        if (existing == Kind::Directory) {
            if (!scan_tree(destination, "", 0, true, title, previous, error)) return false;
            // The save being replaced is backed up to the card (FAT) whichever
            // way it goes: two of its names the card can't tell apart would
            // leave a backup missing one file. Refused before anything changes.
            for (std::size_t i = 0; i < previous.nodes.size(); ++i) {
                for (std::size_t j = i + 1; j < previous.nodes.size(); ++j) {
                    const std::string& a = previous.nodes[i].relative;
                    const std::string& b = previous.nodes[j].relative;
                    if (a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
                            return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
                        })) {
                        error = "the save being replaced has two names the SD card can't tell apart, so it can't be backed up";
                        return false;
                    }
                }
            }
        } else if (existing != Kind::Missing) {
            error = existing == Kind::File ? "there is a file where the destination save folder should be"
                                           : "the destination save folder could not be read" + why;
            return false;
        }
        // FAT (the card) ignores case: SAVE.BIN and save.bin are one file
        // there. The Wii's own memory doesn't.
        const auto same_name = [&](const std::string& a, const std::string& b) {
            if (destination.real) return a == b;
            return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
                return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
            });
        };
        // Two incoming names that would be one file on the card: refused
        // before anything is written.
        for (std::size_t i = 0; i < incoming.nodes.size(); ++i) {
            for (std::size_t j = i + 1; j < incoming.nodes.size(); ++j) {
                if (same_name(incoming.nodes[i].relative, incoming.nodes[j].relative)) {
                    error = "the save has two names the SD card can't tell apart";
                    return false;
                }
            }
        }
        // Fail before changing files if the two saves disagree about whether
        // a path is a file or a folder.
        for (const Node& old : previous.nodes) {
            const auto match = std::find_if(incoming.nodes.begin(), incoming.nodes.end(), [&](const Node& node) {
                return same_name(old.relative, node.relative);
            });
            if (match != incoming.nodes.end() && match->directory != old.directory) {
                error = "the saves use the same name for a file and a folder";
                return false;
            }
        }
        if (into_wii) {
            if (!room_on_wii(incoming, previous, error)) return false;
            // A file already there keeps its attributes; a new one gets the
            // title's. A folder counts only when make_directory will create
            // it or give it another owner: a copy that changes no owner must
            // not be refused for one.
            std::vector<Attributes> wanted;
            for (const Node& node : incoming.nodes) {
                Attributes needed = attributes;
                const std::string path = child(destination, node.relative).path;
                const bool there = std::any_of(previous.nodes.begin(), previous.nodes.end(),
                    [&](const Node& old) { return old.relative == node.relative; });
                const s32 read = there ? WiiNand().get_attributes(path, needed) : 0;
                if (read < 0) {
                    error = "could not read the permissions of " + path + nand_call_error("ISFS_GetAttr", read);
                    return false;
                }
                if (node.directory) {
                    if (there && needed.owner == attributes.owner && needed.group == attributes.group) continue;
                    needed = attributes;
                }
                if (std::find(wanted.begin(), wanted.end(), needed) != wanted.end()) continue;
                if (!try_push_back(wanted, needed)) {
                    error = "there is not enough memory to check the save's owners";
                    return false;
                }
            }
            if (!wii_takes_files(wanted, failure, error)) return false;
        }
        if (existing == Kind::Directory &&
            !backup_tree(destination, previous, root + "/riftwii-backups/" + emunand_title_text(title) +
                (into_wii ? "/wii-save" : "/emulated-save"), error)) return false;
        bool changed = false;
        if (!copy_tree(source, destination, incoming, attributes, changed, error)) {
            if (changed) failure = EmuNandFailure::Started;
            return false;
        }
        failure = EmuNandFailure::Started;
        // A save is a complete folder, not a merge. Remove old-only entries
        // only after all incoming files are published and a backup is safe.
        for (auto old = previous.nodes.rbegin(); old != previous.nodes.rend(); ++old) {
            const bool kept = std::any_of(incoming.nodes.begin(), incoming.nodes.end(), [&](const Node& node) {
                return same_name(old->relative, node.relative);
            });
            if (kept) continue;
            const Location left = child(destination, old->relative);
            const s32 removed = left.real ? WiiNand().remove(left.path) : remove_one(left, old->directory) ? 0 : -1;
            if (removed < 0) {
                error = "the save was copied, but the old " + left.path + " could not be removed" +
                        (left.real ? nand_call_error("ISFS_Delete", removed) : "");
                return false;
            }
        }
        return true;
    }
    if (action == EmuNandAction::MiisToEmulated || action == EmuNandAction::MiisToWii) {
        const bool into_wii = action == EmuNandAction::MiisToWii;
        const Location source{!into_wii, (into_wii ? root : "") + kEmuNandMiis};
        const Location destination{into_wii, (into_wii ? "" : root) + kEmuNandMiis};
        std::uint64_t size = 0;
        if (inspect(source, size) != Kind::File || size == 0 || size > 1024 * 1024) {
            error = "the source Mii database is empty, too large or could not be read";
            return false;
        }
        if (into_wii) {
            // The Wii only takes a whole database: one whose own check does
            // not match would cost it every Mii.
            std::vector<std::uint8_t> db;
            bool missing = false;
            if (!read_mii_db(source, db, missing, error)) return false;
        }
        std::uint64_t old_size = 0;
        std::string why;
        const Kind existing = inspect(destination, old_size, &why);
        Attributes attributes;
        if (existing == Kind::File) {
            // This is a byte-for-byte database transfer. Match this Wii's
            // existing database length before accepting an imported copy.
            if (into_wii && size != old_size) {
                error = "the imported Mii database has a different size from the Wii's database";
                return false;
            }
            if (old_size > 1024 * 1024) {
                error = "the old Mii database is too large to back up";
                return false;
            }
            const s32 read = into_wii ? WiiNand().get_attributes(destination.path, attributes) : 0;
            if (read < 0) {
                error = "the Wii's Mii file permissions could not be read" + nand_call_error("ISFS_GetAttr", read);
                return false;
            }
            if (into_wii && !wii_takes_files({attributes}, failure, error)) return false;
            if (!backup_file(destination, old_size, root + kEmuNandMiis + (into_wii ? ".wii" : ""), error)) return false;
        } else if (existing != Kind::Missing || into_wii) {
            error = "the destination Mii database could not be read" + why;
            return false;
        }
        const Location parent{into_wii, destination.path.substr(0, destination.path.find_last_of('/'))};
        if (!into_wii && !make_card_dirs(parent.path)) {
            error = "the Mii folder could not be created";
            return false;
        }
        bool changed = false;
        const bool copied = copy_file(source, destination, size, parent, attributes, changed, error);
        if (changed) failure = EmuNandFailure::Started;
        return copied;
    }
    if (action == EmuNandAction::RemoveSettings) {
        // Back up both files before removing either one. These are the only
        // system-title files the manager can change, and only on the card.
        std::vector<Location> files;
        for (const char* relative : {kEmuNandSysconf, kEmuNandSettings}) {
            const Location file{false, root + relative};
            std::uint64_t size = 0;
            const Kind kind = inspect(file, size);
            if (kind == Kind::Missing) continue;
            if (kind != Kind::File || size > 1024 * 1024 || !backup_file(file, size, file.path, error)) {
                if (error.empty()) error = "the settings file could not be backed up";
                return false;
            }
            files.push_back(file);
        }
        if (files.empty()) {
            error = "the emulated NAND has no settings files";
            return false;
        }
        failure = EmuNandFailure::Started;
        for (const Location& file : files) {
            if (!remove_one(file, false)) {
                error = "a settings file could not be removed; the backup was kept";
                return false;
            }
        }
        return true;
    }
    error = "the requested action is unknown";
    return false;
}

// Writes `bytes` as `to` on a card: a temporary file in `temp_root`, then
// renamed over the old one, as copy_file publishes.
bool write_card_file(const Location& to, const std::vector<std::uint8_t>& bytes, const Location& temp_root,
                     std::string& error) {
    Location temp;
    if (!temporary_path(temp_root, to.path, temp)) {
        error = "there is no unused temporary filename";
        return false;
    }
    FILE* file = std::fopen(temp.path.c_str(), "wb");
    bool ok = file != nullptr;
    if (ok && !bytes.empty()) ok = std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
    if (file && std::fclose(file) != 0) ok = false;
    std::uint64_t ignored = 0;
    const Kind existing = ok ? inspect(to, ignored) : Kind::Failed;
    Location old;
    if (!ok || !publish_temp(temp, to, temp_root, existing, old, false)) {
        if (file) remove_one(temp, false);
        error = "could not write " + to.path;
        return false;
    }
    if (existing == Kind::File) remove_one(old, false);
    return true;
}

// A shared content the title needs: its file in the source, and the name
// it takes in the destination (new, or one there already with its hash).
struct SharedCopy {
    std::string from;
    std::string name;
    std::uint64_t size = 0;
    bool present = false;  // the destination has it already
};

bool read_content_map(const std::string& root, std::vector<SharedContent>& map, std::string& error) {
    map.clear();
    std::vector<std::uint8_t> bytes;
    const Location file{false, root + "/shared1/content.map"};
    std::uint64_t size = 0;
    const Kind kind = inspect(file, size);
    if (kind == Kind::Missing) return true;
    if (kind != Kind::File || !read_small(file, 1u << 20, bytes) || bytes.size() % 28 != 0) {
        error = "the shared-content list in " + root + " is damaged or could not be read";
        return false;
    }
    map = parse_content_map(bytes.data(), bytes.size());
    if (map.size() * 28 != bytes.size()) {
        error = "the shared-content list in " + root + " is damaged";
        return false;
    }
    return true;
}

bool copy_title(const std::string& from, const std::string& to, std::uint64_t title, bool& already_there,
                std::string& error) {
    EmuNandTitlePaths paths;
    if (!emunand_title_paths(title, paths)) {
        error = "system titles and unknown title types cannot be copied";
        return false;
    }
    // Everything is read and checked first; nothing is written until then.
    std::vector<std::uint8_t> tmd_bytes;
    TmdContents tmd;
    std::string why;
    if (!read_small({false, from + paths.title + "/content/title.tmd"}, 0x10000, tmd_bytes) ||
        !parse_tmd_contents(tmd_bytes.data(), tmd_bytes.size(), tmd, why) || tmd.title_id != title) {
        error = "the title's TMD is missing or damaged, so its program can't be copied";
        return false;
    }
    const Location destination{false, to + paths.title};
    std::uint64_t size = 0;
    const Kind there = inspect(destination, size);
    if (there == Kind::Directory || there == Kind::File) {
        already_there = true;
        error = "the title is already in the destination; delete it there first to copy it again";
        return false;
    }
    if (there != Kind::Missing) {
        error = "the destination could not be read";
        return false;
    }
    Tree tree;
    if (!scan_tree({false, from + paths.title}, "", 0, false, title, tree, error)) return false;
    const Location ticket{false, from + paths.ticket};
    std::uint64_t ticket_size = 0;
    if (inspect(ticket, ticket_size) != Kind::File || ticket_size == 0 || ticket_size > 0x10000) {
        error = "the title's ticket is missing, so the copy could not start";
        return false;
    }
    std::vector<SharedContent> from_map, to_map;
    std::vector<SharedCopy> shared;
    bool map_changed = false;
    for (const TmdContent& content : tmd.contents) {
        if ((content.type & 0x8000) == 0) continue;
        if (from_map.empty() && !read_content_map(from, from_map, error)) return false;
        if (shared.empty() && to_map.empty() && !read_content_map(to, to_map, error)) return false;
        SharedCopy copy;
        const SharedContent* known = find_shared_content(to_map, content.sha1);
        if (known) {
            // Listed there: used as it is only when its file reads back whole.
            copy.name = known->name;
            copy.present = card_file_matches(to + "/shared1/" + copy.name + ".app", content.size, content.sha1);
        }
        if (!copy.present) {
            const SharedContent* source = find_shared_content(from_map, content.sha1);
            if (!source) {
                error = "a shared content the title uses is missing from the source";
                return false;
            }
            copy.from = from + "/shared1/" + source->name + ".app";
            if (inspect({false, copy.from}, copy.size) != Kind::File || copy.size != content.size) {
                error = "a shared content the title uses could not be read";
                return false;
            }
        }
        if (!known) {
            copy.name = next_shared_name(to_map);
            if (copy.name.size() != 8 || !try_push_back(to_map, SharedContent{copy.name, content.sha1})) {
                error = "the destination has too many shared contents";
                return false;
            }
            map_changed = true;
        }
        if (!try_push_back(shared, copy)) {
            error = "there is not enough memory to list the shared contents";
            return false;
        }
    }
    // ES lets a title use its save folder by this list's entry for it.
    const Location uid{false, to + "/sys/uid.sys"};
    std::vector<std::uint8_t> uid_bytes;
    const Kind uid_kind = inspect(uid, size);
    if (uid_kind == Kind::File && !read_small(uid, 12 * 8192, uid_bytes)) {
        error = "the destination's title ownership list could not be read";
        return false;
    }
    if (uid_kind != Kind::File && uid_kind != Kind::Missing) {
        error = "the destination's title ownership list could not be read";
        return false;
    }
    if (!add_wad_title_uid(uid_bytes, title, error)) return false;

    // The folders as they are mounted here: the caller's lines name them.
    logf("Emulated NAND: copying %s: %u files and folders, %llu bytes, %u shared content(s).\n",
         emunand_title_text(title).c_str(), static_cast<unsigned>(tree.nodes.size()),
         static_cast<unsigned long long>(tree.bytes), static_cast<unsigned>(shared.size()));
    // The title's own folder first, then what makes it usable. Cut short,
    // the half-copied title is taken out again; a shared content copied
    // before that stays unused, harmless, until the list names it.
    bool changed = false;  // what fails here is taken out again
    if (!copy_tree({false, from + paths.title}, destination, tree, Attributes{}, changed, error)) {
        std::string ignored_error;
        Tree partial;
        if (scan_tree(destination, "", 0, false, title, partial, ignored_error)) delete_tree(destination, partial, ignored_error);
        return false;
    }
    const Location ticket_copy{false, to + paths.ticket};
    std::uint64_t ignored_size = 0;
    const bool ticket_was_there = inspect(ticket_copy, ignored_size) == Kind::File;
    bool ticket_copied = false;
    // Best effort: a drive taken out keeps what was written to it.
    const auto undo = [&](const std::string& why_failed) {
        error = why_failed;
        std::string ignored_error;
        delete_tree(destination, tree, ignored_error);
        if (ticket_copied && !ticket_was_there) remove_one(ticket_copy, false);
        return false;
    };
    const std::string ticket_dir = ticket_copy.path.substr(0, ticket_copy.path.find_last_of('/'));
    if (!make_card_dirs(ticket_dir) ||
        !copy_file(ticket, ticket_copy, ticket_size, {false, ticket_dir}, Attributes{}, changed, error))
        return undo(error.empty() ? "the ticket could not be copied" : error);
    ticket_copied = true;
    if (!shared.empty() && !make_card_dirs(to + "/shared1")) return undo("the shared-content folder could not be made");
    for (const SharedCopy& copy : shared) {
        if (copy.present) continue;
        if (!copy_file({false, copy.from}, {false, to + "/shared1/" + copy.name + ".app"}, copy.size,
                       {false, to + "/shared1"}, Attributes{}, changed, error))
            return undo(error);
    }
    if (map_changed) {
        const std::vector<std::uint8_t> encoded = serialize_content_map(to_map);
        if (encoded.size() != to_map.size() * 28 ||
            !write_card_file({false, to + "/shared1/content.map"}, encoded, {false, to + "/shared1"}, error))
            return undo(error.empty() ? "the shared-content list could not be written" : error);
    }
    if (!make_card_dirs(to + "/sys") || !write_card_file(uid, uid_bytes, {false, to + "/sys"}, error))
        return undo(error.empty() ? "the title ownership list could not be written" : error);
    return true;
}

}  // namespace

std::string emunand_copy_destination(const std::string& folder) {
    std::string checked;
    if (!emunand_root(folder, checked)) return std::string();
    // The folder Home lists channels from when it is on the SD card, else
    // sd:/nands/01.
    const SharedNandLookup channels = look_up_channel_nand();
    // Settings that couldn't be read name an unknown folder: no copy.
    if (channels.unread) {
        logf("Emulated NAND: no copy offered for this title: %s couldn't be read (%s), so the folder Home lists "
             "channels from isn't known; the next try may work.\n",
             channels.from.c_str(), channels.error.c_str());
        return std::string();
    }
    const bool channels_on_sd = channels.usable && channels.folder.compare(0, 4, "sd:/") == 0;
    const std::string sd_channels = channels_on_sd ? channels.folder : std::string(kSdSharedNand);
    if (shared_nand_on_usb(checked)) return sd_channels;
    if (checked.compare(0, 4, "sd:/") != 0) return std::string();
    // Another folder on the card (WiiFlow's nands/default, one a PC tool
    // filled): into that folder. That one itself: to the USB drive.
    return checked != sd_channels ? sd_channels : std::string(kUsbSharedNand);
}

bool emunand_manager_copy_title(const std::string& from, const std::string& to, std::uint64_t title,
                                bool& already_there, std::string& error) {
    error.clear();
    already_there = false;
    logf("Emulated NAND: asked to copy title %s from %s to %s.\n", emunand_title_text(title).c_str(), from.c_str(),
         to.c_str());
    std::string from_root, to_root;
    bool ok = emunand_root(from, from_root) && emunand_root(to, to_root) && from_root != to_root;
    if (!ok) error = "the two emulated NAND folders are not safe to use";
    // One drive's partition is mounted for writing at a time: the other
    // folder has to be on the SD card, which always is.
    if (ok && shared_nand_on_usb(from_root) && shared_nand_on_usb(to_root)) {
        error = "both folders are on the USB drive; copy through the SD card";
        ok = false;
    }
    CardRoot source;
    CardRoot target;
    if (ok) ok = source.Open(from_root, error) && target.Open(to_root, error);
    if (ok) ok = copy_title(source.path, target.path, title, already_there, error);
    if (ok) logf("Emulated NAND: copied title %s to %s; the original stays in %s.\n", emunand_title_text(title).c_str(),
                 to.c_str(), from.c_str());
    else logf("Emulated NAND: could not copy title %s because %s.\n", emunand_title_text(title).c_str(), error.c_str());
    return ok;
}

std::vector<std::string> emunand_manager_folders() {
    std::vector<std::string> folders;
    // `check`: look that the folder is there first (the default places are
    // offered whether or not the card or drive has one). The /nands loop
    // has just seen its folders on its own mount, and a second mount here
    // would unmount the drive under it when it closed.
    const auto add = [&](const std::string& candidate, bool check) {
        std::string checked;
        if (folders.size() >= kMaxFolders || !emunand_root(candidate, checked) ||
            std::find(folders.begin(), folders.end(), checked) != folders.end()) return;
        if (check) {
            CardRoot root;
            std::string error;
            std::uint64_t ignored = 0;
            if (!root.Open(checked, error) || inspect({false, root.path}, ignored) != Kind::Directory) return;
        }
        try_push_back(folders, checked);
    };
    add(look_up_shared_nand("").folder, true);
    add(look_up_channel_nand().folder, true);
    add(kSdSharedNand, true);
    add(kUsbSharedNand, true);
    for (const char* drive : {"sd:", "usb:"}) {
        CardRoot mounted;
        std::string error;
        if (!mounted.Open(std::string(drive) + "/nands", error)) continue;
        std::vector<std::string> names;
        if (!directory_names({false, mounted.path}, names)) continue;
        for (const std::string& name : names) {
            std::string checked;
            if (!emunand_root(std::string(drive) + "/nands/" + name, checked)) continue;
            std::uint64_t ignored = 0;
            if (inspect({false, mounted.path + "/" + name}, ignored) == Kind::Directory)
                add(std::string(drive) + "/nands/" + name, false);
        }
    }
    // A per-game folder can be outside /nands: the settings file the launch
    // lookup uses names it.
    // Collected first, checked after the file is closed: checking a USB
    // folder mounts its partition again, which would pull the drive out
    // from under the settings file still open on it.
    std::vector<std::string> per_game;
    for (const char* config : {"sd:/apps/usbloader_gx/GXGameSettings.cfg", "usb:/apps/usbloader_gx/GXGameSettings.cfg"}) {
        std::string error;
        read_settings_lines(config, [&](const std::string& line) {
            // As the launch reads it (shared_nand_game_line): a UTF-8 BOM
            // and leading blanks before "game:" are allowed.
            const char* at = line.c_str();
            if (std::strncmp(at, "\xEF\xBB\xBF", 3) == 0) at += 3;
            while (*at == ' ' || *at == '\t') ++at;
            if (std::strncmp(at, "game:", 5) != 0 || std::strlen(at) < 11) return false;
            std::string path;
            std::string checked;
            // Many games share a folder: each folder counts once, compared
            // as emunand_root writes it (no trailing or doubled slashes).
            if (shared_nand_game_line(line, std::string(at + 5, 6), path) && emunand_root(path, checked) &&
                per_game.size() < kMaxFolders && std::find(per_game.begin(), per_game.end(), checked) == per_game.end())
                try_push_back(per_game, checked);
            return false;
        }, error);
    }
    for (const std::string& path : per_game) add(path, true);
    return folders;
}

bool emunand_manager_list(const std::string& folder, std::vector<EmuNandTitle>& titles,
                          bool& sysconf, bool& settings, std::string& error) {
    titles.clear();
    error.clear();
    sysconf = settings = false;
    CardRoot root;
    if (!root.Open(folder, error)) return false;
    std::uint64_t ignored = 0;
    if (inspect({false, root.path}, ignored) != Kind::Directory) {
        error = "the emulated NAND folder is missing or could not be read";
        return false;
    }
    sysconf = inspect({false, root.path + kEmuNandSysconf}, ignored) == Kind::File;
    settings = inspect({false, root.path + kEmuNandSettings}, ignored) == Kind::File;
    std::vector<std::string> types;
    const Kind title_kind = inspect({false, root.path + "/title"}, ignored);
    if (title_kind != Kind::Missing && (title_kind != Kind::Directory || !directory_names({false, root.path + "/title"}, types))) {
        error = "the emulated NAND's title folder could not be read";
        return false;
    }
    for (const std::string& type : types) {
        std::uint64_t type_id = 0;
        if (type.size() != 8 || !emunand_parse_title(type + "00000001", type_id) ||
            !emunand_manageable_title(type_id)) continue;
        std::vector<std::string> names;
        if (!directory_names({false, root.path + "/title/" + type}, names)) continue;
        for (const std::string& name : names) {
            std::uint64_t title = 0;
            if (!emunand_parse_title(type + "-" + name, title) || !emunand_manageable_title(title)) continue;
            EmuNandTitlePaths paths;
            emunand_title_paths(title, paths);
            if (inspect({false, root.path + paths.title}, ignored) != Kind::Directory) continue;
            if (titles.size() >= kMaxTitles || !try_push_back(titles, EmuNandTitle{title, {}, true, false})) {
                error = "there are too many titles, or not enough memory to list them";
                return false;
            }
        }
    }
    // Tickets with no title folder: what a cut-short delete leaves.
    std::vector<std::string> ticket_types;
    if (inspect({false, root.path + "/ticket"}, ignored) == Kind::Directory)
        directory_names({false, root.path + "/ticket"}, ticket_types);
    for (const std::string& type : ticket_types) {
        std::uint64_t type_id = 0;
        if (type.size() != 8 || !emunand_parse_title(type + "00000001", type_id) ||
            !emunand_manageable_title(type_id)) continue;
        std::vector<std::string> names;
        if (!directory_names({false, root.path + "/ticket/" + type}, names)) continue;
        for (const std::string& name : names) {
            std::uint64_t title = 0;
            if (name.size() != 12 || name.compare(8, 4, ".tik") != 0 ||
                !emunand_parse_title(type + "-" + name.substr(0, 8), title) || !emunand_manageable_title(title)) continue;
            const bool listed = std::any_of(titles.begin(), titles.end(), [&](const EmuNandTitle& entry) { return entry.id == title; });
            EmuNandTitlePaths paths;
            emunand_title_paths(title, paths);
            if (listed || inspect({false, root.path + paths.ticket}, ignored) != Kind::File) continue;
            EmuNandTitle entry{title, {}, false, false};
            entry.ticket_only = true;
            if (titles.size() >= kMaxTitles || !try_push_back(titles, entry)) {
                error = "there are too many titles, or not enough memory to list them";
                return false;
            }
        }
    }
    NandSession nand;
    u32 count = 0;
    // The Wii's own titles only add the copy-to and copy-from choices: the
    // emulated NAND is still worth showing without them, but the log says
    // why those choices are missing.
    if (!nand.open || ES_GetNumTitles(&count) < 0 || count > kMaxTitles) {
        logf("Emulated NAND: the Wii's own titles could not be listed, so saves can't be copied to or from it now.\n");
    } else {
        u64* ids = static_cast<u64*>(memalign(32, (count * sizeof(u64) + 31) & ~std::size_t(31)));
        const bool listed = ids && ES_GetTitles(ids, count) >= 0;
        if (!listed)
            logf("Emulated NAND: the Wii's own titles could not be listed, so saves can't be copied to or from it now.\n");
        if (listed) {
            for (u32 index = 0; index < count; ++index) {
                if (!emunand_manageable_title(ids[index])) continue;
                auto found = std::find_if(titles.begin(), titles.end(), [&](const EmuNandTitle& entry) { return entry.id == ids[index]; });
                if (found != titles.end()) found->real = true;
                else if (titles.size() < kMaxTitles && !try_push_back(titles,
                    EmuNandTitle{ids[index], {}, false, true})) {
                    std::free(ids);
                    error = "there is not enough memory to list the Wii's titles";
                    return false;
                }
            }
        }
        std::free(ids);
    }
    for (EmuNandTitle& title : titles) {
        title.name = emunand_title_code(title.id);
        if (title.emulated || title.ticket_only) {
            title.name = title_name({false, root.path}, title.id);
        }
        if (title.real && nand.open && title.name == emunand_title_code(title.id)) {
            title.name = title_name({true, ""}, title.id);
        }
    }
    std::sort(titles.begin(), titles.end(), [](const EmuNandTitle& a, const EmuNandTitle& b) { return a.id < b.id; });
    return true;
}

namespace {

// A Mii database as the manager reads it: whole, at most kMiiDbMaxSize.
bool read_mii_db(const Location& file, std::vector<std::uint8_t>& db, bool& missing, std::string& error) {
    std::uint64_t size = 0;
    const Kind kind = inspect(file, size);
    missing = kind == Kind::Missing;
    db.clear();
    if (missing) return true;
    if (kind != Kind::File || !read_small(file, kMiiDbMaxSize, db)) {
        error = std::string(file.real ? "the Wii's" : "the emulated NAND's") + " Mii database could not be read";
        return false;
    }
    if (!mii_db_valid(db, error)) {
        error = std::string(file.real ? "the Wii's" : "the emulated NAND's") + " Mii database: " + error;
        return false;
    }
    return true;
}

// A new emulated database: the Wii's, every Mii taken out (the Mii Parade's
// part after them stays as the Wii had it).
bool empty_mii_db(const std::vector<std::uint8_t>& wii, std::vector<std::uint8_t>& db, std::string& error) {
    db = wii;
    for (const MiiEntry& mii : mii_db_list(wii)) {
        if (!mii_db_remove(db, mii.slot, error)) return false;
    }
    return true;
}

// Writes a changed database over `to`, the old one backed up first. To the
// Wii it goes by a file on the card, copied with the Wii's file's own
// permissions, as Miis to Wii copies the whole database.
bool write_mii_db(const std::string& root, const Location& to, bool existed, const std::vector<std::uint8_t>& db,
                  EmuNandFailure& failure, std::string& error) {
    failure = EmuNandFailure::Unchanged;
    std::uint64_t old_size = 0;
    std::string why;
    if (existed && inspect(to, old_size, &why) != Kind::File) {
        error = "the old Mii database could not be read" + why;
        return false;
    }
    Attributes attributes;
    if (to.real) {
        if (db.size() != old_size) {
            error = "the changed Mii database has a different size from the Wii's";
            return false;
        }
        const s32 read = WiiNand().get_attributes(to.path, attributes);
        if (read < 0) {
            error = "the Wii's Mii file permissions could not be read" + nand_call_error("ISFS_GetAttr", read);
            return false;
        }
        if (!wii_takes_files({attributes}, failure, error)) return false;
    }
    const std::string card_name = root + kEmuNandMiis;
    const std::string parent = card_name.substr(0, card_name.find_last_of('/'));
    if (!make_card_dirs(parent)) {
        error = "the Mii folder could not be created";
        return false;
    }
    if (existed && !backup_file(to, old_size, card_name + (to.real ? ".wii" : ""), error)) return false;
    if (!to.real) {
        failure = EmuNandFailure::Started;
        return write_card_file(to, db, {false, parent}, error);
    }
    const Location staged{false, card_name + ".new"};
    if (!write_card_file(staged, db, {false, parent}, error)) return false;
    const Location wii_parent{true, to.path.substr(0, to.path.find_last_of('/'))};
    bool changed = false;
    const bool copied = copy_file(staged, to, db.size(), wii_parent, attributes, changed, error);
    if (changed) failure = EmuNandFailure::Started;
    remove_one(staged, false);
    return copied;
}

}  // namespace

bool emunand_manager_read_miis(const std::string& folder, std::vector<std::uint8_t>& wii,
                               std::vector<std::uint8_t>& emulated, std::string& error) {
    error.clear();
    CardRoot root;
    NandSession nand;
    if (!root.Open(folder, error)) return false;
    if (!nand.open) {
        error = "the Wii's internal storage could not be opened";
        return false;
    }
    bool wii_missing = false, emulated_missing = false;
    if (!read_mii_db({true, kEmuNandMiis}, wii, wii_missing, error)) return false;
    if (wii_missing) {
        error = "the Wii has no Mii database";
        return false;
    }
    return read_mii_db({false, root.path + kEmuNandMiis}, emulated, emulated_missing, error);
}

bool emunand_manager_change_mii(const std::string& folder, MiiChange change, std::size_t slot, std::string& error,
                                EmuNandFailure* failure) {
    error.clear();
    EmuNandFailure how = EmuNandFailure::Unchanged;
    const char* description = change == MiiChange::CopyToEmulated ? "copy a Mii from the Wii to the emulated NAND"
                            : change == MiiChange::CopyToWii      ? "copy a Mii from the emulated NAND to the Wii"
                                                                  : "remove a Mii from the emulated NAND";
    logf("Emulated NAND: asked to %s in %s (slot %u).\n", description, folder.c_str(), static_cast<unsigned>(slot));
    CardRoot root;
    NandSession nand;
    bool ok = root.Open(folder, error);
    if (ok && !nand.open) {
        error = "the Wii's internal storage could not be opened";
        ok = false;
    }
    std::vector<std::uint8_t> wii, emulated;
    bool wii_missing = false, emulated_missing = false;
    const Location wii_file{true, kEmuNandMiis};
    const Location emulated_file{false, root.path + kEmuNandMiis};
    if (ok) ok = read_mii_db(wii_file, wii, wii_missing, error) && read_mii_db(emulated_file, emulated, emulated_missing, error);
    if (ok && wii_missing) {
        error = "the Wii has no Mii database";
        ok = false;
    }
    if (ok && emulated_missing && change == MiiChange::CopyToEmulated) ok = empty_mii_db(wii, emulated, error);
    if (ok && emulated_missing && change != MiiChange::CopyToEmulated) {
        error = "the emulated NAND has no Mii database";
        ok = false;
    }
    std::size_t placed = 0;
    std::string name;
    if (ok) {
        const std::vector<std::uint8_t>& from = change == MiiChange::CopyToWii ? emulated : wii;
        for (const MiiEntry& mii : mii_db_list(change == MiiChange::CopyToEmulated ? wii : emulated))
            if (mii.slot == slot) name = mii.name;
        if (change == MiiChange::CopyToEmulated) ok = mii_db_copy(from, slot, emulated, placed, error);
        else if (change == MiiChange::CopyToWii) ok = mii_db_copy(from, slot, wii, placed, error);
        else ok = mii_db_remove(emulated, slot, error);
    }
    if (ok) {
        ok = change == MiiChange::CopyToWii ? write_mii_db(root.path, wii_file, true, wii, how, error)
                                            : write_mii_db(root.path, emulated_file, !emulated_missing, emulated, how, error);
    }
    if (ok) logf("Emulated NAND: finished the request to %s: \"%s\"%s.\n", description, name.c_str(),
                 change == MiiChange::RemoveFromEmulated ? "" : (" in slot " + std::to_string(placed)).c_str());
    else logf("Emulated NAND: could not %s because %s.\n", description, error.c_str());
    if (failure) *failure = how;
    return ok;
}

bool emunand_manager_action(const std::string& folder, EmuNandAction action,
                            std::uint64_t title, std::string& error, EmuNandFailure* failure) {
    error.clear();
    EmuNandFailure how = EmuNandFailure::Unchanged;
    const char* description = "unknown action";
    switch (action) {
        case EmuNandAction::DeleteTitle: description = "delete the emulated title and ticket"; break;
        case EmuNandAction::DeleteSave: description = "delete the emulated save"; break;
        case EmuNandAction::SaveToEmulated: description = "copy the Wii's save to the emulated NAND"; break;
        case EmuNandAction::SaveToWii: description = "copy the emulated save to the Wii"; break;
        case EmuNandAction::MiisToEmulated: description = "copy the Wii's Miis to the emulated NAND"; break;
        case EmuNandAction::MiisToWii: description = "copy the emulated Miis to the Wii"; break;
        case EmuNandAction::RemoveSettings: description = "remove the emulated Wii settings"; break;
    }
    // The Miis and the settings belong to no one title.
    if (title != 0) logf("Emulated NAND: asked to %s in %s for title %s.\n", description, folder.c_str(), emunand_title_text(title).c_str());
    else logf("Emulated NAND: asked to %s in %s.\n", description, folder.c_str());
    CardRoot root;
    NandSession nand;
    bool ok = root.Open(folder, error);
    if (ok && !nand.open && (action == EmuNandAction::SaveToWii || action == EmuNandAction::SaveToEmulated ||
        action == EmuNandAction::MiisToWii || action == EmuNandAction::MiisToEmulated)) {
        error = "the Wii's internal storage could not be opened";
        ok = false;
    }
    if (ok) ok = perform(root.path, action, title, how, error);
    if (ok) logf("Emulated NAND: finished the request to %s.\n", description);
    else logf("Emulated NAND: could not %s because %s.\n", description, error.c_str());
    if (failure) *failure = how;
    return ok;
}

}  // namespace riftwii::wii
