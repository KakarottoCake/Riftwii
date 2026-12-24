// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The checks below are asserts with side effects: they stay on in every build.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "../wii/storage/boundeddir.hpp"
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
    assert(!net_save_path_ok("riftwii.cln") && !net_save_path_ok("RiftWii.CLN/x") && net_save_path_ok("a/riftwii.cln"));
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

    // A name with control bytes: refused, and the reason is printable.
    bad = good;
    bad[dir_at + 1] = 0x1B;
    bad[dir_at + 2] = '\n';
    assert(!check(bad, &why) && why.find("\"d? \"") != std::string::npos);
    for (const char c : why) assert(static_cast<unsigned char>(c) >= 0x20 && c != 0x7F);

    // A file's size running past the end.
    bad = good;
    bad[bad.size() - 4 - 4] = 0x7F;
    assert(!check(bad, &why) && why.find("cut short") != std::string::npos);
    // Two entries an SD card would keep as one: refused on arrival too.
    {
        NetSaveWriter twins;
        std::string why;
        assert(twins.add_file("Lap.dat", reinterpret_cast<const std::uint8_t*>("x"), 1, why));
        assert(twins.add_file("lap.dat", reinterpret_cast<const std::uint8_t*>("y"), 1, why));
        const std::vector<std::uint8_t> bundle = twins.finish();
        std::string error;
        assert(!net_save_check(bundle.data(), bundle.size(), error));
        assert(error.find("upper and lower case") != std::string::npos);
    }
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
                    {"banner.bin", "banner"},     {"empty/", ""}};
    std::vector<std::uint8_t> bundle;
    std::string why;
    assert(net_save_pack(source, bundle, why));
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
    assert(net_save_pack(again, second, why));
    assert(second == bundle);

    // No save at all.
    FakeSource none;
    assert(net_save_pack(none, second, why));
    assert(second.size() == kNetSaveHeaderBytes);

    // A folder or file that can't be read stops the pack with its reason.
    source.fail_list = "ghosts/sub";
    assert(!net_save_pack(source, second, why) && why == "list refused");
    source.fail_list = ":";
    source.fail_read = "ghosts/b.rkg";
    assert(!net_save_pack(source, second, why) && why == "read refused");

    // A path past the NAND's length stops it too, with the writer's reason.
    FakeSource deep;
    std::string path;
    for (int level = 0; level < 8; ++level) {  // 63 bytes of folders, then a file past 64
        path += "folder" + std::to_string(level) + "/";
        deep.files[path] = "";
    }
    deep.files[path + "file"] = "x";
    assert(!net_save_pack(deep, second, why) && why.find("name") != std::string::npos);

    // A name other consoles couldn't keep stops it, naming the entry: the
    // host's game could still see it (by its short alias on the SD card).
    FakeSource odd;
    odd.files = {{"rksys.dat", "license"}, {"this_name_is_too_long", "x"}};
    assert(!net_save_pack(odd, second, why) && why.find("this_name_is_too_long") != std::string::npos);
    odd.files = {{"ghosts/", ""}, {"ghosts/bad:name", "x"}};
    assert(!net_save_pack(odd, second, why) && why.find("ghosts/bad:name") != std::string::npos);
    // Two names an SD card would keep as one stop it before anything is sent.
    odd.files = {{"ghosts/", ""}, {"ghosts/Lap.dat", "x"}, {"ghosts/lap.dat", "y"}};
    assert(!net_save_pack(odd, second, why) && why.find("ghosts/lap.dat") != std::string::npos &&
           why.find("upper and lower case") != std::string::npos);
}

std::vector<std::uint8_t> big_save(std::size_t bytes, unsigned seed) {
    std::string data(bytes, '\0');
    for (std::size_t i = 0; i < bytes; ++i) {
        seed = seed * 1103515245u + 12345u;
        data[i] = static_cast<char>(seed >> 16);
    }
    NetSaveWriter writer;
    assert(file(writer, "banner.bin", "banner"));
    assert(file(writer, "rksys.dat", data));
    return writer.finish();
}

