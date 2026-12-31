// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "../plugins/appstore/storedata.hpp"
#include "zipbuild.hpp"

namespace fs = std::filesystem;
using namespace riftwii;
using namespace riftwii::appstore;

namespace {

int failures = 0;
#define CHECK(test) do { if (!(test)) { std::cerr << "Failed line " << __LINE__ << ": " #test << '\n'; ++failures; } } while (0)

rwp_host host{};
std::uint32_t free_kib = 4096;
bool fail_xml = false;

void Write(const std::string& path, const std::string& bytes) {
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << bytes;
}

std::string Read(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {});
}

void SetUpHost() {
    host.file_read = [](const char* path, std::uint32_t offset, void* data, std::uint32_t length) {
        std::ifstream input(path, std::ios::binary);
        input.seekg(offset);
        input.read(static_cast<char*>(data), length);
        return static_cast<std::int32_t>(input.gcount());
    };
    host.translate = [](const char* english) { return english; };
    host.path_info = [](const char* name, rwp_path_info* info) {
        if (!fs::exists(name)) return -1;
        info->is_directory = fs::is_directory(name);
        info->size = info->is_directory ? 0 : fs::file_size(name);
        return 0;
    };
    host.make_directory = [](const char* name) {
        return fs::is_directory(name) || fs::create_directory(name) ? 0 : -1;
    };
    host.remove_path = [](const char* name) {
        std::error_code error;
        return fs::remove(name, error) ? 0 : -1;
    };
    host.list_directory = [](const char* path, void (*each)(const char*, std::uint32_t, void*), void* arg) {
        if (!fs::is_directory(path)) return -1;
        int count = 0;
        for (const auto& entry : fs::directory_iterator(path)) {
            each(entry.path().filename().string().c_str(), entry.is_directory(), arg);
            ++count;
        }
        return count;
    };
    host.rename_path = [](const char* from, const char* to) {
        if (fs::exists(to) || (fail_xml && fs::path(to).extension() == ".xml")) return -1;
        fs::rename(from, to);
        return 0;
    };
    host.sd_free_kib = [](std::uint32_t* kib) {
        *kib = free_kib;
        return 0;
    };
}

void IgnoreLog(const char*, ...) {}

std::vector<std::uint8_t> download;
bool wrong_file = false;
unsigned downloads = 0;
std::string destination;

