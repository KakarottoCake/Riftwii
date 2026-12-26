// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "textfile.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cstdio>

#include "log.hpp"
#include "riftwii/checkedalloc.hpp"

namespace riftwii::wii {

bool FileExists(const std::string& path) {
    struct stat info;
    return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode);
}

bool ReadBoundedFile(const std::string& path, std::size_t limit, std::vector<std::uint8_t>& bytes) {
    struct stat status;
    if (stat(path.c_str(), &status) != 0 || status.st_size < 0 ||
        static_cast<std::uint64_t>(status.st_size) > limit || !S_ISREG(status.st_mode)) return false;
    if (!try_resize(bytes, static_cast<std::size_t>(status.st_size))) return false;
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return false;
    bool ok = std::fread(bytes.data(), 1, bytes.size(), file) == bytes.size();
    ok = std::fclose(file) == 0 && ok;
    return ok;
}

bool ReadTextFile(const std::string& path, std::string& out, std::size_t cap) {
    out.clear();
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return false;
    if (st.st_size < 0 || static_cast<unsigned long long>(st.st_size) > cap) {
        logf("%s is %lld bytes, more than the %u RiftWii reads; left alone\n", path.c_str(),
             static_cast<long long>(st.st_size), static_cast<unsigned>(cap));
        return false;
    }
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    if (!try_resize(out, static_cast<std::size_t>(st.st_size))) {
        std::fclose(f);
        logf("%s is %lld bytes, more than there is memory for; left alone\n", path.c_str(),
             static_cast<long long>(st.st_size));
        return false;
    }
    const std::size_t wanted = out.size();
    const std::size_t got = wanted == 0 ? 0 : std::fread(&out[0], 1, wanted, f);
    std::fclose(f);
    // Fewer bytes than the file holds is a read error (a bad sector, the
    // card pulled): not the file. Callers then try their backup copy
    // (ReadReplacedFile, settings.txt's .part and .bak) instead of using a
    // file cut short.
    if (got != wanted) {
        logf("%s: read %u of its %u bytes; not used\n", path.c_str(), static_cast<unsigned>(got),
             static_cast<unsigned>(wanted));
        out.clear();
        return false;
    }
    return true;
}

namespace {

// ReadWholeFile for a string or a byte vector: both hold the file as it is.
// False also when there is no memory for the whole file (a pack's file
// sizes it, so it is checked).
template <typename Buffer>
bool read_whole(const std::string& path, Buffer& out) {
    using Byte = typename Buffer::value_type;
    out.clear();
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    // The whole file in one read when its size can be told, so a large
    // pack XML is not copied about as the string grows; then chunks until
    // the end, for a file whose size was not known (or that grew).
    long size = -1;
    if (std::fseek(f, 0, SEEK_END) == 0) size = std::ftell(f);
    std::rewind(f);
    if (size > 0) {
        if (!try_resize(out, static_cast<std::size_t>(size))) {
            std::fclose(f);
            logf("%s: no memory for its %ld bytes\n", path.c_str(), size);
            return false;
        }
        out.resize(std::fread(&out[0], 1, out.size(), f));
    }
    constexpr std::size_t kChunk = 4096;
    int next = std::fgetc(f);
    while (next != EOF) {
        // Grown twofold, as the library would, but checked.
        const std::size_t had = out.size() + 1;
        if (!try_reserve(out, std::max(had + kChunk, out.capacity() * 2))) {
            std::fclose(f);
            logf("%s: no memory for more than its first %u bytes\n", path.c_str(), static_cast<unsigned>(had - 1));
            return false;
        }
        out.push_back(static_cast<Byte>(next));
        out.resize(had + kChunk);
        out.resize(had + std::fread(&out[had], 1, kChunk, f));
        next = std::fgetc(f);
    }
    std::fclose(f);
    return true;
}

}  // namespace

bool ReadWholeFile(const std::string& path, std::string& out) { return read_whole(path, out); }

bool ReadWholeFile(const std::string& path, std::vector<std::uint8_t>& out) { return read_whole(path, out); }

// libfat's rename refuses a name that is taken, so the old file is moved
// aside before the new one takes its name (and a .bak from an earlier save
// is removed first).
static FileResult Replace(const std::string& path, const void* data, std::size_t size, bool picture) {
    const std::string temp = path + ".part";
    const FileResult written = WriteFileResult(temp, data, size);
    if (written != FileResult::Ok) {
        std::remove(temp.c_str());
        return written;
    }
    const std::string backup = path + ".bak";
    struct stat present;
    const bool had_old = stat(path.c_str(), &present) == 0;
    if (had_old && picture && !S_ISREG(present.st_mode)) {
        std::remove(temp.c_str());
        return FileResult::RenameFailed;
    }
    if (had_old) {
        std::remove(backup.c_str());
        if (std::rename(path.c_str(), backup.c_str()) != 0) {
            std::remove(temp.c_str());
            return FileResult::RenameFailed;
        }
    }
    if (std::rename(temp.c_str(), path.c_str()) != 0) {
        if (had_old && std::rename(backup.c_str(), path.c_str()) != 0) {
            logf("%s could not be saved, and the file before it could not be put back: it is kept as %s\n", path.c_str(),
                 backup.c_str());
        }
        if (picture) std::remove(temp.c_str());
        return FileResult::RenameFailed;
    }
    std::remove(backup.c_str());
    return FileResult::Ok;
}

bool ReplacePictureFile(const std::string& path, const void* data, std::size_t size) {
    return Replace(path, data, size, true) == FileResult::Ok;
}

FileResult ReplaceFileResult(const std::string& path, const void* data, std::size_t size) {
    return Replace(path, data, size, false);
}

bool ReplaceWholeFile(const std::string& path, const void* data, std::size_t size) {
    return ReplaceFileResult(path, data, size) == FileResult::Ok;
}

bool ReplaceKeepingReadableBackup(const std::string& path, const void* data, std::size_t size, bool from_backup) {
    if (!from_backup) return ReplaceWholeFile(path, data, size);
    const std::string backup = path + ".bak";
    const std::string part = path + ".part";
    const std::string bad = path + ".bad";
    if (!WriteWholeFile(part, data, size)) {
        std::remove(part.c_str());
        return false;
    }
    // Only a main file that is surely there is moved aside. Anything else
    // (gone, or a stat that failed) leaves it be, and the rename below then
    // fails rather than replace a file it did not move.
    struct stat present;
    const bool had_main = stat(path.c_str(), &present) == 0;
    if (had_main) {
        std::remove(bad.c_str());
        if (std::rename(path.c_str(), bad.c_str()) != 0) {
            std::remove(part.c_str());
            return false;
        }
    }
    if (std::rename(part.c_str(), path.c_str()) != 0) {
        if (had_main) std::rename(bad.c_str(), path.c_str());
        std::remove(part.c_str());
        return false;
    }
    std::remove(backup.c_str());
    std::remove(bad.c_str());
    return true;
}

bool ReadReplacedFile(const std::string& path, std::string& out, std::size_t cap) {
    // The main file first; the backup when it is gone (a save cut between
    // its two renames) or can't be read (over the cap, a bad sector).
    // A .part left by a first save is not read: it may be cut short.
    struct stat present;
    if (stat(path.c_str(), &present) == 0 && ReadTextFile(path, out, cap)) return true;
    return ReadTextFile(path + ".bak", out, cap);
}

}  // namespace riftwii::wii
