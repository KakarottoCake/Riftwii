// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ftpfiles.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <gccore.h>
#include <malloc.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "riftwii/nandlist.hpp"

namespace riftwii::wii {
namespace {

using ftp::Op;
using Size = unsigned long long;

struct Path {
    bool nand;
    bool mount;
    std::string file;
    alignas(32) char name[64] = {};

    explicit Path(const std::string& path)
        : nand(path.rfind("/nand/", 0) == 0 || path == "/nand"), mount(path == "/sd" || path == "/usb") {
        if (nand) {
            file = "/title/00010000";
            if (path.size() >= 14) file += "/" + path.substr(6, 8) + "/data" + path.substr(14);
            if (file.size() < sizeof(name)) std::memcpy(name, file.c_str(), file.size() + 1);
        } else {
            const auto slash = path.find('/', 1);
            file = path.substr(1, slash - 1) + ":" + (slash == std::string::npos ? "/" : path.substr(slash));
        }
    }
};

enum class Kind { Missing, File, Folder, Error };

Kind inspect(const Path& path, Size& size) {
    size = 0;
    // A volume root need not have a FAT directory entry. Probe it the
    // same way as a listing instead of treating a failed stat as absent.
    if (path.mount) {
        DIR* dir = opendir(path.file.c_str());
        if (!dir) return Kind::Error;
        closedir(dir);
        return Kind::Folder;
    }
    if (!path.nand) {
        struct stat info = {};
        if (stat(path.file.c_str(), &info) != 0) return errno == ENOENT ? Kind::Missing : Kind::Error;
        if (S_ISDIR(info.st_mode)) return Kind::Folder;
        if (!S_ISREG(info.st_mode) || info.st_size < 0) return Kind::Error;
        size = info.st_size;
        return Kind::File;
    }
    if (!path.name[0]) return Kind::Error;
    u32 count = 0;
    const s32 listed = ISFS_ReadDir(path.name, nullptr, &count);
    if (listed >= 0) return Kind::Folder;
    const s32 fd = ISFS_Open(path.name, ISFS_OPEN_READ);
    if (fd < 0) return fd == kNandNotFound && listed == kNandNotFound ? Kind::Missing : Kind::Error;
    alignas(32) fstats stats = {};
    const bool ok = ISFS_GetFileStats(fd, &stats) >= 0;
    const bool closed = ISFS_Close(fd) >= 0;
    size = stats.file_length;
    return ok && closed ? Kind::File : Kind::Error;
}

std::string facts(Kind kind, Size bytes) {
    return kind == Kind::Folder ? "type=dir; " : "type=file;size=" + std::to_string(bytes) + "; ";
}

// A listing and a file transfer never run together. Reuse the file buffer
// so the small root listing goes out in one write and large folders don't
// need one socket call per filename or an allocation for the whole list.
struct Listing {
    FtpStream& stream;
    FtpBuffer& buffer;
    unsigned used = 0;

    bool flush() {
        if (used && !stream.send(buffer, used)) return false;
        used = 0;
        return true;
    }