// One message through encode and decode, as the socket would carry it.
NetSaveXfer wire(const NetSaveXfer& message, std::vector<std::uint8_t>& buffer) {
    buffer.assign(kNetSaveXferMaxBytes, 0);
    const std::size_t size = encode_net_save_xfer(message, buffer.data());
    buffer.resize(size);
    NetSaveXfer out;
    assert(decode_net_save_xfer(buffer.data(), buffer.size(), out));
    return out;
}

// The host and one receiver over a link that loses about one chunk in
// `drop_data` and one status in `drop_status` (0: none), picked by a fixed
// pseudo-random sequence (a fixed period could always hit the one chunk
// that is needed), with `corrupt` chunks (by count) damaged on the way.
// Returns the receiver's last step.
NetSaveReceiver::Step run_transfer(const std::vector<std::uint8_t>& bundle, NetSaveReceiver& receiver,
                                   unsigned drop_data, unsigned drop_status, std::vector<unsigned> corrupt,
                                   unsigned& rounds) {
    const std::uint32_t print = net_save_print(bundle);
    const auto size = static_cast<std::uint32_t>(bundle.size());
    NetSaveSender sender(size);
    std::vector<std::uint8_t> buffer;
    std::string why;
    unsigned sent_data = 0;
    unsigned luck = 12345;
    auto lost = [&luck](unsigned one_in) {
        luck = luck * 1103515245u + 12345u;
        return one_in != 0 && (luck >> 16) % one_in == 0;
    };
    NetSaveReceiver::Step last = NetSaveReceiver::Step::Nothing;
    for (rounds = 0; rounds < 100000; ++rounds) {
        bool heard = false;
        if (!sender.heard()) {
            NetSaveXfer offer;
            offer.kind = NetSaveMsg::Offer;
            offer.print = print;
            offer.size = size;
            last = receiver.take(wire(offer, buffer), why);
            if (last == NetSaveReceiver::Step::Failed) return last;
        } else {
            std::uint32_t offset = 0;
            unsigned since_status = 0;
            while (sender.next(offset)) {
                NetSaveXfer chunk = net_save_chunk(bundle, print, offset);
                ++sent_data;
                if (lost(drop_data)) continue;
                std::vector<std::uint8_t> damaged;
                if (!corrupt.empty() && corrupt.front() == sent_data) {
                    corrupt.erase(corrupt.begin());
                    damaged.assign(chunk.data, chunk.data + chunk.length);
                    damaged[0] ^= 0x55;
                    chunk.data = damaged.data();
                }
                last = receiver.take(wire(chunk, buffer), why);
                if (last == NetSaveReceiver::Step::Failed) return last;
                if (++since_status == 4) {
                    since_status = 0;
                    if (!lost(drop_status)) {
                        heard = true;
                        sender.status(wire(receiver.status(), buffer).offset);
                    }
                }
            }
        }
        // The end of a round: the receiver's regular status.
        if (!lost(drop_status)) {
            const NetSaveXfer status = wire(receiver.status(), buffer);
            if (status.print == print) heard = sender.status(status.offset) || heard;
        }
        if (!heard) sender.resend();
        if (sender.complete() && receiver.complete()) {
            NetSaveXfer done;
            done.kind = NetSaveMsg::Done;
            done.print = print;
            done.size = size;
            receiver.take(wire(done, buffer), why);
            assert(receiver.done());
            return NetSaveReceiver::Step::Complete;
        }
    }
    return last;
}

