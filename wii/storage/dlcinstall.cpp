// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "dlcinstall.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "log.hpp"
#include "wadinstall.hpp"
#include "riftwii/dlcfiles.hpp"
#include "riftwii/wadfile.hpp"

#ifdef HW_RVL
#include "memlimits.hpp"
#endif

namespace riftwii::wii {
namespace {

// Contents are read, decrypted and written this much at a time.
constexpr std::size_t kPieceBytes = 256 * 1024;
// Room each file may take past its own size: the card's largest cluster.
constexpr std::uint64_t kClusterSlack = 64 * 1024;
constexpr std::size_t kMaxTmdBytes = 0x10000;
constexpr const char* kStageSuffix = ".riftwii-stage";
constexpr const char* kOldSuffix = ".riftwii-old";

// The copy buffer: one MEM2 block on the Wii (never the MEM1 heap), freed
// when the install ends.
class PieceBuffer {
public:
    PieceBuffer() {
#ifdef HW_RVL
        std::size_t bytes = kPieceBytes;
        data_ = static_cast<std::uint8_t*>(mem::TryMem2Alloc(bytes));
        size_ = (bytes < kPieceBytes ? bytes : kPieceBytes) & ~std::size_t(15);
#else
        data_ = static_cast<std::uint8_t*>(std::malloc(kPieceBytes));
        size_ = kPieceBytes;
#endif
        if (data_ == nullptr) size_ = 0;
    }
    ~PieceBuffer() { std::free(data_); }
    PieceBuffer(const PieceBuffer&) = delete;
    PieceBuffer& operator=(const PieceBuffer&) = delete;
    std::uint8_t* data() const { return data_; }
    std::size_t size() const { return size_; }

private:
    std::uint8_t* data_ = nullptr;
    std::size_t size_ = 0;
};

bool exists(const std::string& path) {
    struct stat info;
    return stat(path.c_str(), &info) == 0;
}

bool is_folder(const std::string& path) {
    struct stat info;
    return stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

bool file_size(const std::string& path, std::uint64_t& size) {
    struct stat info;
    if (stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) return false;
    size = static_cast<std::uint64_t>(info.st_size);
    return true;
}

bool is_file(const std::string& path) {
    std::uint64_t ignored = 0;
    return file_size(path, ignored);
}

void make_folders(const std::string& path) {
    for (std::size_t at = path.find('/', 4); at != std::string::npos; at = path.find('/', at + 1)) {
        mkdir(path.substr(0, at).c_str(), 0777);
    }
    mkdir(path.c_str(), 0777);
}

// A folder's plain file names; subfolders and anything with a path
// separator are left out.
std::vector<std::string> folder_files(const std::string& folder) {
    std::vector<std::string> names;
    DIR* directory = opendir(folder.c_str());
    if (!directory) return names;
    while (const dirent* entry = readdir(directory)) {
        const std::string name = entry->d_name;
        if (name == "." || name == ".." || name.find_first_of("/\\:") != std::string::npos) continue;
        if (!is_file(folder + "/" + name)) continue;
        names.push_back(name);
    }
    closedir(directory);
    return names;
}

// Only RiftWii's own staging and replaced folders are cleared, and only
// their files: an unexpected subfolder is left where it is.
void clear_flat_folder(const std::string& folder) {
    for (const std::string& name : folder_files(folder)) std::remove((folder + "/" + name).c_str());
    rmdir(folder.c_str());
}

bool installed_by_riftwii(const std::string& folder) {
    return is_file(folder + "/" + kInstalledDlcMarker);
}

bool read_small_file(const std::string& path, std::size_t limit, std::vector<std::uint8_t>& out) {
    std::uint64_t size = 0;
    if (!file_size(path, size) || size > limit) return false;
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return false;
    out.resize(static_cast<std::size_t>(size));
    const bool read = std::fread(out.data(), 1, out.size(), file) == out.size();
    std::fclose(file);
    return read;
}

bool write_file(const std::string& path, const void* bytes, std::size_t size, std::string& error) {
    FILE* file = std::fopen(path.c_str(), "wb");
    const bool written = file && std::fwrite(bytes, 1, size, file) == size;
    const bool closed = file && std::fclose(file) == 0;
    if (!written || !closed) {
        error = "the SD card could not save " + path + " (is it full or locked?)";
        std::remove(path.c_str());
        return false;
    }
    return true;
}

// One content, decrypted into `to` and checked against its TMD hash; a
// content that fails the check is removed.
bool copy_content(const ByteSource& wad, const WadContentPlace& place, const std::uint8_t title_key[16],
                  const PieceBuffer& buffer, const std::string& to,
                  const std::function<void(std::uint64_t)>& advanced, std::string& error) {
    FILE* file = std::fopen(to.c_str(), "wb");
    if (!file) {
        error = "the SD card could not create " + to + " (is it full or locked?)";
        return false;
    }
    WadContentDecrypter decrypter(title_key, place.content);
    for (std::uint64_t done = 0; done < place.stored;) {
        const std::uint64_t left = place.stored - done;
        const std::size_t piece = left < buffer.size() ? static_cast<std::size_t>(left) : buffer.size();
        if (!wad.read(place.offset + done, buffer.data(), piece)) {
            error = "the WAD could not be read (was the drive removed?)";
            break;
        }
        const std::size_t own = decrypter.decrypt(buffer.data(), piece);
        if (std::fwrite(buffer.data(), 1, own, file) != own) {
            error = "the SD card ran out of space or could not save " + to;
            break;
        }
        done += piece;
        advanced(piece);
    }
    if (std::fclose(file) != 0 && error.empty()) error = "the SD card could not finish saving " + to;
    if (error.empty() && !decrypter.matches()) {
        char text[96];
        std::snprintf(text, sizeof text, "content %u of the WAD is damaged or uses another Wii's key",
                      static_cast<unsigned>(place.content.index));
        error = text;
    }
    if (!error.empty()) {
        std::remove(to.c_str());
        return false;
    }
    return true;
}

bool card_free_bytes(std::uint64_t& out) {
    struct statvfs info{};
    if (statvfs("sd:/", &info) != 0) {
        logf("DLC install: the SD card's free space could not be read; installing without checking it first.\n");
        return false;
    }
    out = static_cast<std::uint64_t>(info.f_bavail) * static_cast<std::uint64_t>(info.f_frsize);
    return true;
}

// Puts a title folder back in order after an install that stopped part
// way (a power cut, the card pulled). An install publishes in steps: new
// contents and the TMD go to <code>.riftwii-stage; an earlier install
// becomes <code>.riftwii-old and the files it keeps move into the stage;
// the marker is written into the stage; the stage becomes <code>; the old
// folder goes. So a stage with the marker is a whole install; without it,
// the old folder (with its marker) is the last whole one, and the files
// moved out of it go back. Only folders with RiftWii's marker are ever
// restored or promoted.
void recover_title_folder(const std::string& target) {
    const std::string stage = target + kStageSuffix;
    const std::string old = target + kOldSuffix;
    const bool stage_whole = installed_by_riftwii(stage);
    const bool old_whole = installed_by_riftwii(old);
    if (!exists(target)) {
        if (stage_whole) {
            if (std::rename(stage.c_str(), target.c_str()) == 0)
                logf("DLC install: %s was finished from an install that was interrupted.\n", target.c_str());
        } else if (old_whole) {
            // Only the files its own TMD lists go back: new contents the
            // stage held are not the earlier install's.
            std::vector<std::uint8_t> tmd_bytes;
            TmdContents listed;
            std::string ignored;
            if (read_small_file(old + "/title.tmd", kMaxTmdBytes, tmd_bytes) &&
                parse_tmd_contents(tmd_bytes.data(), tmd_bytes.size(), listed, ignored)) {
                for (const TmdContent& content : listed.contents) {
                    const std::string name = dlc_content_file_name(content.index, content.id);
                    if (!exists(old + "/" + name) && is_file(stage + "/" + name))
                        std::rename((stage + "/" + name).c_str(), (old + "/" + name).c_str());
                }
            }
            clear_flat_folder(stage);
            if (std::rename(old.c_str(), target.c_str()) == 0)
                logf("DLC install: %s came back from an install that was interrupted.\n", target.c_str());
        } else if (is_folder(stage)) {
            clear_flat_folder(stage);  // a first install that never finished
        }
    }
    // With a whole <code> in place, what is left beside it is not needed.
    if (installed_by_riftwii(target)) {
        if (is_folder(stage)) clear_flat_folder(stage);
        if (is_folder(old)) clear_flat_folder(old);
    }
}

}  // namespace

bool wad_file_is_dlc(const std::string& path) {
    std::string error;
    const auto wad = open_wad_source(path, error);
    WadMetadata metadata;
    return wad && read_wad_metadata(*wad, metadata, error) && wad_is_dlc(metadata);
}

bool install_dlc_wad(const std::string& path, const std::uint8_t common_key[16],
                     const std::function<void(double)>& progress, std::string& code, std::string& error,
                     const std::function<bool(std::uint64_t&)>& free_bytes) {
    error.clear();
    code.clear();
    const auto wad = open_wad_source(path, error);
    WadMetadata metadata;
    if (!wad || !read_wad_metadata(*wad, metadata, error)) return false;
    if (!wad_is_dlc(metadata)) {
        error = "the WAD is a channel, not a game's downloadable content";
        return false;
    }
    code = dlc_title_code(metadata.tmd.title_id);
    const std::string root = kInstalledDlcRoot;
    const std::string target = root + "/" + code;
    const std::string stage = target + kStageSuffix;
    const std::string old = target + kOldSuffix;
    recover_title_folder(target);
    // The game's own encrypted backups of its songs, or a pack's folder,
    // can be in the same place: they stay as they are.
    const bool merging = installed_by_riftwii(target);
    if (exists(target) && !merging && rmdir(target.c_str()) != 0) {
        error = target + " already holds files RiftWii did not install there (the game's own song backups, or a "
                "pack's): move them off the card's private/wii/data folder first";
        return false;
    }

    // Songs come as many WADs for one title: what is installed stays, and
    // the TMDs are merged (merge_dlc_tmds says which one leads). The card
    // ignores case, so aBJE and ABJE share a folder: the merge refuses a
    // TMD for another title.
    std::vector<std::uint8_t> installed_tmd_bytes;
    TmdContents installed_tmd;
    std::vector<std::uint8_t> tmd_bytes = metadata.tmd_bytes;
    if (merging) {
        if (!read_small_file(target + "/title.tmd", kMaxTmdBytes, installed_tmd_bytes) ||
            !parse_tmd_contents(installed_tmd_bytes.data(), installed_tmd_bytes.size(), installed_tmd, error) ||
            !merge_dlc_tmds(installed_tmd_bytes, metadata.tmd_bytes, tmd_bytes, error)) {
            if (error.empty()) error = "its title.tmd can't be read";
            error = target + ": " + error;
            return false;
        }
    }
    TmdContents merged;
    if (!parse_tmd_contents(tmd_bytes.data(), tmd_bytes.size(), merged, error)) return false;

    // Which of the WAD's contents are written: those the merged TMD lists
    // with this hash (one the installed, newer TMD has replaced is not),
    // and not already on the card with that hash.
    std::vector<const WadContentPlace*> writes;
    std::uint64_t total = 0;
    std::uint64_t needed = tmd_bytes.size() + 2 * kClusterSlack;
    for (const WadContentPlace& place : metadata.places) {
        const TmdContent* listed = tmd_content_by_index(merged, place.content.index);
        if (listed == nullptr || listed->sha1 != place.content.sha1) {
            logf("DLC install: content %u of %s is older than the installed one and is not used.\n",
                 static_cast<unsigned>(place.content.index), path.c_str());
            continue;
        }
        if (merging) {
            const TmdContent* had = tmd_content_by_index(installed_tmd, place.content.index);
            std::uint64_t size = 0;
            const std::string name = dlc_content_file_name(place.content.index, place.content.id);
            if (had != nullptr && had->sha1 == place.content.sha1 && file_size(target + "/" + name, size) &&
                size == place.content.size)
                continue;  // already there
        }
        writes.push_back(&place);
        total += place.stored;
        needed += place.content.size + kClusterSlack;
    }

    // The key first, so a WAD for another Wii says so rather than asking
    // for room.
    std::uint8_t title_key[16] = {};
    const bool have_key = common_key
        ? decrypt_title_key(metadata.ticket.data(), metadata.ticket.size(), common_key, title_key, error)
        : read_console_wad_install_key(*wad, metadata, title_key, error);
    if (!have_key) {
        clear_wad_key(title_key, sizeof title_key);
        return false;
    }
    std::uint64_t available = 0;
    const bool known = free_bytes ? free_bytes(available) : card_free_bytes(available);
    if (known && available < needed) {
        clear_wad_key(title_key, sizeof title_key);
        char text[160];
        std::snprintf(text, sizeof text, "the SD card has %llu MB free and this content needs %llu MB",
                      static_cast<unsigned long long>(available >> 20),
                      static_cast<unsigned long long>((needed + (1u << 20) - 1) >> 20));
        error = text;
        return false;
    }
    PieceBuffer buffer;
    if (buffer.data() == nullptr || buffer.size() == 0) {
        clear_wad_key(title_key, sizeof title_key);
        error = "not enough memory to install the WAD";
        return false;
    }

    make_folders(root);
    make_folders(stage);
    std::uint64_t done = 0;
    const auto advanced = [&](std::uint64_t bytes) {
        done += bytes;
        if (progress && total) progress(static_cast<double>(done) / static_cast<double>(total));
    };
    for (const WadContentPlace* place : writes) {
        const std::string name = dlc_content_file_name(place->content.index, place->content.id);
        if (!copy_content(*wad, *place, title_key, buffer, stage + "/" + name, advanced, error)) break;
    }
    clear_wad_key(title_key, sizeof title_key);
    if (progress) progress(1.0);
    // The TMD the WAD carries, signature and all, or the merged one: the
    // launch serves it to the game as a console serves its installed title.
    if (error.empty()) write_file(stage + "/title.tmd", tmd_bytes.data(), tmd_bytes.size(), error);
    if (!error.empty()) {
        clear_flat_folder(stage);
        return false;
    }
    // The earlier install steps aside and the files it keeps move over:
    // renames only, so nothing is copied twice.
    if (merging) {
        if (std::rename(target.c_str(), old.c_str()) != 0) {
            error = "the SD card could not set the earlier copy of " + target + " aside";
            clear_flat_folder(stage);
            return false;
        }
        for (const std::string& name : folder_files(old)) {
            DlcContentName parsed;
            if (!parse_dlc_content_name(name, parsed) || exists(stage + "/" + name)) continue;
            if (std::rename((old + "/" + name).c_str(), (stage + "/" + name).c_str()) != 0) {
                error = "the SD card could not move " + old + "/" + name;
                break;
            }
        }
    }
    // Last: the marker says the folder is whole.
    if (error.empty()) {
        char text[160];
        std::snprintf(text, sizeof text,
                      "RiftWii installed this downloadable content from WADs.\ntitle = %016llx\ncontents = %u\n",
                      static_cast<unsigned long long>(metadata.tmd.title_id),
                      static_cast<unsigned>(merged.contents.size()));
        write_file(stage + "/" + kInstalledDlcMarker, text, std::strlen(text), error);
    }
    if (error.empty() && std::rename(stage.c_str(), target.c_str()) != 0)
        error = "the SD card could not finish installing " + target + " (is it full or locked?)";
    // Either way the folder is put back in order: finished when the stage
    // is whole, the earlier install back otherwise.
    recover_title_folder(target);
    if (!error.empty()) return false;
    logf("DLC install: %s is in %s (%u of its contents written, %u listed in all).\n", path.c_str(), target.c_str(),
         static_cast<unsigned>(writes.size()), static_cast<unsigned>(merged.contents.size()));
    return true;
}

std::vector<std::string> find_installed_dlc(const std::string& game_id) {
    if (game_id.size() < 4) return {};
    // First, any of the game's title folders an install left half done
    // (a power cut between its renames) is put back in order.
    std::vector<std::string> interrupted;
    DIR* directory = opendir(kInstalledDlcRoot);
    if (!directory) return {};
    while (const dirent* entry = readdir(directory)) {
        const std::string name = entry->d_name;
        for (const char* suffix : {kStageSuffix, kOldSuffix}) {
            const std::size_t length = std::strlen(suffix);
            if (name.size() == 4 + length && name.compare(4, length, suffix) == 0 &&
                dlc_title_for_game(game_id, name.substr(0, 4)))
                interrupted.push_back(name.substr(0, 4));
        }
    }
    closedir(directory);
    for (const std::string& code : interrupted) recover_title_folder(std::string(kInstalledDlcRoot) + "/" + code);

    std::vector<InstalledDlcFolder> folders;
    directory = opendir(kInstalledDlcRoot);
    if (!directory) return {};
    while (const dirent* entry = readdir(directory)) {
        const std::string name = entry->d_name;
        // A title's folder is its four-letter code; the stage and replaced
        // folders are longer and never served.
        if (name.size() != 4 || !dlc_title_for_game(game_id, name)) continue;
        const std::string folder = std::string(kInstalledDlcRoot) + "/" + name;
        InstalledDlcFolder found;
        found.name = name;
        found.is_directory = is_folder(folder);
        found.has_marker = installed_by_riftwii(folder);
        found.has_tmd = is_file(folder + "/title.tmd");
        folders.push_back(found);
    }
    closedir(directory);
    return installed_dlc_for_game(game_id, folders);
}

}  // namespace riftwii::wii