    bool append(const std::string& line) {
        if (line.size() > sizeof(buffer)) return false;
        if (line.size() > sizeof(buffer) - used && !flush()) return false;
        std::memcpy(buffer + used, line.data(), line.size());
        used += line.size();
        ++stream.entries;
        return true;
    }
};

bool entry(const ftp::Options& options, const ftp::Request& request, Listing& list, const std::string& name) {
    if (name == "." || name == ".." || name.find('/') != std::string::npos) return true;
    const std::string child = ftp::resolve(options, request.text, name);
    if (child.empty()) return true;
    Size bytes = 0;
    const Kind kind = inspect(Path(child), bytes);
    if (kind != Kind::File && kind != Kind::Folder) return true;
    const bool folder = kind == Kind::Folder;
    std::string line;
    if (request.op == Op::MachineList) {
        line = facts(kind, bytes);
    } else if (request.op == Op::List) {
        if (ftp::is_log_path(child)) line = folder ? "dr-xr-xr-x" : "-r--r--r--";
        else line = folder ? "drwxr-xr-x" : "-rw-r--r--";
        line += " 1 wii wii " + std::to_string(bytes) + " Jan 01  2000 ";
    }
    line += name + "\r\n";
    if (!list.append(line)) return false;
    if (request.text == "/") list.stream.roots += " " + name;
    return true;
}

bool listing(const ftp::Options& options, const ftp::Request& request, FtpStream& stream, FtpBuffer& buffer) {
    Listing list{stream, buffer};
    if (request.text == "/") {
        for (const char* name : {"sd", "usb", "nand"}) {
            if (!entry(options, request, list, name)) return false;
        }
        return list.flush();
    }
    Path path(request.text);
    if (path.nand) {
        std::vector<std::string> names;
        u32 count = 0;
        const auto read = [](void* context, char* list, u32* found) {
            return ISFS_ReadDir(static_cast<Path*>(context)->name, list, found);
        };
        const auto allocate = [](std::size_t size) { return memalign(32, size); };
        if (!path.name[0] || list_nand_with(read, &path, allocate, std::free, names, count) != NandList::Ok)
            return false;
        for (const auto& name : names) {
            if (!entry(options, request, list, name)) return false;
        }
        return list.flush();
    }
    DIR* dir = opendir(path.file.c_str());
    if (!dir) return false;
    bool ok = true;
    unsigned count = 0;
    while (ok) {
        errno = 0;
        const auto* item = readdir(dir);
        if (!item) {
            ok = errno == 0;
            break;
        }
        ok = ++count <= 65536 && entry(options, request, list, item->d_name);
    }
    closedir(dir);
    return ok && list.flush();
}

bool download(const Path& source, FtpStream& stream, FtpBuffer& buffer) {
    Size size = 0;
    if (inspect(source, size) != Kind::File) return false;
    const int fd = source.nand ? ISFS_Open(source.name, ISFS_OPEN_READ) : open(source.file.c_str(), O_RDONLY);
    if (fd < 0) return false;
    Size done = 0;
    bool ok = true;
    while (done < size) {
        const int bytes = source.nand ? ISFS_Read(fd, buffer, sizeof(buffer)) : read(fd, buffer, sizeof(buffer));
        if (bytes <= 0 || !stream.send(buffer, bytes)) {
            ok = false;
            break;
        }
        done += bytes;
        stream.progress(done, size);
    }
    const int result = source.nand ? ISFS_Close(fd) : close(fd);
    return ok && result >= 0 && done == size;
}

// A dropped connection must never truncate an old file. Stage the upload
// in its own directory and publish only after the last byte has been closed.
bool upload(const ftp::Options& options, const std::string& target, FtpStream& stream, FtpBuffer& buffer) {
    const Path destination(target);
    Size size = 0;
    const Kind before = inspect(destination, size);
    if (before != Kind::Missing && !(before == Kind::File && options.replace)) return false;
    const std::string folder = target.substr(0, target.rfind('/') + 1);
    // A power failure may have left an earlier upload or backup here.
    // Never overwrite those, and keep the folder usable on the next boot.
    std::string scratch;
    for (unsigned i = 0; i < 16; ++i) {
        const auto base = folder + ".rwftp" + std::to_string(i);
        if (inspect(Path(base + ".tmp"), size) != Kind::Missing) continue;
        if (!destination.nand && inspect(Path(base + ".bak"), size) != Kind::Missing) continue;
        scratch = base;
        break;
    }
    if (scratch.empty()) return false;
    const Path temp(scratch + ".tmp");
    const Path backup(scratch + ".bak");
    int fd = -1;
    u32 owner = 0;
    u16 group = 0;
    u8 flags = 0, user = 3, team = 3, other = 0;
    if (destination.nand) {
        if (!temp.name[0] || !destination.name[0]) return false;
        if (before == Kind::File &&
            ISFS_GetAttr(destination.name, &owner, &group, &flags, &user, &team, &other) < 0) return false;
        if (ISFS_CreateFile(temp.name, flags, user, team, other) < 0) return false;
        fd = ISFS_Open(temp.name, ISFS_OPEN_WRITE);
        if (fd < 0) {
            ISFS_Delete(temp.name);
            return false;
        }
    } else {
        fd = open(temp.file.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0666);
        if (fd < 0) return false;
    }
    Size done = 0;
    bool ok = false;
    while (true) {
        const int bytes = stream.receive(buffer, sizeof(buffer));
        if (bytes <= 0) {
            ok = bytes == 0;
            break;
        }
        if (done + bytes > (destination.nand ? 32ull << 20 : 0xffffffffull)) break;
        const int written = destination.nand ? ISFS_Write(fd, buffer, bytes) : write(fd, buffer, bytes);
        if (written != bytes) break;
        done += bytes;
        stream.progress(done, 0);
    }
    const int closed = destination.nand ? ISFS_Close(fd) : close(fd);
    ok = ok && closed >= 0 && inspect(destination, size) == before;
    if (destination.nand) {
        if (ok && before == Kind::File)
            ok = ISFS_SetAttr(temp.name, owner, group, flags, user, team, other) >= 0;
        if (ok && ISFS_Rename(temp.name, destination.name) >= 0) return true;
        ISFS_Delete(temp.name);
        return false;
    }
    const bool replace = before == Kind::File;
    if (ok && replace) {
        ok = inspect(backup, size) == Kind::Missing && rename(destination.file.c_str(), backup.file.c_str()) == 0;
    }
    if (ok) {
        if (rename(temp.file.c_str(), destination.file.c_str()) == 0) {
            if (replace) unlink(backup.file.c_str());
            return true;
        }
        if (replace) rename(backup.file.c_str(), destination.file.c_str());
    }
    unlink(temp.file.c_str());
    return false;
}

}  // namespace

bool FtpDirectory(const std::string& path) {
    Size size = 0;
    return path == "/" || inspect(Path(path), size) == Kind::Folder;
}

std::string FtpMachineInfo(const std::string& path) {
    Size size = 0;
    const Kind kind = path == "/" ? Kind::Folder : inspect(Path(path), size);
    if (kind != Kind::File && kind != Kind::Folder) return "550 Path unavailable";
    return "250-Listing\r\n " + facts(kind, size) + path + "\r\n250 End";
}

bool FtpSize(const std::string& path, Size& size) {
    return path != "/" && inspect(Path(path), size) == Kind::File;
}

bool FtpModify(const ftp::Request& request) {
    const Path path(request.text);
    Size size = 0;
    const Kind kind = inspect(path, size);
    if (request.op == Op::Make && kind == Kind::Missing) {
        return path.nand ? ISFS_CreateDir(path.name, 0, 3, 3, 0) >= 0 : mkdir(path.file.c_str(), 0777) == 0;
    }
    if (request.op == Op::Delete && kind == Kind::File)
        return path.nand ? ISFS_Delete(path.name) >= 0 : unlink(path.file.c_str()) == 0;
    if (request.op == Op::RemoveDir && kind == Kind::Folder)
        return path.nand ? ISFS_Delete(path.name) >= 0 : rmdir(path.file.c_str()) == 0;
    return false;
}

bool FtpTransfer(const ftp::Options& options, const ftp::Request& request, FtpStream& stream) {
    // Transfers are serialized on the server thread. Its stack includes
    // this buffer, aligned for ISFS, and is released when the thread ends.
    alignas(32) FtpBuffer buffer;
    if (request.op == Op::Upload) return upload(options, request.text, stream, buffer);
    if (request.op == Op::Download) return download(Path(request.text), stream, buffer);
    return listing(options, request, stream, buffer);
}

}  // namespace riftwii::wii
