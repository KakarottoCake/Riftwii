// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "wadfolder.hpp"

#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <set>

#include "loadersettings.hpp"
#include "log.hpp"
#include "sdfile.hpp"
#include "sharednandfind.hpp"
#include "textfile.hpp"
#include "usbcatalog.hpp"
#include "wadinstall.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/netsavekeep.hpp"
#include "riftwii/settingsfile.hpp"
#include "riftwii/sha256.hpp"
#include "riftwii/textlines.hpp"
#include "riftwii/usbgame.hpp"
#include "riftwii/wadfile.hpp"

namespace riftwii::wii {
namespace {

constexpr const char* kCache = "sd:/riftwii/wiiware-cache";
constexpr std::size_t kMaxWads = 1024;
constexpr std::size_t kMaxEntries = 8192;

std::string title_folder(const std::string& nand, std::uint64_t title) {
    return nand + save_title_dir(title);
}

bool file_size_is(const std::string& path, std::uint64_t size) {
    struct stat info;
    return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
           static_cast<std::uint64_t>(info.st_size) == size;
}

bool read_file(const std::string& path, std::size_t most, std::vector<std::uint8_t>& bytes) {
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return false;
    const bool sought = std::fseek(file, 0, SEEK_END) == 0;
    const long size = sought ? std::ftell(file) : -1;
    const bool read = size >= 0 && static_cast<unsigned long>(size) <= most &&
                      try_resize(bytes, static_cast<std::size_t>(size)) && std::fseek(file, 0, SEEK_SET) == 0 &&
                      std::fread(bytes.data(), 1, bytes.size(), file) == bytes.size();
    std::fclose(file);
    return read;
}

std::uint64_t modified_time(const std::string& path) {
    if (is_usb_path(path)) return 0;
    struct stat info;
    return stat(path.c_str(), &info) == 0 ? static_cast<std::uint64_t>(info.st_mtime) : 0;
}

Sha1Digest source_stamp(const WadMetadata& metadata, std::uint64_t modified) {
    Sha1 hash;
    hash.update(metadata.fingerprint.data(), metadata.fingerprint.size());
    std::uint8_t bytes[8];
    for (unsigned i = 0; i < 8; ++i) bytes[i] = static_cast<std::uint8_t>(modified >> (56 - i * 8));
    hash.update(bytes, sizeof bytes);
    return hash.finish();
}

bool safe_entry(const std::string& name) {
    return !name.empty() && name[0] != '.' && name.size() <= 255 &&
           name.find_first_of("/\\:") == std::string::npos;
}

struct WadFile {
    std::string path;
    std::uint64_t size = 0;
    std::uint64_t modified = 0;  // zero when the folder's reader has none
};

// The SD card's folder read once, sizes and dates with it. A stat for each
// name, as below, walks the whole folder again every time: with hundreds of
// WADs in it that alone took seconds. False for a card RiftWii's own reader
// doesn't know (FAT16), which libfat then lists.
bool list_card_folder(const std::string& folder, std::vector<VolumeEntry>& entries, bool& missing) {
    std::vector<Fat32Entry> found;
    std::string error;
    if (!list_sd_directory(folder, found, missing, error)) return false;
    for (const Fat32Entry& entry : found)
        if (!try_push_back(entries, volume_entry_from_fat(entry))) break;
    return true;
}

// `listed` holds the paths found so far (path_fold_case): a WAD two of a
// drive's folders reach is added once, before it counts toward kMaxWads.
void scan_folder(const std::string& folder, bool nested, std::vector<WadFile>& files, std::size_t& visited,
                 std::set<std::string>& listed, const ChannelLook& look) {
    if (look.stopped() || files.size() >= kMaxWads || visited >= kMaxEntries) return;
    std::vector<VolumeEntry> entries;
    bool missing = false;
    bool counted = false;  // `visited` has these entries already
    if (is_usb_path(folder)) {
        std::string error;
        if (!list_usb_folder(folder, entries, &error)) {
            if (!volume_folder_missing(error)) look.could_not_read();
            return;
        }
    } else if (!list_card_folder(folder, entries, missing)) {
        if (missing) return;
        counted = true;
        errno = 0;
        DIR* directory = opendir(folder.c_str());
        if (!directory) {
            if (errno != ENOENT && errno != ENOTDIR) look.could_not_read();
            return;
        }
        while (const dirent* entry = readdir(directory)) {
            if (++visited > kMaxEntries) break;
            const std::string name = entry->d_name;
            if (!safe_entry(name)) continue;
            struct stat info;
            if (stat((folder + "/" + name).c_str(), &info) != 0) continue;
            VolumeEntry item;
            item.name = name;
            item.is_directory = S_ISDIR(info.st_mode);
            item.size = static_cast<std::uint64_t>(info.st_size);
            if (!try_push_back(entries, std::move(item))) break;
        }
        closedir(directory);
    }
    for (const VolumeEntry& entry : entries) {
        if (look.stopped()) return;
        if (files.size() >= kMaxWads) break;
        if (!counted && ++visited > kMaxEntries) break;
        if (!safe_entry(entry.name)) continue;
        const std::string path = folder + "/" + entry.name;
        if (entry.is_directory) {
            if (!nested) scan_folder(path, true, files, visited, listed, look);
        } else if (entry.name.size() > 4 && strcasecmp(entry.name.c_str() + entry.name.size() - 4, ".wad") == 0) {
            if (!listed.insert(path_fold_case(path)).second) continue;
            if (!try_push_back(files, WadFile{path, entry.size, entry.modified})) break;
        }
    }
}

bool installed_contents(const NandChannel& channel, const WadMetadata& metadata) {
    const std::string& folder = channel.emu_nand;
    std::vector<std::uint8_t> bytes;
    read_file(folder + "/shared1/content.map", 1u << 20, bytes);
    const auto shared = parse_content_map(bytes.data(), bytes.size());
    for (const TmdContent& content : metadata.tmd.contents) {
        std::string path = folder + nand_content_path(metadata.tmd.title_id, content.id);
        if ((content.type & 0x8000) != 0) {
            const SharedContent* found = find_shared_content(shared, content.sha1);
            if (!found) return false;
            path = folder + "/shared1/" + found->name + ".app";
        }
        if (!file_size_is(path, content.size)) return false;
    }
    char ticket[48];
    std::snprintf(ticket, sizeof ticket, "/ticket/00010001/%08x.tik", static_cast<unsigned>(metadata.tmd.title_id));
    if (!read_file(folder + ticket, 0x10000, bytes) || bytes != metadata.ticket) return false;
    if (!read_file(folder + "/sys/uid.sys", 12 * 8192, bytes)) return false;
    const std::size_t original_size = bytes.size();
    std::string error;
    return add_wad_title_uid(bytes, metadata.tmd.title_id, error) && bytes.size() == original_size;
}

}  // namespace

bool wad_managed_title(const std::string& folder, std::uint64_t title_id) {
    return PathExists(title_folder(folder, title_id) + "/content/.riftwii-wad");
}

void merge_wad_channels(std::vector<NandChannel>& out, std::vector<NandChannel>& found,
                        std::vector<NandChannel>* hidden) {
    for (NandChannel& channel : found) {
        auto existing = std::find_if(out.begin(), out.end(), [&](const NandChannel& other) {
            return other.title_id == channel.title_id;
        });
        if (existing == out.end()) {
            if (!try_push_back(out, std::move(channel))) break;
        } else if (!existing->wad_path.empty() || (existing->emu_nand.empty() && existing->playable)) {
            // An SD WAD wins over a USB duplicate. An installed real-NAND
            // copy retains its established launch/save location.
            // Without the memory to keep it, it is only opened again.
            if (hidden) (void)try_push_back(*hidden, std::move(channel));
            continue;
        } else {
            // The installed copy's folder, when the WAD could be prepared
            // there: only an emulated NAND on the SD card can be. Its save is
            // there, so the launch's second settings lookup leaves it alone.
            if (existing->emu_nand.compare(0, 4, "sd:/") == 0) {
                channel.emu_nand = existing->emu_nand;
                channel.emu_nand_recheck = false;
                channel.emu_nand_installed = true;
            }
            *existing = std::move(channel);
        }
    }
}

std::string wad_nand_folder(const SharedNandLookup& nand) {
    if (nand.unread) return std::string();
    const bool on_sd = nand.usable && nand.folder.compare(0, 4, "sd:/") == 0;
    return on_sd ? nand.folder : std::string("sd:/nands/01");
}

namespace {

// Every WAD folder of one drive ("sd", "usb", "usb2"): wiiware and the
// player's game folders (wad_folders_on). A WAD two folders reach, such as
// a game folder inside wiiware, is listed once.
void scan_drive_folders(const std::string& device, std::vector<WadFile>& files, std::size_t& visited,
                        const ChannelLook& look) {
    std::set<std::string> listed;
    for (const std::string& folder : wad_folders_on(Settings(), device)) {
        if (look.stopped()) return;
        scan_folder(device + ":" + folder, false, files, visited, listed, look);
    }
}

// The WAD as Home has it, when its size and date are the same: both come
// from the folder, so the file itself is not opened.
const NandChannel* known_wad(const ChannelLook& look, const WadFile& file) {
    if (!look.known || file.modified == 0) return nullptr;
    for (const NandChannel& channel : *look.known) {
        if (channel.wad_path == file.path)
            return channel.wad_size == file.size && channel.wad_modified == file.modified ? &channel : nullptr;
    }
    return nullptr;
}

// The WADs `files` names, read into `found`. Returns how many could not be.
unsigned read_wads(const std::vector<WadFile>& files, const SharedNandLookup& nand, const std::string& folder,
                   std::vector<NandChannel>& found, unsigned& kept, const ChannelLook& look) {
    unsigned unreadable = 0;
    mkdir("sd:/riftwii", 0777);
    mkdir(kCache, 0777);
    unsigned dlc_wads = 0;  // downloadable content: counted once per look
    for (const WadFile& file : files) {
        if (look.stopped()) return unreadable;
        if (const NandChannel* known = known_wad(look, file)) {
            NandChannel channel = *known;
            channel.emu_nand = folder;
            channel.emu_nand_recheck = nand.drive_unchecked;
            channel.emu_nand_installed = false;  // the merge says so again
            if (!try_push_back(found, std::move(channel))) break;
            ++kept;
            continue;
        }
        const std::string& path = file.path;
        std::string error;
        const auto source = open_wad_source(path, error);
        WadMetadata metadata;
        if (!source || !read_wad_metadata(*source, metadata, error)) {
            logf("WiiWare folder: %s was left out because %s.\n", path.c_str(), error.c_str());
            ++unreadable;
            continue;
        }
        if (wad_is_dlc(metadata)) {
            // Songs and other extras are no game of their own: no Home tile.
            ++dlc_wads;
            continue;
        }
        const ChannelClass kind = classify_channel(metadata.tmd.title_id);
        if (kind.kind == ChannelKind::None) continue;
        const std::uint64_t modified = modified_time(path);
        const auto digest = sha1(reinterpret_cast<const std::uint8_t*>(path.data()), path.size());
        const std::string cache = std::string(kCache) + "/" + hex_bytes(digest.data(), digest.size());
        std::vector<std::uint8_t> bytes;
        WadCacheRecord record;
        bool cached = read_file(cache + ".meta", 0x800, bytes) && decode_wad_cache(bytes.data(), bytes.size(), record) &&
                      record.fingerprint == metadata.fingerprint && record.modified == modified &&
                      record.title_id == metadata.tmd.title_id && file_size_is(cache + ".bnr", record.banner_size);
        const bool banner_changed = !cached;
        if (!cached) {
            std::uint8_t key[16] = {};
            const bool read = read_console_wad_banner(*source, metadata, key, bytes, error);
            clear_wad_key(key, sizeof key);
            if (!read) {
                logf("WiiWare folder: %s was left out because %s.\n", path.c_str(), error.c_str());
                ++unreadable;
                continue;
            }
            record.fingerprint = metadata.fingerprint;
            record.modified = modified;
            record.title_id = metadata.tmd.title_id;
            record.banner_size = static_cast<std::uint32_t>(bytes.size());
            if (!try_assign_range(record.banner_head, bytes.begin(), bytes.begin() + std::min<std::size_t>(bytes.size(), 0x700))) continue;
            // libfat cannot rename over a stale banner. Replace it so a changed WAD
            // or cache format doesn't cost seconds of rereading on every start.
            cached = ReplaceWholeFile(cache + ".bnr", bytes.data(), bytes.size()) && encode_wad_cache(record, bytes) &&
                     ReplaceWholeFile(cache + ".meta", bytes.data(), bytes.size());
            logf("WiiWare folder: %s had its banner read; the SD cache %s.\n", path.c_str(), cached ? "was saved" : "could not be saved");
        }
        NandChannel channel;
        channel.title_id = metadata.tmd.title_id;
        channel.tmd = std::move(metadata.tmd);
        channel.kind = kind;
        channel.code = channel_code(channel.title_id);
        channel.game_id = channel_game_id(channel.code, channel.tmd.maker);
        if (banner_changed) {
            // Home's shared banner store must stop using an older WAD's art.
            std::remove(("sd:/riftwii/banners/" + channel.game_id + ".bnr").c_str());
        }
        parse_banner_names(record.banner_head.data(), record.banner_head.size(), channel.names);
        channel.wad_path = path;
        channel.wad_size = file.size;
        channel.wad_modified = file.modified;
        channel.wad_stamp = source_stamp(metadata, modified);
        if (cached) channel.wad_banner_cache = cache + ".bnr";
        channel.emu_nand = folder;
        channel.emu_nand_recheck = nand.drive_unchecked;
        channel.playable = true;  // its program is in the validated WAD
        if (!try_push_back(found, std::move(channel))) break;
    }
    if (dlc_wads != 0)
        logf("WiiWare folder: %u WAD(s) of downloadable content left out (not games); Settings > Games > Manage "
             "emulated NAND > Install WAD files installs them from sd:/wad.\n", dlc_wads);
    return unreadable;
}

}  // namespace

unsigned list_wad_channels(bool usb, std::vector<NandChannel>& out, const ChannelLook& look,
                           std::vector<NandChannel>* hidden) {
    std::vector<WadFile> files;
    std::size_t visited = 0;
    if (usb) {
        for (std::string root : usb_volume_roots()) {
            // "usb2:/" is the drive "usb2", as game_folders names it.
            const std::size_t colon = root.find(':');
            if (colon != std::string::npos) root.erase(colon);
            if (look.stopped()) return 0;
            scan_drive_folders(root, files, visited, look);
        }
    } else {
        // A folder listing kept from before may lack what libfat wrote since.
        forget_sd_layout();
        scan_drive_folders("sd", files, visited, look);
    }
    if (look.stopped()) return 0;
    // No WADs: the emulated NAND they would go into is not looked up (its
    // settings file is read from the card), and nothing is merged.
    if (files.empty()) return 0;
    if (!usb)
        std::sort(files.begin(), files.end(), [](const WadFile& a, const WadFile& b) { return a.path < b.path; });
    const SharedNandLookup nand = look_up_channel_nand();
    const std::string folder = wad_nand_folder(nand);
    if (folder.empty()) {
        // Left out rather than listed for a folder the settings may not name.
        logf("WiiWare folder: %u WADs were left out because %s couldn't be read (%s).\n",
             static_cast<unsigned>(files.size()), nand.from.c_str(), nand.error.c_str());
        look.could_not_read();
        return static_cast<unsigned>(files.size());
    }
    if (nand.usable && folder != nand.folder)
        logf("WiiWare folder: the emulated NAND for channels is %s, not on the SD card, so WADs are prepared in %s.\n",
             nand.folder.c_str(), folder.c_str());
    std::vector<NandChannel> found;
    unsigned kept = 0;
    const unsigned unreadable = read_wads(files, nand, folder, found, kept, look);
    if (look.stopped()) return unreadable;
    logf("WiiWare folder: %u WAD games found on %s; %u of them had not changed and were not opened.\n",
         static_cast<unsigned>(found.size()), usb ? "the USB partitions" : "the SD card", kept);
    merge_wad_channels(out, found, hidden);
    return unreadable;
}

void read_wad_channel(const std::string& path, std::vector<NandChannel>& out) {
    const SharedNandLookup nand = look_up_channel_nand();
    const std::string folder = wad_nand_folder(nand);
    if (folder.empty()) {
        logf("WiiWare folder: %s can't be opened because %s couldn't be read (%s).\n", path.c_str(), nand.from.c_str(),
             nand.error.c_str());
        return;
    }
    // Its size and date stay unknown here: the next look reads it once more.
    unsigned kept = 0;
    read_wads({WadFile{path}}, nand, folder, out, kept, ChannelLook{});
}

bool prepare_wad_channel(NandChannel& channel, const std::function<void(double)>& progress, std::string& error) {
    if (channel.wad_path.empty()) return true;
    if (channel.emu_nand_recheck) {
        // The scan chose the folder before the USB drive was read. Home has
        // read it since, so its settings, if any, now count.
        const SharedNandLookup nand = look_up_channel_nand();
        const std::string folder = wad_nand_folder(nand);
        if (folder.empty()) {
            error = nand.from + " couldn't be read (" + nand.error + ")";
            return false;
        }
        if (folder != channel.emu_nand)
            logf("WiiWare folder: %s goes into %s, as %s says (read after the USB drive).\n",
                 channel.wad_path.c_str(), folder.c_str(), nand.from.c_str());
        channel.emu_nand = folder;
        channel.emu_nand_recheck = false;
    }
    const auto source = open_wad_source(channel.wad_path, error);
    WadMetadata metadata;
    if (!source || !read_wad_metadata(*source, metadata, error)) return false;
    if (metadata.tmd.title_id != channel.title_id) {
        error = "the WAD is now a different game; read the drives again";
        return false;
    }
    if (!prepare_wad_nand_system(channel.emu_nand, error)) return false;
    const Sha1Digest stamp = source_stamp(metadata, modified_time(channel.wad_path));
    const std::string title = title_folder(channel.emu_nand, channel.title_id);
    const std::string marker = title + "/content/.riftwii-wad";
    std::vector<std::uint8_t> bytes;
    const bool managed = wad_managed_title(channel.emu_nand, channel.title_id);
    Sha1Digest prepared;
    const bool has_stamp = read_file(marker, prepared.size(), bytes) && bytes.size() == prepared.size();
    if (has_stamp) std::copy(bytes.begin(), bytes.end(), prepared.begin());
    const bool same_tmd = read_file(title + "/content/title.tmd", 0x10000, bytes) && bytes == metadata.tmd_bytes;
    const bool contents = same_tmd && installed_contents(channel, metadata);
    if (!wad_needs_preparation(stamp, has_stamp ? &prepared : nullptr, contents, same_tmd)) {
        logf("WiiWare folder: %s is already ready in %s; unpacking was skipped.\n", channel.game_id.c_str(), channel.emu_nand.c_str());
        return true;
    }
    const bool new_title = !read_file(title + "/content/title.tmd", 0x10000, bytes);
    std::string code;
    if (progress) progress(0);
    logf("WiiWare folder: getting %s ready from %s in %s.\n", channel.game_id.c_str(), channel.wad_path.c_str(), channel.emu_nand.c_str());
    const bool installed = install_wad(channel.wad_path, channel.emu_nand, progress, code, error,
                                       channel.title_id, managed || new_title ? &stamp : nullptr);
    if (!installed) return false;
    channel.wad_stamp = stamp;
    return true;
}

}  // namespace riftwii::wii
