// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netsavepack.hpp"

#include <dirent.h>
#include <fat.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <cstdio>
#include <utility>

#include "d2xsave.hpp"
#include "log.hpp"
#include "nandpermissions.hpp"
#include "nanduse.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/netplaysave.hpp"

namespace riftwii::wii {
namespace {

std::string join(const std::string& root, const std::string& path) {
    return path.empty() ? root : root + "/" + path;
}

class SdSource : public NetSaveSource {
public:
    explicit SdSource(std::string root) : root_(std::move(root)) {}

    bool list(const std::string& path, std::vector<Name>& names, std::string& why) override {
        names.clear();
        const std::string folder = join(root_, path);
        DIR* d = opendir(folder.c_str());
        if (d == nullptr) {
            // No save folder yet is no save; a folder inside one that can't
            // be opened is a problem, and so is any other error (a card that
            // didn't answer), which must not send an empty save.
            if (path.empty() && (errno == ENOENT || errno == ENOTDIR)) return true;
            why = folder + " could not be opened";
            return false;
        }
        bool ok = true;
        for (;;) {
            errno = 0;
            const dirent* e = readdir(d);
            if (e == nullptr) {
                // The folder's end, or a read that failed partway: only the
                // end is the whole list.
                if (errno != 0 && errno != ENOENT) {
                    why = folder + " could not be read to its end";
                    ok = false;
                }
                break;
            }
            const std::string n = e->d_name;
            if (n == "." || n == "..") continue;
            const std::string full = folder + "/" + n;
            const int attributes = FAT_getAttr(full.c_str());
            if (attributes >= 0 && (static_cast<unsigned>(attributes) & ATTR_HIDDEN) != 0) continue;
            struct stat st = {};
            if (stat(full.c_str(), &st) != 0) {
                why = full + " could not be read";
                ok = false;
                break;
            }
            if (!try_push_back(names, Name{n, S_ISDIR(st.st_mode)})) {
                why = "no room in memory to list " + folder;
                ok = false;
                break;
            }
        }
        closedir(d);
        return ok;
    }

    bool read(const std::string& path, std::vector<std::uint8_t>& bytes, std::string& why) override {
        bytes.clear();
        const std::string file = join(root_, path);
        FILE* f = std::fopen(file.c_str(), "rb");
        if (f == nullptr) {
            why = file + " could not be opened";
            return false;
        }
        std::uint8_t chunk[2048];
        bool ok = true;
        for (;;) {
            const std::size_t got = std::fread(chunk, 1, sizeof(chunk), f);
            if (got == 0) break;
            if (bytes.size() + got > kNetSaveMaxBytes) {
                why = file + " is larger than netplay can send";
                ok = false;
                break;
            }
            if (!try_append(bytes, chunk, chunk + got)) {
                why = "no room in memory for " + file;
                ok = false;
                break;
            }
        }
        if (ok && std::ferror(f) != 0) {
            why = file + " could not be read";
            ok = false;
        }
        std::fclose(f);
        return ok;
    }

private:
    std::string root_;
};

class NandSource : public NetSaveSource {
public:
    NandSource(std::string root, bool permissions_open) : root_(std::move(root)), permissions_(permissions_open) {}

    bool list(const std::string& path, std::vector<Name>& names, std::string& why) override {
        names.clear();
        const std::string folder = join(root_, path);
        std::vector<std::string> found;
        std::uint32_t count = 0;
        // The save's own folder strictly: only "not found" is no save, so a
        // refusal can't send an empty one. Inside it, a name that can't be
        // listed is a file (reading it then says if it's something else).
        std::int32_t refusal = 0;
        const NandList listed = path.empty() ? ListNandSaveFolderStrict(folder, found, count, refusal)
                                             : ListNandSaveFolder(folder, found, count);
        if (listed == NandList::NotThere && path.empty()) return true;  // no save on the Wii
        if (listed == NandList::Failed) {
            why = folder + " could not be listed (error " + std::to_string(refusal) + ")";
            return false;
        }
        if (listed != NandList::Ok) return refused(folder, listed, count, why);
        // A NAND list doesn't say which names are folders: one that can be
        // listed is (an empty folder too), a file can't.
        std::vector<std::string> inner;
        for (std::string& n : found) {
            const std::string full = folder + "/" + n;
            std::uint32_t inner_count = 0;
            const NandList kind = ListNandSaveFolder(full, inner, inner_count);
            if (kind != NandList::Ok && kind != NandList::NotThere) return refused(full, kind, inner_count, why);
            if (!try_push_back(names, Name{std::move(n), kind == NandList::Ok})) {
                why = "no room in memory to list " + folder;
                return false;
            }
        }
        return true;
    }

