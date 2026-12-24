// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netplaysave.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

#include "riftwii/checkedalloc.hpp"
#include "riftwii/logtext.hpp"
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

// The message names at most kNetSavePathBytes of the path, so a long
// invalid one (the writer checks paths only here) can't grow it: like every
// other message, it stays a small allocation of known size.
std::string named(const char* what, std::string_view path, const char* problem) {
    const bool cut = path.size() > kNetSavePathBytes;
    std::string text = what;
    text += " \"";
    text.append(path.data(), cut ? kNetSavePathBytes : path.size());
    make_one_line(text);  // a refused path may hold any byte
    if (cut) text += "...";
    text += "\" ";
    text += problem;
    text += '.';
    return text;
}

// A name as an SD card compares it: upper and lower case are one.
char fold_char(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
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
    // RiftWii's own mark for a save that isn't whole yet, at the top of the
    // save's folder: from another console it would have this one replaced.
    constexpr std::string_view kMarker = "riftwii.cln";
    const std::string_view top = path.substr(0, path.find('/'));
    if (top.size() == kMarker.size()) {
        bool same = true;
        for (std::size_t i = 0; i < top.size(); ++i) same = same && fold_char(top[i]) == fold_char(kMarker[i]);
        if (same) return false;
    }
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
        error = named(what, path, "has a name RiftPlay can't send");
        return false;
    }
    const std::string_view last(last_, last_size_);
    const bool last_folder = !last.empty() && last_kind_ == NetSaveKind::Folder;
    if (const char* problem = order_problem(last, !last.empty(), last_folder, path)) {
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
                " MB, more than RiftPlay can send.";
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
    std::memcpy(last_, path.data(), path.size());  // net_save_path_ok bounds it
    last_size_ = path.size();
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
        error = "The host's save is larger than RiftPlay can take.";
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
    // Every path as an SD card sees it, to find two it would keep as one:
    // the folded names one after another in a single checked buffer, at
    // most kNetSavePathBytes each.
    std::vector<char> folded_names;
    std::vector<std::string_view> folded;
    if (!try_reserve(folded_names, count * kNetSavePathBytes) || !try_reserve(folded, count)) {
        error = "There's no room in memory to check the host's save.";
        return false;
    }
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
        // The reserve above keeps every name in place while others are added.
        const std::size_t start = folded_names.size();
        for (const char c : entry.path) folded_names.push_back(fold_char(c));
        folded.emplace_back(folded_names.data() + start, entry.path.size());
    }
    if (at != end) {
        error = "The host's save has extra bytes after its last file.";
        return false;
    }
    std::sort(folded.begin(), folded.end());
    const auto twin = std::adjacent_find(folded.begin(), folded.end());
    if (twin != folded.end()) {
        error = named("The host's save has two entries like", *twin,
                      "that differ only in upper and lower case, which an SD card can't keep apart");
        return false;
    }
    return true;
}

namespace {

// One folder of the save, then what it holds, depth first. The path limit
// (kNetSavePathBytes) keeps the depth down to 32.
bool pack_folder(NetSaveSource& source, const std::string& path, NetSaveWriter& writer, std::string& why) {
    std::vector<NetSaveSource::Name> names;
    if (!source.list(path, names, why)) return false;
    std::sort(names.begin(), names.end(),
              [](const NetSaveSource::Name& a, const NetSaveSource::Name& b) { return a.name < b.name; });
    std::vector<std::uint8_t> bytes;
    for (const NetSaveSource::Name& entry : names) {
        const std::string inner = path.empty() ? entry.name : path + "/" + entry.name;
        if (entry.folder) {
            if (!writer.add_folder(inner, why) || !pack_folder(source, inner, writer, why)) return false;
            continue;
        }
        if (!source.read(inner, bytes, why) || !writer.add_file(inner, bytes.data(), bytes.size(), why))
            return false;
    }
    return true;
}

}  // namespace

bool net_save_pack(NetSaveSource& source, std::vector<std::uint8_t>& bundle, std::string& why) {
    NetSaveWriter writer;
    if (!pack_folder(source, "", writer, why)) return false;
    // The same check every other console runs on arrival (names an SD card
    // can't keep, two that differ only in case), so the host refuses what
    // they would, before anything is sent.
    std::vector<std::uint8_t> packed = writer.finish();
    if (!net_save_check(packed.data(), packed.size(), why)) return false;
    bundle = std::move(packed);
    return true;
}

std::uint32_t net_save_print(const std::uint8_t* bytes, std::size_t size) { return net_pack_hash(bytes, size); }

