// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The Rift Store's installs (plugins/appstore/storedata.cpp) against a card
// that is a folder named "sd:" in the test's own folder, with a stand-in for
// RiftWii's side of the plugin: jobs run when the test lets them, and the
// "internet" is a list and one zip.
#include "storedata.hpp"

#include <zlib.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

#include "riftwii/sha256.hpp"
#include "zipbuild.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace fs = std::filesystem;
using namespace riftwii;
using namespace riftwii::appstore;

namespace {

rwp_host g_table;
std::string g_list;
std::vector<std::uint8_t> g_zip;
int g_downloads = 0;
void (*g_job)(void*) = nullptr;
void* g_job_arg = nullptr;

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
        fs::create_directory(path, error);
        return fs::is_directory(path) ? 0 : -1;
    };
    g_table.remove_path = [](const char* path) -> std::int32_t { return std::remove(path) == 0 ? 0 : -1; };
    g_table.rename_path = [](const char* from, const char* to) -> std::int32_t {
        return !fs::exists(to) && std::rename(from, to) == 0 ? 0 : -1;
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
        ++g_downloads;
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(g_zip.data()), static_cast<std::streamsize>(g_zip.size()));
        const Sha256Digest digest = sha256(g_zip.data(), g_zip.size());
        std::memcpy(sha, digest.data(), 32);
        return out.good() ? 1 : 0;
    };
    g_table.background_start = [](void (*job)(void*), void* arg) -> std::int32_t {
        g_job = job;
        g_job_arg = arg;
        return 0;
    };
    g_table.background_running = []() -> std::uint32_t { return g_job != nullptr ? 1 : 0; };
    g_table.background_cancel = [] {};
}

// The job that was started, run to its end, and its answer taken.
void run_job(Store& store) {
    if (g_job != nullptr) g_job(g_job_arg);
    g_job = nullptr;
    store.Pump(0);
}