    bool read(const std::string& path, std::vector<std::uint8_t>& bytes, std::string& why) override {
        return ReadNandSaveFile(join(root_, path), bytes, permissions_, why);
    }

private:
    static bool refused(const std::string& folder, NandList listed, std::uint32_t count, std::string& why) {
        if (listed == NandList::NoRoom) {
            why = "no room in memory to list " + folder;
        } else if (listed == NandList::Damaged) {
            logf("Netplay save: %s lists a damaged folder (count %u)\n", folder.c_str(), static_cast<unsigned>(count));
            why = folder + " lists a damaged folder";
        } else {
            why = folder + " could not be listed";
        }
        return false;
    }

    std::string root_;
    bool permissions_;
};

void log_packed(const char* from, const std::string& where, const std::vector<std::uint8_t>& bundle) {
    logf("Netplay save: packed %s (%s): %u bytes, fingerprint %08x\n", from, where.c_str(),
         static_cast<unsigned>(bundle.size()), static_cast<unsigned>(net_save_print(bundle)));
}

bool is_dir(const std::string& path) {
    struct stat st = {};
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool exists(const std::string& path) {
    struct stat st = {};
    return stat(path.c_str(), &st) == 0;
}

// mkdir -p, from the first folder after "sd:/".
bool make_dirs(const std::string& path) {
    const std::size_t root = path.find(":/");
    if (root == std::string::npos) return false;
    for (std::size_t at = path.find('/', root + 2);; at = path.find('/', at + 1)) {
        const std::string part = at == std::string::npos ? path : path.substr(0, at);
        if (!is_dir(part) && mkdir(part.c_str(), 0777) != 0 && !is_dir(part)) return false;
        if (at == std::string::npos) return true;
    }
}

// Removes `path` and all it holds, hidden entries too. False when
// something is still there afterwards.
bool remove_tree(const std::string& path) {
    if (DIR* d = opendir(path.c_str())) {
        std::vector<std::string> names;
        while (dirent* e = readdir(d)) {
            const std::string n = e->d_name;
            if (n != "." && n != ".." && !try_push_back(names, n)) break;
        }
        closedir(d);
        for (const std::string& n : names) {
            const std::string child = path + "/" + n;
            if (is_dir(child)) remove_tree(child);
            else unlink(child.c_str());
        }
        rmdir(path.c_str());
    } else {
        unlink(path.c_str());
    }
    return !exists(path);
}

bool write_whole(const std::string& path, const std::uint8_t* data, std::size_t size) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) return false;
    const bool wrote = size == 0 || std::fwrite(data, 1, size, f) == size;
    const bool closed = std::fclose(f) == 0;
    return wrote && closed;
}

}  // namespace

bool PackSdSave(const std::string& data_dir, std::vector<std::uint8_t>& bundle, std::string& why) {
    SdSource source(data_dir);
    if (!net_save_pack(source, bundle, why)) return false;
    log_packed("the save on the SD card", data_dir, bundle);
    return true;
}

