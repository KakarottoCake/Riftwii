// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ftpfiles.hpp"
#include "ftprecovery.hpp"
#include "ftpio.hpp"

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

using ftp_engine::io;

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
        DIR* dir = io->opendir(path.file.c_str());
        if (!dir) return Kind::Error;
        io->closedir(dir);
        return Kind::Folder;
    }
    if (!path.nand) {
        struct stat info = {};
        if (io->stat(path.file.c_str(), &info) != 0) return io->last_error() == ENOENT ? Kind::Missing : Kind::Error;
        if (S_ISDIR(info.st_mode)) return Kind::Folder;
        if (!S_ISREG(info.st_mode) || info.st_size < 0) return Kind::Error;
        size = info.st_size;
        return Kind::File;
    }
    if (!path.name[0]) return Kind::Error;
    u32 count = 0;
    const s32 listed = io->ISFS_ReadDir(path.name, nullptr, &count);
    if (listed >= 0) return Kind::Folder;
    const s32 fd = io->ISFS_Open(path.name, ISFS_OPEN_READ);
    if (fd < 0) return fd == kNandNotFound && listed == kNandNotFound ? Kind::Missing : Kind::Error;
    alignas(32) fstats stats = {};
    const bool ok = io->ISFS_GetFileStats(fd, &stats) >= 0;
    const bool closed = io->ISFS_Close(fd) >= 0;
    size = stats.file_length;
    return ok && closed ? Kind::File : Kind::Error;
}

std::string facts(Kind kind, Size bytes) {
    return kind == Kind::Folder ? "type=dir; " : "type=file;size=" + std::to_string(bytes) + "; ";
}

// A listing owns the shared block only until its final flush.
struct Listing {
    FtpStream& stream;
    FtpBuffer& buffer;
    unsigned used = 0;