void write(const std::string& path, const std::string& text) {
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string read(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool staging_empty() {
    return !fs::exists("sd:/riftwii/apps/staging") && !fs::exists("sd:/riftwii/apps/download.tmp");
}

// A card with nothing on it, and the list with one mod.
void start(Store& store) {
    fs::remove_all("sd:");
    fs::create_directories("sd:/riftwii/apps");
    g_downloads = 0;
    store.StartList();
    store.Pump(0);
    run_job(store);
    EXPECT_TRUE(store.list_state == ListState::Ready && store.apps.size() == 1);
}

void publish_mod() {
    const std::vector<ziptest::TestFile> files = {{"riivolution/Newer.xml", "<new/>"},
                                                  {"Newer/a.arc", "new a"},
                                                  {"Newer/sub/b.arc", "new b"}};
    g_zip = ziptest::make_zip(files);
    const Sha256Digest digest = sha256(g_zip.data(), g_zip.size());
    std::string hex;
    for (const std::uint8_t byte : digest) {
        char two[3];
        std::snprintf(two, sizeof(two), "%02x", byte);
        hex += two;
    }
    g_list = "{\"schema\":1,\"apps\":[{\"id\":\"gb1\",\"name\":\"Newer\",\"author\":\"Someone\",\"version\":\"1\","
             "\"category\":\"mods\",\"kind\":\"mod\",\"description\":\"A mod.\",\"page\":\"https://example.com/1\","
             "\"platforms\":[\"wii\"],\"game\":\"A game\",\"games\":[\"SMNE\"],\"program\":\"riivolution/Newer.xml\","
             "\"data_folders\":[\"Newer\"],\"download\":{\"url\":\"https://example.com/1.zip\",\"format\":\"zip\","
             "\"sha256\":\"" + hex + "\",\"size\":" + std::to_string(g_zip.size()) + ",\"files\":3,\"unpacked_size\":100},"
             "\"install\":[{\"from\":\"riivolution/\",\"to\":\"riivolution/\"},{\"from\":\"Newer/\",\"to\":\"Newer/\"}]}]}";
}

void expect_installed() {
    EXPECT_TRUE(read("sd:/riivolution/Newer.xml") == "<new/>");
    EXPECT_TRUE(read("sd:/Newer/a.arc") == "new a" && read("sd:/Newer/sub/b.arc") == "new b");
    EXPECT_TRUE(fs::exists("sd:/riftwii/apps/gb1.txt") && staging_empty());
}

// Nothing of the mod's is there: no question.
void test_fresh_install() {
    Store store;
    start(store);
    write("sd:/Newer/my notes.txt", "mine");  // not a file of the mod's
    EXPECT_TRUE(store.StartInstall(0, false));
    run_job(store);
    EXPECT_TRUE(store.TakeFinished() && store.finished_ok && store.finished_replaces.empty());
    expect_installed();
    EXPECT_TRUE(read("sd:/Newer/my notes.txt") == "mine");
}

// A file of the same name is there, not put there by the store: nothing
// changes until the player says Replace, and nothing at all on Cancel.
void test_question(bool replace) {
    Store store;
    start(store);
    write("sd:/Newer/a.arc", "old a");
    EXPECT_TRUE(store.StartInstall(0, false));
    run_job(store);
    EXPECT_TRUE(store.TakeFinished() && !store.finished_ok);
    EXPECT_TRUE(store.finished_replaces == std::vector<std::string>{"sd:/Newer"});
    EXPECT_TRUE(read("sd:/Newer/a.arc") == "old a" && !fs::exists("sd:/Newer/sub") && !fs::exists("sd:/riivolution"));
    EXPECT_TRUE(!store.changed);

    store.AnswerReplace(replace);
    EXPECT_TRUE(store.InstallRunning(0) && !store.StartInstall(0, true));
    run_job(store);
    EXPECT_TRUE(store.TakeFinished() && store.finished_replaces.empty());
    EXPECT_TRUE(g_downloads == 1);  // the answer needs no second download
    if (replace) {
        EXPECT_TRUE(store.finished_ok && store.changed);
        expect_installed();
    } else {
        EXPECT_TRUE(!store.finished_ok && !store.changed);
        EXPECT_TRUE(store.progress.Read().stage == InstallStage::Cancelled);
        EXPECT_TRUE(read("sd:/Newer/a.arc") == "old a" && !fs::exists("sd:/Newer/sub") && !fs::exists("sd:/riivolution"));
        EXPECT_TRUE(!fs::exists("sd:/riftwii/apps/gb1.txt") && staging_empty());
        // The next install starts afresh and asks again.
        EXPECT_TRUE(store.StartInstall(0, false));
        run_job(store);
        EXPECT_TRUE(store.TakeFinished() && store.finished_replaces.size() == 1);
    }
}

// Stopped while it waited behind another download: the staged files go.
void test_stop_after_the_answer() {
    Store store;
    start(store);
    write("sd:/Newer/a.arc", "old a");
    EXPECT_TRUE(store.StartInstall(0, false));
    run_job(store);
    EXPECT_TRUE(store.TakeFinished());
    g_table.background_start = [](void (*)(void*), void*) -> std::int32_t { return -1; };  // busy
    store.AnswerReplace(true);
    store.CancelInstall();
    fill_table();
    store.Pump(0);
    run_job(store);
    EXPECT_TRUE(store.TakeFinished() && !store.finished_ok);
    EXPECT_TRUE(store.progress.Read().stage == InstallStage::Cancelled);
    EXPECT_TRUE(read("sd:/Newer/a.arc") == "old a" && staging_empty());
}

// The page's own Replace question came first (the mod's XML is there): it
// isn't asked twice. An update of the store's own files asks nothing.
void test_already_answered_and_update() {
    Store store;
    start(store);
    write("sd:/riivolution/Newer.xml", "<old/>");
    write("sd:/Newer/a.arc", "old a");
    store.Refresh(0);
    EXPECT_TRUE(store.apps[0].state == AppState::OnCard);
    EXPECT_TRUE(store.StartInstall(0, true));
    run_job(store);
    EXPECT_TRUE(store.TakeFinished() && store.finished_ok);
    expect_installed();
    EXPECT_TRUE(store.StartInstall(0, false));
    run_job(store);
    EXPECT_TRUE(store.TakeFinished() && store.finished_ok && store.finished_replaces.empty());
    expect_installed();
}

}  // namespace

namespace riftwii::plugin {
const rwp_host& host() { return g_table; }
}  // namespace riftwii::plugin

int main() {
    fill_table();
    publish_mod();
    test_fresh_install();
    test_question(true);
    test_question(false);
    test_stop_after_the_answer();
    test_already_answered_and_update();
    fs::remove_all("sd:");
    if (g_failures) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "appstore tests passed" << std::endl;
    return 0;
}