void test_messages() {
    std::vector<std::uint8_t> buffer(kNetSaveXferMaxBytes);
    const auto bundle = big_save(3000, 1);
    const NetSaveXfer chunk = net_save_chunk(bundle, 0x1234, 1200);
    assert(chunk.length == kNetSaveChunkBytes && chunk.data == bundle.data() + 1200);
    const NetSaveXfer last = net_save_chunk(bundle, 0x1234, 2400);
    assert(last.length == bundle.size() - 2400);
    std::size_t size = encode_net_save_xfer(chunk, buffer.data());
    assert(size == kNetSaveXferHeaderBytes + kNetSaveChunkBytes);
    NetSaveXfer out;
    assert(decode_net_save_xfer(buffer.data(), size, out));
    assert(out.kind == NetSaveMsg::Data && out.print == 0x1234 && out.size == bundle.size() && out.offset == 1200);
    assert(out.length == kNetSaveChunkBytes && std::equal(out.data, out.data + out.length, bundle.begin() + 1200));
    // Cut short, one byte too many, another magic, another kind.
    assert(!decode_net_save_xfer(buffer.data(), size - 1, out));
    assert(!decode_net_save_xfer(buffer.data(), kNetSaveXferHeaderBytes - 1, out));
    buffer[0] = 'X';
    assert(!decode_net_save_xfer(buffer.data(), size, out));
    buffer[0] = 'R';
    buffer[4] = 9;
    assert(!decode_net_save_xfer(buffer.data(), size, out));

    NetSaveXfer offer;
    offer.kind = NetSaveMsg::Offer;
    offer.print = 7;
    offer.size = kNetSaveHeaderBytes;
    size = encode_net_save_xfer(offer, buffer.data());
    assert(size == kNetSaveXferHeaderBytes);
    assert(decode_net_save_xfer(buffer.data(), size, out) && out.kind == NetSaveMsg::Offer && out.data == nullptr);
    // Sizes no bundle can have, and an offset past the end.
    offer.size = kNetSaveHeaderBytes - 1;
    assert(!decode_net_save_xfer(buffer.data(), encode_net_save_xfer(offer, buffer.data()), out));
    offer.size = static_cast<std::uint32_t>(kNetSaveMaxBytes + 1);
    assert(!decode_net_save_xfer(buffer.data(), encode_net_save_xfer(offer, buffer.data()), out));
    offer.size = 100;
    offer.offset = 101;
    assert(!decode_net_save_xfer(buffer.data(), encode_net_save_xfer(offer, buffer.data()), out));
    // A chunk running past the bundle's end.
    NetSaveXfer past = net_save_chunk(bundle, 1, 2400);
    past.size = 2500;
    assert(!decode_net_save_xfer(buffer.data(), encode_net_save_xfer(past, buffer.data()), out));
    // An offer carrying bytes, and a Data message carrying none.
    size = encode_net_save_xfer(chunk, buffer.data());
    buffer[4] = static_cast<std::uint8_t>(NetSaveMsg::Offer);
    assert(!decode_net_save_xfer(buffer.data(), size, out));
    NetSaveXfer empty = chunk;
    empty.length = 0;
    assert(!decode_net_save_xfer(buffer.data(), encode_net_save_xfer(empty, buffer.data()), out));
}

void test_transfer() {
    const auto bundle = big_save(100000, 2);
    unsigned rounds = 0;
    {
        NetSaveReceiver receiver;
        assert(run_transfer(bundle, receiver, 0, 0, {}, rounds) == NetSaveReceiver::Step::Complete);
        assert(receiver.bundle() == bundle);
    }
    {
        // Lost chunks and lost statuses: it still gets there.
        NetSaveReceiver receiver;
        assert(run_transfer(bundle, receiver, 7, 3, {}, rounds) == NetSaveReceiver::Step::Complete);
        assert(receiver.bundle() == bundle);
        NetSaveReceiver worse;
        assert(run_transfer(bundle, worse, 2, 2, {}, rounds) == NetSaveReceiver::Step::Complete);
        assert(worse.bundle() == bundle);
    }
    {
        // A chunk damaged on the way: the bundle fails its check, is asked
        // for again, and comes right the second time.
        NetSaveReceiver receiver;
        assert(run_transfer(bundle, receiver, 0, 0, {5}, rounds) == NetSaveReceiver::Step::Complete);
        assert(receiver.bundle() == bundle);
        // Damaged both times: it gives up with a reason.
        NetSaveReceiver twice;
        const unsigned chunks = static_cast<unsigned>((bundle.size() + kNetSaveChunkBytes - 1) / kNetSaveChunkBytes);
        assert(run_transfer(bundle, twice, 0, 0, {5, chunks + 5}, rounds) == NetSaveReceiver::Step::Failed);
    }
    {
        // An empty save (a fresh start) is one short chunk.
        NetSaveWriter writer;
        const auto none = writer.finish();
        NetSaveReceiver receiver;
        assert(run_transfer(none, receiver, 0, 0, {}, rounds) == NetSaveReceiver::Step::Complete);
        assert(receiver.bundle() == none);
    }
}

