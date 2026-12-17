// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/riifs_sync.hpp"

#include <set>

namespace riftwii::riifs {
namespace {

char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

std::string folded(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = lower(c);
    return out;
}

// Limits on what a server may make the card hold. A name is one FAT name;
// a path stays well inside what libfat takes. The depth and folder counts
// stop a server whose folders loop (a symlink to a parent) from recursing
// until the Wii runs out of stack, or for ever.
constexpr std::size_t kMaxPath = 768;
constexpr unsigned kMaxDepth = 32;
constexpr unsigned kMaxFolders = 16384;
// FAT32's largest file: a size past it comes from a server not to be
// believed (BUG-11).
constexpr std::uint64_t kMaxFileBytes = 0xFFFFFFFFull;

std::string normal(const std::string& path) {
    std::string out;
    for (char c : path) out += c == '\\' ? '/' : c;
    if (out.empty() || out[0] != '/') out = "/" + out;
    while (out.size() > 1 && out.back() == '/') out.pop_back();
    return out;
}

// A pack's path as the server's: "." and ".." worked out, so the copy
// cannot land outside the cache. False for a path that climbs above the
// server's root or holds a name the card cannot take.
bool clean_path(const std::string& path, std::string& out) {
    std::vector<std::string> parts;
    std::string part;
    const std::string norm = normal(path) + "/";
    for (std::size_t i = 1; i < norm.size(); ++i) {
        if (norm[i] != '/') {
            part += norm[i];
            continue;
        }
        if (part == "..") {
            if (parts.empty()) return false;
            parts.pop_back();
        } else if (!part.empty() && part != ".") {
            if (!name_ok(part)) return false;
            parts.push_back(part);
        }
        part.clear();
    }
    out.clear();
    for (const std::string& p : parts) out += "/" + p;
    if (out.empty()) out = "/";
    return out.size() <= kMaxPath;
}

std::string parent_of(const std::string& path) {
    const std::size_t slash = path.find_last_of('/');
    return slash == std::string::npos || slash == 0 ? std::string() : path.substr(0, slash);
}

bool ends_with(const std::string& name, const std::string& suffix) {
    if (suffix.empty()) return true;
    if (name.size() < suffix.size()) return false;
    return folded(name.substr(name.size() - suffix.size())) == folded(suffix);
}

// FAT on the card compares names without case; a server on Linux may not.
// Comparing folded keeps a copy from being taken for a stale file.
class Syncer {
public:
    Syncer(Client& client, LocalStore& local, const std::string& root, const SyncOptions& options,
           SyncStats& stats, std::string& error)
        : client_(client), local_(local), root_(root), options_(options), stats_(stats), error_(error) {
        for (const std::string& k : options.keep) keep_.push_back(folded(normal(k)));
    }

    bool file(const std::string& path, const Stat* known, bool keep_missing = false) {
        if (path.size() > kMaxPath) {
            error_ = "RiiFS: the path is too long: " + path.substr(0, 80) + "...";
            return false;
        }
        if ((!seeding_ && kept(path)) || !done_.insert(folded(path)).second) return true;
        Stat st;
        if (known) {
            st = *known;
        } else {
            bool missing = false;
            if (!client_.stat(path, st, missing, error_)) {
                if (!missing) return false;
                ++stats_.missing;
                if (keep_missing) return true;
                return drop(path, true);
            }
        }
        if (st.is_directory()) {
            ++stats_.missing;  // a folder where a file was named; the pack reports it
            return true;
        }
        ++stats_.checked;
        const std::string target = root_ + path;
        std::uint64_t size = 0;
        bool exists = false;
        if (!options_.force && local_.file_size(target, size, exists) && exists && size == st.size) {
            return report(path);
        }
        // A size checked before anything is written: a PC (or anything on
        // the network answering as one) could otherwise fill the card.
        if (st.size > kMaxFileBytes) {
            error_ = "RiiFS: the PC gives " + path.substr(0, 80) + " a size no SD card file can have";
            return false;
        }
        if (st.size > local_.free_bytes()) {
            error_ = "RiiFS: the SD card has no room for " + path.substr(0, 80) + " (" + std::to_string(st.size) +
                     " bytes)";
            return false;
        }
        const std::string dir = parent_of(target);
        if (!dir.empty() && !local_.make_dirs(dir)) {
            error_ = "RiiFS: cannot create " + dir;
            return false;
        }
        if (!local_.begin_file(target)) {
            error_ = "RiiFS: cannot write " + target;
            return false;
        }
        std::uint64_t written = 0;
        const bool ok = client_.fetch(path, st.size, [&](const std::uint8_t* data, std::size_t n) {
            written += n;
            return local_.write(data, n);
        }, error_);
        if (!local_.end_file(ok)) {
            if (ok) error_ = "RiiFS: cannot finish writing " + target;
            return false;
        }
        if (!ok) return false;
        ++stats_.copied;
        stats_.bytes += written;
        return report(path);
    }

