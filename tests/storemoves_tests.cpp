// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The Rift Store's installs (plugins/appstore/storedata.cpp) when the power
// goes at any step: the next visit finds the old version whole or the new
// one whole. The card is a folder named "sd:" in the test's own folder, and
// RiftWii's side of the plugin is a stand-in. After the "power cut" none of
// its calls change the card.
#include "storedata.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

#include "riftwii/sha256.hpp"
#include "zipbuild.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << " (step " << g_cut_at << ")" << std::endl; g_failures++; } } while (0)

namespace fs = std::filesystem;
using namespace riftwii;
using namespace riftwii::appstore;

namespace {

rwp_host g_table;
std::string g_list;
std::vector<std::uint8_t> g_zip;
bool g_counting = false;  // while an install moves its files in
int g_steps = 0;
int g_cut_at = 0;         // the step the power goes before; 0: never
bool g_dead = false;
std::string g_refuse;     // a rename onto this path fails
bool g_sd_error = false;  // from that rename on, every rename and the removal of g_stuck fail
std::string g_stuck;
bool g_erring = false;

// Whether a call that changes the card still can.
bool powered() {
    if (g_counting && !g_dead && ++g_steps == g_cut_at) g_dead = true;
    return !g_dead;
}

void quiet(const char*, ...) {}

void fill_table() {
    g_table.size = sizeof(g_table);
    g_table.log = quiet;
    g_table.translate = [](const char* english) { return english; };
    g_table.version = [] { return "2612-1"; };
    g_table.file_read = [](const char* path, std::uint32_t offset, void* buffer, std::uint32_t bytes) -> std::int32_t {
        FILE* file = std::fopen(path, "rb");
        if (!file) return -1;
        std::fseek(file, static_cast<long>(offset), SEEK_SET);
        const std::size_t got = std::fread(buffer, 1, bytes, file);
        std::fclose(file);
        return static_cast<std::int32_t>(got);
    };
    g_table.path_info = [](const char* path, rwp_path_info* out) -> std::int32_t {
        std::error_code error;
        const fs::file_status status = fs::status(path, error);
        if (error || !fs::exists(status)) return -1;
        out->is_directory = fs::is_directory(status) ? 1 : 0;
        out->size = out->is_directory ? 0 : fs::file_size(path, error);
        return 0;
    };
    g_table.make_directory = [](const char* path) -> std::int32_t {
        std::error_code error;
        if (!fs::is_directory(path) && powered()) fs::create_directory(path, error);
        return fs::is_directory(path) ? 0 : -1;
    };
    g_table.remove_path = [](const char* path) -> std::int32_t {
        if (g_erring && g_stuck == path) return -1;
        return fs::exists(path) && powered() && std::remove(path) == 0 ? 0 : -1;
    };
    g_table.rename_path = [](const char* from, const char* to) -> std::int32_t {
        if (g_sd_error && g_refuse == to) g_erring = true;
        if (g_erring) return -1;
        return g_refuse != to && !fs::exists(to) && powered() && std::rename(from, to) == 0 ? 0 : -1;
    };
    g_table.list_directory = [](const char* path, void (*each)(const char*, std::uint32_t, void*), void* arg) -> std::int32_t {
        std::error_code error;
        std::int32_t count = 0;
        for (const auto& entry : fs::directory_iterator(path, error)) {
            each(entry.path().filename().string().c_str(), entry.is_directory() ? 1 : 0, arg);
            ++count;
        }
        return error ? -1 : count;
    };
    g_table.sd_free_kib = [](std::uint32_t* kib) -> std::int32_t {
        *kib = 1u << 20;
        return 0;
    };
    g_table.net_ready = [](char*, std::uint32_t) -> std::int32_t { return 1; };
    g_table.http_get = [](const char*, std::uint8_t* buffer, std::uint32_t capacity, std::uint32_t* length, char*,
                          std::uint32_t) -> std::int32_t {
        if (g_list.size() > capacity) return 0;
        std::memcpy(buffer, g_list.data(), g_list.size());
        *length = static_cast<std::uint32_t>(g_list.size());
        return 1;
    };
    g_table.http_download = [](const char*, const char* path, std::uint32_t, std::uint8_t sha[32],
                               void (*)(std::uint32_t, void*), void*, char*, std::uint32_t) -> std::int32_t {
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(g_zip.data()), static_cast<std::streamsize>(g_zip.size()));
        const Sha256Digest digest = sha256(g_zip.data(), g_zip.size());
        std::memcpy(sha, digest.data(), 32);
        g_counting = true;  // from here on, every change may be the last
        return out.good() ? 1 : 0;
    };
    g_table.background_start = [](void (*job)(void*), void* arg) -> std::int32_t {
        job(arg);
        return 0;
    };
    g_table.background_running = []() -> std::uint32_t { return 0; };
    g_table.background_cancel = [] {};
    g_table.texture_create = [](const std::uint8_t*, std::uint32_t, std::uint32_t) -> std::uint32_t { return 1; };
    g_table.texture_free = [](std::uint32_t) {};
}