void test_copy_and_new_offer() {
    const auto bundle = big_save(5000, 3);
    const std::uint32_t print = net_save_print(bundle);
    std::vector<std::uint8_t> buffer;
    std::string why;
    NetSaveXfer offer;
    offer.kind = NetSaveMsg::Offer;
    offer.print = print;
    offer.size = static_cast<std::uint32_t>(bundle.size());

    NetSaveReceiver receiver;
    assert(!receiver.use_copy(std::vector<std::uint8_t>(bundle)));  // nothing offered yet
    assert(receiver.take(wire(offer, buffer), why) == NetSaveReceiver::Step::Offered);
    // No room is taken for the download yet: the copy may make it unneeded.
    assert(receiver.bundle().capacity() == 0);
    assert(receiver.take(wire(offer, buffer), why) == NetSaveReceiver::Step::Nothing);  // the same offer again
    assert(!receiver.use_copy(big_save(5000, 4)));  // another save
    assert(!receiver.complete());
    assert(receiver.use_copy(std::vector<std::uint8_t>(bundle)));
    assert(receiver.complete() && receiver.bundle() == bundle);
    assert(receiver.status().offset == bundle.size());
    // Chunks that come anyway change nothing.
    assert(receiver.take(wire(net_save_chunk(bundle, print, 0), buffer), why) == NetSaveReceiver::Step::Nothing);
    assert(receiver.bundle() == bundle);

    // A host that starts again with another save: the receiver starts over,
    // but only for its offer. A stray chunk of that save leaves the
    // accepted one as it is.
    const auto other = big_save(2000, 5);
    NetSaveXfer again = offer;
    again.print = net_save_print(other);
    again.size = static_cast<std::uint32_t>(other.size());
    assert(receiver.take(wire(net_save_chunk(other, again.print, 0), buffer), why) ==
           NetSaveReceiver::Step::Nothing);
    assert(receiver.complete() && receiver.bundle() == bundle);
    assert(receiver.take(wire(again, buffer), why) == NetSaveReceiver::Step::Offered);
    assert(!receiver.complete() && receiver.received() == 0);
    // A chunk out of order is left for later.
    assert(receiver.take(wire(net_save_chunk(other, again.print, 1200), buffer), why) ==
           NetSaveReceiver::Step::Nothing);
    assert(receiver.take(wire(net_save_chunk(other, again.print, 0), buffer), why) == NetSaveReceiver::Step::Took);
    // A Done before the save is complete doesn't complete it.
    NetSaveXfer done = again;
    done.kind = NetSaveMsg::Done;
    receiver.take(wire(done, buffer), why);
    assert(receiver.done() && !receiver.complete());

    // The sender's window: no more than kWindow chunks before a status.
    NetSaveSender sender(static_cast<std::uint32_t>(bundle.size() * 20));
    std::uint32_t offset = 0;
    assert(!sender.next(offset));  // nothing before the receiver is heard
    assert(sender.status(0));
    unsigned sent = 0;
    while (sender.next(offset)) ++sent;
    assert(sent == NetSaveSender::kWindow);
    assert(sender.status(static_cast<std::uint32_t>(kNetSaveChunkBytes * 3)));
    assert(sender.next(offset) && offset == kNetSaveChunkBytes * NetSaveSender::kWindow);
    sender.resend();
    assert(sender.next(offset) && offset == kNetSaveChunkBytes * 3);
    // Further back (the receiver started again): sending goes back there.
    assert(sender.status(static_cast<std::uint32_t>(kNetSaveChunkBytes)));
    assert(sender.next(offset) && offset == kNetSaveChunkBytes);
    assert(!sender.status(static_cast<std::uint32_t>(kNetSaveChunkBytes)));  // the same again
    assert(!sender.status(static_cast<std::uint32_t>(bundle.size() * 20 + 1)));  // past the end
    // Finished: a status that comes late doesn't make it unfinished.
    assert(sender.status(static_cast<std::uint32_t>(bundle.size() * 20)) && sender.complete());
    assert(!sender.status(static_cast<std::uint32_t>(kNetSaveChunkBytes)) && sender.complete());
    assert(!sender.next(offset));
}

