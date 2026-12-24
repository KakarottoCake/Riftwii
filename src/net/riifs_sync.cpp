// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/riifs_sync.hpp"

#include "riftwii/checkedalloc.hpp"
#include "riftwii/patch.hpp"

#include <cstdio>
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
// cannot land outside the cache. Dots and spaces at a name's end go, as the
// card (and a Windows PC) drops them: the path is then spelled as the file
// is. False for a path that climbs above the server's root or holds a name
// the card cannot take.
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
            while (!part.empty() && (part.back() == '.' || part.back() == ' ')) part.pop_back();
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

std::string without_end_slashes(std::string root) {
    while (!root.empty() && root.back() == '/') root.pop_back();
    return root;
}

// A line of the saves list, or a pack's save folder, as the list spells it.
bool save_folder(const std::string& path, std::string& out) {
    return !path.empty() && clean_path(path, out) && savegame_folder_allowed(out);
}

// The folders the saves list names, folded, and whether its last line is
// whole. A line that is no save folder is skipped.
bool read_saves(LocalStore& local, const std::string& root, std::set<std::string>& folders, std::size_t& bytes,
                bool& ends_line, std::string& error) {
    const std::string path = saves_list_path(root);
    std::string text;
    bool exists = false;
    if (!local.read_file(path, kMaxSavesList, text, exists)) {
        error = "RiiFS: cannot read " + path + ", which says where the packs' saves are";
        return false;
    }
    if (!exists) text.clear();
    bytes = text.size();
    ends_line = text.empty() || text.back() == '\n';
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = text.find('\n', at);
        if (end == std::string::npos) break;  // cut short while it was written
        std::string line = text.substr(at, end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();  // edited on a PC
        std::string folder;
        if (save_folder(line, folder)) folders.insert(folded(folder));
        at = end + 1;
    }
    return true;
}

// FAT on the card compares names without case; a server on Linux may not.
// Comparing folded keeps a copy from being taken for a stale file.
class Syncer {
public:
    Syncer(Client& client, LocalStore& local, const std::string& root, const SyncOptions& options,
           const std::set<std::string>& saves, SyncStats& stats, std::string& error)
        : client_(client), local_(local), root_(root), options_(options), stats_(stats), error_(error) {
        for (const std::string& k : options.keep) {
            // Spelled as the paths copied are, so the two compare.
            std::string clean;
            keep_.push_back(folded(clean_path(k, clean) ? clean : normal(k)));
        }
        keep_.insert(keep_.end(), saves.begin(), saves.end());
    }