std::string read(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// The list offers the app at `version`; version 2 has a file version 1 has not.
void publish(const std::string& version) {
    std::vector<ziptest::TestFile> files = {{"boot.dol", "program " + version},
                                            {"data/a.bin", "a " + version},
                                            {"data/b..c.bin", "b " + version}};
    if (version != "1") files.push_back({"more/new.bin", "new " + version});
    g_zip = ziptest::make_zip(files);
    std::size_t unpacked = 0;
    for (const auto& file : files) unpacked += file.data.size();
    std::string hex;
    for (const std::uint8_t byte : sha256(g_zip.data(), g_zip.size())) {
        char two[3];
        std::snprintf(two, sizeof(two), "%02x", byte);
        hex += two;
    }
    g_list = "{\"schema\":1,\"apps\":[{\"id\":\"demo\",\"name\":\"Demo\",\"author\":\"Someone\",\"version\":\"" + version +
             "\",\"released\":\"2026-12-01\",\"category\":\"tools\",\"description\":\"A demo\","
             "\"page\":\"https://example.org/demo\",\"platforms\":[\"wii\"],"
             "\"download\":{\"url\":\"https://example.org/demo.zip\",\"format\":\"zip\",\"size\":" +
             std::to_string(g_zip.size()) + ",\"sha256\":\"" + hex + "\",\"files\":" + std::to_string(files.size()) +
             ",\"unpacked_size\":" + std::to_string(unpacked) +
             "},\"install\":[{\"from\":\"\",\"to\":\"apps/demo/\"}]}]}";
}

bool load(Store& store) {
    store.StartList();
    for (int frame = 0; frame < 4 && store.list_state == ListState::Loading; ++frame) store.Pump(0);
    return store.list_state == ListState::Ready && store.apps.size() == 1;
}

// One visit to the store that installs `version`, the power going before
// step `cut_at` of it (0: never). Whether the install said it was done.
bool install(const std::string& version, int cut_at) {
    publish(version);
    Store store;
    EXPECT_TRUE(load(store));
    g_steps = 0;
    g_cut_at = cut_at;
    EXPECT_TRUE(store.StartInstall(0, false));
    for (int frame = 0; frame < 8 && store.Busy(); ++frame) store.Pump(0);
    store.Pump(0);
    g_counting = false;
    return store.finished_ok;
}

// The next visit: the list is enough to put things right.
void visit() {
    g_dead = false;
    Store store;
    EXPECT_TRUE(load(store));
}

bool is_version(const std::string& version) {
    const std::string own = "sd:/apps/demo/";
    return read(own + "boot.dol") == "program " + version && read(own + "data/a.bin") == "a " + version &&
           read(own + "data/b..c.bin") == "b " + version &&
           (version == "1" ? !fs::exists(own + "more") : read(own + "more/new.bin") == "new " + version) &&
           fs::exists("sd:/riftwii/apps/demo.txt");
}

bool nothing_left_over() {
    return !fs::exists("sd:/riftwii/apps/staging") && !fs::exists("sd:/riftwii/apps/download.tmp") &&
           (!fs::exists("sd:/riftwii/apps/backup") || fs::is_empty("sd:/riftwii/apps/backup"));
}

void empty_card() {
    fs::remove_all("sd:");
    fs::create_directories("sd:/riftwii/apps");
    g_dead = false;
}

void test_update_cut_at_every_step() {
    int old_kept = 0, new_kept = 0;
    bool finished = false;
    for (int step = 1; step < 200 && !finished; ++step) {
        empty_card();
        EXPECT_TRUE(install("1", 0) && is_version("1") && nothing_left_over());
        install("2", step);
        finished = !g_dead;  // more steps than the install has
        visit();
        if (is_version("1")) ++old_kept;
        else if (is_version("2")) ++new_kept;
        else EXPECT_TRUE(!"one version, whole");
        EXPECT_TRUE(nothing_left_over());
        // And the store can go on from there.
        EXPECT_TRUE(install("3", 0) && is_version("3") && nothing_left_over());
    }
    g_cut_at = 0;
    EXPECT_TRUE(finished && old_kept > 8 && new_kept > 4);
}

void test_first_install_cut_at_every_step() {
    bool finished = false;
    for (int step = 1; step < 200 && !finished; ++step) {
        empty_card();
        install("2", step);
        finished = !g_dead;
        visit();
        EXPECT_TRUE(is_version("2") || (!fs::exists("sd:/apps/demo/boot.dol") && !fs::exists("sd:/apps/demo/data/a.bin") &&
                                        !fs::exists("sd:/riftwii/apps/demo.txt")));
        EXPECT_TRUE(nothing_left_over());
    }
    g_cut_at = 0;
    EXPECT_TRUE(finished);
}

// The undoing cut short too, at each of its own steps.
void test_undo_cut_at_every_step() {
    bool finished = false;
    for (int step = 1; step < 200 && !finished; ++step) {
        empty_card();
        EXPECT_TRUE(install("1", 0));
        // Stopped with the last file (the store's note) still to go in.
        int cut = 0;
        for (int probe = 1; probe < 200; ++probe) {
            empty_card();
            install("1", 0);
            install("2", probe);
            if (read("sd:/apps/demo/more/new.bin") == "new 2" && !fs::exists("sd:/riftwii/apps/demo.txt")) {
                cut = probe;
                break;
            }
        }
        EXPECT_TRUE(cut != 0);
        g_dead = false;
        g_steps = 0;
        g_cut_at = step;
        g_counting = true;
        { Store store; load(store); }
        g_counting = false;
        finished = !g_dead;
        g_cut_at = 0;
        visit();
        EXPECT_TRUE(is_version("1") && nothing_left_over());
    }
    EXPECT_TRUE(finished);
}

// No power cut: a file that will not go in puts the others back at once.
void test_refused_move() {
    empty_card();
    EXPECT_TRUE(install("1", 0));
    g_refuse = "sd:/apps/demo/more/new.bin";
    EXPECT_TRUE(!install("2", 0));
    g_refuse.clear();
    EXPECT_TRUE(read("sd:/apps/demo/boot.dol") == "program 1" && read("sd:/apps/demo/data/a.bin") == "a 1");
    EXPECT_TRUE(nothing_left_over());
}

// An SD error stops the install at a file and goes on while the others are
// put back, so the list stays. A file the old app makes before the next
// visit is its own, whether the new one of that name was in for a moment or
// never; the visit undoes the rest.
void test_failed_roll_back() {
    const std::string own = "sd:/apps/demo/";
    const std::string moving = "sd:/riftwii/apps/backup/demo.moving";
    // Stopped at the store's note, with every new file in, and at more/new.bin.
    for (const std::string& stop : {std::string("sd:/riftwii/apps/demo.txt"), own + "more/new.bin"}) {
        for (const std::string& stuck : {std::string(), own + "data/a.bin", own + "more/new.bin"}) {
            for (const bool second_try_fails : {false, true}) {
                // While the store's own new.bin is in the way, the app has
                // none to make: only once a visit has taken it out.
                if (!second_try_fails && stuck == own + "more/new.bin") continue;
                empty_card();
                EXPECT_TRUE(install("1", 0));
                g_refuse = stop;
                g_stuck = stuck;
                g_sd_error = true;
                EXPECT_TRUE(!install("2", 0));
                EXPECT_TRUE(g_erring && fs::exists(moving));
                if (second_try_fails) {
                    g_stuck.clear();  // it can go now, but no old file comes back
                    visit();
                    EXPECT_TRUE(fs::exists(moving));
                }
                // The card works again, and the app makes the file.
                g_erring = g_sd_error = false;
                g_refuse.clear();
                g_stuck.clear();
                fs::create_directories(own + "more");
                std::ofstream(own + "more/new.bin") << "the app's own";
                visit();
                EXPECT_TRUE(read(own + "more/new.bin") == "the app's own");
                EXPECT_TRUE(read(own + "boot.dol") == "program 1" && read(own + "data/a.bin") == "a 1" &&
                            read(own + "data/b..c.bin") == "b 1" && fs::exists("sd:/riftwii/apps/demo.txt"));
                EXPECT_TRUE(nothing_left_over());
            }
        }
    }
}

// Backups no list names, and a list that is not whole.
void test_other_files() {
    empty_card();
    fs::create_directories("sd:/riftwii/apps/backup");
    std::ofstream("sd:/riftwii/apps/backup/old-0.bak") << "someone's only copy";
    std::ofstream("sd:/riftwii/apps/backup/demo.moving") << "sd:/keep.txt\t\tsd:/riftwii/apps/staging/0.part\n";
    std::ofstream("sd:/keep.txt") << "mine";
    publish("1");
    visit();
    EXPECT_TRUE(read("sd:/riftwii/apps/backup/old-0.bak") == "someone's only copy" && read("sd:/keep.txt") == "mine");
    EXPECT_TRUE(!fs::exists("sd:/riftwii/apps/backup/demo.moving"));
    // One with a line the store never writes is not followed, and stays.
    std::ofstream("sd:/riftwii/apps/backup/demo.moving") << "sd:/keep.txt\tsd:/elsewhere.bak\tsd:/riftwii/apps/staging/0.part\nend\n";
    std::ofstream("sd:/elsewhere.bak") << "other";
    // The same line in a list of old files only: it stops no install.
    fs::copy_file("sd:/riftwii/apps/backup/demo.moving", "sd:/riftwii/apps/backup/demo.done");
    fs::rename("sd:/riftwii/apps/backup/demo.moving", "sd:/set-aside");
    EXPECT_TRUE(install("1", 0) && install("2", 0) && is_version("2"));
    EXPECT_TRUE(!fs::exists("sd:/riftwii/apps/backup/demo.moving") && !fs::exists("sd:/riftwii/apps/backup/demo-0.bak"));
    fs::rename("sd:/set-aside", "sd:/riftwii/apps/backup/demo.moving");
    EXPECT_TRUE(!install("3", 0) && is_version("2"));
    visit();
    EXPECT_TRUE(read("sd:/keep.txt") == "mine" && read("sd:/elsewhere.bak") == "other");
    EXPECT_TRUE(fs::exists("sd:/riftwii/apps/backup/demo.moving"));
}

// Every file and folder on the card, with what is in it.
std::string whole_card() {
    std::vector<std::string> entries;
    for (const auto& entry : fs::recursive_directory_iterator("sd:"))
        entries.push_back(entry.path().string() + (entry.is_directory() ? "/" : "=" + read(entry.path().string())) + "\n");
    std::sort(entries.begin(), entries.end());
    std::string all;
    for (const std::string& entry : entries) all += entry;
    return all;
}

// A list whose line names a place no install uses changes nothing, in
// either kind of list; the same card with a line of the store's is undone.
void test_places_no_install_uses() {
    const std::string own = "sd:/apps/demo/boot.dol", kept = "sd:/riftwii/apps/backup/demo-0.bak";
    const std::string staged = "sd:/riftwii/apps/staging/0.part";
    const struct { std::string target, backup, staged; } lines[] = {
        {"sd:/riftwii/settings.txt", kept, staged},
        {"sd:/riftwii/settings.txt", "", staged},
        {"sd:/riftwii/apps/other.txt", kept, staged},
        {"sd:/apps/riftwii/boot.dol", kept, staged},
        {"sd:/apps/RiftWii/boot.dol", "", staged},
        {"sd:/apps/other/boot.dol", kept, staged},
        {"sd:/riivolution/save/a.bin", kept, staged},
        {"sd:/keep.txt", kept, staged},
        {"sd:/apps/demo/..", kept, staged},
        {"sd:/apps/demo/../other/boot.dol", kept, staged},
        {"sd:/apps/demo/..\\other\\boot.dol", kept, staged},
        {"sd:/apps/demo//boot.dol", kept, staged},
        {"sd:/apps/demo/", kept, staged},
        {own, "sd:/keep.txt", staged},
        {own, "sd:/riftwii/apps/backup/../demo-0.bak", staged},
        {own, "sd:/riftwii/apps/backup/in/demo-0.bak", staged},
        {own, "sd:/riftwii/apps/backup/..", staged},
        {own, "sd:/riftwii/apps/backup/", staged},
        {own, "sd:/riftwii/apps/backup/other-0.bak", staged},
        {own, kept, "sd:/gone.part"},
        {own, kept, "sd:/riftwii/apps/staging/.."},
        {own, kept, "sd:/riftwii/apps/staging/in/0.part"},
    };
    const auto card_with = [](const std::string& list, const std::string& line) {
        empty_card();
        for (const char* folder : {"sd:/riftwii/apps/backup/in", "sd:/apps/demo", "sd:/apps/riftwii", "sd:/apps/other", "sd:/riivolution/save"})
            fs::create_directories(folder);
        for (const char* file : {"sd:/keep.txt", "sd:/riftwii/settings.txt", "sd:/riftwii/apps/demo-0.bak", "sd:/riftwii/apps/other.txt",
                                 "sd:/riftwii/apps/backup/demo-0.bak", "sd:/riftwii/apps/backup/other-0.bak",
                                 "sd:/riftwii/apps/backup/in/demo-0.bak", "sd:/apps/demo/boot.dol", "sd:/apps/riftwii/boot.dol",
                                 "sd:/apps/other/boot.dol", "sd:/riivolution/save/a.bin"})
            std::ofstream(file) << "was " << file;
        std::ofstream("sd:/riftwii/apps/backup/" + list) << line << "\nend\n";
    };
    publish("1");
    for (const char* list : {"demo.moving", "demo.done"}) {
        for (const auto& line : lines) {
            card_with(list, line.target + "\t" + line.backup + "\t" + line.staged);
            const std::string before = whole_card();
            visit();
            if (whole_card() != before) {
                std::cerr << "FAILED: " << list << " with " << line.target << " | " << line.backup << " | " << line.staged << std::endl;
                ++g_failures;
            }
        }
        card_with(list, own + "\t" + kept + "\t" + staged);
        visit();
        EXPECT_TRUE(!fs::exists(kept) && !fs::exists(std::string("sd:/riftwii/apps/backup/") + list));
        EXPECT_TRUE(read(own) == "was " + (std::string(list) == "demo.moving" ? kept : own));
    }
}

}  // namespace

namespace riftwii::plugin {
const rwp_host& host() { return g_table; }
}  // namespace riftwii::plugin

int main() {
    fill_table();
    test_update_cut_at_every_step();
    test_first_install_cut_at_every_step();
    test_undo_cut_at_every_step();
    test_refused_move();
    test_failed_roll_back();
    test_other_files();
    test_places_no_install_uses();
    fs::remove_all("sd:");
    if (g_failures == 0) std::cout << "All store move tests passed." << std::endl;
    return g_failures == 0 ? 0 : 1;
}