bool PackNandSave(std::uint64_t title_id, std::vector<std::uint8_t>& bundle, std::string& why) {
    if (NandOpen() < 0) {
        why = "the Wii's save could not be read (ISFS)";
        return false;
    }
    char root[48];
    std::snprintf(root, sizeof(root), "/title/%08x/%08x/data", static_cast<unsigned>(title_id >> 32),
                  static_cast<unsigned>(title_id & 0xFFFFFFFFu));
    NandPermissionSession permissions("Netplay save");
    NandSource source(root, permissions.IsOpen());
    if (!net_save_pack(source, bundle, why)) return false;
    log_packed("the Wii's own save", root, bundle);
    return true;
}

std::string NetplaySaveFolder(const std::string& game_id) {
    if (game_id.size() != 6) return std::string();
    for (const char c : game_id)
        if (!std::isalnum(static_cast<unsigned char>(c))) return std::string();
    return "sd:/riftwii/netplay/save/" + game_id;
}

namespace {

// The bundle's folders and files into `data_dir`, which is there. In a
// folder just emptied, anything already there is another name that only
// differs by case; in a save folder being filled again, a file there is
// overwritten (a copy cut short holds only files of the same save).
bool write_entries(const std::uint8_t* bundle, std::size_t size, const std::string& data_dir, bool emptied,
                   unsigned& files, std::string& why) {
    const std::uint8_t* at = net_save_first(bundle);
    const std::uint8_t* end = bundle + size;
    NetSaveEntry entry;
    files = 0;
    while (net_save_read(at, end, entry)) {
        const std::string target = data_dir + "/" + std::string(entry.path);
        if (emptied && exists(target)) {
            why = "the host's save has two names that differ only in upper and lower case (" +
                  std::string(entry.path) + "), which an SD card can't keep apart";
            return false;
        }
        if (entry.kind == NetSaveKind::Folder) {
            if (!exists(target) && mkdir(target.c_str(), 0777) != 0) {
                why = "the folder " + target + " could not be made";
                return false;
            }
            continue;
        }
        if (!write_whole(target, entry.data, entry.size)) {
            why = "the file " + target + " could not be written (is the SD card full?)";
            return false;
        }
        ++files;
    }
    return true;
}

// The SD card's free bytes and cluster size. False when they can't be read.
bool sd_space(std::uint64_t& free_bytes, std::uint32_t& cluster) {
    struct statvfs info {};
    if (statvfs("sd:/", &info) != 0) return false;
    cluster = static_cast<std::uint32_t>(info.f_bsize ? info.f_bsize : info.f_frsize);
    const std::uint64_t unit = info.f_frsize ? info.f_frsize : info.f_bsize;
    free_bytes = static_cast<std::uint64_t>(info.f_bavail) * unit;
    return true;
}

// The room the bundle's files take, with a megabyte to spare for the
// folders' own entries.
std::uint64_t room_needed(const std::uint8_t* bundle, std::size_t size, std::uint32_t cluster) {
    return net_save_disk_bytes(bundle, size, cluster) + 1024u * 1024u;
}

std::string megabytes(std::uint64_t bytes) { return std::to_string((bytes + 1024 * 1024 - 1) / (1024 * 1024)); }

// Whether the SD card has room for the bundle's files.
bool room_for(const std::uint8_t* bundle, std::size_t size, std::string& why) {
    std::uint64_t free_bytes = 0;
    std::uint32_t cluster = 0;
    if (!sd_space(free_bytes, cluster)) {
        why = "the SD card's free space could not be read";
        return false;
    }
    const std::uint64_t needed = room_needed(bundle, size, cluster);
    if (free_bytes >= needed) return true;
    why = "the SD card has " + megabytes(free_bytes) + " MB free, and a copy of the Wii's save needs about " +
          megabytes(needed) + " MB";
    return false;
}

}  // namespace

