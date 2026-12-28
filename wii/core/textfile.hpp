// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace riftwii::wii {

// Unlike FileExists, a directory also counts.
inline bool PathExists(const char* path) {
    struct stat info;
    return stat(path, &info) == 0;
}

inline bool PathExists(const std::string& path) { return PathExists(path.c_str()); }
bool FileExists(const std::string& path);

// A regular file, including an empty one. A short read or a failed close is an error.
bool ReadBoundedFile(const std::string& path, std::size_t limit, std::vector<std::uint8_t>& bytes);

// A text file of RiftWii's own (settings, history, choices, a language
// override, meta.xml) read whole. One larger than `cap` is not read: the
// menu's heap is about a megabyte, and a stray huge file must not take it
// down. False when the file is missing, unreadable or too large (the last
// is logged).
constexpr std::size_t kTextFileCap = 256u << 10;
bool ReadTextFile(const std::string& path, std::string& out, std::size_t cap = kTextFileCap);

// For the callers that never had a cap: a pack's XML, a title list, a GCT,
// a disc file's replacement (megabytes, so read straight into its bytes).
// False if opening the file or allocating memory fails. A read error keeps what came.
bool ReadWholeFile(const std::string& path, std::string& out);
bool ReadWholeFile(const std::string& path, std::vector<std::uint8_t>& out);

// For callers that report which step failed.
enum class FileResult { Ok, OpenFailed, WriteFailed, RenameFailed };
// Inline, so that a plugin can write files without the rest of textfile.cpp.
inline FileResult WriteFileResult(const std::string& path, const void* data, std::size_t size) {
    FILE* file = std::fopen(path.c_str(), "wb");
    if (!file) return FileResult::OpenFailed;
    const std::size_t written = size == 0 ? 0 : std::fwrite(data, 1, size, file);
    const bool closed = std::fclose(file) == 0;
    return written == size && closed ? FileResult::Ok : FileResult::WriteFailed;
}

// `size` bytes written to `path` in place of what it held. True only when
// the file opened, every byte was written and it closed cleanly. A power cut
// or a full card halfway leaves the file cut short: for caches, logs and
// files RiftWii can make again. A player's own file uses ReplaceWholeFile.
inline bool WriteWholeFile(const std::string& path, const void* data, std::size_t size) {
    return WriteFileResult(path, data, size) == FileResult::Ok;
}

// `size` bytes saved as `path` without ever leaving it half-written. They go
// to `path.part` first; once that is whole, the old file steps aside as
// `path.bak` and the new one takes its name, and the .bak is removed. Each
// step that fails leaves the old copy readable: a failed write removes the
// .part; a failed last rename puts the old copy back at `path` and keeps the
// whole new one as `path.part`. A power cut between the two renames leaves
// only `path.bak`, which ReadReplacedFile reads. With no `path`, a .bak left
// by an earlier cut-off save stays until this save has succeeded.
bool ReplaceWholeFile(const std::string& path, const void* data, std::size_t size);

// ReplaceWholeFile for a picture or a picture site's key: it leaves a folder
// of that name alone, and a failed save leaves no .part (it may hold the key).
bool ReplacePictureFile(const std::string& path, const void* data, std::size_t size);

FileResult ReplaceFileResult(const std::string& path, const void* data, std::size_t size);

// The last step of ReplaceWholeFile, for a file too big to hold in memory:
// `path.part`, already written whole and closed, takes the name `path`. When
// it can't, the old file stays at `path` and the .part is removed.
bool InstallPartFile(const std::string& path);

// ReplaceWholeFile, told whether the caller's contents came from `path.bak`
// (`path` unreadable or unusable). ReplaceWholeFile would remove that
// readable .bak before moving the main file aside, so a failed rename could
// leave no readable copy. With `from_backup` the main file goes to
// `path.bad` instead, and the .bak stays until the new file is in place.
bool ReplaceKeepingReadableBackup(const std::string& path, const void* data, std::size_t size, bool from_backup);

// ReadTextFile of `path`, or of `path.bak` when `path` is missing (a save
// cut off between ReplaceWholeFile's two renames).
bool ReadReplacedFile(const std::string& path, std::string& out, std::size_t cap = kTextFileCap);

}  // namespace riftwii::wii
