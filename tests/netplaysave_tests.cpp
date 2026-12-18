// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cassert>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "riftwii/netplaysave.hpp"

using namespace riftwii;

namespace {

struct Item {
    NetSaveKind kind;
    std::string path;
    std::string bytes;
};

std::vector<Item> read_all(const std::vector<std::uint8_t>& bundle) {
    std::string error;
    assert(net_save_check(bundle.data(), bundle.size(), error));
    std::vector<Item> out;
    const std::uint8_t* at = net_save_first(bundle.data());
    const std::uint8_t* end = bundle.data() + bundle.size();
    NetSaveEntry entry;
    while (net_save_read(at, end, entry))
        out.push_back({entry.kind, std::string(entry.path),
                       std::string(reinterpret_cast<const char*>(entry.data), entry.size)});
    assert(at == end);
    return out;
}

bool file(NetSaveWriter& writer, const char* path, const std::string& bytes) {
    std::string error;
    return writer.add_file(path, bytes.data(), bytes.size(), error);
}

bool folder(NetSaveWriter& writer, const char* path) {
    std::string error;
    return writer.add_folder(path, error);
}

bool check(const std::vector<std::uint8_t>& bundle, std::string* why = nullptr) {
    std::string error;
    const bool ok = net_save_check(bundle.data(), bundle.size(), error);
    if (why) *why = error;
    assert(ok == error.empty());
    return ok;
}

void test_names() {
    assert(net_save_name_ok("rksys.dat"));
    assert(net_save_name_ok("banner.bin"));
    assert(net_save_name_ok("wc24scr.vff"));
    assert(net_save_name_ok("123456789012"));
    assert(!net_save_name_ok("1234567890123"));
    assert(!net_save_name_ok(""));
    assert(!net_save_name_ok("."));
    assert(!net_save_name_ok(".."));
    assert(!net_save_name_ok("a\\b"));
    assert(!net_save_name_ok("a:b"));
    assert(!net_save_name_ok("a*"));
    assert(!net_save_name_ok("a?"));
    assert(!net_save_name_ok("a\"b"));
    assert(!net_save_name_ok("a<b"));
    assert(!net_save_name_ok("a|b"));
    assert(!net_save_name_ok("a\nb"));
    assert(!net_save_name_ok("caf\xC3\xA9"));
    assert(!net_save_name_ok(" lead"));
    assert(!net_save_name_ok("trail "));
    assert(!net_save_name_ok("trail."));
    assert(net_save_name_ok(".hidden"));

    assert(net_save_path_ok("rksys.dat"));
    assert(net_save_path_ok("ghosts/one.rkg"));
    assert(!net_save_path_ok("/rksys.dat"));
    assert(!net_save_path_ok("ghosts/"));
    assert(!net_save_path_ok("ghosts//one"));
    assert(!net_save_path_ok("../up"));
    assert(!net_save_path_ok("a/../b"));
    assert(!net_save_path_ok(""));
    std::string longest;
    while (longest.size() + 2 <= kNetSavePathBytes) longest += longest.empty() ? "a" : "/a";
    assert(longest.size() <= kNetSavePathBytes && net_save_path_ok(longest));
    assert(!net_save_path_ok(longest + "/a"));
}

void test_order() {
    assert(net_save_before("a", "b"));
    assert(!net_save_before("b", "a"));
    assert(!net_save_before("a", "a"));
    // A folder comes before what it holds, and what it holds before a name
    // that sorts after it by bytes ('.' is below '/').
    assert(net_save_before("a", "a/b"));
    assert(net_save_before("a/b", "a.x"));
    assert(net_save_before("a/z", "a.x"));
    assert(!net_save_before("a.x", "a/b"));
    assert(net_save_before("a/b", "a/b/c"));
    assert(net_save_before("a/b/c", "a/c"));
    assert(net_save_before("B", "a"));  // bytes: upper case first
}

void test_round_trip() {
    NetSaveWriter writer;
    assert(file(writer, "banner.bin", std::string(0x60A0, 'b')));
    assert(folder(writer, "ghosts"));
    assert(file(writer, "ghosts/one.rkg", "ghost one"));
    assert(folder(writer, "ghosts/sub"));
    assert(file(writer, "ghosts/sub/deep", ""));
    assert(file(writer, "ghosts/two.rkg", "ghost two"));
    assert(file(writer, "rksys.dat", std::string("\0\x01\xFFsave", 7)));
    assert(writer.entries() == 7);
    const auto bundle = writer.finish();
    const auto items = read_all(bundle);
    assert(items.size() == 7);
    assert(items[0].kind == NetSaveKind::File && items[0].path == "banner.bin" && items[0].bytes.size() == 0x60A0);
    assert(items[1].kind == NetSaveKind::Folder && items[1].path == "ghosts" && items[1].bytes.empty());
    assert(items[2].path == "ghosts/one.rkg" && items[2].bytes == "ghost one");
    assert(items[3].kind == NetSaveKind::Folder && items[3].path == "ghosts/sub");
    assert(items[4].kind == NetSaveKind::File && items[4].path == "ghosts/sub/deep" && items[4].bytes.empty());
    assert(items[5].path == "ghosts/two.rkg");
    assert(items[6].path == "rksys.dat" && items[6].bytes == std::string("\0\x01\xFFsave", 7));
}

void test_empty_save() {
    // No save at all (a fresh start) is a bundle with no entries.
    NetSaveWriter writer;
    const auto bundle = writer.finish();
    assert(bundle.size() == kNetSaveHeaderBytes);
    assert(check(bundle));
    assert(read_all(bundle).empty());
    NetSaveWriter again;
    assert(net_save_print(again.finish()) == net_save_print(bundle));
}

void test_writer_refuses() {
    std::string error;
    {
        NetSaveWriter writer;
        assert(file(writer, "b", "x"));
        assert(!writer.add_file("a", "x", 1, error));
        assert(error.find("out of order") != std::string::npos);
        assert(!writer.add_file("b", "x", 1, error));  // twice
        assert(!writer.add_folder("b", error));        // a folder named like a file already there
        assert(writer.entries() == 1);
        // The refused entries left nothing behind.
        assert(read_all(writer.finish()).size() == 1);
    }
    {
        NetSaveWriter writer;
        assert(!writer.add_file("ghosts/one", "x", 1, error));  // its folder never listed
        assert(error.find("folder") != std::string::npos);
        assert(file(writer, "ghosts", "x"));
        assert(!writer.add_file("ghosts/one", "x", 1, error));  // "ghosts" is a file
        assert(!writer.add_file("../evil", "x", 1, error));
        assert(error.find("name") != std::string::npos);
        assert(!writer.add_file("bad", nullptr, 4, error));
    }
    {
        // A folder above the last entry still holds later files.
        NetSaveWriter writer;
        assert(folder(writer, "a"));
        assert(folder(writer, "a/b"));
        assert(file(writer, "a/b/c", "1"));
        assert(file(writer, "a/d", "2"));
        assert(!writer.add_file("e/f", "3", 1, error));  // "e" never listed
        assert(file(writer, "e", "3"));
        assert(check(writer.finish()));
    }
    {
        NetSaveWriter writer;
        const std::string big(kNetSaveMaxBytes, 'x');
        assert(!writer.add_file("big", big.data(), big.size(), error));
        assert(error.find("MB") != std::string::npos);
        assert(writer.entries() == 0);
    }
    {
        NetSaveWriter writer;
        char name[8];
        for (std::size_t i = 0; i < kNetSaveMaxEntries; ++i) {
            std::snprintf(name, sizeof(name), "f%04u", static_cast<unsigned>(i));
            assert(file(writer, name, ""));
        }
        assert(!writer.add_file("g", "", 0, error));
        assert(writer.entries() == kNetSaveMaxEntries);
    }
}

std::vector<std::uint8_t> sample() {
    NetSaveWriter writer;
    assert(folder(writer, "dir"));
    assert(file(writer, "dir/a", "alpha"));
    assert(file(writer, "z", "zulu"));
    return writer.finish();
}

void test_check_refuses() {
    const auto good = sample();
    std::string why;
    assert(check(good));

    auto bad = good;
    bad[0] = 'X';
    assert(!check(bad, &why) && why.find("didn't arrive") != std::string::npos);
    bad = good;
    bad[4] = kNetSaveVersion + 1;
    assert(!check(bad, &why) && why.find("newer") != std::string::npos);
    bad = good;
    bad[5] = 1;  // flags this version doesn't know
    assert(!check(bad));
    assert(!check(std::vector<std::uint8_t>(good.begin(), good.begin() + 5)));
    assert(!check(std::vector<std::uint8_t>()));

    // Cut short anywhere after the header.
    for (std::size_t size = kNetSaveHeaderBytes; size < good.size(); ++size)
        assert(!check(std::vector<std::uint8_t>(good.begin(), good.begin() + size)));
    // A byte too many.
    bad = good;
    bad.push_back(0);
    assert(!check(bad, &why) && why.find("extra") != std::string::npos);
    // A count that doesn't match the entries.
    bad = good;
    bad[11] = 2;
    assert(!check(bad, &why) && why.find("extra") != std::string::npos);
    bad = good;
    bad[11] = 4;
    assert(!check(bad, &why) && why.find("cut short") != std::string::npos);
    bad = good;
    bad[8] = 0xFF;
    assert(!check(bad, &why) && why.find("too many") != std::string::npos);

    // An unknown entry kind.
    bad = good;
    bad[kNetSaveHeaderBytes] = 3;
    assert(!check(bad));

    // A path that leaves the save folder, with its length unchanged.
    bad = good;
    const std::size_t dir_at = kNetSaveHeaderBytes + 2;  // "dir"
    bad[dir_at] = '.';
    bad[dir_at + 1] = '.';
    bad[dir_at + 2] = '/';
    assert(!check(bad, &why) && why.find("can't be written") != std::string::npos);

    // Out of order: "z" renamed to "a" (before "dir").
    bad = good;
    bad[bad.size() - 4 - 4 - 1] = 'a';
    assert(!check(bad, &why) && why.find("out of order") != std::string::npos);

    // A file whose folder is missing: the folder entry "dir" renamed to "dia".
    bad = good;
    bad[dir_at + 2] = 'a';
    assert(!check(bad, &why) && why.find("folder") != std::string::npos);

    // A file's size running past the end.
    bad = good;
    bad[bad.size() - 4 - 4] = 0x7F;
    assert(!check(bad, &why) && why.find("cut short") != std::string::npos);
}

void test_print() {
    const auto one = sample();
    const auto two = sample();
    assert(net_save_print(one) == net_save_print(two));
    // Any change to a file's bytes, a name or the list changes it.
    auto changed = one;
    changed.back() ^= 1;
    assert(net_save_print(changed) != net_save_print(one));
    NetSaveWriter writer;
    assert(folder(writer, "dir"));
    assert(file(writer, "dir/a", "alpha"));
    assert(file(writer, "y", "zulu"));
    assert(net_save_print(writer.finish()) != net_save_print(one));
}

// A save folder in memory: a path ending in '/' is a folder.
class FakeSource : public NetSaveSource {
public:
    std::map<std::string, std::string> files;
    // A path to refuse; ":" is none, since "" is the save folder itself.
    std::string fail_list = ":";
    std::string fail_read = ":";
    unsigned lists = 0;