std::uint64_t net_save_disk_bytes(const std::uint8_t* bytes, std::size_t size, std::uint32_t cluster) {
    if (cluster == 0) cluster = 1;
    const std::uint8_t* at = net_save_first(bytes);
    const std::uint8_t* end = bytes + size;
    NetSaveEntry entry;
    std::uint64_t total = 0;
    while (net_save_read(at, end, entry)) {
        const std::uint64_t used = entry.kind == NetSaveKind::Folder ? 1u : (entry.size + cluster - 1u) / cluster;
        total += used * cluster;
    }
    return total;
}

std::size_t encode_net_save_xfer(const NetSaveXfer& message, std::uint8_t* out) {
    const std::size_t length = message.kind == NetSaveMsg::Data ? message.length : 0;
    set_word(out, kNetSaveXferMagic);
    out[4] = static_cast<std::uint8_t>(message.kind);
    out[5] = 0;
    out[6] = static_cast<std::uint8_t>(length >> 8);
    out[7] = static_cast<std::uint8_t>(length);
    set_word(out + 8, message.print);
    set_word(out + 12, message.size);
    set_word(out + 16, message.offset);
    for (std::size_t i = 0; i < length; ++i) out[kNetSaveXferHeaderBytes + i] = message.data[i];
    return kNetSaveXferHeaderBytes + length;
}

bool decode_net_save_xfer(const void* data, std::size_t size, NetSaveXfer& out) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    if (size < kNetSaveXferHeaderBytes || size > kNetSaveXferMaxBytes || get_word(bytes) != kNetSaveXferMagic ||
        bytes[5] != 0)
        return false;
    const auto kind = static_cast<NetSaveMsg>(bytes[4]);
    if (kind != NetSaveMsg::Offer && kind != NetSaveMsg::Status && kind != NetSaveMsg::Data &&
        kind != NetSaveMsg::Done)
        return false;
    const std::size_t length = (std::size_t(bytes[6]) << 8) | bytes[7];
    if (length != size - kNetSaveXferHeaderBytes || (kind != NetSaveMsg::Data && length != 0) ||
        (kind == NetSaveMsg::Data && length == 0))
        return false;
    out.kind = kind;
    out.print = get_word(bytes + 8);
    out.size = get_word(bytes + 12);
    out.offset = get_word(bytes + 16);
    out.data = length != 0 ? bytes + kNetSaveXferHeaderBytes : nullptr;
    out.length = static_cast<std::uint16_t>(length);
    return out.size >= kNetSaveHeaderBytes && out.size <= kNetSaveMaxBytes && out.offset <= out.size &&
           length <= out.size - out.offset;
}

NetSaveXfer net_save_chunk(const std::vector<std::uint8_t>& bundle, std::uint32_t print, std::uint32_t offset) {
    NetSaveXfer message;
    message.kind = NetSaveMsg::Data;
    message.print = print;
    message.size = static_cast<std::uint32_t>(bundle.size());
    message.offset = offset;
    const std::size_t left = offset < bundle.size() ? bundle.size() - offset : 0;
    message.length = static_cast<std::uint16_t>(std::min(left, kNetSaveChunkBytes));
    message.data = bundle.data() + offset;
    return message;
}

std::vector<std::uint8_t> net_shared_join(const std::vector<std::uint8_t>& miis, const std::vector<std::uint8_t>& save) {
    std::vector<std::uint8_t> out;
    if (!try_reserve(out, 8 + miis.size() + save.size())) return out;
    for (const std::uint32_t word : {kNetSharedMagic, static_cast<std::uint32_t>(miis.size())})
        for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<std::uint8_t>(word >> shift));
    out.insert(out.end(), miis.begin(), miis.end());
    out.insert(out.end(), save.begin(), save.end());
    return out;
}

bool net_shared_split(const std::uint8_t* bytes, std::size_t size, NetShared& out) {
    const auto word = [&](std::size_t at) {
        return std::uint32_t(bytes[at]) << 24 | std::uint32_t(bytes[at + 1]) << 16 | std::uint32_t(bytes[at + 2]) << 8 |
               bytes[at + 3];
    };
    out = NetShared{};
    out.save = bytes;
    out.save_size = size;
    if (size < 8 || word(0) != kNetSharedMagic) return true;
    const std::size_t miis = word(4);
    if (miis > size - 8) return false;
    out.miis = bytes + 8;
    out.miis_size = miis;
    out.save = bytes + 8 + miis;
    out.save_size = size - 8 - miis;
    return true;
}