    bool file(const std::string& path, const Stat* known) {
        if (path.size() > kMaxPath) {
            error_ = "RiiFS: the path is too long: " + path.substr(0, 80) + "...";
            return false;
        }
        if (!seeding_ && kept(path)) {
            ++stats_.kept;
            return true;
        }
        if (!done_.insert(folded(path)).second) return true;
        Stat st;
        if (known) {
            st = *known;
        } else {
            bool missing = false;
            if (!client_.stat(path, st, missing, error_)) {
                if (!missing) return false;
                ++stats_.missing;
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
            if (exists) {
                ++stats_.kept;
                return true;
            }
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
        std::size_t left_out = 0;
        // A folder's listing is held while its subfolders are copied, so the
        // listings open at once share one allowance.
        if (!client_.list(path, remote, missing, error_, kMaxListingBytes - open_listings_, &left_out)) {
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
        if (left_out != 0 && options_.left_out) options_.left_out(path, left_out);
        const std::size_t held_bytes = listing_bytes(remote);
        open_listings_ += held_bytes;
        for (DirEntry& e : remote) {
            const std::string child = join_path(path == "/" ? std::string() : path, e.name);
            if (e.stat.is_directory()) {
                if (recursive) {
                    ++depth_;
                    const bool ok = folder(child, true, suffix);
                    --depth_;
                    if (!ok) return false;
                }
            } else if (ends_with(e.name, suffix)) {
                const bool too_big = options_.max_file_bytes != 0 && e.stat.size > options_.max_file_bytes;
                if (too_big || (options_.max_files != 0 && listed_files_ >= options_.max_files)) {
                    ++(too_big ? stats_.too_big : stats_.too_many);
                    e.name.clear();  // not among `present` below
                    continue;
                }
                ++listed_files_;
                if (!file(child, &e.stat)) return false;
            }
        }
        open_listings_ -= held_bytes;
        std::set<std::string> present;
        for (const DirEntry& e : remote) {
            if (!e.name.empty()) present.insert(folded(e.name));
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
    std::uint32_t listed_files_ = 0;  // counted against max_files
    std::size_t open_listings_ = 0;  // listing_bytes of the folders being copied
};

}  // namespace

namespace {
// One small file from the PC into `out`. True when it was read, or when the
// PC lacks it (`missing`; a folder by that name counts) or it is past `cap`
// (`too_big`); false only when the PC couldn't be read.
bool fetch_small(Client& client, const std::string& path, std::uint32_t cap, std::string& out, bool& missing,
                 bool& too_big, std::string& error) {
    Stat st;
    missing = too_big = false;
    if (!client.stat(path, st, missing, error)) {
        if (!missing) return false;
        error.clear();
        return true;
    }
    if (st.is_directory()) {
        missing = true;
        return true;
    }
    if (st.size > cap) {
        too_big = true;
        return true;
    }
    out.clear();
    // The menu's memory can be short: no room is a failed copy, not a crash
    // (CodeRabbit on GitHub, 17 Dec).
    if (!try_reserve(out, static_cast<std::size_t>(st.size))) {
        error = "RiiFS: no memory for " + path.substr(0, 80);
        return false;
    }
    bool room = true;
    const bool ok = client.fetch(
        path, st.size,
        [&](const std::uint8_t* data, std::size_t n) {
            room = try_append(out, reinterpret_cast<const char*>(data), n);
            return room;
        },
        error);
    if (!room) error = "RiiFS: no memory for " + path.substr(0, 80);
    return ok && room;
}

bool write_whole(LocalStore& local, const std::string& path, const std::string& bytes) {
    if (!local.make_dirs(parent_of(path)) || !local.begin_file(path)) return false;
    const bool ok = bytes.empty() || local.write(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
    return local.end_file(ok) && ok;
}
}  // namespace

bool controls_set_folder(const std::string& layout, std::string& folder) {
    std::string path;
    if (!clean_path(layout, path) || path == "/") return false;
    std::uint64_t hash = 14695981039346656037ull;  // FNV-1a
    for (const char c : folded(path)) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ull;
    }
    std::string base = path.substr(path.find_last_of('/') + 1);
    if (base.size() > 48) base.resize(48);
    char hex[17];
    std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(hash));
    folder = "/" + base + "-" + hex;
    return true;
}

bool copy_controls(Client& client, LocalStore& local, const std::string& local_root, const ControlsRequest& request,
                   ControlsResult& result, std::string& error) {
    result = ControlsResult();
    std::string root = local_root;
    while (!root.empty() && root.back() == '/') root.pop_back();
    std::string layout, gestures;
    if (!clean_path(request.layout, layout) || !clean_path(request.gestures, gestures) || layout == "/" ||
        gestures == "/") {
        error = "RiiFS: a pack names a layout outside the PC's shared folder, or with a name the card cannot take: " +
                request.layout.substr(0, 80);
        return false;
    }
    std::string text;
    bool missing = false, too_big = false;
    if (!fetch_small(client, layout, request.layout_cap, text, missing, too_big, error)) return false;
    if (too_big) {
        error = "RiiFS: the PC's " + layout.substr(0, 80) + " is bigger than a layout can be (" +
                std::to_string(request.layout_cap) + " bytes)";
        return false;
    }
    // Each layout's set has a folder of its own (controls_set_folder), so two
    // layouts beside one gestures folder on the PC never share a card copy
    // (CodeRabbit on GitHub, 17 Dec).
    std::string folder;
    controls_set_folder(layout, folder);
    const std::string set = root + folder;
    const std::string set_layout = set + "/" + kControlsLayoutName;
    // A set goes layout first: if that can't be removed, the rest stays as
    // it was, whole; once it's gone, no launch reads what's left (CodeRabbit
    // on GitHub, 17 Dec). A file where the set's folder goes (an earlier
    // copy's layout) goes as well.
    const auto remove_set = [&]() {
        std::uint64_t size = 0;
        bool exists = false;
        if (!local.file_size(set_layout, size, exists)) return false;
        return (!exists || local.remove(set_layout)) && local.remove(set);
    };
    if (missing) {
        // Withdrawn on the PC: the folder is the controls', so the card's
        // set goes too, and the launch uses the built-in mapping.
        result.layout_missing = true;
        if (remove_set()) return true;
        error = "RiiFS: can't remove the layout the PC no longer has from " + root;
        return false;
    }
    std::vector<std::pair<std::string, std::string>> got;  // name, bytes
    std::set<std::string> named;
    std::uint64_t total = text.size();
    const std::vector<std::string> names = request.names ? request.names(text) : std::vector<std::string>();
    for (const std::string& name : names) {
        // The card ignores case: two spellings are one file.
        if (named.count(folded(name)) != 0) continue;
        const std::string path = gestures + "/" + name + ".txt";
        std::string bytes;
        // The PC's layout names them: no more than the request allows are
        // asked for or held (CodeRabbit CLI).
        if (named.size() >= request.max_gestures || !name_ok(name + ".txt") || path.size() > kMaxPath) {
            result.skipped.push_back(name);
            continue;
        }
        named.insert(folded(name));
        if (!fetch_small(client, path, request.gesture_cap, bytes, missing, too_big, error)) return false;
        if (missing || too_big) {
            result.skipped.push_back(name);
            continue;
        }
        total += bytes.size();
        got.emplace_back(name, std::move(bytes));
    }
    if (total > local.free_bytes()) {
        error = "RiiFS: the SD card has no room for the controls (" + std::to_string(total) + " bytes)";
        return false;
    }
    // The old set goes first, so a gesture the layout no longer names, or the
    // PC no longer has, doesn't stay behind; then the gestures; the layout
    // last, so a layout on the card means its set is whole. A copy that stops
    // partway leaves gestures without a layout, which no launch reads.
    if (!remove_set()) {
        // Said only when the old layout is still there: once it's gone, so
        // is the set (CodeRabbit CLI).
        std::uint64_t size = 0;
        bool still = false;
        const bool known = local.file_size(set_layout, size, still);
        error = "RiiFS: can't remove the old controls from the card under " + root +
                (known && still ? "; they stay in use" : "; the game starts without them");
        return false;
    }
    bool ok = true;
    for (std::size_t i = 0; ok && i < got.size(); ++i) {
        ok = write_whole(local, set + "/gestures/" + got[i].first + ".txt", got[i].second);
        if (ok) ++result.gestures;
    }
    ok = ok && write_whole(local, set_layout, text);
    if (!ok) {
        local.remove(set);
        result.gestures = 0;
        error = "RiiFS: can't write the controls to the card under " + root;
        return false;
    }
    result.bytes = total;
    return true;
}

std::string saves_list_path(const std::string& local_root) { return without_end_slashes(local_root) + ".saves.txt"; }

bool remember_saves(LocalStore& local, const std::string& local_root, const std::vector<std::string>& folders,
                    std::string& error) {
    if (folders.empty()) return true;
    const std::string root = without_end_slashes(local_root);
    std::set<std::string> known;
    std::size_t bytes = 0;
    bool ends_line = true;
    if (!read_saves(local, root, known, bytes, ends_line, error)) return false;
    std::string added;
    for (const std::string& path : folders) {
        std::string folder;
        if (save_folder(path, folder) && known.insert(folded(folder)).second) added += folder + "\n";
    }
    if (added.empty()) return true;
    // A line cut short is ended with a character no name has, so it is
    // never read as the folder its first half names.
    if (!ends_line) added.insert(0, "?\n");
    const std::string list = saves_list_path(root);
    if (added.size() > kMaxSavesList - bytes) {
        error = "RiiFS: " + list + " is full; delete the lines of saves that are gone";
        return false;
    }
    const std::string parent = parent_of(root);
    if ((!parent.empty() && !local.make_dirs(parent)) || !local.append_file(list, added)) {
        error = "RiiFS: cannot write " + list;
        return false;
    }
    return true;
}

bool sync(Client& client, LocalStore& local, const std::string& local_root, const std::vector<SyncItem>& items,
          const SyncOptions& options, SyncStats& stats, std::string& error) {
    const std::string root = without_end_slashes(local_root);
    std::set<std::string> saves;
    std::size_t bytes = 0;
    bool ends_line = true;
    if (!read_saves(local, root, saves, bytes, ends_line, error)) return false;
    Syncer syncer(client, local, root, options, saves, stats, error);
    for (const SyncItem& item : items) {
        std::string path;
        if (!clean_path(item.path, path)) {
            error = "RiiFS: a pack names a path outside the PC's shared folder, or with a name the card cannot take: " +
                    item.path.substr(0, 80);
            return false;
        }
        const bool ok = item.folder ? syncer.folder(path, item.recursive, item.suffix)
                                    : syncer.file(path, nullptr);
        if (!ok) return false;
    }
    return true;
}

}  // namespace riftwii::riifs
