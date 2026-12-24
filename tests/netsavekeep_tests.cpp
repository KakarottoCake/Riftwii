// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "riftwii/netsavekeep.hpp"
#include "riftwii/saveinstall.hpp"

using namespace riftwii;

namespace {

void test_ask_note() {
    assert(netplay_ask_path("SMNE01") == "sd:/riftwii/netplay/save/SMNE01.ask");
    assert(netplay_ask_path("SMNE0").empty());
    assert(netplay_ask_path("../x01").empty());
    assert(netplay_ask_game("SMNE01.ask") == "SMNE01");
    assert(netplay_ask_game("SMNE01").empty());
    assert(netplay_ask_game("SMNE01.new").empty());
    assert(netplay_ask_game("SM.E01.ask").empty());
    assert(netplay_ask_game("SMNE011.ask").empty());
    std::uint64_t title = 0;
    const std::string text = netplay_ask_text(0x00010000534d4e45ull);
    assert(text == "title 00010000534d4e45\n");
    assert(netplay_ask_read(text, title) && title == 0x00010000534d4e45ull);
    assert(netplay_ask_read("title 00010004524D4345", title) && title == 0x00010004524d4345ull);
    assert(netplay_ask_read("title 00010000534d4e45\r\n", title));
    assert(!netplay_ask_read("title 0001000053", title) && title == 0);
    assert(!netplay_ask_read("title 00010000534d4e4g\n", title));
    assert(!netplay_ask_read("title 0000000000000000\n", title));
    assert(!netplay_ask_read("title 00010000534d4e4500\n", title));
    assert(!netplay_ask_read("", title));
    assert(save_title_dir(0x00010000534d4e45ull) == "/title/00010000/534d4e45");
}

void test_backups() {
    const std::vector<std::string> names = {
        "data",
        "data.before-20261219-075200-1",
        "data.before-20261219-075200-2",
        "data.before-20261101-120000-1",
        "data.download",
        "data.before-20261219-07520-1",
        "data.before-20261219-075200-0",
        "data.before-20261219-075200-x",
        "data.before-2026121x-075200-1",
        "data.before-20261220-000000-1000",
    };
    const auto found = save_backups(names);
    assert(found.size() == 3);
    assert(found[0].name == "data.before-20261219-075200-2" && found[0].serial == 2);
    assert(found[1].name == "data.before-20261219-075200-1");
    assert(found[2].stamp == "20261101-120000");
    assert(save_backup_date("20261219-075200") == "2026-12-19 07:52");
    assert(save_backup_date("bad") == "bad");
}

void test_backup_path() {
    std::set<std::string> taken = {"t/data.before-20261219-075200-1"};
    const auto exists = [&](const std::string& p) { return taken.count(p) != 0; };
    assert(save_backup_path("t", "20261219-075200", exists) == "t/data.before-20261219-075200-2");
    assert(save_backup_path("t", "20261219-075201", exists) == "t/data.before-20261219-075201-1");
    assert(save_backup_path("t", "2026-12-19", exists).empty());
    assert(save_backup_path("t", "20261219-075200", {}).empty());
    for (unsigned i = 1; i <= 999; ++i) taken.insert("t/data.before-20261219-075200-" + std::to_string(i));
    assert(save_backup_path("t", "20261219-075200", exists).empty());
}

// Keep and restore are save_publish moves: the netplay copy (or a backup)
// into data, the save that was there to a new backup.
void test_keep_and_restore() {
    std::map<std::string, std::string> fs = {{"net/data", "netplay"}, {"sd/data", "mine"}};
    SavePublishOps ops;
    ops.exists = [&](const std::string& p) { return fs.count(p) != 0; };
    ops.move = [&](const std::string& from, const std::string& to) {
        if (!fs.count(from) || fs.count(to)) return false;
        fs[to] = fs[from];
        fs.erase(from);
        return true;
    };
    std::string error;
    const std::string backup = save_backup_path("sd", "20261219-075200", ops.exists);
    assert(save_publish("net/data", "sd/data", backup, true, ops, error));
    assert(fs["sd/data"] == "netplay" && fs[backup] == "mine" && !fs.count("net/data"));
    // Restoring the backup keeps the netplay save as a backup in turn.
    const std::string second = save_backup_path("sd", "20261219-080000", ops.exists);
    assert(save_publish(backup, "sd/data", second, true, ops, error));
    assert(fs["sd/data"] == "mine" && fs[second] == "netplay" && !fs.count(backup));
    // A failed move into place puts the old save back.
    fs = {{"net/data", "netplay"}, {"sd/data", "mine"}};
    int moves = 0;
    ops.move = [&](const std::string& from, const std::string& to) {
        if (++moves == 2 || !fs.count(from) || fs.count(to)) return false;
        fs[to] = fs[from];
        fs.erase(from);
        return true;
    };
    assert(!save_publish("net/data", "sd/data", "sd/data.before-20261219-075200-1", true, ops, error));
    assert(fs["sd/data"] == "mine" && fs["net/data"] == "netplay");
}

}  // namespace

int main() {
    test_ask_note();
    test_backups();
    test_backup_path();
    test_keep_and_restore();
    std::puts("netsavekeep tests passed");
    return 0;
}