// What NetSaveHostRun asks to send, in order.
struct FakeOutbox final : NetSaveHostRun::Outbox {
    struct Sent {
        char kind;  // 'o' offer, 'c' chunk, 'd' dropped
        unsigned peer;
        std::uint32_t offset;
    };
    std::vector<Sent> sent;
    void offer(unsigned peer) override { sent.push_back({'o', peer, 0}); }
    void chunk(unsigned peer, std::uint32_t offset) override { sent.push_back({'c', peer, offset}); }
    void dropped(unsigned peer) override { sent.push_back({'d', peer, 0}); }
    unsigned count(char kind, unsigned peer) const {
        unsigned n = 0;
        for (const Sent& s : sent) n += s.kind == kind && s.peer == peer;
        return n;
    }
};

// The host's timing on a made-up clock of 1,000 ticks a second.
// The host's Miis travel in front of the save, in one transfer.
void test_shared_miis() {
    const auto save = big_save(3000, 5);
    const std::vector<std::uint8_t> miis = {1, 7, 42, 43};
    const auto both = net_shared_join(miis, save);
    NetShared shared;
    assert(net_shared_split(both.data(), both.size(), shared));
    assert(std::vector<std::uint8_t>(shared.miis, shared.miis + shared.miis_size) == miis);
    assert(std::vector<std::uint8_t>(shared.save, shared.save + shared.save_size) == save);
    // A save alone is all save.
    assert(net_shared_split(save.data(), save.size(), shared) && shared.miis == nullptr && shared.save_size == save.size());
    // A length past the end, and a save that fails its own check.
    auto bad = both;
    bad[4] = 0x7F;
    assert(!net_shared_split(bad.data(), bad.size(), shared));
    assert(!net_shared_split(both.data(), 10, shared));

    std::vector<std::uint8_t> buffer;
    std::string why;
    NetSaveXfer offer;
    offer.kind = NetSaveMsg::Offer;
    offer.print = net_save_print(both);
    offer.size = static_cast<std::uint32_t>(both.size());
    NetSaveReceiver receiver;
    assert(receiver.take(wire(offer, buffer), why) == NetSaveReceiver::Step::Offered);
    // The same save with other Miis isn't what the host offers.
    assert(!receiver.use_copy(net_shared_join({0}, save)));
    assert(receiver.use_copy(net_shared_join(miis, save)) && receiver.complete());
}