namespace {
// Everything the host sent: the save inside, checked whole.
bool shared_check(const std::vector<std::uint8_t>& bundle, std::string& problem) {
    NetShared shared;
    if (!net_shared_split(bundle.data(), bundle.size(), shared)) {
        problem = "The host's Miis arrived damaged.";
        return false;
    }
    return net_save_check(shared.save, shared.save_size, problem);
}
}  // namespace

void NetSaveReceiver::restart() {
    bundle_.clear();
    complete_ = false;
}

NetSaveReceiver::Step NetSaveReceiver::take(const NetSaveXfer& message, std::string& why) {
    if (message.kind == NetSaveMsg::Status) return Step::Nothing;
    const bool same = offered_ && message.print == print_ && message.size == size_;
    if (!same) {
        // A first offer, or a host that now offers another save (it
        // started again): this one starts from nothing. Only an offer
        // starts a transfer: a stray chunk or Done of another save (an
        // earlier launch's, late) must not throw away the one accepted.
        // The host sends chunks only after this console's status shows it
        // has the offer, so none of the right save's comes first.
        if (message.kind != NetSaveMsg::Offer) return Step::Nothing;
        offered_ = true;
        done_ = false;
        failures_ = 0;
        print_ = message.print;
        size_ = message.size;
        restart();
        // The room for the download is taken with its first chunk: a
        // console that already has this save (use_copy) needs none.
        if (message.kind == NetSaveMsg::Offer) return Step::Offered;
    }
    if (message.kind == NetSaveMsg::Done) {
        done_ = true;
        return Step::Nothing;
    }
    if (message.kind != NetSaveMsg::Data || complete_ || message.offset != bundle_.size()) return Step::Nothing;
    if (bundle_.capacity() < size_ && !try_reserve(bundle_, size_)) {
        why = "There's no room in memory for the host's save.";
        return Step::Failed;
    }
    bundle_.insert(bundle_.end(), message.data, message.data + message.length);
    if (bundle_.size() < size_) return Step::Took;
    std::string problem;
    if (net_save_print(bundle_) == print_ && shared_check(bundle_, problem)) {
        complete_ = true;
        return Step::Complete;
    }
    // A bundle that arrived wrong is asked for again once.
    restart();
    if (++failures_ >= 2) {
        why = problem.empty() ? "The host's save arrived damaged twice." : problem;
        return Step::Failed;
    }
    return Step::Took;
}

bool NetSaveReceiver::use_copy(std::vector<std::uint8_t>&& copy) {
    if (!offered_ || complete_ || copy.size() != size_ || net_save_print(copy) != print_) return false;
    std::string problem;
    if (!shared_check(copy, problem)) return false;
    bundle_ = std::move(copy);
    complete_ = true;
    return true;
}

NetSaveXfer NetSaveReceiver::status() const {
    NetSaveXfer message;
    message.kind = NetSaveMsg::Status;
    message.print = print_;
    message.size = size_;
    message.offset = static_cast<std::uint32_t>(bundle_.size());
    return message;
}

bool NetSaveSender::status(std::uint32_t offset) {
    if (offset > size_) return false;
    const bool first = !heard_;
    heard_ = true;
    if (offset == acked_) return first;
    // A receiver that has the whole save never starts it again (a new
    // offer would be a new sender): a lower offset now is a status that
    // came late, and must not make it look unfinished.
    if (acked_ >= size_) return false;
    // Further on: what was sent arrived. Further back: the receiver started
    // the bundle again (it arrived damaged), or an old status came late;
    // either way, sending again from there is safe.
    if (offset < acked_ || sent_ < offset) sent_ = offset;
    const bool back = offset < acked_;
    acked_ = offset;
    // Only what gets the transfer on is news, and one start from the
    // beginning: a console that goes back and forth stands still.
    if (back && !restarted_) {
        restarted_ = true;
        furthest_ = offset;
        return true;
    }
    if (offset <= furthest_) return first;
    furthest_ = offset;
    return true;
}

bool NetSaveSender::next(std::uint32_t& offset) {
    if (!heard_ || sent_ >= size_) return false;
    if (sent_ - acked_ >= kWindow * kNetSaveChunkBytes) return false;
    offset = sent_;
    sent_ = std::min<std::uint32_t>(size_, sent_ + static_cast<std::uint32_t>(kNetSaveChunkBytes));
    return true;
}