    bool folder(const std::string& path, bool recursive, const std::string& suffix) {
        if (!seeding_ && kept(path)) {
            // A save folder: the card's copy wins once it exists.
            std::vector<LocalEntry> held;
            bool exists = false;
            if (!local_.list(root_ + path, held, exists)) {
                error_ = "RiiFS: cannot list " + root_ + path;
                return false;
            }
            if (exists) return true;
            seeding_ = true;
            const bool ok = folder(path, true, std::string());
            seeding_ = false;
            if (ok && !local_.make_dirs(root_ + path)) {
                error_ = "RiiFS: cannot create " + root_ + path;
                return false;
            }
            return ok;
        }
        if (path.size() > kMaxPath || depth_ >= kMaxDepth) {
            error_ = "RiiFS: folders nested too deep at " + path.substr(0, 80);
            return false;
        }
        if (++folders_ > kMaxFolders) {
            error_ = "RiiFS: more than " + std::to_string(kMaxFolders) + " folders to copy; does the PC's folder link back to itself?";
            return false;
        }
        std::vector<DirEntry> remote;
        bool missing = false;
        if (!client_.list(path, remote, missing, error_)) {
            if (!missing) return false;
            if (seeding_) return true;  // no save on the PC: the game starts one
            ++stats_.missing;
            // A whole folder goes with it. One named for some of what it
            // holds (top level only, or by suffix) loses only that, as when
            // the server lists it: the rest may be another pack's, or a save
            // (CodeRabbit on GitHub, 16 Dec: a pack's gestures folder).
            if (recursive && suffix.empty()) return drop(path);
            return prune(path, std::set<std::string>(), recursive, suffix);
        }
        std::set<std::string> present;
        for (const DirEntry& e : remote) {
            // A name is one name: "../x" or "a/b" would land outside this
            // folder, or outside the cache.
            if (!name_ok(e.name)) {
                error_ = "RiiFS: the PC listed a name the card cannot take in " + path;
                return false;
            }
            present.insert(folded(e.name));
            const std::string child = join_path(path == "/" ? std::string() : path, e.name);
            if (e.stat.is_directory()) {
                if (recursive) {
                    ++depth_;
                    const bool ok = folder(child, true, suffix);
                    --depth_;
                    if (!ok) return false;
                }
            } else if (ends_with(e.name, suffix)) {
                if (!file(child, &e.stat)) return false;
            }
        }
        return prune(path, present, recursive, suffix);
    }

private:
    // What the card holds in `path` that the server no longer has (not in
    // `present`, folded names), of the kinds the folder was named for.
    bool prune(const std::string& path, const std::set<std::string>& present, bool recursive,
               const std::string& suffix) {
        std::vector<LocalEntry> held;
        bool exists = false;
        if (!local_.list(root_ + path, held, exists)) {
            error_ = "RiiFS: cannot list " + root_ + path;
            return false;
        }
        if (!exists) return true;
        for (const LocalEntry& e : held) {
            if (present.count(folded(e.name))) continue;
            if (e.is_directory ? !recursive : !ends_with(e.name, suffix)) continue;
            const std::string child = join_path(path == "/" ? std::string() : path, e.name);
            // A subfolder the PC no longer has, under a suffix filter, may
            // hold what the filter doesn't name: only its matching files go,
            // within the copy's own limits, and a kept save stays whole
            // (CodeRabbit CLI).
            if (e.is_directory && !suffix.empty()) {
                if (kept(child)) continue;
                if (child.size() > kMaxPath || depth_ >= kMaxDepth || ++folders_ > kMaxFolders) {
                    error_ = "RiiFS: folders nested too deep, or too many, at " + (root_ + child).substr(0, 80);
                    return false;
                }
                ++depth_;
                const bool ok = prune(child, std::set<std::string>(), recursive, suffix);
                --depth_;
                if (!ok) return false;
                continue;
            }
            if (!drop(child)) return false;
        }
        return true;
    }