bool UnpackNetSave(const std::uint8_t* bundle, std::size_t size, const std::string& folder,
                   const std::string& data_dir, std::string& why) {
    if (!net_save_check(bundle, size, why)) return false;
    if (folder.compare(0, 25, "sd:/riftwii/netplay/save/") != 0 || folder.size() <= 25 ||
        data_dir.compare(0, folder.size() + 1, folder + "/") != 0) {
        why = "the netplay save folder " + folder + " isn't one netplay may empty";
        return false;
    }
    // Written beside the folder first (a game ID is letters and digits, so
    // "<ID>.new" and "<ID>.old" are never another game's), and swapped in
    // only once every entry is written: a full SD card leaves last session's
    // copy as it was. When the card can't hold both copies at once, the old
    // one goes first, as there is no keeping it then.
    const std::string fresh = folder + ".new";
    const std::string old = folder + ".old";
    const std::string fresh_data = fresh + data_dir.substr(folder.size());
    // A swap that failed both ways last time left only "<ID>.old": put it
    // back before anything below empties it.
    if (!exists(folder) && exists(old) && rename(old.c_str(), folder.c_str()) != 0) {
        why = "last session's netplay save in " + old + " could not be moved back to " + folder;
        return false;
    }
    std::uint64_t free_bytes = 0;
    std::uint32_t cluster = 0;
    if (exists(folder) && sd_space(free_bytes, cluster) && free_bytes < room_needed(bundle, size, cluster)) {
        logf("Netplay save: the SD card has %s MB free, too little to keep last session's copy while the new one "
             "is written, so the old copy goes first\n",
             megabytes(free_bytes).c_str());
        if (!remove_tree(folder)) {
            why = "last session's netplay save in " + folder + " could not be removed";
            return false;
        }
    }
    if (!remove_tree(fresh) || !remove_tree(old) || !make_dirs(fresh_data)) {
        why = "the netplay save folder " + fresh_data + " could not be made";
        return false;
    }
    unsigned files = 0;
    if (!write_entries(bundle, size, fresh_data, true, files, why)) {
        remove_tree(fresh);
        return false;
    }
    const bool had_old = exists(folder);
    if (had_old && rename(folder.c_str(), old.c_str()) != 0) {
        remove_tree(fresh);
        why = "last session's netplay save in " + folder + " could not be moved aside";
        return false;
    }
    if (rename(fresh.c_str(), folder.c_str()) != 0) {
        if (had_old) rename(old.c_str(), folder.c_str());
        remove_tree(fresh);
        why = "the new netplay save in " + fresh + " could not be moved to " + folder;
        return false;
    }
    if (had_old) remove_tree(old);
    // A note about the copy just replaced is about a save no longer there.
    const std::string ask = folder + ".ask";
    if (exists(ask)) unlink(ask.c_str());
    if (size == kNetSaveHeaderBytes)
        logf("Netplay save: %s starts empty (a fresh save)\n", data_dir.c_str());
    else
        logf("Netplay save: wrote %u file(s) of the shared save (fingerprint %08x) into %s\n", files,
             static_cast<unsigned>(net_save_print(bundle, size)), data_dir.c_str());
    return true;
}

bool CopyNetSaveInto(const std::uint8_t* bundle, std::size_t size, const std::string& data_dir, std::string& why) {
    if (!net_save_check(bundle, size, why) || !room_for(bundle, size, why)) return false;
    if (!make_dirs(data_dir)) {
        why = "the save folder " + data_dir + " could not be made";
        return false;
    }
    unsigned files = 0;
    if (!write_entries(bundle, size, data_dir, false, files, why)) return false;
    logf("Netplay save: copied %u file(s) of the Wii's save (fingerprint %08x) into %s\n", files,
         static_cast<unsigned>(net_save_print(bundle, size)), data_dir.c_str());
    return true;
}

bool DeleteNetplaySave(const std::string& folder) {
    // Only a game's own folder (six letters and digits): never "." or "..".
    if (folder.size() <= 25 || folder != NetplaySaveFolder(folder.substr(25))) return false;
    remove_tree(folder);
    // Gone only when the card says so: a card that can't be read isn't.
    struct stat st;
    return stat(folder.c_str(), &st) != 0 && errno == ENOENT;
}

}  // namespace riftwii::wii