    bool list(const std::string& path, std::vector<Name>& names, std::string& why) override {
        ++lists;
        names.clear();
        if (path == fail_list) {
            why = "list refused";
            return false;
        }
        const std::string prefix = path.empty() ? "" : path + "/";
        // Listed in reverse, so the packer's own sort is what orders them.
        for (auto it = files.rbegin(); it != files.rend(); ++it) {
            const std::string& key = it->first;
            if (key.compare(0, prefix.size(), prefix) != 0 || key.size() == prefix.size()) continue;
            std::string rest = key.substr(prefix.size());
            const bool folder = rest.back() == '/';
            if (folder) rest.pop_back();
            if (rest.find('/') != std::string::npos) continue;
            names.push_back({rest, folder});
        }
        return true;
    }

    bool read(const std::string& path, std::vector<std::uint8_t>& bytes, std::string& why) override {
        if (path == fail_read) {
            why = "read refused";
            return false;
        }
        const std::string& text = files.at(path);
        bytes.assign(text.begin(), text.end());
        return true;
    }
};

void test_pack() {
    FakeSource source;
    source.files = {{"rksys.dat", "license"},     {"ghosts/", ""},           {"ghosts/b.rkg", "B"},
                    {"ghosts/a.rkg", "A"},        {"ghosts/sub/", ""},       {"ghosts.bak", "old"},
                    {"banner.bin", "banner"},     {"empty/", ""},            {"this_name_is_too_long", "x"},
                    {"ghosts/bad:name", "x"}};
    std::vector<std::uint8_t> bundle;
    unsigned skipped = 99;
    std::string why;
    assert(net_save_pack(source, bundle, skipped, why));
    assert(skipped == 2);
    const auto items = read_all(bundle);
    std::vector<std::string> paths;
    for (const Item& item : items) paths.push_back(item.path);
    const std::vector<std::string> expected = {"banner.bin",   "empty",      "ghosts", "ghosts/a.rkg",
                                               "ghosts/b.rkg", "ghosts/sub", "ghosts.bak", "rksys.dat"};
    assert(paths == expected);
    assert(items[1].kind == NetSaveKind::Folder && items[5].kind == NetSaveKind::Folder);
    assert(items[3].bytes == "A" && items[7].bytes == "license");

    // The same files listed in another order pack to the same bundle.
    FakeSource again;
    again.files = source.files;
    std::vector<std::uint8_t> second;
    assert(net_save_pack(again, second, skipped, why));
    assert(second == bundle);

    // No save at all.
    FakeSource none;
    assert(net_save_pack(none, second, skipped, why) && skipped == 0);
    assert(second.size() == kNetSaveHeaderBytes);

    // A folder or file that can't be read stops the pack with its reason.
    source.fail_list = "ghosts/sub";
    assert(!net_save_pack(source, second, skipped, why) && why == "list refused");
    source.fail_list = ":";
    source.fail_read = "ghosts/b.rkg";
    assert(!net_save_pack(source, second, skipped, why) && why == "read refused");

    // A path past the NAND's length stops it too, with the writer's reason.
    FakeSource deep;
    std::string path;
    for (int level = 0; level < 8; ++level) {  // 63 bytes of folders, then a file past 64
        path += "folder" + std::to_string(level) + "/";
        deep.files[path] = "";
    }
    deep.files[path + "file"] = "x";
    assert(!net_save_pack(deep, second, skipped, why) && why.find("name") != std::string::npos);
}

}  // namespace

int main() {
    test_names();
    test_order();
    test_round_trip();
    test_empty_save();
    test_writer_refuses();
    test_check_refuses();
    test_print();
    test_pack();
    std::puts("netplaysave tests passed");
    return 0;
}
