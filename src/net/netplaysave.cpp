// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netplaysave.hpp"

#include <algorithm>

#include "riftwii/checkedalloc.hpp"
#include "riftwii/netplaypacks.hpp"

// Kept small, like the pack check: the menu's program sits under the
// 16 MiB line with little room to spare (wii/core/mem1tail.ld). A bundle
// is checked and walked in place.
namespace riftwii {

namespace {

std::uint32_t get_word(const std::uint8_t* at) {
    return (std::uint32_t(at[0]) << 24) | (std::uint32_t(at[1]) << 16) | (std::uint32_t(at[2]) << 8) | at[3];
}

void put_word(std::vector<std::uint8_t>& out, std::uint32_t word) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<std::uint8_t>(word >> shift));
}

void set_word(std::uint8_t* at, std::uint32_t word) {
    for (int i = 0; i < 4; ++i) at[i] = static_cast<std::uint8_t>(word >> (24 - 8 * i));
}

// The folder `path` is in, "" for the save folder itself.
std::string_view parent_of(std::string_view path) {
    const std::size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string_view() : path.substr(0, slash);
}

// Whether `path` may follow `last` (empty for the first entry): in save
// order, and in a folder that is already in the bundle. Every folder above
// `last` was checked the same way when it came, so the parent is in the
// bundle when it is `last` itself (a folder) or a folder above `last`.
const char* order_problem(std::string_view last, bool have_last, bool last_folder, std::string_view path) {
    if (have_last && !net_save_before(last, path)) return "is out of order or listed twice";
    const std::string_view parent = parent_of(path);
    if (parent.empty()) return nullptr;
    if (have_last && last_folder && parent == last) return nullptr;
    if (have_last && last.size() > parent.size() && last.substr(0, parent.size()) == parent &&
        last[parent.size()] == '/')
        return nullptr;
    return "is in a folder the save doesn't list first";
}

std::string named(const char* what, std::string_view path, const char* problem) {
    std::string text = what;
    text += " \"";
    text.append(path.data(), path.size());
    text += "\" ";
    text += problem;
    text += '.';
    return text;
}

}  // namespace

bool net_save_name_ok(std::string_view name) {
    if (name.empty() || name.size() > kNetSaveNameBytes || name == "." || name == "..") return false;
    // FAT drops a trailing dot or space and a leading space, so two
    // different NAND names could land on one SD file.
    if (name.front() == ' ' || name.back() == ' ' || name.back() == '.') return false;
    for (const char c : name) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || byte > 0x7E) return false;
        switch (c) {
            case '/': case '\\': case ':': case '*': case '?': case '"': case '<': case '>': case '|':
                return false;
            default:
                break;
        }
    }
    return true;
}

bool net_save_path_ok(std::string_view path) {
    if (path.empty() || path.size() > kNetSavePathBytes) return false;
    std::size_t start = 0;
    for (;;) {
        const std::size_t slash = path.find('/', start);
        const std::string_view name =
            path.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
        if (!net_save_name_ok(name)) return false;
        if (slash == std::string_view::npos) return true;
        start = slash + 1;
    }
}

bool net_save_before(std::string_view a, std::string_view b) {
    std::size_t i = 0;
    std::size_t j = 0;
    for (;;) {
        if (i >= a.size()) return j < b.size();  // `a` ran out first: a folder before what it holds
        if (j >= b.size()) return false;
        const std::size_t a_end = std::min(a.find('/', i), a.size());
        const std::size_t b_end = std::min(b.find('/', j), b.size());
        const int order = a.substr(i, a_end - i).compare(b.substr(j, b_end - j));
        if (order != 0) return order < 0;
        i = a_end + 1;
        j = b_end + 1;
    }
}

NetSaveWriter::NetSaveWriter() {
    put_word(out_, kNetSaveMagic);
    out_.push_back(kNetSaveVersion);
    out_.push_back(0);  // flags
    out_.push_back(0);
    out_.push_back(0);
    put_word(out_, 0);  // the entry count, set by finish()
}

bool NetSaveWriter::add(NetSaveKind kind, std::string_view path, std::size_t size, std::string& error) {
    const char* what = kind == NetSaveKind::Folder ? "The save's folder" : "The save's file";
    if (!net_save_path_ok(path)) {
        error = named(what, path, "has a name netplay can't send");
        return false;
    }
    const bool last_folder = !last_.empty() && last_kind_ == NetSaveKind::Folder;
    if (const char* problem = order_problem(last_, !last_.empty(), last_folder, path)) {
        error = named(what, path, problem);
        return false;
    }
    if (entries_ + 1 > kNetSaveMaxEntries) {
        error = "The save has more than " + std::to_string(kNetSaveMaxEntries) + " files and folders.";
        return false;
    }
    const std::size_t entry = 2 + path.size() + (kind == NetSaveKind::File ? 4 + size : 0);
    if (size > kNetSaveMaxBytes || out_.size() + entry > kNetSaveMaxBytes) {
        error = "The save is larger than " + std::to_string(kNetSaveMaxBytes / (1024 * 1024)) +
                " MB, more than netplay can send.";
        return false;
    }
    // Room for the whole entry first, so a Wii short of memory gets a
    // message instead of stopping in the middle of a copy.
    const std::size_t needed = out_.size() + entry;
    if (needed > out_.capacity() && !detail::reserve_quietly(out_, std::max(needed, out_.capacity() * 2)) &&
        !try_reserve(out_, needed)) {
        error = "There's no room in memory for the save.";
        return false;
    }
    out_.push_back(static_cast<std::uint8_t>(kind));
    out_.push_back(static_cast<std::uint8_t>(path.size()));
    out_.insert(out_.end(), path.begin(), path.end());
    if (kind == NetSaveKind::File) put_word(out_, static_cast<std::uint32_t>(size));
    last_.assign(path.data(), path.size());
    last_kind_ = kind;
    ++entries_;
    return true;
}