NetSaveHostRun::NetSaveHostRun(std::uint32_t size, unsigned peers, std::uint32_t now, std::uint32_t ticks_per_sec,
                               unsigned guests)
    : clock_(now), count_(peers < kNetSaveMaxPeers ? peers : kNetSaveMaxPeers), guests_(guests), tps_(ticks_per_sec) {
    for (unsigned i = 0; i < count_; ++i) {
        peers_[i].sender = NetSaveSender(size);
        peers_[i].offer_at = now - tps_;  // the first offer goes at once
        peers_[i].resend_at = now;
        peers_[i].progress_at = now;
    }
}

bool NetSaveHostRun::status(unsigned peer, std::uint32_t offset, std::uint32_t now) {
    if (peer >= count_ || peers_[peer].dropped) return false;
    Peer& p = peers_[peer];
    const bool was_complete = p.sender.complete();
    if (p.sender.status(offset)) p.progress_at = now;
    return !was_complete && p.sender.complete();
}

NetSaveHostRun::State NetSaveHostRun::step(std::uint32_t now, Outbox& out) {
    bool all = true;
    const bool too_long = clock_.seconds(now, tps_) >= kNetSaveLimitSeconds;
    for (unsigned i = 0; i < count_; ++i) {
        Peer& p = peers_[i];
        if (p.dropped) continue;
        if (p.sender.complete()) {
            // It waits for Done while the others still get theirs: the
            // offer, once a second, tells it the host is still here.
            if (passed(now, p.offer_at, tps_)) {
                out.offer(i);
                p.offer_at = now;
            }
            continue;
        }
        all = false;
        if (too_long || passed(now, p.progress_at, kNetSaveStallSeconds * tps_)) {
            if (i < guests_) return State::Failed;
            p.dropped = true;
            out.dropped(i);
            continue;
        }
        if (!p.sender.heard()) {
            if (passed(now, p.offer_at, tps_ / 10u)) {
                out.offer(i);
                p.offer_at = now;
            }
            continue;
        }
        // No progress for a quarter second: what was on its way is lost (a
        // receiver missing one chunk keeps sending the same status).
        if (passed(now, p.progress_at, tps_ / 4u) && passed(now, p.resend_at, tps_ / 4u)) {
            p.sender.resend();
            p.resend_at = now;
        }
        std::uint32_t offset = 0;
        while (p.sender.next(offset)) out.chunk(i, offset);
    }
    return all ? State::Done : State::Sending;
}

NetSaveGuestRun::NetSaveGuestRun(std::uint32_t now, std::uint32_t ticks_per_sec)
    : clock_(now), tps_(ticks_per_sec), progress_at_(now), host_at_(now), status_at_(now) {}

NetSaveReceiver::Step NetSaveGuestRun::take(const NetSaveXfer& message, std::uint32_t now, std::string& why) {
    host_at_ = now;
    const NetSaveReceiver::Step step = receiver_.take(message, why);
    if (step == NetSaveReceiver::Step::Offered) {
        // Another save (the host started again): the wait starts over.
        progress_at_ = now;
        moved_on_ = false;
        status_offset_ = 0;
    }
    if (step == NetSaveReceiver::Step::Took || step == NetSaveReceiver::Step::Complete) progress_at_ = now;
    return step;
}

bool NetSaveGuestRun::status_due(std::uint32_t now) {
    if (!receiver_.offered()) return false;
    const std::uint32_t got = receiver_.received();
    const bool due = passed(now, status_at_, tps_ / 20u) || got - status_offset_ >= 4u * kNetSaveChunkBytes ||
                     (receiver_.complete() && status_offset_ != got);
    if (!due) return false;
    status_at_ = now;
    status_offset_ = got;
    return true;
}

NetSaveGuestRun::State NetSaveGuestRun::check(std::uint32_t now, std::string& why) {
    const bool may_go_on = receiver_.complete() && (receiver_.done() || moved_on_);
    if (clock_.seconds(now, tps_) >= kNetSaveLimitSeconds + 60u && !may_go_on) {
        why = "sending the host's save took too long.";
        return State::Failed;
    }
    if (receiver_.complete()) {
        // The host's Done comes once every console has the save; until then
        // it repeats its offer here each second. Only a host quiet for
        // longer than it would wait for a stalled watcher is gone on
        // without.
        if (receiver_.done()) end_ = End::Done;
        else if (moved_on_) end_ = End::MovedOn;
        else if (passed(now, host_at_, (kNetSaveStallSeconds + 5u) * tps_)) end_ = End::Quiet;
        return end_ == End::None ? State::Waiting : State::Done;
    }
    if (passed(now, progress_at_, kNetSaveStallSeconds * tps_)) {
        why = receiver_.offered() ? "the host stopped sending its save." : "the host didn't offer its save.";
        return State::Failed;
    }
    return State::Waiting;
}

}  // namespace riftwii
