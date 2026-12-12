// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gcpatch.hpp"

#include <dirent.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "log.hpp"
#include "memlimits.hpp"
#include "progress.hpp"
#include "usbcatalog.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/imagecache.hpp"
#include "riftwii/vcdiff.hpp"
#include "riftwii/imagevolume.hpp"

namespace riftwii::wii {

namespace {

// The Wii's share of memory for preparing, sized for the menu, which has
// about 30 MB free with its covers and music loaded: a window (8 MB in
// xdelta3's patches) and its data, its copy window read at once up to
// 4 MB, larger ones through 2 MB of cache. With 8 MB each, Super Mario
// Eclipse ran the menu out of memory in its third window.
VcdiffLimits wii_limits() {
    VcdiffLimits l;
    l.max_window = 32u << 20;
    l.whole_copy_window = 4u << 20;
    l.cache_block = 64u << 10;
    l.cache_blocks = 32;
    return l;
}

// A file on the card, or (to read only) an original on the USB drive,
// through the menu's view of it (usbcatalog.hpp).
struct File {
    std::FILE* f = nullptr;
    std::uint64_t size = 0;
    std::string usb_path;  // set: read from the USB drive
    explicit File(const std::string& path, const char* mode = "rb") {
        if (riftwii::is_usb_path(path) && mode[0] == 'r') {
            if (read_usb_range(path, 0, nullptr, 0, size)) usb_path = path;
            return;
        }
        f = std::fopen(path.c_str(), mode);
        // The size from the directory entry, not a seek to the end, which in
        // libfat follows the file's whole cluster chain: the list's patch
        // check opens every GameCube original at every start.
        struct stat st;
        if (f && mode[0] == 'r') {
            if (fstat(fileno(f), &st) != 0 || st.st_size <= 0) {
                std::fclose(f);
                f = nullptr;
                return;
            }
            size = static_cast<std::uint64_t>(st.st_size);
        }
    }
    bool ok() const { return f != nullptr || !usb_path.empty(); }
    ~File() {
        if (f) std::fclose(f);
    }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    VcdiffReadFn reader() {
        return [this](std::uint64_t at, void* out, std::size_t n) {
            if (!usb_path.empty()) {
                std::uint64_t whole = 0;
                return read_usb_range(usb_path, at, static_cast<std::uint8_t*>(out), n, whole);
            }
            return fseeko(f, static_cast<off_t>(at), SEEK_SET) == 0 && std::fread(out, 1, n, f) == n;
        };
    }
};

bool ends_with(const std::string& s, const char* tail) {
    const std::size_t n = std::strlen(tail);
    if (s.size() < n) return false;
    for (std::size_t i = 0; i < n; ++i)
        if (std::tolower(static_cast<unsigned char>(s[s.size() - n + i])) != tail[i]) return false;
    return true;
}

std::vector<std::string> list_patches() {
    std::vector<std::string> out;
    DIR* d = opendir(kGcPatchDir);
    if (!d) return out;
    while (dirent* e = readdir(d)) {
        const std::string name = e->d_name;
        if (name[0] == '.') continue;
        if (ends_with(name, ".xdelta") || ends_with(name, ".vcdiff")) out.push_back(std::string(kGcPatchDir) + "/" + name);
    }
    closedir(d);
    return out;
}

// The launch screen's bar (progress.hpp) while a patch is applied: 0 to
// 99%, the label with the time left once there is enough to go by,
// redrawn at most twice a second (each redraw costs the copy time).
void show_progress(const std::string& id, std::uint64_t done, std::uint64_t total, u64 start, u64& last_label) {
    const u64 now = gettime();
    if (last_label != 0 && ticks_to_millisecs(now - last_label) < 500) return;
    last_label = now;
    const unsigned elapsed = static_cast<unsigned>(ticks_to_secs(now - start));
    char label[64];
    if (done == 0 || total == 0 || elapsed < 5) {
        std::snprintf(label, sizeof(label), "Preparing %s from its patch (once)", id.c_str());
    } else {
        const std::uint64_t left = std::uint64_t(elapsed) * (total - done) / done;
        if (left >= 60)
            std::snprintf(label, sizeof(label), "Preparing %s (once): about %u min %02u s left", id.c_str(),
                          static_cast<unsigned>(left / 60), static_cast<unsigned>(left % 60));
        else
            std::snprintf(label, sizeof(label), "Preparing %s (once): about %u s left", id.c_str(),
                          static_cast<unsigned>(left));
    }
    const int percent = total ? static_cast<int>(done * 99 / total) : 0;
    ProgressStage(label, percent);
}

}  // namespace

void ScanGcPatches(std::vector<ImageGame>& games, bool (*stop)()) {
    const std::vector<std::string> patches = list_patches();
    if (patches.empty()) return;
    std::vector<ImageGame> found;
    for (const std::string& path : patches) {
        if (stop && stop()) return;
        File patch(path);
        if (!patch.ok()) continue;
        bool listed = false;
        bool dropped = false;
        // Why each GameCube game was not its original, for the log: a
        // tester's patch matched none and the log could not say why.
        std::string why;
        for (const ImageGame& g : games) {
            if (stop && stop()) return;
            // The original on the card or the USB drive (the list scanned:
            // ScanGcImages' or ScanUsbGcImages'); the game is made on the card.
            if (!g.gamecube || !g.gc_patch_source.empty()) continue;
            // A patch is applied to an ISO's bytes as they are on the card,
            // not to the disc inside an RVZ.
            if (g.format == UsbImageFormat::Rvz) continue;
            File original(g.path);
            if (!original.ok()) continue;
            std::vector<std::uint8_t> head;
            bool checked = false;
            std::string error;
            // At every start, while the list is made: a damaged patch that
            // still asked for too much memory must not end RiftWii (BUG-02).
            OutOfMemoryScope out_of_memory;
            const bool read_head = vcdiff_head(patch.reader(), patch.size, original.reader(), original.size, 0x60,
                                               head, checked, error, wii_limits());
            if (!read_head && out_of_memory.failed()) {
                error = "the patch asks for more memory than RiftWii has (is the file damaged?)";
            }
            if (!read_head) {
                why += (why.empty() ? "" : "; ") + g.id + ": " + error;
                continue;  // not this one's original
            }
            if (!checked) {
                logf("GameCube patch %s: no checksum to tell its original by; not listed\n", path.c_str());
                break;
            }
            ImageGame x;
            x.device = ImageDevice::Sd;
            x.path = path;
            x.format = UsbImageFormat::Iso;
            x.id.assign(reinterpret_cast<const char*>(head.data()), 6);
            // Patch output is untrusted too: this ID names the generated
            // image and its choices file when the player launches it.
            if (!valid_gc_image_id(x.id)) {
                logf("GameCube patch %s: its game ID cannot safely name a folder, so it is not listed.\n", path.c_str());
                listed = true;
                break;
            }
            x.disc_number = head[6];
            x.revision = head[7];
            x.title.assign(reinterpret_cast<const char*>(head.data() + 0x20),
                           strnlen(reinterpret_cast<const char*>(head.data() + 0x20), 0x40));
            x.checked = true;
            x.gamecube = true;
            x.gc_patch_source = g.path;
            bool have = false;
            for (ImageGame& other : games) {
                if (!other.gamecube || other.id != x.id || !other.gc_patch_source.empty()) continue;
                // A replaced output must not make the patch disappear.
                if (other.cached_gamecube && !refresh_cached_gamecube(other)) {
                    other.cached_gamecube = false;
                    other.path.clear();
                    dropped = true;
                    continue;
                }
                if (other.id == x.id) {
                    have = true;
                    break;
                }
            }
            logf("GameCube patch %s: makes %s \"%s\" from %s%s\n", path.c_str(), x.id.c_str(), x.title.c_str(),
                 x.gc_patch_source.c_str(), have ? " (already there: not listed)" : "");
            if (!have) found.push_back(std::move(x));
            listed = true;
            break;
        }
        // Both loops hold references into games. Remove failed copies only
        // after leaving them, before another patch can use a stale ID.
        if (dropped) {
            games.erase(std::remove_if(games.begin(), games.end(), [](const ImageGame& game) {
                return game.path.empty();
            }), games.end());
        }
        if (!listed)
            logf("GameCube patch %s: none of the GameCube games is its original (%s)\n", path.c_str(),
                 why.empty() ? "no GameCube ISO on the SD card" : why.c_str());
    }
    for (ImageGame& x : found) games.push_back(std::move(x));
}

bool GcPatchSpace(const GcImage& image, std::uint64_t& need, std::uint64_t& have) {
    File original(image.patch_source);
    if (!original.ok()) return false;
    need = original.size + (64u << 20);
    have = 0;
    struct statvfs vfs;
    if (statvfs("sd:/", &vfs) == 0) have = std::uint64_t(vfs.f_bavail) * vfs.f_frsize;
    return true;
}

bool PrepareGcPatch(GcImage& image, std::string& error, const GcPrepareProgress& caller_progress) {
    const std::string dir = "sd:/games/" + image.id;
    const std::string final_path = dir + "/game.iso";
    const std::string part = dir + "/game.iso.part";
    File patch(image.path), original(image.patch_source);
    if (!patch.ok() || !original.ok()) {
        error = "cannot open " + std::string(patch.ok() ? image.patch_source : image.path);
        return false;
    }
    // A part left by an earlier try that ended without cleaning up (out of
    // memory restarts RiftWii from inside the patch) would count against
    // the free space this one needs.
    std::remove(part.c_str());
    struct statvfs vfs;
    if (statvfs("sd:/", &vfs) == 0) {
        const std::uint64_t free_bytes = std::uint64_t(vfs.f_bavail) * vfs.f_frsize;
        if (free_bytes < original.size + (64u << 20)) {
            error = "the SD card needs " + std::to_string((original.size >> 20) + 64) + " MB free to prepare this game (" +
                    std::to_string(free_bytes >> 20) + " MB free)";
            return false;
        }
    }
    mkdir("sd:/games", 0777);
    mkdir(dir.c_str(), 0777);
    std::remove(part.c_str());
    logf("GameCube: preparing %s from %s and %s, once; it is kept as %s\n", image.id.c_str(), image.patch_source.c_str(),
         image.path.c_str(), final_path.c_str());
    bool ok;
    VcdiffStats stats;
    {
        File out(part, "w+b");
        if (!out.f) {
            error = "cannot write " + part;
            return false;
        }
        std::setvbuf(out.f, nullptr, _IOFBF, 256 << 10);
        std::uint64_t written = 0;
        int shown = -1;
        const u64 start = gettime();
        u64 last_label = 0;
        if (!caller_progress) ProgressStage("Preparing the game from its patch (once)", 0);
        ok = mem::GuardLaunchMemory(error, [&] { return apply_vcdiff(
            patch.reader(), patch.size, original.reader(), original.size,
            [&](const std::uint8_t* d, std::size_t n) {
                if (std::fwrite(d, 1, n, out.f) != n) return false;
                written += n;
                return true;
            },
            [&](std::uint64_t at, void* dst, std::size_t n) {
                // Windows that copy from earlier output read it back.
                std::fflush(out.f);
                const bool r = fseeko(out.f, static_cast<off_t>(at), SEEK_SET) == 0 && std::fread(dst, 1, n, out.f) == n;
                fseeko(out.f, 0, SEEK_END);
                return r;
            },
            [&](std::uint64_t done, std::uint64_t total) {
                const int pct = static_cast<int>(done * 100 / (total ? total : 1));
                if (!caller_progress) show_progress(image.id, done, total, start, last_label);
                if (pct / 5 != shown / 5) {
                    shown = pct;
                    logf("Preparing %s: %d%% (%llu MB, %u s)\n", image.id.c_str(), pct,
                         static_cast<unsigned long long>(written >> 20),
                         static_cast<unsigned>(ticks_to_secs(gettime() - start)));
                }
                return !caller_progress || caller_progress(done, total);
            },
            error, wii_limits(), &stats); });
        if (ok && std::fflush(out.f) != 0) {
            ok = false;
            error = "cannot write " + part;
        }
    }
    if (!ok) {
        std::remove(part.c_str());
        if (error == "stopped") {
            logf("GameCube: preparing %s was stopped; the partial file is deleted\n", image.id.c_str());
            return false;
        }
        error = "preparing " + image.id + ": " + error;
        return false;
    }
    if (std::rename(part.c_str(), final_path.c_str()) != 0) {
        std::remove(part.c_str());
        error = "cannot rename " + part;
        return false;
    }
    if (!caller_progress) ProgressStage("Starting the game", 100);
    logf("GameCube: %s prepared (the original read %llu times, %llu MB)\n", final_path.c_str(),
         static_cast<unsigned long long>(stats.source_reads), static_cast<unsigned long long>(stats.source_bytes >> 20));
    image.path = final_path;
    image.patch_source.clear();
    return true;
}

}  // namespace riftwii::wii
