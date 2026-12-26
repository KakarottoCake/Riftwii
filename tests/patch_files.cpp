// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "patch_files.hpp"
#include "riftwii/checkedalloc.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>
#include <utility>
#include <dirent.h>
#include <sys/stat.h>

namespace riftwii {

FileByteSource::FileByteSource(std::string path, std::uint64_t size)
    : path_(std::move(path)), size_(size) {}

OpenStatus FileByteSource::open(const std::string& path, std::unique_ptr<FileByteSource>& out,
                                std::string& error) {
    if (path.empty()) {
        error = "empty file path";
        return OpenStatus::Invalid;
    }
    if (path.find('\0') != std::string::npos) {
        error = "embedded null in file path";
        return OpenStatus::Invalid;
    }
    struct stat st;
    std::memset(&st, 0, sizeof(st));
    if (::stat(path.c_str(), &st) != 0) {
        const int err = errno;
        if (err == ENOENT || err == ENOTDIR) {
            error = "no such file '" + path + "'";
            return OpenStatus::NotFound;
        }
        error = "cannot stat file '" + path + "': " + std::strerror(err);
        return OpenStatus::IoError;
    }
    if (!S_ISREG(st.st_mode)) {
        error = "not a regular file '" + path + "'";
        return OpenStatus::Invalid;
    }
    // A negative st_size can only mean a 32-bit off_t has wrapped, i.e. the
    // file is far beyond the cap.
    if (st.st_size < 0) {
        error = "file too large '" + path + "'";
        return OpenStatus::TooLarge;
    }
    const std::uint64_t size = static_cast<std::uint64_t>(st.st_size);
    if (size > kMaxFileBytes) {
        error = "file too large '" + path + "'";
        return OpenStatus::TooLarge;
    }
    // Prove readability now so a permission problem is reported at preflight
    // rather than as a mysterious read failure later.
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) {
        const int err = errno;
        error = "cannot open file '" + path + "': " + std::strerror(err);
        return (err == ENOENT || err == ENOTDIR) ? OpenStatus::NotFound : OpenStatus::IoError;
    }
    std::fclose(f);
    // The object and its copy of the path, both checked: the copy is made
    // here and moved in, so the constructor allocates nothing.
    out.reset();
    std::string path_copy;
    if (try_reserve(path_copy, path.size())) {
        path_copy = path;
        out.reset(new (std::nothrow) FileByteSource(std::move(path_copy), size));
    }
    if (!out) {
        error = "allocation failure";
        return OpenStatus::IoError;
    }
    error.clear();
    return OpenStatus::Ok;
}

std::uint64_t FileByteSource::size() const {
    return size_;
}

bool FileByteSource::read(std::uint64_t offset, std::uint8_t* destination,
                          std::size_t length) const {
    if (offset > size_ || static_cast<std::uint64_t>(length) > size_ - offset) {
        return false;
    }
    if (length == 0) {
        return true;
    }
    if (destination == nullptr) {
        return false;
    }
    // fseek positions with `long`; the cap keeps every valid offset inside
    // its range, and the guard makes that assumption explicit.
    if (offset > static_cast<std::uint64_t>(std::numeric_limits<long>::max())) {
        return false;
    }
    // A separate handle keeps concurrent reads from sharing a file position.
    std::FILE* f = std::fopen(path_.c_str(), "rb");
    if (f == nullptr) {
        return false;
    }
    if (std::fseek(f, static_cast<long>(offset), SEEK_SET) != 0) {
        std::fclose(f);
        return false;
    }
    std::size_t done = 0;
    while (done < length) {
        std::size_t got = std::fread(destination + done, 1, length - done, f);
        if (got == 0) {
            if (std::ferror(f) != 0) {
                std::fclose(f);
                return false;
            }
            break;  // EOF: tested size above, so this means truncation raced us.
        }
        done += got;
    }
    std::fclose(f);
    return done == length;
}

DirectoryProvider::DirectoryProvider(std::string disc_root, std::string sd_root)
    : disc_root_(std::move(disc_root)), sd_root_(std::move(sd_root)) {}

static OpenStatus list_native_directory(const std::string& native_path, std::vector<ExternalEntry>& out, std::string& error) {
    DIR* dir = opendir(native_path.c_str());
    if (!dir) {
        const int err = errno;
        error = std::string("opendir: ") + std::strerror(err);
        return (err == ENOENT || err == ENOTDIR) ? OpenStatus::NotFound : OpenStatus::IoError;
    }
    std::vector<ExternalEntry> entries;
    for (;;) {
        errno = 0;
        const dirent* e = readdir(dir);
        if (!e) {
            if (errno != 0) {
                error = std::string("readdir: ") + std::strerror(errno);
                closedir(dir);
                return OpenStatus::IoError;
            }
            break;
        }
        const std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        ExternalEntry entry;
        entry.name = name;
        bool known = false;
#ifdef DT_DIR
        if (e->d_type == DT_DIR) {
            entry.is_directory = true;
            known = true;
        } else if (e->d_type == DT_REG) {
            known = true;
        }
#endif
        if (!known) {
            struct stat st;
            const std::string full = native_path + "/" + name;
            if (stat(full.c_str(), &st) != 0) {
                error = "stat '" + full + "': " + std::strerror(errno);
                closedir(dir);
                return OpenStatus::IoError;
            }
            entry.is_directory = S_ISDIR(st.st_mode);
        }
        entries.push_back(std::move(entry));
    }
    closedir(dir);
    out = std::move(entries);
    error.clear();
    return OpenStatus::Ok;
}

OpenStatus DirectoryProvider::list_external(const std::string& sd_dir, std::vector<ExternalEntry>& out,
                                            std::string& error) {
    if (sd_dir.empty() || sd_dir[0] != '/') {
        error = "external folder must be absolute";
        return OpenStatus::Invalid;
    }
    return list_native_directory(join(sd_root_, sd_dir), out, error);
}

std::string DirectoryProvider::join(const std::string& root, const std::string& abs_path) {
    std::string r = root;
    while (r.size() > 1 && (r.back() == '/' || r.back() == '\\')) {
        r.pop_back();
    }
    if (r.empty()) r = ".";
    return r + abs_path;  // abs_path always starts with '/'.
}

OpenStatus DirectoryProvider::open_disc(const std::string& disc_path,
                                        std::unique_ptr<ByteSource>& out, std::string& error) {
    if (disc_path.empty() || disc_path[0] != '/') {
        error = "disc path must be absolute '" + disc_path + "'";
        return OpenStatus::Invalid;
    }
    std::unique_ptr<FileByteSource> f;
    const OpenStatus status = FileByteSource::open(join(disc_root_, disc_path), f, error);
    if (status != OpenStatus::Ok) {
        error = "disc file '" + disc_path + "' " + to_string(status) + ": " + error;
        return status;
    }
    out = std::move(f);
    return OpenStatus::Ok;
}

OpenStatus DirectoryProvider::open_external(const std::string& sd_path,
                                            std::unique_ptr<ByteSource>& out, std::string& error) {
    if (sd_path.empty() || sd_path[0] != '/') {
        error = "external path must be absolute";
        return OpenStatus::Invalid;
    }
    std::unique_ptr<FileByteSource> f;
    const OpenStatus status = FileByteSource::open(join(sd_root_, sd_path), f, error);
    if (status != OpenStatus::Ok) {
        error = "external file '" + sd_path + "' " + to_string(status) + ": " + error;
        return status;
    }
    out = std::move(f);
    return OpenStatus::Ok;
}

}  // namespace riftwii