    bool kept(const std::string& path) const {
        const std::string f = folded(path);
        for (const std::string& k : keep_) {
            if (f == k || (f.size() > k.size() && f.compare(0, k.size(), k) == 0 && f[k.size()] == '/')) return true;
        }
        return false;
    }

    // Removes the local copy of a server path the server does not have.
    // `file_only`: a file was asked for, so a folder by that name on the card
    // stays: it isn't what the PC is missing (CodeRabbit on GitHub, 17 Dec).
    bool drop(const std::string& path, bool file_only = false) {
        if (kept(path)) return true;
        const std::string target = root_ + path;
        std::uint64_t size = 0;
        bool exists = false;
        std::vector<LocalEntry> entries;
        bool dir_exists = false;
        // A card that can't say what's there fails the copy: the stale copy
        // would stay, and the copy count as done (CodeRabbit CLI).
        if (!local_.file_size(target, size, exists)) {
            error_ = "RiiFS: cannot read " + target;
            return false;
        }
        const bool file_there = exists;
        if (!file_there && !local_.list(target, entries, dir_exists)) {
            error_ = "RiiFS: cannot list " + target;
            return false;
        }
        const bool dir_there = !file_there && dir_exists;
        if (!file_there && !dir_there) return true;
        if (dir_there && file_only) return true;
        if (dir_there) {
            const std::string prefix = folded(path == "/" ? path : path + "/");
            for (const std::string& keep : keep_) {
                if (keep.compare(0, prefix.size(), prefix) != 0) continue;
                // Removing this parent recursively would also remove a save
                // the card owns. Prune its stale siblings individually.
                for (const LocalEntry& entry : entries) {
                    if (!drop(join_path(path, entry.name))) return false;
                }
                return true;
            }
        }
        if (!local_.remove(target)) {
            error_ = "RiiFS: cannot remove the stale copy " + target;
            return false;
        }
        ++stats_.removed;
        return true;
    }

    bool report(const std::string& path) {
        if (options_.progress && !options_.progress(stats_, path)) {
            error_ = "RiiFS: copy stopped";
            return false;
        }
        return true;
    }

    Client& client_;
    LocalStore& local_;
    std::string root_;
    const SyncOptions& options_;
    SyncStats& stats_;
    std::string& error_;
    std::vector<std::string> keep_;
    std::set<std::string> done_;
    bool seeding_ = false;
    unsigned depth_ = 0;
    unsigned folders_ = 0;
};

}  // namespace

bool sync(Client& client, LocalStore& local, const std::string& local_root, const std::vector<SyncItem>& items,
          const SyncOptions& options, SyncStats& stats, std::string& error) {
    std::string root = local_root;
    while (!root.empty() && root.back() == '/') root.pop_back();
    Syncer syncer(client, local, root, options, stats, error);
    for (const SyncItem& item : items) {
        std::string path;
        if (!clean_path(item.path, path)) {
            error = "RiiFS: a pack names a path outside the PC's shared folder: " + item.path.substr(0, 80);
            return false;
        }
        const bool ok = item.folder ? syncer.folder(path, item.recursive, item.suffix)
                                    : syncer.file(path, nullptr, item.keep_missing);
        if (!ok) return false;
    }
    return true;
}

}  // namespace riftwii::riifs