bool NetSaveWriter::add_folder(std::string_view path, std::string& error) {
    return add(NetSaveKind::Folder, path, 0, error);
}

bool NetSaveWriter::add_file(std::string_view path, const void* bytes, std::size_t size, std::string& error) {
    if (size != 0 && bytes == nullptr) {
        error = named("The save's file", path, "has no bytes to send");
        return false;
    }
    if (!add(NetSaveKind::File, path, size, error)) return false;
    const auto* first = static_cast<const std::uint8_t*>(bytes);
    if (size != 0) out_.insert(out_.end(), first, first + size);
    return true;
}

std::vector<std::uint8_t> NetSaveWriter::finish() {
    set_word(out_.data() + 8, static_cast<std::uint32_t>(entries_));
    std::vector<std::uint8_t> done;
    done.swap(out_);
    return done;
}

const std::uint8_t* net_save_first(const std::uint8_t* bytes) { return bytes + kNetSaveHeaderBytes; }

bool net_save_read(const std::uint8_t*& at, const std::uint8_t* end, NetSaveEntry& entry) {
    if (end - at < 2) return false;
    const auto kind = static_cast<NetSaveKind>(at[0]);
    if (kind != NetSaveKind::Folder && kind != NetSaveKind::File) return false;
    const std::size_t length = at[1];
    const std::uint8_t* next = at + 2;
    if (static_cast<std::size_t>(end - next) < length) return false;
    entry.kind = kind;
    entry.path = std::string_view(reinterpret_cast<const char*>(next), length);
    next += length;
    entry.data = nullptr;
    entry.size = 0;
    if (kind == NetSaveKind::File) {
        if (end - next < 4) return false;
        const std::uint32_t size = get_word(next);
        next += 4;
        if (static_cast<std::size_t>(end - next) < size) return false;
        entry.data = next;
        entry.size = size;
        next += size;
    }
    at = next;
    return true;
}

bool net_save_check(const std::uint8_t* bytes, std::size_t size, std::string& error) {
    if (bytes == nullptr || size < kNetSaveHeaderBytes || get_word(bytes) != kNetSaveMagic) {
        error = "The host's save didn't arrive as a save.";
        return false;
    }
    if (bytes[4] != kNetSaveVersion || bytes[5] != 0 || bytes[6] != 0 || bytes[7] != 0) {
        error = "The host's save is in a newer format. Use the same RiftWii version on every console.";
        return false;
    }
    if (size > kNetSaveMaxBytes) {
        error = "The host's save is larger than netplay can take.";
        return false;
    }
    const std::uint32_t count = get_word(bytes + 8);
    if (count > kNetSaveMaxEntries) {
        error = "The host's save lists too many files.";
        return false;
    }
    const std::uint8_t* at = net_save_first(bytes);
    const std::uint8_t* end = bytes + size;
    std::string_view last;
    bool last_folder = false;
    for (std::uint32_t index = 0; index < count; ++index) {
        NetSaveEntry entry;
        if (!net_save_read(at, end, entry)) {
            error = "The host's save arrived cut short or damaged.";
            return false;
        }
        if (!net_save_path_ok(entry.path)) {
            error = named("The host's save has an entry", entry.path, "with a name that can't be written");
            return false;
        }
        if (const char* problem = order_problem(last, index != 0, last_folder, entry.path)) {
            error = named("The host's save entry", entry.path, problem);
            return false;
        }
        last = entry.path;
        last_folder = entry.kind == NetSaveKind::Folder;
    }
    if (at != end) {
        error = "The host's save has extra bytes after its last file.";
        return false;
    }
    return true;
}

namespace {

// One folder of the save, then what it holds, depth first. The path limit
// (kNetSavePathBytes) keeps the depth down to 32.
bool pack_folder(NetSaveSource& source, const std::string& path, NetSaveWriter& writer, unsigned& skipped,
                 std::string& why) {
    std::vector<NetSaveSource::Name> names;
    if (!source.list(path, names, why)) return false;
    std::sort(names.begin(), names.end(),
              [](const NetSaveSource::Name& a, const NetSaveSource::Name& b) { return a.name < b.name; });
    std::vector<std::uint8_t> bytes;
    for (const NetSaveSource::Name& entry : names) {
        if (!net_save_name_ok(entry.name)) {
            ++skipped;
            continue;
        }
        const std::string inner = path.empty() ? entry.name : path + "/" + entry.name;
        if (entry.folder) {
            if (!writer.add_folder(inner, why) || !pack_folder(source, inner, writer, skipped, why)) return false;
            continue;
        }
        if (!source.read(inner, bytes, why) || !writer.add_file(inner, bytes.data(), bytes.size(), why))
            return false;
    }
    return true;
}

}  // namespace

bool net_save_pack(NetSaveSource& source, std::vector<std::uint8_t>& bundle, unsigned& skipped, std::string& why) {
    skipped = 0;
    NetSaveWriter writer;
    if (!pack_folder(source, "", writer, skipped, why)) return false;
    bundle = writer.finish();
    return true;
}

std::uint32_t net_save_print(const std::uint8_t* bytes, std::size_t size) { return net_pack_hash(bytes, size); }

}  // namespace riftwii