void CheckStore() {
    fs::create_directory("sd:");
    fs::create_directory("rwmods:");
    host.size = sizeof(host);
    host.log = IgnoreLog;
    host.net_ready = [](char*, std::uint32_t) { return 1; };
    host.background_start = [](void (*worker)(void*), void* argument) {
        worker(argument);
        return 0;
    };
    host.background_running = [] { return 0u; };
    host.background_cancel = [] {};
    host.http_download = [](const char*, const char* path, std::uint32_t limit, std::uint8_t* digest,
                            void (*)(std::uint32_t, void*), void*, char*, std::uint32_t) {
        destination = path;
        ++downloads;
        if (download.size() != limit) return 0;
        std::memset(digest, wrong_file ? 1 : 0, 32);
        Write(path, std::string(download.begin(), download.end()));
        return 1;
    };
    AppListing listing{};
    std::strcpy(listing.id, "testmod");
    std::strcpy(listing.program, "riivolution/demo.xml");
    std::strcpy(listing.version, "1");
    std::strcpy(listing.data_folders[0], "demo");
    listing.data_folder_count = 1;
    listing.install_count = 2;
    std::strcpy(listing.install[0].from, "riivolution/");
    std::strcpy(listing.install[0].to, "riivolution/");
    std::strcpy(listing.install[1].from, "demo/");
    std::strcpy(listing.install[1].to, "demo/");
    listing.mod = true;
    listing.format = AppFormat::Zip;
    listing.files = 2;
    listing.unpacked_size = 1024;
    std::strcpy(listing.sha256, std::string(64, '0').c_str());
    download = ziptest::make_zip({{"riivolution/demo.xml", "xml"}, {"demo/a.bin", "asset"}});
    listing.size = download.size();
    Store store;
    store.apps.resize(1);
    App& app = store.apps.front();
    app.listing = &listing;
    store.Refresh(0);
    CHECK(app.state == AppState::Get && !app.on_sd && !app.on_usb);
    CHECK(!store.StartInstall(0, true));  // No USB mount, no fallback to SD.
    store.usb_free_kib = [](std::uint32_t* kib) {
        if (free_kib == 0) return -1;
        *kib = free_kib;
        return 0;
    };
    const auto install = [&](bool usb, bool success) {
        CHECK(store.StartInstall(0, usb));
        store.Pump();
        CHECK(store.TakeFinished() && store.finished_ok == success);
    };

    CHECK(!store.usb_touched);
    free_kib = 0;
    install(true, false);
    free_kib = 1;
    install(true, false);
    CHECK(downloads == 0 && store.usb_touched);
    free_kib = 4096;
    wrong_file = true;
    install(true, false);
    CHECK(!fs::exists("rwmods:/riivolution/demo.xml"));
    wrong_file = false;
    fail_xml = true;
    install(true, false);
    CHECK(!fs::exists("rwmods:/demo/a.bin"));
    CHECK(!fs::exists("rwmods:/riftwii/apps/testmod.txt"));
    fail_xml = false;

    install(true, true);
    CHECK(destination == "rwmods:/riftwii/apps/download.tmp");
    CHECK(app.state == AppState::Installed && app.UsbOnly());
    CHECK(fs::is_empty("sd:"));
    CHECK(Read("rwmods:/demo/a.bin") == "asset");
    CHECK(Read("rwmods:/riivolution/demo.xml") == "xml");
    CHECK(!fs::exists(destination));
    CHECK(fs::exists("rwmods:/riftwii/apps/testmod.txt"));

    // Updating a USB mod stays on USB, even when SD is the default.
    std::strcpy(listing.version, "2");
    install(false, true);
    CHECK(fs::is_empty("sd:"));
    CHECK(Read("rwmods:/riftwii/apps/testmod.txt").find("version=2") != std::string::npos);
    Write("rwmods:/demo/keep.txt", "personal");
    CHECK(store.StartRemove(0));
    store.Pump();
    CHECK(store.TakeFinished() && store.finished_ok);
    CHECK(!app.on_sd && !app.on_usb && !fs::exists("rwmods:/riivolution/demo.xml"));
    CHECK(Read("rwmods:/demo/keep.txt") == "personal");
    CHECK(store.finished_leftovers.empty());

    store.usb_touched = false;
    install(false, true);
    CHECK(!store.usb_touched);
    CHECK(destination == "sd:/riftwii/apps/download.tmp");
    CHECK(app.state == AppState::Installed && app.on_sd && !app.on_usb);
    CHECK(Read("sd:/demo/a.bin") == "asset");
    Write("rwmods:/riivolution/demo.xml", "other");
    store.Refresh(0);
    CHECK(app.on_sd && app.on_usb);
    CHECK(store.StartRemove(0));
    store.Pump();
    CHECK(store.TakeFinished() && store.finished_ok);
    CHECK(!fs::exists("sd:/riivolution/demo.xml"));
    CHECK(Read("rwmods:/riivolution/demo.xml") == "other");
    CHECK(app.UsbOnly());
    listing.mod = false;
    store.Refresh(0);
    CHECK(!app.on_sd && !app.on_usb && !store.StartInstall(0, true));
}

}  // namespace

namespace riftwii::plugin {
const rwp_host& host() { return ::host; }
}  // namespace riftwii::plugin

int main() {
    SetUpHost();
    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() / ("riftwii-moddrive-" + std::to_string(unique));
    if (!fs::create_directory(root)) return 1;
    // The host's sd: and rwmods: are directories in this test's own
    // workspace. Never resolve a Wii path from the developer's checkout.
    const auto previous = fs::current_path();
    fs::current_path(root);
#if !defined(_WIN32) || defined(__CYGWIN__)
    CheckStore();
#else
    // Native Windows reserves colons. MSYS2 and Linux can model both mounts.
    (void)CheckStore;
#endif
    fs::current_path(previous);
    fs::remove_all(root);
    return failures ? 1 : 0;
}
