// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/riifs.hpp"
#include "riftwii/riifs_plan.hpp"
#include "riftwii/riifs_sync.hpp"

#include <algorithm>
#include <cstring>
#include <deque>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) do { if (cond) { std::cerr << "FAILED: false expected for " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using riftwii::riifs::Client;

namespace {

void put32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v >> 24));
    out.push_back(static_cast<std::uint8_t>(v >> 16));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
    out.push_back(static_cast<std::uint8_t>(v));
}

void put64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    put32(out, static_cast<std::uint32_t>(v >> 32));
    put32(out, static_cast<std::uint32_t>(v));
}

std::uint32_t get32(const std::uint8_t* p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
}

// A RiiFS server in memory, answering the way the published servers do:
// option words buffered until a command, stats as 24 bytes before the
// result word, reads padded to the requested length, directory names in a
// 1024-byte field, "." and ".." listed first. Paths are case-sensitive.
class FakeServer final : public riftwii::riifs::Transport {
public:
    std::map<std::string, std::vector<std::uint8_t>> files;
    std::set<std::string> extra_dirs;  // empty folders
    // A hostile server: names listed in a folder as they are, files of one
    // byte, whatever they hold.
    std::map<std::string, std::vector<std::string>> rogue_names;
    // Every folder under this one lists a folder of its own, as a symlink
    // to a parent does on a PC.
    std::string loop;
    std::size_t listing_extra = 0;  // this many more files in "/big"
    std::int32_t version = 4;
    bool broken = false;  // drop the connection
    std::string failed_next_stat;  // listed name whose stat failed on the PC
    std::uint32_t reads = 0;
    std::vector<std::uint32_t> commands;

    bool send(const void* data, std::size_t length) override {
        if (broken) return false;
        const auto* p = static_cast<const std::uint8_t*>(data);
        in_.insert(in_.end(), p, p + length);
        pump();
        return true;
    }
    bool receive(void* data, std::size_t length) override {
        if (broken || out_.size() < length) return false;
        std::copy(out_.begin(), out_.begin() + static_cast<std::ptrdiff_t>(length), static_cast<std::uint8_t*>(data));
        out_.erase(out_.begin(), out_.begin() + static_cast<std::ptrdiff_t>(length));
        return true;
    }
    bool is_dir(const std::string& path) const {
        if (path == "/" || extra_dirs.count(path)) return true;
        if (!loop.empty() && path.compare(0, loop.size(), loop) == 0) return true;
        if (listing_extra && path == "/big") return true;
        const std::string prefix = path + "/";
        for (const auto& f : files) {
            if (f.first.compare(0, prefix.size(), prefix) == 0) return true;
        }
        return false;
    }

private:
    void pump() {
        for (;;) {
            if (in_.size() < 8) return;
            const std::uint32_t action = get32(in_.data());
            if (action == 1) {
                if (in_.size() < 12) return;
                const std::uint32_t option = get32(in_.data() + 4), length = get32(in_.data() + 8);
                if (in_.size() < 12 + length) return;
                options_[option].assign(in_.begin() + 12, in_.begin() + 12 + length);
                in_.erase(in_.begin(), in_.begin() + 12 + length);
            } else {
                const std::uint32_t command = get32(in_.data() + 4);
                in_.erase(in_.begin(), in_.begin() + 8);
                commands.push_back(command);
                run(command);
            }
        }
    }
    std::string text(std::uint32_t option) {
        const auto& v = options_[option];
        return std::string(v.begin(), v.end());
    }
    std::uint32_t word(std::uint32_t option) {
        const auto& v = options_[option];
        return v.size() >= 4 ? get32(v.data()) : 0xFFFFFFFFu;
    }
    void result(std::int32_t v) {
        std::vector<std::uint8_t> b;
        put32(b, static_cast<std::uint32_t>(v));
        out_.insert(out_.end(), b.begin(), b.end());
    }
    void stat_bytes(std::uint64_t size, std::uint32_t mode) {
        std::vector<std::uint8_t> b;
        put64(b, 7);
        put64(b, size);
        put32(b, 0);
        put32(b, mode);
        out_.insert(out_.end(), b.begin(), b.end());
    }
    void run(std::uint32_t command) {
        switch (command) {
        case 0x00:
            result(text(0x00) == "1.03" ? version : -1);
            break;
        case 0x01:
            result(1);
            break;
        case 0x17: {  // stat
            const std::string path = text(0x02);
            if (files.count(path)) {
                stat_bytes(files[path].size(), 0x8000);
                result(0);
            } else if (is_dir(path)) {
                stat_bytes(0, 0xC000);
                result(0);
            } else {
                stat_bytes(0, 0);
                result(-1);
            }
            break;
        }
        case 0x10: {  // open
            const std::string path = text(0x02);
            if (!files.count(path)) {
                result(-1);
                break;
            }
            open_[next_fd_] = {path, 0};
            result(next_fd_++);
            break;
        }
        case 0x11: {  // read
            ++reads;
            const std::uint32_t fd = word(0x01), length = word(0x04);
            std::size_t got = 0;
            if (open_.count(fd)) {
                auto& o = open_[fd];
                const auto& data = files[o.first];
                got = std::min<std::size_t>(length, data.size() - o.second);
                out_.insert(out_.end(), data.begin() + o.second, data.begin() + o.second + got);
                o.second += got;
            }
            out_.insert(out_.end(), length - got, 0);
            result(static_cast<std::int32_t>(got));
            break;
        }
        case 0x16:
            result(open_.erase(word(0x01)) ? 1 : 0);
            break;
        case 0x21: {  // open dir
            const std::string path = text(0x02);
            if (!is_dir(path)) {
                result(-1);
                break;
            }
            std::vector<std::pair<std::string, std::pair<std::uint64_t, std::uint32_t>>> list;
            list.push_back({".", {0, 0xC000}});
            list.push_back({"..", {0, 0xC000}});
            const std::string prefix = path == "/" ? "/" : path + "/";
            std::set<std::string> seen;
            auto add_child = [&](const std::string& full) {
                if (full.compare(0, prefix.size(), prefix) != 0 || full.size() == prefix.size()) return;
                const std::string rest = full.substr(prefix.size());
                const std::size_t slash = rest.find('/');
                const std::string name = rest.substr(0, slash);
                if (!seen.insert(name).second) return;
                if (slash == std::string::npos && files.count(full)) {
                    list.push_back({name, {files[full].size(), 0x8000}});
                } else {
                    list.push_back({name, {0, 0xC000}});
                }
            };
            for (const auto& f : files) add_child(f.first);
            for (const auto& d : extra_dirs) add_child(d);
            if (rogue_names.count(path)) {
                for (const std::string& n : rogue_names[path]) list.push_back({n, {1, 0x8000}});
            }
            if (!loop.empty() && path.compare(0, loop.size(), loop) == 0) list.push_back({"again", {0, 0xC000}});
            if (listing_extra && path == "/big") {
                for (std::size_t i = 0; i < listing_extra; ++i) list.push_back({"f" + std::to_string(i), {0, 0x8000}});
            }
            dirs_[next_fd_] = {list, 0};
            result(next_fd_++);
            break;
        }
        case 0x22:
            result(dirs_.erase(word(0x01)) ? 1 : -1);
            break;
        case 0x23: {  // next name
            std::vector<std::uint8_t> name(1024, 0);
            const std::uint32_t fd = word(0x01);
            if (!dirs_.count(fd) || dirs_[fd].second >= dirs_[fd].first.size()) {
                out_.insert(out_.end(), name.begin(), name.end());
                result(-1);
                break;
            }
            const std::string& n = dirs_[fd].first[dirs_[fd].second].first;
            std::memcpy(name.data(), n.data(), n.size());
            out_.insert(out_.end(), name.begin(), name.end());
            result(static_cast<std::int32_t>(n.size()));
            break;
        }
        case 0x24: {  // next stat
            const std::uint32_t fd = word(0x01);
            auto& d = dirs_[fd];
            const auto& entry = d.first[d.second++];
            if (entry.first == failed_next_stat) {
                stat_bytes(0, 0);
                result(-1);
                break;
            }
            const auto& e = entry.second;
            stat_bytes(e.first, e.second);
            result(0);
            break;
        }
        default:
            break;  // unknown commands get no answer, as on the C server
        }
    }