    bool append(const std::string& line) {
        if (line.size() > sizeof(buffer) - used) return false;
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

// Publication runs on one worker without yielding to other clients. One
// exclusive record per drive locates the old name without a tree walk.
const char* pending_path(bool usb) {
    return usb ? "usb:/.rwftp.pending" : "sd:/.rwftp.pending";
}

bool remember_original(const char* record, const std::string& path, FtpStream& stream) {
    const int fd = io->open(record, O_CREAT | O_EXCL | O_WRONLY, 0666);
    if (fd < 0) {
        const int error = io->last_error();
        if (error == EEXIST) stream.recovery_failed = true;
        return stream.storage_failure("create recovery record", error);
    }
    // Close a complete record before moving the only copy of the old file.
    const auto line = path + "\n";
    const int written = io->write(fd, line.data(), line.size());
    const int error = written < 0 ? io->last_error() : EIO;
    const int closed = io->close(fd);
    if (written == static_cast<int>(line.size()) && closed == 0) return true;
    const int failure = closed != 0 ? io->last_error() : error;
    io->unlink(record);
    return stream.storage_failure("write recovery record", failure);
}

struct Replacement {
    std::string folder;
    std::string backup;

    explicit Replacement(const std::string& path) {
        const auto slash = path.rfind('/');
        folder = path.substr(0, slash + 1) + ".rwftp.old";
        backup = folder + path.substr(slash);
    }

    // A published file and its predecessor can both survive a power loss.
    // A successful delete must not make that predecessor eligible for restore.
    bool prepare_delete(const std::string& target) const {
        struct stat info = {};
        if (io->stat(backup.c_str(), &info) != 0) return io->last_error() == ENOENT;
        if (!S_ISREG(info.st_mode) || !ftp::keep_aside(*io, backup, target)) return false;
        io->rmdir(folder.c_str());
        return true;
    }

    bool restore(const std::string& target, bool optional = false) const {
        struct stat info = {};
        if (io->stat(backup.c_str(), &info) != 0) return optional && io->last_error() == ENOENT;
        if (!S_ISREG(info.st_mode)) return false;
        if (io->stat(target.c_str(), &info) == 0 || io->last_error() != ENOENT) return false;
        if (io->rename(backup.c_str(), target.c_str()) != 0) return false;
        io->rmdir(folder.c_str());
        return true;
    }
};

// A backup is never allowed to replace an existing file. If both names
// survived, keep both for manual recovery and report the conflict.
bool recover_folder(const ftp::Options& options, const ftp::Request& request, const Path& path) {
    const std::string folder = path.file + (path.mount ? "" : "/") + ".rwftp.old";
    DIR* dir = io->opendir(folder.c_str());
    if (!dir) return true;
    bool ok = true;
    unsigned count = 0;
    while (const auto* item = io->readdir(dir)) {
        const std::string name = item->d_name;
        if (name == "." || name == "..") continue;
        if (++count > 16 || name.find('/') != std::string::npos) {
            ok = false;
            break;
        }
        const auto child = ftp::resolve(options, request.text, name);
        if (child.empty() || !ftp::writable(child)) continue;
        const Path target(child);
        if (!Replacement(target.file).restore(target.file)) ok = false;
    }
    io->closedir(dir);
    io->rmdir(folder.c_str());
    return ok;
}

}  // namespace

bool FtpRecover(const ftp::Options& options, bool usb) {
    const char* record = pending_path(usb);
    struct stat info = {};
    if (io->stat(record, &info) != 0) return io->last_error() == ENOENT;
    if (!S_ISREG(info.st_mode) || info.st_size < 0) return false;
    // The marker is closed before the first rename. A torn record cannot
    // tell us what to restore. Preserve it without blocking the entire drive.
    char line[481];
    std::string path;
    if (info.st_size > 0 && static_cast<Size>(info.st_size) <= sizeof(line)) {
        const int fd = io->open(record, O_RDONLY);
        if (fd < 0) return false;
        const int bytes = io->read(fd, line, info.st_size);
        // A transient read error is not evidence of an incomplete record.
        if (io->close(fd) != 0 || bytes != info.st_size) return false;
        if (line[bytes - 1] == '\n') path.assign(line, bytes - 1);
    }
    if (!ftp::recovery_target(options, usb, path)) {
        ftp::keep_aside(*io, record, record);
        return false;
    }

    const Path target(path);
    const Replacement original(target.file);
    Size size = 0;
    const Kind current = inspect(target, size);
    if (current == Kind::Missing) {
        if (!original.restore(target.file)) return false;
        io->changed(usb);
    } else if (current != Kind::File) {
        return false;
    }
    // A crash after publication can leave both files intact. Never select
    // a winner or erase either one. Other folders can still be updated.
    const bool clear = io->stat(original.backup.c_str(), &info) != 0 && io->last_error() == ENOENT;
    if (clear) io->rmdir(original.folder.c_str());
    return io->unlink(record) == 0 && clear;
}

FtpListing::~FtpListing() {
    if (directory) io->closedir(directory);
}

bool FtpListing::begin(const ftp::Options& options, const ftp::Request& request, FtpStream& stream) {
    if (request.text == "/") {
        if (options.sd) names.emplace_back("sd");
        if (options.usb) names.emplace_back("usb");
        if (options.nand) names.emplace_back("nand");
        return true;
    }
    Path path(request.text);
    if (path.nand) {
        u32 count = 0;
        const auto read = [](void* context, char* list, u32* found) {
            return io->ISFS_ReadDir(static_cast<Path*>(context)->name, list, found);
        };
        const auto allocate = [](std::size_t size) { return io->memalign(32, size); };
        return path.name[0] && list_nand_with(read, &path, allocate, std::free, names, count) == NandList::Ok;
    }
    if (options.protect && !recover_folder(options, request, path)) stream.recovery_failed = true;
    directory = io->opendir(path.file.c_str());
    return directory != nullptr;
}

int FtpListing::read(const ftp::Options& options, const ftp::Request& request, FtpStream& stream,
                     FtpBuffer& buffer) {
    Listing list{stream, buffer};
    const u32 start = io->millis();
    // One turn must fit in the shared buffer even for 255-byte names
    // with LIST metadata. Count hidden entries against the time budget too.
    for (unsigned i = 0; i < 32 && !done; ++i) {
        if (directory) {
            io->reset_error();
            const auto* item = io->readdir(directory);
            if (!item) {
                const int error = io->last_error();
                if (error) {
                    stream.storage_failure("read directory", error);
                    return -EIO;
                }
                done = true;
                break;
            }
            if (++cursor > 65536 || !entry(options, request, list, item->d_name)) return -EIO;
        } else {
            if (cursor == names.size()) {
                done = true;
                break;
            }
            if (!entry(options, request, list, names[cursor++])) return -EIO;
        }
        if (io->millis() - start >= 8) break;
    }
    return static_cast<int>(list.used);
}

void FtpUpload::Release::operator()(FtpUpload* upload) const {
    upload->~FtpUpload();
    std::free(upload);
}

bool FtpFile::begin(const ftp::Options& options, const ftp::Request& request, FtpStream& stream) {
    const auto& target = request.text;
    const Path destination(target);
    const unsigned generation = ftp::on_usb(target) ? io->usb_generation() : 0;
    nand = destination.nand;
    if (request.op == Op::Download) {
        if (inspect(destination, length) != Kind::File) return false;
        fd = nand ? io->ISFS_Open(destination.name, ISFS_OPEN_READ) : io->open(destination.file.c_str(), O_RDONLY);
        if (fd < 0) return stream.storage_failure("open", nand ? fd : io->last_error());
        return true;
    }
    if (request.op != Op::Upload || !options.protect) return false;
    // Stage each upload in its own directory. Check both names in case
    // another client is writing there or power failed in an older session.
    Size size = 0;
    Kind before = inspect(destination, size);
    const Replacement original(destination.file);
    if (!destination.nand && before == Kind::Missing) {
        if (!original.restore(destination.file, true)) {
            stream.recovery_failed = true;
            return false;
        }
        before = inspect(destination, size);
    }
    if (before != Kind::Missing && !(before == Kind::File && options.replace)) return false;
    const std::string folder = target.substr(0, target.rfind('/') + 1);
    replace = before == Kind::File;
    for (unsigned i = 0; i < 16; ++i) {
        const auto base = folder + ".rwftp" + std::to_string(i);
        if (inspect(Path(base + ".tmp"), size) != Kind::Missing) continue;
        if (!destination.nand && inspect(Path(base + ".bak"), size) != Kind::Missing) continue;
        scratch = base;
        break;
    }
    if (scratch.empty()) return stream.storage_failure("no staging file", 0);
    void* storage = io->memalign(alignof(FtpUpload), sizeof(FtpUpload));
    if (!storage) return stream.storage_failure("upload buffer", ENOMEM);
    decltype(upload) staged(new (storage) FtpUpload);
    if (generation && generation != io->usb_generation()) return stream.storage_failure("USB changed", ENODEV);
    staged->usb_generation = generation;
    const Path temp(scratch + ".tmp");
    if (destination.nand) {
        if (!temp.name[0] || !destination.name[0]) return false;
        if (before == Kind::File &&
            io->ISFS_GetAttr(destination.name, &owner, &group, &flags, &user, &team, &other) < 0) return false;
        const int created = io->ISFS_CreateFile(temp.name, flags, user, team, other);
        if (created < 0) return stream.storage_failure("create", created);
        fd = io->ISFS_Open(temp.name, ISFS_OPEN_WRITE);
        if (fd < 0) {
            io->ISFS_Delete(temp.name);
            return stream.storage_failure("open", fd);
        }
    } else {
        fd = io->open(temp.file.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0666);
        if (fd < 0) return stream.storage_failure("open", io->last_error());
    }
    upload = std::move(staged);
    return true;
}

bool FtpFile::close_handle(FtpStream& stream) {
    if (fd < 0) return true;
    const int closed = nand ? io->ISFS_Close(fd) : io->close(fd);
    fd = -1;
    if (closed < 0) return stream.storage_failure("close", nand ? closed : io->last_error());
    return true;
}

bool FtpFile::write(FtpStream& stream, const FtpBuffer& buffer, unsigned bytes, const std::string& expected) {
    auto& stage = *upload;
    if (bytes > sizeof(stage.block) - stage.used || stream.transferred + bytes > (nand ? 32ull << 20 : 0xffffffffull))
        return stream.storage_failure("file too large", EFBIG);
    stage.eof = bytes == 0;
    if (bytes) {
        stage.hash.received.update(buffer, bytes);
        std::memcpy(stage.block + stage.used, buffer, bytes);
        stage.used += bytes;
        stream.transferred += bytes;
        if (stage.used < sizeof(stage.block)) return true;
    }
    if (stage.eof && !stage.hash.matches_sender(expected)) return stream.verification_failure("sender checksum");
    if (stage.used) {
        if (!stage.hash.before_write(stage.block, stage.used)) return stream.verification_failure("buffer checksum");
        if (stage.usb_generation) {
            const int error = ftp::write_usb_block(*io, fd, stage.usb_generation, stage.block, stage.used,
                                                   stream.transferred - stage.used, stream.write_retries);
            if (error) return stream.storage_failure("USB write", error);
        } else {
            const int written = nand ? io->ISFS_Write(fd, stage.block, stage.used) : io->write(fd, stage.block, stage.used);
            if (written < 0) return stream.storage_failure("write", nand ? written : io->last_error());
            if (static_cast<unsigned>(written) != stage.used) return stream.storage_failure("short write", written);
        }
        stage.used = 0;
    }

    // Check FAT files in bounded ranges to avoid a long silence after
    // the last packet. NAND files are capped and have no append mode.
    if (!stage.eof && (nand || stream.transferred - stage.verified < (4u << 20))) return true;
    if (!close_handle(stream)) return false;
    const Path temp(scratch + ".tmp");
    Size size = 0;
    if (inspect(temp, size) != Kind::File || size != stream.transferred)
        return stream.verification_failure("staged size");
    fd = nand ? io->ISFS_Open(temp.name, ISFS_OPEN_READ) : io->open(temp.file.c_str(), O_RDONLY);
    if (fd < 0) return stream.storage_failure("reopen", nand ? fd : io->last_error());
    if (stage.verified) {
        const auto offset = io->lseek(fd, stage.verified, SEEK_SET);
        if (offset < 0 || static_cast<Size>(offset) != stage.verified)
            return stream.storage_failure("verify offset", io->last_error());
    }
    stage.checking = true;
    return true;
}

// One disk read per turn, so another client can still browse or transfer.
int FtpFile::verify_block(FtpStream& stream) {
    auto& stage = *upload;
    if (stage.usb_generation && stage.usb_generation != io->usb_generation()) {
        stream.storage_failure("USB changed", ENODEV);
        return -EIO;
    }
    const Size left = stream.transferred - stage.verified;
    if (left) {
        const unsigned count = left < sizeof(stage.block) ? static_cast<unsigned>(left) : sizeof(stage.block);
        const int bytes = nand ? io->ISFS_Read(fd, stage.block, count) : io->read(fd, stage.block, count);
        if (bytes != static_cast<int>(count)) {
            stream.storage_failure("verify read", !nand && bytes < 0 ? io->last_error() : bytes);
            return -EIO;
        }
        stage.hash.reopened.update(stage.block, count);
        stage.verified += count;
        if (stage.verified < stream.transferred) return bytes;
    }
    if (!stage.hash.readback_matches()) {
        stream.verification_failure("readback checksum");
        return -EIO;
    }
    if (stage.eof) return 0;
    if (!close_handle(stream)) return -EIO;
    const Path temp(scratch + ".tmp");
    fd = io->open(temp.file.c_str(), O_WRONLY | O_APPEND);
    if (fd < 0) {
        stream.storage_failure("resume staging", io->last_error());
        return -EIO;
    }
    stage.checking = false;
    return 1;
}

int FtpFile::read(FtpStream& stream, FtpBuffer& buffer) {
    const Size left = length - stream.transferred;
    if (!left) return 0;
    const unsigned count = left < sizeof(buffer) ? static_cast<unsigned>(left) : sizeof(buffer);
    const int bytes = nand ? io->ISFS_Read(fd, buffer, count) : io->read(fd, buffer, count);
    if (bytes > 0) return bytes;
    stream.storage_failure("read", nand || !bytes ? bytes : io->last_error());
    return -1;
}

bool FtpFile::finish(const ftp::Request& request, FtpStream& stream, bool ok) {
    if (!close_handle(stream)) ok = false;
    if (request.op == Op::Download) return ok && stream.transferred == length;

    const Path destination(request.text);
    const Path temp(scratch + ".tmp");
    Size size = 0;
    // A new drive can have an unrelated file with the same staging name.
    // Do not rename or remove anything on it.
    if (upload->usb_generation && upload->usb_generation != io->usb_generation()) {
        if (!stream.storage_stage) stream.storage_failure("USB changed", ENODEV);
        return false;
    }
    if (ok && (!upload->eof || !upload->checking || upload->verified != stream.transferred ||
               inspect(temp, size) != Kind::File || size != stream.transferred))
        ok = stream.verification_failure("incomplete verification");
    upload.reset();
    const Kind before = replace ? Kind::File : Kind::Missing;
    if (ok && inspect(destination, size) != before) ok = stream.storage_failure("target changed", 0);
    if (destination.nand) {
        if (ok && before == Kind::File) {
            const int result = io->ISFS_SetAttr(temp.name, owner, group, flags, user, team, other);
            if (result < 0) ok = stream.storage_failure("attributes", result);
        }
        if (ok) {
            const int result = io->ISFS_Rename(temp.name, destination.name);
            if (result >= 0) return true;
            stream.storage_failure("rename", result);
        }
        io->ISFS_Delete(temp.name);
        return false;
    }
    const Replacement original(destination.file);
    const char* record = pending_path(ftp::on_usb(request.text));
    if (ok && replace) {
        // A power loss while writing the record can leave an empty folder.
        // Never reuse one containing a previous original.
        ok = io->mkdir(original.folder.c_str(), 0777) == 0;
        if (!ok && io->last_error() == EEXIST && io->rmdir(original.folder.c_str()) == 0)
            ok = io->mkdir(original.folder.c_str(), 0777) == 0;
        if (!ok) {
            const int error = io->last_error();
            if (error == EEXIST || error == ENOTEMPTY) stream.recovery_failed = true;
            stream.storage_failure("backup folder", error);
        }
        if (ok) {
            ok = remember_original(record, request.text, stream);
            if (ok && io->rename(destination.file.c_str(), original.backup.c_str()) != 0) {
                ok = stream.storage_failure("backup", io->last_error());
                io->unlink(record);
            }
            if (!ok) io->rmdir(original.folder.c_str());
        }
    }
    if (ok) {
        if (io->rename(temp.file.c_str(), destination.file.c_str()) == 0) {
            if (replace) {
                if (io->unlink(original.backup.c_str()) != 0) stream.recovery_failed = true;
                io->rmdir(original.folder.c_str());
                if (io->unlink(record) != 0) stream.recovery_failed = true;
            }
            return true;
        }
        stream.storage_failure("rename", io->last_error());
        if (replace && (!original.restore(destination.file) || io->unlink(record) != 0))
            stream.recovery_failed = true;
    }
    io->unlink(temp.file.c_str());
    return false;
}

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
        return path.nand ? io->ISFS_CreateDir(path.name, 0, 3, 3, 0) >= 0 : io->mkdir(path.file.c_str(), 0777) == 0;
    }
    if (request.op == Op::Delete && kind == Kind::File) {
        if (path.nand) return io->ISFS_Delete(path.name) >= 0;
        return Replacement(path.file).prepare_delete(path.file) && io->unlink(path.file.c_str()) == 0;
    }
    if (request.op == Op::RemoveDir && kind == Kind::Folder)
        return path.nand ? io->ISFS_Delete(path.name) >= 0 : io->rmdir(path.file.c_str()) == 0;
    return false;
}

}  // namespace riftwii::wii