void test_host_run() {
    constexpr std::uint32_t kSec = 1000;
    const std::uint32_t size = static_cast<std::uint32_t>(kNetSaveChunkBytes * 40);
    using State = NetSaveHostRun::State;

    // A full room needs all three guests, even if both watchers are done.
    for (unsigned missing = 0; missing < 5; ++missing) {
        NetSaveHostRun run(size, 5, 0, kSec, 3);
        FakeOutbox out;
        assert(run.step(0, out) == State::Sending);
        for (unsigned peer = 0; peer < 5; ++peer) {
            assert(out.count('o', peer) == 1);
            if (peer != missing) assert(run.status(peer, size, 100));
        }
        assert(run.step(29999, out) == State::Sending);
        if (missing < 3) {
            assert(run.step(30000, out) == State::Failed);
            assert(!run.dropped(missing));
        } else {
            assert(run.step(30000, out) == State::Sending);
            assert(run.dropped(missing));
            assert(run.step(30001, out) == State::Done);
        }
    }

    // Offers go at once, then every tenth of a second, until it answers.
    {
        NetSaveHostRun run(size, 1, 0, kSec);
        FakeOutbox out;
        assert(run.step(0, out) == State::Sending && out.count('o', 0) == 1);
        assert(run.step(50, out) == State::Sending && out.count('o', 0) == 1);
        assert(run.step(100, out) == State::Sending && out.count('o', 0) == 2);
        // A guest that never answers fails the launch after 30 seconds, not before.
        assert(run.step(29999, out) == State::Sending);
        assert(run.step(30000, out) == State::Failed);
    }
    // The clock wrapping around changes nothing.
    {
        const std::uint32_t start = 0xFFFFFF00u;
        NetSaveHostRun run(size, 1, start, kSec);
        FakeOutbox out;
        assert(run.step(start, out) == State::Sending && out.count('o', 0) == 1);
        assert(run.step(start + 29999u, out) == State::Sending);
        assert(run.step(start + 30000u, out) == State::Failed);
    }
    // A window of chunks once it answers; the same chunks again after a
    // quarter second with no progress.
    {
        NetSaveHostRun run(size, 1, 0, kSec);
        FakeOutbox out;
        run.step(0, out);
        assert(!run.status(0, 0, 10));
        run.step(10, out);
        assert(out.count('c', 0) == NetSaveSender::kWindow);
        run.step(200, out);
        assert(out.count('c', 0) == NetSaveSender::kWindow);  // nothing new yet
        run.step(260, out);
        assert(out.count('c', 0) == 2 * NetSaveSender::kWindow && out.sent.back().kind == 'c');
        assert(out.sent[out.sent.size() - NetSaveSender::kWindow].offset == 0);  // from the start again
        assert(run.status(0, size, 300));  // it has it all now
        assert(run.step(300, out) == State::Done);
    }
    // A guest's last status read just as its time runs out still counts:
    // the hook feeds statuses before step().
    {
        NetSaveHostRun run(size, 1, 0, kSec);
        FakeOutbox out;
        run.step(0, out);
        run.status(0, 0, 0);
        assert(run.status(0, size, 30000));
        assert(run.step(30000, out) == State::Done);
    }
    // A watcher that stops answering is dropped; the guest that has the save
    // is told the host is still here once a second meanwhile.
    {
        NetSaveHostRun run(size, 3, 0, kSec);
        FakeOutbox out;
        run.step(0, out);
        run.status(0, 0, 0);
        assert(run.status(0, size, 0));
        run.status(1, 0, 0);  // watcher 1 answers and keeps getting it
        unsigned keep_alive = out.count('o', 0);
        for (std::uint32_t t = 10; t <= 3000; t += 10) {
            if (t % 500 == 0) run.status(1, (t / 500) * kNetSaveChunkBytes, t);
            assert(run.step(t, out) == State::Sending);
        }
        assert(out.count('o', 0) - keep_alive == 3);
        // Watcher 2 never answered: dropped at 30 seconds. Watcher 1 then
        // finishes, and the transfer is done without watcher 2.
        assert(run.step(29999, out) == State::Sending && !run.dropped(2));
        run.status(1, 7 * kNetSaveChunkBytes, 29999);
        assert(run.step(30000, out) == State::Sending && run.dropped(2) && out.count('d', 2) == 1);
        assert(run.status(1, size, 30100));
        assert(run.step(30100, out) == State::Done);
        assert(!run.dropped(0) && !run.dropped(1));
        // A dropped watcher's late status changes nothing.
        assert(!run.status(2, size, 30200));
    }
}

// Consoles that keep the others waiting with messages that lead nowhere.
void test_transfer_ends_whatever_arrives() {
    constexpr std::uint32_t kSec = 1000;
    const std::uint32_t size = static_cast<std::uint32_t>(kNetSaveChunkBytes * 4000);
    // A guest that says one thing, then another: 30 seconds after the last
    // real progress it is over.
    {
        NetSaveHostRun run(size, 1, 0, kSec);
        FakeOutbox out;
        std::uint32_t t = 0;
        while (run.step(t, out) == NetSaveHostRun::State::Sending) {
            run.status(0, (t / 100) % 2 ? 2400 : 1200, t);
            t += 100;
        }
        assert(t >= 30000 && t < 31000);
    }
    // One that gets a byte further every ten seconds, at the limit, on a
    // tick counter that starts over many times.
    {
        const std::uint32_t ticks = 60750000u, step = ticks / 2u;
        NetSaveHostRun run(size, 1, 5u, ticks);
        FakeOutbox out;
        std::uint32_t now = 5u, halves = 0;
        while (run.step(now, out) == NetSaveHostRun::State::Sending) {
            now += step;
            ++halves;
            if (halves % 20 == 0) run.status(0, halves / 20, now);
        }
        assert(halves == 2 * kNetSaveLimitSeconds);
    }
    // A host that offers another save every second (and says at once that it
    // is done with it), and one that never says that everybody has it.
    const std::vector<std::uint8_t> bundle = big_save(3000, 7);
    for (const bool complete : {false, true}) {
        NetSaveGuestRun run(0, kSec);
        std::vector<std::uint8_t> buffer;
        std::string why;
        NetSaveXfer offer;
        offer.kind = NetSaveMsg::Offer;
        offer.size = static_cast<std::uint32_t>(bundle.size());
        std::uint32_t t = 0;
        while (run.check(t, why) == NetSaveGuestRun::State::Waiting) {
            t += kSec;
            offer.print = complete ? net_save_print(bundle) : t;
            offer.kind = NetSaveMsg::Offer;
            run.take(wire(offer, buffer), t, why);
            if (!complete) {
                offer.kind = NetSaveMsg::Done;
                run.take(wire(offer, buffer), t, why);
            }
            if (complete && t == kSec) {
                for (std::uint32_t at = 0; at < offer.size; at += kNetSaveChunkBytes)
                    run.take(wire(net_save_chunk(bundle, offer.print, at), buffer), t, why);
                assert(run.receiver().complete());
            }
        }
        assert(t == (kNetSaveLimitSeconds + 60) * kSec && why.find("too long") != std::string::npos);
    }
}