    std::vector<std::uint8_t> in_;
    std::deque<std::uint8_t> out_;
    std::map<std::uint32_t, std::vector<std::uint8_t>> options_;
    std::int32_t next_fd_ = 1;
    std::map<std::int32_t, std::pair<std::string, std::size_t>> open_;
    std::map<std::int32_t, std::pair<std::vector<std::pair<std::string, std::pair<std::uint64_t, std::uint32_t>>>, std::size_t>>
        dirs_;
};

// The card, in memory: FAT-like, names compared without case.
class FakeCard final : public riftwii::riifs::LocalStore {
public:
    std::map<std::string, std::vector<std::uint8_t>> files;  // folded path -> bytes
    std::set<std::string> dirs;                              // folded paths
    std::uint32_t writes = 0;
    std::uint64_t room = UINT64_MAX;                         // free_bytes
    std::uint64_t free_bytes() override { return room; }

    static std::string fold(std::string s) {
        for (char& c : s) c = (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c;
        return s;
    }
    bool file_size(const std::string& path, std::uint64_t& size, bool& exists) override {
        const auto f = files.find(fold(path));
        exists = f != files.end();
        size = exists ? f->second.size() : 0;
        return true;
    }
    bool list(const std::string& dir, std::vector<riftwii::riifs::LocalEntry>& out, bool& exists) override {
        const std::string d = fold(dir);
        out.clear();
        if (!list_fails.empty() && d == fold(list_fails)) return false;
        exists = dirs.count(d) != 0;
        if (!exists) return true;
        const std::string prefix = d + "/";
        std::set<std::string> seen;
        auto add = [&](const std::string& full, bool is_dir) {
            if (full.compare(0, prefix.size(), prefix) != 0) return;
            const std::string rest = full.substr(prefix.size());
            if (rest.empty() || rest.find('/') != std::string::npos) return;
            if (seen.insert(rest).second) out.push_back({rest, is_dir});
        };
        for (const auto& f : files) add(f.first, false);
        for (const auto& x : dirs) add(x, true);
        return true;
    }
    bool make_dirs(const std::string& dir) override {
        std::string d = fold(dir);
        while (!d.empty()) {
            dirs.insert(d);
            const std::size_t slash = d.find_last_of('/');
            if (slash == std::string::npos || slash == 0) break;
            d = d.substr(0, slash);
        }
        return true;
    }
    bool begin_file(const std::string& path) override {
        if (!begin_fails.empty() && fold(path) == fold(begin_fails)) return false;
        open_ = fold(path);
        files[open_].clear();
        ++writes;
        return true;
    }
    bool write(const std::uint8_t* data, std::size_t length) override {
        files[open_].insert(files[open_].end(), data, data + length);
        return true;
    }
    bool end_file(bool keep) override {
        if (!keep) files.erase(open_);
        return true;
    }
    bool read_file(const std::string& path, std::size_t cap, std::string& out, bool& exists) override {
        const auto f = files.find(fold(path));
        out.clear();
        exists = f != files.end();
        if (!read_fails.empty() && fold(path) == fold(read_fails)) return false;
        if (!exists) return true;
        out.assign(f->second.begin(), f->second.end());
        return out.size() <= cap;
    }
    bool append_file(const std::string& path, const std::string& added) override {
        if (!begin_fails.empty() && fold(path) == fold(begin_fails)) return false;
        std::vector<std::uint8_t>& file = files[fold(path)];
        file.insert(file.end(), added.begin(), added.end());
        return true;
    }
    void put(const std::string& path, const std::string& content) {
        make_dirs(path.substr(0, path.find_last_of('/')));
        files[fold(path)].assign(content.begin(), content.end());
    }
    bool remove(const std::string& path) override {
        if (!remove_fails.empty() && fold(path) == fold(remove_fails)) return false;
        const std::string p = fold(path);
        const std::string prefix = p + "/";
        files.erase(p);
        for (auto it = files.begin(); it != files.end();) {
            it = it->first.compare(0, prefix.size(), prefix) == 0 ? files.erase(it) : std::next(it);
        }
        for (auto it = dirs.begin(); it != dirs.end();) {
            it = (*it == p || it->compare(0, prefix.size(), prefix) == 0) ? dirs.erase(it) : std::next(it);
        }
        return true;
    }
    std::string text(const std::string& path) {
        const auto& v = files[fold(path)];
        return std::string(v.begin(), v.end());
    }
    bool has(const std::string& path) { return files.count(fold(path)) != 0; }
    std::string list_fails;   // a folder whose listing fails
    std::string begin_fails;  // a file that can't be created
    std::string read_fails;   // a file that can't be read
    std::string remove_fails; // a path that can't be removed

private:
    std::string open_;
};

std::vector<std::uint8_t> bytes(const std::string& s) { return std::vector<std::uint8_t>(s.begin(), s.end()); }

}  // namespace

static void TestClient() {
    FakeServer server;
    server.files["/riivolution/mod.xml"] = bytes("<wiidisc/>");
    server.files["/riivolution/Mod/a.arc"] = bytes("0123456789abcdefghij");  // 20 bytes
    server.extra_dirs.insert("/riivolution/Mod/Empty");
    Client client(server);
    std::string error;
    EXPECT_TRUE(client.handshake(error));

    riftwii::riifs::Stat st;
    bool missing = false;
    EXPECT_TRUE(client.stat("/riivolution/Mod/a.arc", st, missing, error));
    EXPECT_EQ(st.size, 20u);
    EXPECT_FALSE(st.is_directory());
    EXPECT_TRUE(client.stat("/riivolution/Mod", st, missing, error));
    EXPECT_TRUE(st.is_directory());
    EXPECT_FALSE(client.stat("/riivolution/nope.arc", st, missing, error));
    EXPECT_TRUE(missing);

    std::vector<riftwii::riifs::DirEntry> list;
    EXPECT_TRUE(client.list("/riivolution", list, missing, error));
    EXPECT_EQ(list.size(), 2u);  // "." and ".." left out
    EXPECT_EQ(list[0].name, "Mod");
    EXPECT_TRUE(list[0].stat.is_directory());
    EXPECT_EQ(list[1].name, "mod.xml");
    EXPECT_EQ(list[1].stat.size, 10u);
    EXPECT_FALSE(client.list("/nothing", list, missing, error));
    EXPECT_TRUE(missing);

    // A read in pieces: 7 + 7 + 6, then the probe past the end.
    std::string got;
    auto sink = [&](const std::uint8_t* d, std::size_t n) {
        got.append(reinterpret_cast<const char*>(d), n);
        return true;
    };
    EXPECT_TRUE(client.fetch("/riivolution/Mod/a.arc", 20, sink, error, 7));
    EXPECT_EQ(got, "0123456789abcdefghij");
    EXPECT_EQ(server.reads, 3u);
    // A file that changed since its stat fails the copy either way.
    got.clear();
    EXPECT_FALSE(client.fetch("/riivolution/Mod/a.arc", 19, sink, error, 7));
    got.clear();
    EXPECT_FALSE(client.fetch("/riivolution/Mod/a.arc", 21, sink, error, 7));
    // The stream stays in step after those: the next request works.
    EXPECT_TRUE(client.stat("/riivolution/mod.xml", st, missing, error));
    EXPECT_EQ(st.size, 10u);
    // An empty file.
    server.files["/e.bin"] = {};
    got.clear();
    EXPECT_TRUE(client.fetch("/e.bin", 0, sink, error));
    EXPECT_EQ(got, "");
    EXPECT_FALSE(client.fetch("/none.bin", 0, sink, error));
    client.goodbye();
    EXPECT_EQ(server.commands.back(), 0x01u);

    // An old or unknown server.
    FakeServer old;
    old.version = -1;
    Client c2(old);
    EXPECT_FALSE(c2.handshake(error));
    FakeServer gone;
    gone.broken = true;
    Client c3(gone);
    EXPECT_FALSE(c3.handshake(error));

    EXPECT_EQ(riftwii::riifs::join_path("/a\\b", "c"), "/a/b/c");
    EXPECT_EQ(riftwii::riifs::join_path("/a/", "c"), "/a/c");
}

static void TestMissingSaveParent() {
    const std::string root = "sd:/riftwii/riifs/pc_1137";
    const std::string save = root + "/Pack/Data/Save/data.bin";
    const std::string stale = root + "/Pack/Data/old.arc";
    // Either the listing omits Data, or a direct request finds it missing.
    for (bool list_parent : {false, true}) {
        FakeServer server;
        server.extra_dirs.insert("/Pack");
        Client client(server);
        FakeCard card;
        card.make_dirs(root + "/Pack/Data/Save");
        card.begin_file(save);
        const auto saved = bytes("player save");
        card.write(saved.data(), saved.size());
        card.end_file(true);
        card.begin_file(stale);
        card.end_file(true);

        std::vector<riftwii::riifs::SyncItem> items(1);
        items[0].path = list_parent ? "/Pack" : "/Pack/Data";
        items[0].folder = true;
        riftwii::riifs::SyncOptions options;
        options.keep.push_back("/PACK/DATA/SAVE");  // FAT names ignore case.
        riftwii::riifs::SyncStats stats;
        std::string error;
        EXPECT_TRUE(riftwii::riifs::sync(client, card, root, items, options, stats, error));
        EXPECT_TRUE(card.has(save));
        EXPECT_EQ(card.text(save), "player save");
        EXPECT_FALSE(card.has(stale));
        EXPECT_EQ(stats.removed, 1u);
    }
}

static void TestSync() {
    FakeServer server;
    server.files["/riivolution/Pack.xml"] = bytes("<wiidisc/>");
    server.files["/riivolution/readme.txt"] = bytes("hi");
    server.files["/riivolution/Pack/Stage/A.arc"] = bytes("AAAA");
    server.files["/riivolution/Pack/Stage/Deep/B.arc"] = bytes("BBBBBB");
    server.files["/riivolution/Pack/single.bin"] = bytes("S");
    server.files["/riivolution/Pack/SaveGame/data.bin"] = bytes("server save");
    Client client(server);
    std::string error;
    EXPECT_TRUE(client.handshake(error));

    FakeCard card;
    const std::string root = "sd:/riftwii/riifs/pc_1137";
    std::vector<riftwii::riifs::SyncItem> items;
    riftwii::riifs::SyncItem folder;
    folder.path = "/riivolution/Pack/Stage";
    folder.folder = true;
    items.push_back(folder);
    riftwii::riifs::SyncItem one;
    one.path = "riivolution\\Pack\\single.bin";  // normalised
    items.push_back(one);
    riftwii::riifs::SyncOptions options;
    options.keep.push_back("/riivolution/Pack/SaveGame");
    riftwii::riifs::SyncStats stats;
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, items, options, stats, error));
    EXPECT_EQ(stats.copied, 3u);
    EXPECT_EQ(stats.bytes, 11u);
    EXPECT_EQ(card.text(root + "/riivolution/Pack/Stage/Deep/B.arc"), "BBBBBB");
    EXPECT_EQ(card.text(root + "/riivolution/pack/single.bin"), "S");

    // Unchanged: nothing copied again.
    stats = {};
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, items, options, stats, error));
    EXPECT_EQ(stats.checked, 3u);
    EXPECT_EQ(stats.copied, 0u);

    // A new size is noticed; the same size is not, unless forced.
    server.files["/riivolution/Pack/Stage/A.arc"] = bytes("AAAAA");
    server.files["/riivolution/Pack/single.bin"] = bytes("T");
    stats = {};
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, items, options, stats, error));
    EXPECT_EQ(stats.copied, 1u);
    EXPECT_EQ(card.text(root + "/riivolution/Pack/Stage/A.arc"), "AAAAA");
    EXPECT_EQ(card.text(root + "/riivolution/Pack/single.bin"), "S");
    options.force = true;
    stats = {};
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, items, options, stats, error));
    EXPECT_EQ(stats.copied, 3u);
    EXPECT_EQ(card.text(root + "/riivolution/Pack/single.bin"), "T");
    options.force = false;

    // A file the server dropped leaves the mirrored folder, subfolder too.
    server.files.erase("/riivolution/Pack/Stage/Deep/B.arc");
    stats = {};
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, items, options, stats, error));
    EXPECT_EQ(stats.removed, 1u);
    EXPECT_FALSE(card.has(root + "/riivolution/Pack/Stage/Deep/B.arc"));
    EXPECT_FALSE(card.dirs.count(FakeCard::fold(root + "/riivolution/Pack/Stage/Deep")));
    // A single file the server dropped is removed too, and counted missing.
    server.files.erase("/riivolution/Pack/single.bin");
    stats = {};
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, items, options, stats, error));
    EXPECT_EQ(stats.missing, 1u);
    EXPECT_FALSE(card.has(root + "/riivolution/Pack/single.bin"));

    // A save folder the card lacks comes from the PC once...
    std::vector<riftwii::riifs::SyncItem> save(1);
    save[0].path = "/riivolution/Pack/SaveGame";
    save[0].folder = true;
    stats = {};
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, save, options, stats, error));
    EXPECT_EQ(card.text(root + "/riivolution/Pack/SaveGame/data.bin"), "server save");
    // ...and one the PC lacks is just created (the game starts a save).
    std::vector<riftwii::riifs::SyncItem> none(1);
    none[0].path = "/riivolution/Pack/NoSave";
    none[0].folder = true;
    riftwii::riifs::SyncOptions keep_none = options;
    keep_none.keep.push_back("/riivolution/Pack/NoSave");
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, none, keep_none, stats, error));
    EXPECT_TRUE(card.dirs.count(FakeCard::fold(root + "/riivolution/Pack/NoSave")) != 0);
    // After that the card's save is never touched, even inside a mirrored folder.
    server.files["/riivolution/Pack/SaveGame/data.bin"] = bytes("newer server save");
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, save, options, stats, error));
    card.make_dirs(root + "/riivolution/Pack/SaveGame");
    card.begin_file(root + "/riivolution/Pack/SaveGame/data.bin");
    card.write(reinterpret_cast<const std::uint8_t*>("card save!"), 10);
    card.end_file(true);
    std::vector<riftwii::riifs::SyncItem> whole(1);
    whole[0].path = "/riivolution/Pack";
    whole[0].folder = true;
    stats = {};
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, whole, options, stats, error));
    EXPECT_EQ(card.text(root + "/riivolution/Pack/SaveGame/data.bin"), "card save!");

    // XML only, top level: the pack list.
    std::vector<riftwii::riifs::SyncItem> xmls(1);
    xmls[0].path = "/riivolution";
    xmls[0].folder = true;
    xmls[0].recursive = false;
    xmls[0].suffix = ".XML";
    card.make_dirs(root + "/riivolution");
    card.begin_file(root + "/riivolution/Old.xml");
    card.end_file(true);
    stats = {};
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, xmls, options, stats, error));
    EXPECT_TRUE(card.has(root + "/riivolution/Pack.xml"));
    EXPECT_FALSE(card.has(root + "/riivolution/readme.txt"));
    EXPECT_FALSE(card.has(root + "/riivolution/Old.xml"));  // gone from the server
    EXPECT_TRUE(card.dirs.count(FakeCard::fold(root + "/riivolution/Pack")) != 0);  // not a listed kind: kept

    // A filtered folder the server does not have loses only what it was
    // named for (CodeRabbit on GitHub, 16 Dec): a pack's gestures folder
    // missing on the PC leaves another pack's save inside it alone.
    card.make_dirs(root + "/riivolution/pad/gestures/save");
    card.begin_file(root + "/riivolution/pad/gestures/old.txt");
    card.end_file(true);
    card.begin_file(root + "/riivolution/pad/gestures/save/data.bin");
    card.write(reinterpret_cast<const std::uint8_t*>("card save!"), 10);
    card.end_file(true);
    card.begin_file(root + "/riivolution/pad/gestures/notes.bin");
    card.end_file(true);
    std::vector<riftwii::riifs::SyncItem> gestures(1);
    gestures[0].path = "/riivolution/pad/gestures";
    gestures[0].folder = true;
    gestures[0].recursive = false;
    gestures[0].suffix = ".txt";
    stats = {};
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, gestures, options, stats, error));
    EXPECT_EQ(stats.missing, 1u);
    EXPECT_FALSE(card.has(root + "/riivolution/pad/gestures/old.txt"));
    EXPECT_EQ(card.text(root + "/riivolution/pad/gestures/save/data.bin"), "card save!");
    EXPECT_TRUE(card.has(root + "/riivolution/pad/gestures/notes.bin"));
    // A file the PC doesn't have leaves a folder by that name on the card
    // alone (CodeRabbit on GitHub, 17 Dec).
    card.make_dirs(root + "/riivolution/pad/layout.txt/save");
    card.begin_file(root + "/riivolution/pad/layout.txt/save/data.bin");
    card.end_file(true);
    std::vector<riftwii::riifs::SyncItem> layout(1);
    layout[0].path = "/riivolution/pad/layout.txt";
    stats = {};
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, layout, options, stats, error));
    EXPECT_EQ(stats.missing, 1u);
    EXPECT_TRUE(card.has(root + "/riivolution/pad/layout.txt/save/data.bin"));
    // The card failing to list the folder fails the copy (CodeRabbit CLI),
    // and so does it failing to list a whole folder the PC no longer has.
    card.list_fails = root + "/riivolution/pad/gestures";
    EXPECT_FALSE(riftwii::riifs::sync(client, card, root, gestures, options, stats, error));
    std::vector<riftwii::riifs::SyncItem> whole_gone(1);
    whole_gone[0].path = "/riivolution/pad/gestures";
    whole_gone[0].folder = true;
    EXPECT_FALSE(riftwii::riifs::sync(client, card, root, whole_gone, options, stats, error));
    card.list_fails.clear();
    // With subfolders too, a stale subfolder under the filter loses only its
    // matching files, and a kept save's folder nothing (CodeRabbit CLI).
    card.begin_file(root + "/riivolution/pad/gestures/save/old.txt");
    card.end_file(true);
    card.make_dirs(root + "/riivolution/pad/gestures/kept");
    card.begin_file(root + "/riivolution/pad/gestures/kept/slot.txt");
    card.end_file(true);
    gestures[0].recursive = true;
    riftwii::riifs::SyncOptions keep_slot = options;
    keep_slot.keep.push_back("/riivolution/pad/gestures/kept");
    stats = {};
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, gestures, keep_slot, stats, error));
    EXPECT_FALSE(card.has(root + "/riivolution/pad/gestures/save/old.txt"));
    EXPECT_TRUE(card.has(root + "/riivolution/pad/gestures/kept/slot.txt"));
    EXPECT_EQ(card.text(root + "/riivolution/pad/gestures/save/data.bin"), "card save!");
    EXPECT_TRUE(card.has(root + "/riivolution/pad/gestures/notes.bin"));

    // A folder the server does not have is removed from the cache.
    server.files.erase("/riivolution/Pack/Stage/A.arc");
    stats = {};
    EXPECT_TRUE(riftwii::riifs::sync(client, card, root, items, options, stats, error));
    EXPECT_FALSE(card.dirs.count(FakeCard::fold(root + "/riivolution/Pack/Stage")));

    // Progress can stop the copy.
    server.files["/riivolution/Pack/Stage/C.arc"] = bytes("C");
    options.progress = [](const riftwii::riifs::SyncStats&, const std::string&) { return false; };
    stats = {};
    EXPECT_FALSE(riftwii::riifs::sync(client, card, root, items, options, stats, error));

    // A lost connection fails the sync.
    server.broken = true;
    options.progress = nullptr;
    EXPECT_FALSE(riftwii::riifs::sync(client, card, root, items, options, stats, error));
}