// A guest's timing on the same made-up clock.
void test_guest_run() {
    constexpr std::uint32_t kSec = 1000;
    using State = NetSaveGuestRun::State;
    using End = NetSaveGuestRun::End;
    const std::vector<std::uint8_t> bundle = big_save(3000, 7);
    const std::uint32_t print = net_save_print(bundle);
    const auto size = static_cast<std::uint32_t>(bundle.size());
    std::vector<std::uint8_t> buffer;
    auto message = [&](NetSaveMsg kind, std::uint32_t with_print) {
        NetSaveXfer m;
        m.kind = kind;
        m.print = with_print;
        m.size = size;
        return m;
    };
    // Takes every chunk at time `now`, so the save is complete.
    auto send_all = [&](NetSaveGuestRun& run, std::uint32_t now) {
        std::string why;
        NetSaveReceiver::Step last = NetSaveReceiver::Step::Nothing;
        for (std::uint32_t offset = 0; offset < size; offset += kNetSaveChunkBytes)
            last = run.take(wire(net_save_chunk(bundle, print, offset), buffer), now, why);
        assert(last == NetSaveReceiver::Step::Complete);
    };
    std::string why;

    // No offer: the launch fails after 30 seconds, saying so.
    {
        NetSaveGuestRun run(0, kSec);
        assert(run.check(29999, why) == State::Waiting);
        assert(run.check(30000, why) == State::Failed && why.find("didn't offer") != std::string::npos);
    }
    // An offer and then nothing: the wait counts from the offer.
    {
        NetSaveGuestRun run(0, kSec);
        assert(run.take(wire(message(NetSaveMsg::Offer, print), buffer), 20000, why) ==
               NetSaveReceiver::Step::Offered);
        assert(run.check(49999, why) == State::Waiting);
        assert(run.check(50000, why) == State::Failed && why.find("stopped sending") != std::string::npos);
    }
    // The save, then Done.
    {
        NetSaveGuestRun run(0, kSec);
        run.take(wire(message(NetSaveMsg::Offer, print), buffer), 10, why);
        send_all(run, 20);
        assert(run.check(20, why) == State::Waiting);  // the host may still be sending to a watcher
        run.take(wire(message(NetSaveMsg::Done, print), buffer), 30, why);
        assert(run.check(30, why) == State::Done && run.end() == End::Done);
    }
    // Every Done lost: the host's setup check lets it go on, but only once
    // it has the save.
    {
        NetSaveGuestRun run(0, kSec);
        run.take(wire(message(NetSaveMsg::Offer, print), buffer), 10, why);
        run.host_moved_on();
        assert(run.check(10, why) == State::Waiting);
        send_all(run, 20);
        run.host_moved_on();
        assert(run.check(20, why) == State::Done && run.end() == End::MovedOn);
    }
    // The host's offers once a second keep it waiting past 35 seconds while
    // a slow watcher is served; a host quiet for 35 seconds is gone on
    // without.
    {
        NetSaveGuestRun run(0, kSec);
        run.take(wire(message(NetSaveMsg::Offer, print), buffer), 10, why);
        send_all(run, 20);
        std::uint32_t t = 20;
        for (; t <= 100000; t += 1000) {
            run.take(wire(message(NetSaveMsg::Offer, print), buffer), t, why);
            assert(run.check(t, why) == State::Waiting);
        }
        const std::uint32_t last = t - 1000;
        assert(run.check(last + 34999, why) == State::Waiting);
        assert(run.check(last + 35000, why) == State::Done && run.end() == End::Quiet);
    }
    // A new offer after the save came (the host started again) starts the
    // wait over: no going on with the old save.
    {
        NetSaveGuestRun run(0, kSec);
        run.take(wire(message(NetSaveMsg::Offer, print), buffer), 10, why);
        send_all(run, 20);
        assert(run.take(wire(message(NetSaveMsg::Offer, print + 1), buffer), 1000, why) ==
               NetSaveReceiver::Step::Offered);
        assert(!run.receiver().complete());
        assert(run.check(30999, why) == State::Waiting);
        assert(run.check(31000, why) == State::Failed);
    }
    // Statuses: not before an offer, then every 50 ms or every four chunks,
    // and at once at the end.
    {
        NetSaveGuestRun run(0, kSec);
        assert(!run.status_due(100));
        run.take(wire(message(NetSaveMsg::Offer, print), buffer), 100, why);
        assert(run.status_due(100));  // 100 ms since it started
        assert(!run.status_due(120));
        assert(run.status_due(150));
        send_all(run, 160);  // three chunks in: the end
        assert(run.status_due(160));
        assert(!run.status_due(170));
    }
}

}  // namespace