// A server on the network must not reach outside the cache folder, nor
// crash the Wii with folders that never end.
// A set folder's name with its file name's letters folded, so two spellings
// of one path compare equal (the code part is already case-blind).
static std::string folded_set(std::string s) {
    for (char& c : s) c = (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c;
    return s;
}

// A network pack's controls: the layout and the gestures it names, into a
// folder of their own, replaced as a set.
static void TestControls() {
    using riftwii::riifs::ControlsRequest;
    using riftwii::riifs::ControlsResult;
    FakeServer server;
    server.files["/pad/layout.txt"] = bytes("swing forehand\nlob lob\nagain FOREHAND\n");
    server.files["/pad/gestures/forehand.txt"] = bytes("FORE");
    server.files["/pad/gestures/lob.txt"] = bytes("LOB");
    server.files["/pad/gestures/unused.txt"] = bytes("UNUSED");
    server.files["/pad/gestures/huge.txt"] = bytes(std::string(40, 'x'));
    Client client(server);
    std::string error;
    EXPECT_TRUE(client.handshake(error));
    FakeCard card;
    const std::string root = "sd:/riftwii/riifs-controls/pc_1137";
    const auto set_of = [&](const std::string& layout) {
        std::string folder;
        EXPECT_TRUE(riftwii::riifs::controls_set_folder(layout, folder));
        return root + folder;
    };
    ControlsRequest request;
    request.layout = "/pad/layout.txt";
    request.gestures = "/pad/gestures";
    request.layout_cap = 64;
    request.gesture_cap = 32;
    request.max_gestures = 3;
    // Each line's second word, as the layout's parser would give its names.
    request.names = [](const std::string& text) {
        std::vector<std::string> names;
        std::size_t at = 0;
        while (at < text.size()) {
            const std::size_t end = text.find('\n', at);
            const std::string line = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
            const std::size_t space = line.find(' ');
            if (space != std::string::npos) names.push_back(line.substr(space + 1));
            if (end == std::string::npos) break;
            at = end + 1;
        }
        return names;
    };
    // A gesture the layout no longer names goes when the set is replaced.
    card.make_dirs(set_of("/pad/layout.txt") + "/gestures");
    card.begin_file(set_of("/pad/layout.txt") + "/gestures/old.txt");
    card.end_file(true);
    ControlsResult result;
    EXPECT_TRUE(riftwii::riifs::copy_controls(client, card, root, request, result, error));
    EXPECT_FALSE(result.layout_missing);
    EXPECT_EQ(result.gestures, 2u);
    EXPECT_EQ(card.text(set_of("/pad/layout.txt") + "/layout.txt"), "swing forehand\nlob lob\nagain FOREHAND\n");
    EXPECT_EQ(card.text(set_of("/pad/layout.txt") + "/gestures/forehand.txt"), "FORE");
    EXPECT_EQ(card.text(set_of("/pad/layout.txt") + "/gestures/lob.txt"), "LOB");
    EXPECT_FALSE(card.has(set_of("/pad/layout.txt") + "/gestures/unused.txt"));
    EXPECT_FALSE(card.has(set_of("/pad/layout.txt") + "/gestures/old.txt"));
    // A gesture the PC no longer has, or past its cap, is gone from the card
    // too (the shared one is used), and named in `skipped`.
    server.files.erase("/pad/gestures/lob.txt");
    server.files["/pad/layout.txt"] = bytes("swing forehand\nlob lob\nbig huge\nbad a:b\n");
    EXPECT_TRUE(riftwii::riifs::copy_controls(client, card, root, request, result, error));
    EXPECT_EQ(result.gestures, 1u);
    EXPECT_EQ(result.skipped.size(), 3u);
    EXPECT_FALSE(card.has(set_of("/pad/layout.txt") + "/gestures/lob.txt"));
    EXPECT_FALSE(card.has(set_of("/pad/layout.txt") + "/gestures/huge.txt"));
    EXPECT_TRUE(card.has(set_of("/pad/layout.txt") + "/gestures/forehand.txt"));
    // Names past max_gestures aren't asked for (CodeRabbit CLI).
    server.files["/pad/gestures/lob.txt"] = bytes("LOB");
    server.files["/pad/layout.txt"] = bytes("a forehand\nb lob\nc unused\nd huge\n");
    request.gesture_cap = 64;
    EXPECT_TRUE(riftwii::riifs::copy_controls(client, card, root, request, result, error));
    EXPECT_EQ(result.gestures, 3u);
    EXPECT_EQ(result.skipped.size(), 1u);
    EXPECT_FALSE(card.has(set_of("/pad/layout.txt") + "/gestures/huge.txt"));
    request.gesture_cap = 32;
    server.files.erase("/pad/gestures/lob.txt");
    server.files["/pad/layout.txt"] = bytes("swing forehand\nlob lob\nbig huge\nbad a:b\n");
    EXPECT_TRUE(riftwii::riifs::copy_controls(client, card, root, request, result, error));
    // A layout past its cap fails and leaves the card's set as it was.
    server.files["/pad/layout.txt"] = bytes(std::string(65, 'x'));
    EXPECT_FALSE(riftwii::riifs::copy_controls(client, card, root, request, result, error));
    EXPECT_TRUE(card.has(set_of("/pad/layout.txt") + "/gestures/forehand.txt"));
    EXPECT_EQ(card.text(set_of("/pad/layout.txt") + "/layout.txt"), "swing forehand\nlob lob\nbig huge\nbad a:b\n");
    // No room changes nothing either.
    server.files["/pad/layout.txt"] = bytes("swing forehand\n");
    card.room = 3;
    EXPECT_FALSE(riftwii::riifs::copy_controls(client, card, root, request, result, error));
    EXPECT_TRUE(card.has(set_of("/pad/layout.txt") + "/gestures/forehand.txt"));
    card.room = UINT64_MAX;
    // A write that fails leaves neither layout nor gestures: never a new
    // layout with old gestures.
    card.begin_fails = set_of("/pad/layout.txt") + "/gestures/forehand.txt";
    EXPECT_FALSE(riftwii::riifs::copy_controls(client, card, root, request, result, error));
    EXPECT_FALSE(card.has(set_of("/pad/layout.txt") + "/layout.txt"));
    EXPECT_FALSE(card.has(set_of("/pad/layout.txt") + "/gestures/forehand.txt"));
    card.begin_fails.clear();
    // A layout the PC withdrew is removed with its gestures.
    EXPECT_TRUE(riftwii::riifs::copy_controls(client, card, root, request, result, error));
    EXPECT_TRUE(card.has(set_of("/pad/layout.txt") + "/gestures/forehand.txt"));
    server.files.erase("/pad/layout.txt");
    EXPECT_TRUE(riftwii::riifs::copy_controls(client, card, root, request, result, error));
    EXPECT_TRUE(result.layout_missing);
    EXPECT_FALSE(card.has(set_of("/pad/layout.txt") + "/layout.txt"));
    EXPECT_FALSE(card.has(set_of("/pad/layout.txt") + "/gestures/forehand.txt"));
    // Two layouts beside one gestures folder on the PC keep sets of their
    // own: copying the second leaves the first's gestures (CodeRabbit on
    // GitHub, 17 Dec).
    server.files["/pad/layout.txt"] = bytes("swing forehand\n");
    server.files["/pad/gestures/lob.txt"] = bytes("LOB");
    server.files["/pad/other.txt"] = bytes("lob lob\n");
    EXPECT_TRUE(riftwii::riifs::copy_controls(client, card, root, request, result, error));
    ControlsRequest other = request;
    other.layout = "/pad/other.txt";
    EXPECT_TRUE(riftwii::riifs::copy_controls(client, card, root, other, result, error));
    EXPECT_TRUE(card.has(set_of("/pad/layout.txt") + "/gestures/forehand.txt"));
    EXPECT_TRUE(card.has(set_of("/pad/other.txt") + "/gestures/lob.txt"));
    EXPECT_FALSE(card.has(set_of("/pad/layout.txt") + "/gestures/lob.txt"));
    // The layout is written last: one that can't be written leaves no set.
    card.begin_fails = set_of("/pad/other.txt") + "/layout.txt";
    EXPECT_FALSE(riftwii::riifs::copy_controls(client, card, root, other, result, error));
    EXPECT_FALSE(card.has(set_of("/pad/other.txt") + "/gestures/lob.txt"));
    card.begin_fails.clear();
    // An old layout the card can't remove fails the copy and leaves its set
    // whole, still in use (CodeRabbit on GitHub, 17 Dec).
    EXPECT_TRUE(riftwii::riifs::copy_controls(client, card, root, other, result, error));
    server.files["/pad/other.txt"] = bytes("swing forehand\n");
    card.remove_fails = set_of("/pad/other.txt") + "/layout.txt";
    EXPECT_FALSE(riftwii::riifs::copy_controls(client, card, root, other, result, error));
    EXPECT_EQ(card.text(set_of("/pad/other.txt") + "/layout.txt"), "lob lob\n");
    EXPECT_TRUE(card.has(set_of("/pad/other.txt") + "/gestures/lob.txt"));
    card.remove_fails.clear();
    // Set folders sit side by side, one level down, named for the layout's
    // file and a code from its whole path, case ignored: a layout under a
    // path that was another layout's isn't inside that one's set (CodeRabbit
    // on GitHub, 17 Dec).
    std::string a_set, b_set, c_set;
    EXPECT_TRUE(riftwii::riifs::controls_set_folder("/a/x.txt", a_set));
    EXPECT_TRUE(riftwii::riifs::controls_set_folder("/a/x.txt/y.txt", b_set));
    EXPECT_TRUE(riftwii::riifs::controls_set_folder("/A/X.TXT", c_set));
    EXPECT_EQ(a_set.substr(0, 7), std::string("/x.txt-"));
    EXPECT_EQ(a_set.find('/', 1), std::string::npos);
    EXPECT_EQ(b_set.find('/', 1), std::string::npos);
    EXPECT_TRUE(a_set != b_set);
    EXPECT_EQ(folded_set(a_set), folded_set(c_set));
    EXPECT_FALSE(riftwii::riifs::controls_set_folder("/../x.txt", a_set));
    // A path out of the PC's shared folder is refused.
    request.layout = "/../x.txt";
    EXPECT_FALSE(riftwii::riifs::copy_controls(client, card, root, request, result, error));
    // A PC that drops the connection changes nothing.
    request.layout = "/pad/layout.txt";
    server.files["/pad/layout.txt"] = bytes("swing forehand\n");
    EXPECT_TRUE(riftwii::riifs::copy_controls(client, card, root, request, result, error));
    server.broken = true;
    EXPECT_FALSE(riftwii::riifs::copy_controls(client, card, root, request, result, error));
    EXPECT_TRUE(card.has(set_of("/pad/layout.txt") + "/layout.txt"));
    EXPECT_TRUE(card.has(set_of("/pad/layout.txt") + "/gestures/forehand.txt"));
}

static void TestListingStatFailure() {
    FakeServer server;
    server.files["/Pack/A.arc"] = bytes("server file");
    server.failed_next_stat = "A.arc";
    Client client(server);
    std::string error;
    bool missing = false;
    std::vector<riftwii::riifs::DirEntry> entries;
    EXPECT_FALSE(client.list("/Pack", entries, missing, error));
    EXPECT_FALSE(missing);
    EXPECT_TRUE(entries.empty());
    EXPECT_EQ(server.commands.back(), 0x22u);  // close the directory on failure
    riftwii::riifs::Stat stat;
    EXPECT_TRUE(client.stat("/Pack/A.arc", stat, missing, error));

    const std::string root = "sd:/riftwii/riifs/pc_1137";
    const std::string path = root + "/Pack/A.arc";
    FakeCard card;
    card.make_dirs(root + "/Pack");
    card.begin_file(path);
    const auto original = bytes("cached file");
    card.write(original.data(), original.size());
    card.end_file(true);
    std::vector<riftwii::riifs::SyncItem> items(1);
    items[0].path = "/Pack";
    items[0].folder = true;
    riftwii::riifs::SyncStats stats;
    EXPECT_FALSE(riftwii::riifs::sync(client, card, root, items, {}, stats, error));
    EXPECT_EQ(card.writes, 1u);  // only the fixture, never a replacement
    EXPECT_TRUE(card.has(path));
    EXPECT_EQ(card.text(path), "cached file");
    EXPECT_TRUE(error.find("stat") != std::string::npos);
}

static void TestHostileServer() {
    using riftwii::riifs::SyncItem;
    const std::string root = "sd:/riftwii/riifs/pc_1137";
    auto outside = [&](const FakeCard& card) {
        for (const auto& f : card.files) {
            if (f.first.find("..") != std::string::npos || f.first.compare(0, root.size(), FakeCard::fold(root)) != 0) return true;
        }
        return false;
    };
    std::vector<SyncItem> stage(1);
    stage[0].path = "/riivolution/Pack/Stage";
    stage[0].folder = true;
    for (const std::string& bad : std::vector<std::string>{"../../../apps/riftwii/boot.dol", "a/b.arc", "a\\b.arc", "sd:boot.dol",
                                  "a\x1b" "b.arc", "a\nb.arc", "a\x7f.arc", std::string(256, 'x')}) {
        FakeServer server;
        server.files["/riivolution/Pack/Stage/A.arc"] = bytes("AAAA");
        server.rogue_names["/riivolution/Pack/Stage"].push_back(bad);
        Client client(server);
        std::string error;
        EXPECT_TRUE(client.handshake(error));
        FakeCard card;
        riftwii::riifs::SyncStats stats;
        riftwii::riifs::SyncOptions options;
        std::string reported;
        options.left_out = [&](const std::string& folder, std::size_t names) {
            reported += folder + " " + std::to_string(names) + "\n";
        };
        // Left out, and the rest of the folder is copied.
        EXPECT_TRUE(riftwii::riifs::sync(client, card, root, stage, options, stats, error));
        EXPECT_FALSE(outside(card));
        EXPECT_EQ(card.files.size(), 1u);
        EXPECT_EQ(card.text(root + "/riivolution/Pack/Stage/A.arc"), "AAAA");
        EXPECT_EQ(reported, "/riivolution/Pack/Stage 1\n");
    }
    EXPECT_TRUE(riftwii::riifs::name_ok(std::string(255, 'x')));
    // A name is printable text, in any alphabet.
    for (int byte = 0; byte < 0x20; ++byte) EXPECT_FALSE(riftwii::riifs::name_ok(std::string("a") + static_cast<char>(byte) + "b"));
    EXPECT_FALSE(riftwii::riifs::name_ok("a\x7f"));
    EXPECT_TRUE(riftwii::riifs::name_ok("caf\xC3\xA9 \xE3\x82\xBC.arc"));
    EXPECT_TRUE(riftwii::riifs::name_ok("..hidden"));
    EXPECT_FALSE(riftwii::riifs::name_ok(""));
    // Only names FAT stores as they are...
    for (const char* bad : {"a*b", "a?b", "a\"b", "a<b", "a>b", "a|b", "SaveGame.", "SaveGame ", "SaveGame. .", "...",
                            "SAVEGA~1", "savega~2.bin", "SA3F2A~1.TXT", "SAV~BEEF.BI", "A~1."}) {
        EXPECT_FALSE(riftwii::riifs::name_ok(bad));
    }
    // ...and the ones packs use, close to those forms as they may be.
    for (const char* good : {"Course.arc", "a.b.c.szs", ".DS_Store", "._Pack.xml", "~$notes.doc", "backup~", "Stage~", "map~old.arc",
                             "TrackName~1.szs", "a~1.json", "v1~2 final.brstm", "My Track (v1.2) [HD]!.szs", "R&B, 100%+1=#1;@'`^{}.bin",
                             " leading"}) {
        EXPECT_TRUE(riftwii::riifs::name_ok(good));
    }
    EXPECT_FALSE(riftwii::riifs::name_ok(std::string("a\0b", 3)));

    // A pack's own path: ".." is worked out inside the server's root, and
    // one that climbs above it is refused.
    {
        FakeServer server;
        server.files["/riivolution/Pack/single.bin"] = bytes("S");
        server.files["/apps/riftwii/boot.dol"] = bytes("DOL");
        Client client(server);
        std::string error;
        EXPECT_TRUE(client.handshake(error));
        FakeCard card;
        riftwii::riifs::SyncStats stats;
        std::vector<SyncItem> items(1);
        items[0].path = "/riivolution/Pack/./Stage/../single.bin";
        EXPECT_TRUE(riftwii::riifs::sync(client, card, root, items, {}, stats, error));
        EXPECT_EQ(card.text(root + "/riivolution/Pack/single.bin"), "S");
        items[0].path = "/riivolution/../../../apps/riftwii/boot.dol";
        EXPECT_FALSE(riftwii::riifs::sync(client, card, root, items, {}, stats, error));
        items[0].path = "/riivolution/a:b.bin";
        EXPECT_FALSE(riftwii::riifs::sync(client, card, root, items, {}, stats, error));
        EXPECT_FALSE(outside(card));
    }

    // A listed name that is another name for a kept save folder is left out,
    // and a pack's own path spelled that way keeps the save too.
    for (const std::string& other_name : std::vector<std::string>{"savedata.", "savedata ", "SAVEDA~1"}) {
        FakeServer server;
        server.files["/mod/" + other_name + "/slot.bin"] = bytes("from the PC");
        Client client(server);
        std::string error;
        EXPECT_TRUE(client.handshake(error));
        FakeCard card;
        card.make_dirs(root + "/mod/savedata");
        card.begin_file(root + "/mod/savedata/slot.bin");
        card.write(reinterpret_cast<const std::uint8_t*>("played"), 6);
        card.end_file(true);
        riftwii::riifs::SyncOptions options;
        options.keep.push_back("/mod/savedata");
        riftwii::riifs::SyncStats stats;
        std::vector<SyncItem> items(1);
        items[0].path = "/mod";
        items[0].folder = true;
        EXPECT_TRUE(riftwii::riifs::sync(client, card, root, items, options, stats, error));
        EXPECT_EQ(card.files.size(), 1u);
        EXPECT_EQ(card.text(root + "/mod/savedata/slot.bin"), "played");
        items[0].path = "/mod/" + other_name;
        const bool copied = riftwii::riifs::sync(client, card, root, items, options, stats, error);
        EXPECT_EQ(copied, other_name != "SAVEDA~1");  // the dot or space goes, and the folder is kept
        EXPECT_EQ(card.files.size(), 1u);
        EXPECT_EQ(card.text(root + "/mod/savedata/slot.bin"), "played");
    }

    // A folder that contains itself stops at the depth limit, cleanly.
    {
        FakeServer server;
        server.loop = "/riivolution/Loop";
        Client client(server);
        std::string error;
        EXPECT_TRUE(client.handshake(error));
        FakeCard card;
        riftwii::riifs::SyncStats stats;
        std::vector<SyncItem> items(1);
        items[0].path = "/riivolution/Loop";
        items[0].folder = true;
        EXPECT_FALSE(riftwii::riifs::sync(client, card, root, items, {}, stats, error));
        EXPECT_TRUE(error.find("too deep") != std::string::npos);
        // The connection is still in step after it.
        riftwii::riifs::Stat st;
        bool missing = false;
        EXPECT_TRUE(client.stat("/riivolution/Loop", st, missing, error));
    }

    // A listing longer than a FAT folder can hold is refused, and the
    // folder is closed so the connection stays usable.
    {
        FakeServer server;
        server.listing_extra = 65537;
        Client client(server);
        std::string error;
        EXPECT_TRUE(client.handshake(error));
        std::vector<riftwii::riifs::DirEntry> list;
        bool missing = false;
        EXPECT_FALSE(client.list("/big", list, missing, error));
        EXPECT_FALSE(missing);
        EXPECT_TRUE(list.empty());
        server.files["/x.bin"] = bytes("x");
        riftwii::riifs::Stat st;
        EXPECT_TRUE(client.stat("/x.bin", st, missing, error));
        server.listing_extra = 65536;
        EXPECT_TRUE(client.list("/big", list, missing, error));
        EXPECT_EQ(list.size(), 65536u);
        // Entries that are skipped count too (BUG-11): a folder answering
        // "." 70,000 times is refused, and the connection stays usable.
        server.rogue_names["/dots"] = std::vector<std::string>(70000, ".");
        server.extra_dirs.insert("/dots");
        EXPECT_FALSE(client.list("/dots", list, missing, error));
        EXPECT_TRUE(error.find("more than") != std::string::npos);
        EXPECT_TRUE(client.stat("/x.bin", st, missing, error));
    }

    // Bad names among good ones: the good ones, and how many were not. Only
    // bad names: an empty folder, not an error.
    {
        FakeServer server;
        server.files["/Pack/A.arc"] = bytes("AAAA");
        server.files["/Pack/Old Stuff./in.arc"] = bytes("old");
        server.files["/Pack/Sub/B.arc"] = bytes("BBBB");
        server.rogue_names["/Pack"] = {"Icon\r", "notes?.txt", "SAVEGA~1.BIN", "C.arc"};
        server.extra_dirs.insert("/Bad");
        server.rogue_names["/Bad"] = {"Icon\r", "a*b"};
        Client client(server);
        std::string error;
        EXPECT_TRUE(client.handshake(error));
        std::vector<riftwii::riifs::DirEntry> list;
        bool missing = false;
        std::size_t left_out = 9;
        EXPECT_TRUE(client.list("/Pack", list, missing, error, riftwii::riifs::kMaxListingBytes, &left_out));
        std::set<std::string> names;
        for (const auto& e : list) names.insert(e.name);
        EXPECT_TRUE(names == (std::set<std::string>{"A.arc", "C.arc", "Sub"}));
        EXPECT_EQ(left_out, 4u);
        EXPECT_TRUE(client.list("/Pack/Sub", list, missing, error, riftwii::riifs::kMaxListingBytes, &left_out));
        EXPECT_EQ(left_out, 0u);
        EXPECT_TRUE(client.list("/Bad", list, missing, error, riftwii::riifs::kMaxListingBytes, &left_out));
        EXPECT_FALSE(missing);
        EXPECT_TRUE(list.empty());
        EXPECT_EQ(left_out, 2u);
        EXPECT_FALSE(client.list("/none", list, missing, error, riftwii::riifs::kMaxListingBytes, &left_out));
        EXPECT_EQ(left_out, 0u);

        // A pack that names one of them gets nothing in its place: the file
        // counts as missing, or, with a name no card file can have, the copy
        // stops.
        FakeCard card;
        riftwii::riifs::SyncStats stats;
        std::vector<SyncItem> items(1);
        items[0].path = "/Pack/Old Stuff./in.arc";
        EXPECT_TRUE(riftwii::riifs::sync(client, card, root, items, {}, stats, error));
        EXPECT_EQ(stats.missing, 1u);
        for (const char* named : {"/Pack/notes?.txt", "/Pack/SAVEGA~1.BIN"}) {
            items[0].path = named;
            EXPECT_FALSE(riftwii::riifs::sync(client, card, root, items, {}, stats, error));
            EXPECT_TRUE(error.find("cannot take") != std::string::npos);
        }
        EXPECT_TRUE(card.files.empty());
    }

    // Names left out count against a listing's limits as the others do, and
    // the connection stays usable.
    {
        FakeServer server;
        server.files["/x.bin"] = bytes("x");
        server.rogue_names["/long"] = std::vector<std::string>(10000, std::string(1023, 'n'));
        server.extra_dirs.insert("/long");
        Client client(server);
        std::string error;
        EXPECT_TRUE(client.handshake(error));
        std::vector<riftwii::riifs::DirEntry> list;
        bool missing = false;
        server.commands.clear();
        EXPECT_FALSE(client.list("/long", list, missing, error));
        EXPECT_FALSE(missing);
        EXPECT_TRUE(list.empty());
        EXPECT_TRUE(error.find("more files than there is room for") != std::string::npos);
        const std::size_t long_fits = riftwii::riifs::kMaxListingBytes / (riftwii::riifs::kListingEntryBytes + 1023);
        // ".", "..", the names there is room for and the one there isn't.
        EXPECT_EQ(static_cast<std::size_t>(std::count(server.commands.begin(), server.commands.end(), 0x23u)), long_fits + 3);
        riftwii::riifs::Stat st;
        EXPECT_TRUE(client.stat("/x.bin", st, missing, error));
        // Short ones end at the count of entries.
        server.rogue_names["/short"] = std::vector<std::string>(70000, "?");
        server.extra_dirs.insert("/short");
        EXPECT_FALSE(client.list("/short", list, missing, error));
        EXPECT_TRUE(error.find("more than") != std::string::npos);
        EXPECT_TRUE(client.stat("/x.bin", st, missing, error));

        // Good names, more of them than a listing may take.
        std::vector<std::string>& many = server.rogue_names["/many"];
        server.extra_dirs.insert("/many");
        const std::size_t fits = riftwii::riifs::kMaxListingBytes / (riftwii::riifs::kListingEntryBytes + 250);
        const auto name = [](std::size_t i) {
            const std::string number = std::to_string(i);
            return std::string(250 - number.size(), 'n') + number;
        };
        for (std::size_t i = 0; i < fits; ++i) many.push_back(name(i));
        EXPECT_TRUE(client.list("/many", list, missing, error));
        EXPECT_EQ(list.size(), fits);
        EXPECT_TRUE(riftwii::riifs::listing_bytes(list) <= riftwii::riifs::kMaxListingBytes);
        many.push_back(name(fits));
        EXPECT_FALSE(client.list("/many", list, missing, error));
        EXPECT_TRUE(error.find("more files than there is room for") != std::string::npos);
        EXPECT_TRUE(client.stat("/x.bin", st, missing, error));
    }

    // The pack list's limits: a file past the size, or past the count, stays
    // on the PC, and an old copy of it leaves the card.
    {
        FakeServer server;
        server.files["/riivolution/A.xml"] = std::vector<std::uint8_t>(2u << 20, ' ');
        server.files["/riivolution/B.xml"] = std::vector<std::uint8_t>(1u << 20, ' ');  // just fits
        for (int i = 0; i < 300; ++i) server.files["/riivolution/P" + std::to_string(1000 + i) + ".xml"] = bytes("<wiidisc/>");
        server.files["/riivolution/readme.txt"] = bytes("hi");
        server.files["/apps/riivolution/More.xml"] = bytes("<wiidisc/>");
        Client client(server);
        std::string error;
        EXPECT_TRUE(client.handshake(error));
        FakeCard card;
        card.make_dirs(root + "/riivolution");
        card.begin_file(root + "/riivolution/A.xml");
        card.end_file(true);
        card.begin_file(root + "/riivolution/P1299.xml");
        card.end_file(true);
        std::vector<SyncItem> lists(2);
        lists[0].path = "/riivolution";
        lists[1].path = "/apps/riivolution";
        for (SyncItem& list : lists) {
            list.folder = true;
            list.recursive = false;
            list.suffix = ".xml";
        }
        riftwii::riifs::SyncOptions options;
        options.force = true;
        options.max_file_bytes = 1u << 20;
        options.max_files = 256;
        riftwii::riifs::SyncStats stats;
        EXPECT_TRUE(riftwii::riifs::sync(client, card, root, lists, options, stats, error));
        EXPECT_EQ(stats.copied, 256u);
        EXPECT_EQ(stats.too_big, 1u);
        EXPECT_EQ(stats.too_many, 46u);  // 45 here, and the other folder's: the count is the server's
        EXPECT_EQ(card.files.size(), 256u);
        EXPECT_FALSE(card.has(root + "/riivolution/A.xml"));
        EXPECT_TRUE(card.has(root + "/riivolution/B.xml"));
        EXPECT_TRUE(card.has(root + "/riivolution/P1254.xml"));
        EXPECT_FALSE(card.has(root + "/riivolution/P1255.xml"));
        EXPECT_FALSE(card.has(root + "/riivolution/P1299.xml"));
    }

    // Folders inside each other share that allowance: each listing here is
    // over half of it. Side by side, each has it to itself.
    for (const bool nested : {true, false}) {
        FakeServer server;
        server.extra_dirs.insert("/Pack");
        const std::string second = nested ? "/Pack/a/b" : "/Pack/b";
        const std::size_t half = riftwii::riifs::kMaxListingBytes / (riftwii::riifs::kListingEntryBytes + 200) / 2 + 50;
        for (const std::string& folder : {std::string("/Pack/a"), second}) {
            server.extra_dirs.insert(folder);
            std::vector<std::string>& names = server.rogue_names[folder];
            for (std::size_t i = 0; i < half; ++i) {
                const std::string number = std::to_string(i);
                names.push_back(std::string(200 - number.size(), 'n') + number);
            }
        }
        Client client(server);
        std::string error;
        EXPECT_TRUE(client.handshake(error));
        FakeCard card;
        riftwii::riifs::SyncStats stats;
        std::vector<SyncItem> items(1);
        items[0].path = "/Pack";
        items[0].folder = true;
        items[0].suffix = ".none";  // the listings only
        EXPECT_EQ(riftwii::riifs::sync(client, card, root, items, {}, stats, error), !nested);
        EXPECT_EQ(stats.missing, 0u);
        if (nested) EXPECT_TRUE(error.find("more files than there is room for") != std::string::npos);
    }

    // A file bigger than the card has room for is refused before anything
    // is written (BUG-11).
    {
        FakeServer server;
        server.files["/riivolution/Pack/big.bin"] = std::vector<std::uint8_t>(5000, 0x42);
        Client client(server);
        std::string error;
        EXPECT_TRUE(client.handshake(error));
        FakeCard card;
        card.room = 4096;
        riftwii::riifs::SyncStats stats;
        std::vector<SyncItem> items(1);
        items[0].path = "/riivolution/Pack/big.bin";
        EXPECT_FALSE(riftwii::riifs::sync(client, card, root, items, {}, stats, error));
        EXPECT_TRUE(error.find("no room") != std::string::npos);
        EXPECT_TRUE(card.files.empty());
        card.room = 8192;
        EXPECT_TRUE(riftwii::riifs::sync(client, card, root, items, {}, stats, error));
    }
}

// A folder that ever was a pack's save folder stays the card's, whatever
// later launches copy.
static void TestRememberedSaves() {
    using riftwii::riifs::remember_saves;
    using riftwii::riifs::sync;
    const std::string root = "sd:/riftwii/riifs/pc_1137";
    const std::string list = "sd:/riftwii/riifs/pc_1137.saves.txt";
    EXPECT_EQ(riftwii::riifs::saves_list_path(root + "/"), list);
    FakeServer server;
    server.files["/mod/stage.arc"] = bytes("STAGE");
    server.files["/mod/SaveGame/slot0.bin"] = bytes("PC");
    Client client(server);
    std::string error;
    EXPECT_TRUE(client.handshake(error));
    FakeCard card;
    riftwii::riifs::SyncStats stats;

    // The first launch: the pack names its save folder, seeded from the PC.
    std::vector<riftwii::riifs::SyncItem> save(1);
    save[0].path = "/mod/SaveGame";
    save[0].folder = true;
    EXPECT_TRUE(remember_saves(card, root, {"/mod/SaveGame"}, error));
    EXPECT_TRUE(sync(client, card, root, save, {}, stats, error));
    EXPECT_EQ(card.text(root + "/mod/SaveGame/slot0.bin"), "PC");
    EXPECT_EQ(card.text(list), "/mod/SaveGame\n");
    // Noted once, in any spelling the card takes for the same folder.
    EXPECT_TRUE(remember_saves(card, root + "/", {"/mod/savegame", "/mod/SaveGame.", "/mod/x/../SaveGame/"}, error));
    EXPECT_EQ(card.text(list), "/mod/SaveGame\n");

    // The game saves.
    card.put(root + "/mod/SaveGame/slot0.bin", "forty hours");
    card.put(root + "/mod/SaveGame/slot1.bin", "another");
    const auto saves_untouched = [&]() {
        return card.text(root + "/mod/SaveGame/slot0.bin") == "forty hours" &&
               card.text(root + "/mod/SaveGame/slot1.bin") == "another";
    };

    // Later launches copy the folder around it and name no save folder.
    std::vector<riftwii::riifs::SyncItem> whole(1);
    whole[0].path = "/mod";
    whole[0].folder = true;
    for (const bool force : {false, true}) {
        riftwii::riifs::SyncOptions options;
        options.force = force;
        stats = {};
        EXPECT_TRUE(sync(client, card, root, whole, options, stats, error));
        EXPECT_TRUE(saves_untouched());
        EXPECT_TRUE(card.has(root + "/mod/stage.arc"));
        EXPECT_EQ(stats.removed, 0u);
        EXPECT_EQ(stats.kept, 1u);
        // One of its files by name.
        std::vector<riftwii::riifs::SyncItem> one(1);
        one[0].path = "/mod/savegame/slot0.bin";
        EXPECT_TRUE(sync(client, card, root, one, options, stats, error));
        EXPECT_TRUE(saves_untouched());
    }
    // The PC no longer has the save folder, then none of it.
    server.files.erase("/mod/SaveGame/slot0.bin");
    EXPECT_TRUE(sync(client, card, root, whole, {}, stats, error));
    EXPECT_TRUE(saves_untouched());
    server.files.clear();
    EXPECT_TRUE(sync(client, card, root, whole, {}, stats, error));
    EXPECT_TRUE(saves_untouched());
    EXPECT_FALSE(card.has(root + "/mod/stage.arc"));

    // The list isn't in the copied tree: a PC's file of that name is another.
    server.files["/pc_1137.saves.txt"] = bytes("x");
    std::vector<riftwii::riifs::SyncItem> top(1);
    top[0].path = "/";
    top[0].folder = true;
    EXPECT_TRUE(sync(client, card, root, top, {}, stats, error));
    EXPECT_EQ(card.text(list), "/mod/SaveGame\n");
    EXPECT_TRUE(saves_untouched());

    // Folders that hold no saves are not noted: the packs' own would keep
    // the pack list from ever being read again.
    EXPECT_TRUE(remember_saves(card, root, {"/", "", "/riivolution", "/Riivolution.", "/apps/x", "/../x", "/a|b"}, error));
    EXPECT_EQ(card.text(list), "/mod/SaveGame\n");

    // A line cut short names nothing, also once more lines follow it.
    card.put(list, "/mod/SaveGame\r\n/mod/st");
    EXPECT_TRUE(remember_saves(card, root, {"/riivolution/save/x"}, error));
    EXPECT_EQ(card.text(list), "/mod/SaveGame\r\n/mod/st?\n/riivolution/save/x\n");
    server.files["/mod/st/a.arc"] = bytes("A");
    server.files["/mod/SaveGame/slot0.bin"] = bytes("PC again");
    EXPECT_TRUE(sync(client, card, root, whole, {}, stats, error));
    EXPECT_TRUE(card.has(root + "/mod/st/a.arc"));
    EXPECT_TRUE(saves_untouched());

    // A list that can't be read stops the copy: nothing says what to leave.
    card.read_fails = list;
    const std::uint32_t writes = card.writes;
    EXPECT_FALSE(sync(client, card, root, whole, {}, stats, error));
    EXPECT_TRUE(error.find(list) != std::string::npos);
    EXPECT_EQ(card.writes, writes);
    EXPECT_FALSE(remember_saves(card, root, {"/mod/other"}, error));
    card.read_fails.clear();
    // Nor is one written that the card can't take, or that is full.
    card.begin_fails = list;
    EXPECT_FALSE(remember_saves(card, root, {"/mod/other"}, error));
    card.begin_fails.clear();
    card.put(list, std::string(riftwii::riifs::kMaxSavesList - 5, 'x') + "\n");
    EXPECT_FALSE(remember_saves(card, root, {"/mod/other"}, error));
    EXPECT_TRUE(error.find("full") != std::string::npos);
    EXPECT_TRUE(remember_saves(card, root, {}, error));
}

// What a pack's launch asks the PC for: never a path with this Wii's own
// number in it.
static void TestPackCopy() {
    const char* const xml =
        "<wiidisc version=\"1\" root=\"/mod\"><id game=\"RFT\"/>"
        "<options><section name=\"S\"><option name=\"O\" default=\"1\"><choice name=\"On\"><patch id=\"p\"/>"
        "</choice></option></section></options>"
        "<patch id=\"p\">"
        "<file disc=\"/a.arc\" external=\"a{$__gameid}.arc\"/>"
        "<file disc=\"/b.arc\" external=\"/x/{$__ngid}.bin\"/>"
        "<folder disc=\"/c\" external=\"c\" recursive=\"false\"/>"
        "<folder disc=\"/d\" external=\"{$__ngid}/d\"/>"
        "<memory offset=\"0x80001800\" valuefile=\"v.bin\"/>"
        "<memory offset=\"0x80001900\" valuefile=\"{$__ngid}.v\"/>"
        "<savegame external=\"save\"/>"
        "<savegame external=\"/saves/{$__ngid}\"/>"
        "</patch></wiidisc>";
    riftwii::Package package;
    std::string error;
    EXPECT_TRUE(riftwii::parse_package(xml, package, error));
    riftwii::DiscIdentity disc{"RFTE01", 0, 0};
    for (const std::uint32_t number : {0x12345678u, 0u}) {  // 0: not known
        disc.console_id = number;
        riftwii::riifs::PackCopy copy;
        EXPECT_TRUE(riftwii::riifs::plan_pack_copy(package, disc, copy, error));
        std::string asked;
        for (const riftwii::riifs::SyncItem& item : copy.items) {
            asked += item.path + (item.folder ? item.recursive ? "/**" : "/*" : "") + " ";
        }
        if (number != 0) {
            EXPECT_EQ(asked, "/mod/aRFT.arc /mod/c/* /mod/v.bin /mod/save/** ");
            EXPECT_EQ(copy.with_console_id, 4u);
            // The card's own save folder keeps its name, and its protection.
            EXPECT_EQ(copy.saves.size(), 2u);
            EXPECT_EQ(copy.saves.back(), "/saves/12345678");
        } else {
            EXPECT_EQ(copy.items.size(), 8u);
            EXPECT_EQ(copy.with_console_id, 0u);
        }
    }
    EXPECT_TRUE(error.empty());
}

int main() {
    TestClient();
    TestPackCopy();
    TestRememberedSaves();
    TestMissingSaveParent();
    TestSync();
    TestHostileServer();
    TestListingStatFailure();
    TestControls();
    if (g_failures) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "riifs tests passed" << std::endl;
    return 0;
}