void test_disk_bytes() {
    // The room a copy of the Wii's save takes on the SD card: each file in
    // whole clusters, a cluster for each folder.
    NetSaveWriter writer;
    std::string error;
    const std::vector<std::uint8_t> one(1, 7), exact(32768, 1), over(32769, 2);
    assert(writer.add_folder("banner", error));
    assert(writer.add_file("banner/a.bin", one.data(), one.size(), error));
    assert(writer.add_file("empty.bin", one.data(), 0, error));
    assert(writer.add_file("exact.bin", exact.data(), exact.size(), error));
    assert(writer.add_file("over.bin", over.data(), over.size(), error));
    const auto bundle = writer.finish();
    // folder 1 + a.bin 1 + exact 1 + over 2 + empty 0 clusters.
    assert(net_save_disk_bytes(bundle.data(), bundle.size(), 32768) == 5u * 32768u);
    assert(net_save_disk_bytes(bundle.data(), bundle.size(), 0) == 1u + 1u + 32768u + 32769u);
    NetSaveWriter none;
    const auto empty = none.finish();
    assert(net_save_disk_bytes(empty.data(), empty.size(), 32768) == 0);
}

// A save folder goes with all it holds; one nested deeper than any save (a
// damaged card's folder can hold itself) is refused and stays whole.
static void test_remove_save_tree() {
    const std::string top = "netplaysave-remove-test";
    const auto make = [](const std::string& path) { return std::filesystem::create_directories(path); };
    const auto write = [](const std::string& path) { std::ofstream(path) << "x"; };
    using riftwii::wii::remove_save_tree;
    assert(remove_save_tree(top));
    assert(make(top + "/data/ghosts"));
    write(top + "/data/a.bin");
    write(top + "/data/ghosts/b.bin");
    assert(remove_save_tree(top) && !std::filesystem::exists(top));
    std::string deep = top;
    for (int level = 0; level < 45; ++level) deep += "/d";
    assert(make(deep));
    write(deep + "/x");
    write(top + "/a.bin");  // read before the folder, and still not removed
    assert(!remove_save_tree(top));
    assert(std::filesystem::exists(deep + "/x") && std::filesystem::exists(top + "/a.bin"));
    std::filesystem::remove_all(top);
}

int main() {
    test_remove_save_tree();
    test_names();
    test_disk_bytes();
    test_order();
    test_round_trip();
    test_empty_save();
    test_writer_refuses();
    test_check_refuses();
    test_print();
    test_pack();
    test_messages();
    test_transfer();
    test_copy_and_new_offer();
    test_shared_miis();
    test_host_run();
    test_transfer_ends_whatever_arrives();
    test_guest_run();
    std::puts("netplaysave tests passed");
    return 0;
}
