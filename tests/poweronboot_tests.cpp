// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Settings > Start at power-on (wii/storage/poweronboot.cpp) against a
// stand-in for the Wii's memory: Priiloader is set to start the installed
// file only while that file is whole. The card is a folder named "sd:" in
// the test's own folder.
#include "poweronboot.hpp"

#include <gccore.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <string>

#include "channelbuild.hpp"
#include "nandchannels.hpp"
#include "online.hpp"
#include "riftwii/priiloaderboot.hpp"

namespace fs = std::filesystem;
using namespace riftwii;
using namespace riftwii::wii;

namespace {

int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::cerr << "Line " << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

const std::string kSettings = kPriiloaderSettingsPath;
const std::string kProgram = kPriiloaderProgramPath;
const std::string kInfo = kPriiloaderProgramInfoPath;

struct Handle {
    std::string path;
    std::size_t offset = 0;
};
std::map<std::string, std::string> nand;
std::map<s32, Handle> handles;
// What goes wrong when a file at this path is written.
std::string bad_path;
enum class Fault { None, Damaged, Short, CloseFails } fault = Fault::None;
// Every program Priiloader could have been told to start.
std::string new_program, old_program;

// After every change to the Wii's memory, as a power cut there leaves it.
void check_start() {
    if (nand[kSettings].empty() || nand[kSettings][0] != 4) return;
    CHECK(nand.count(kProgram) == 1 && (nand[kProgram] == new_program || nand[kProgram] == old_program));
    CHECK(nand.count(kInfo) == 1);
}

std::string text(const std::vector<std::uint8_t>& bytes) { return std::string(bytes.begin(), bytes.end()); }

void reset(int choice) {
    CHECK(handles.empty());
    fs::remove_all("sd:");
    fs::create_directories("sd:/apps/riftwii_channel");
    nand.clear();
    bad_path.clear();
    fault = Fault::None;
    const std::vector<std::uint8_t> dol = channeltest::small_dol(true);
    const std::vector<std::uint8_t> file = channeltest::installer(dol);
    std::ofstream("sd:/apps/riftwii_channel/boot.dol", std::ios::binary) << text(file);
    new_program = text(dol);
    old_program = "the program from before";
    nand[kProgram] = old_program;
    nand[kInfo] = "info";
    nand[kSettings] = std::string(32, '\0');
    nand[kSettings][0] = static_cast<char>(choice);
}

void on_and_off() {
    reset(4);
    CHECK(SetPowerOnStart(true) == PowerOnError::None);
    CHECK(nand[kProgram] == new_program && nand[kSettings][0] == 4);
    CHECK(ReadPowerOnStart() == PowerOnStart::On);
    CHECK(SetPowerOnStart(false) == PowerOnError::None);
    CHECK(nand[kProgram] == old_program && nand[kInfo] == "info" && nand[kSettings][0] == 4);
    CHECK(!fs::exists("sd:/riftwii/priiloader"));
}

// The program or its info is not on the Wii as it was written: Priiloader
// is not told to start it, and Off puts the old one back.
void bad_writes() {
    for (const std::string& path : {kProgram, kInfo}) {
        for (const Fault what : {Fault::Damaged, Fault::Short, Fault::CloseFails}) {
            reset(4);
            bad_path = path;
            fault = what;
            CHECK(SetPowerOnStart(true) == PowerOnError::WriteFailed);
            CHECK(nand[kSettings][0] == 3);
            CHECK(ReadPowerOnStart() == PowerOnStart::Unfinished);
            // Off meets the same fault: still not started, and the copy stays.
            CHECK(SetPowerOnStart(false) == PowerOnError::WriteFailed);
            CHECK(nand[kSettings][0] == 3 && fs::exists("sd:/riftwii/priiloader/main.bin"));
            fault = Fault::None;
            CHECK(SetPowerOnStart(false) == PowerOnError::None);
            CHECK(nand[kProgram] == old_program && nand[kInfo] == "info" && nand[kSettings][0] == 4);
        }
    }
}

// An installer with one byte of the forwarder changed: nothing changes.
void damaged_installer() {
    reset(3);
    std::string file = text(channeltest::installer(channeltest::small_dol(true)));
    file[file.find("apps/riftwii/boot.dol") - 1] ^= 1;
    std::ofstream("sd:/apps/riftwii_channel/boot.dol", std::ios::binary) << file;
    CHECK(SetPowerOnStart(true) == PowerOnError::BadInstaller);
    CHECK(nand[kProgram] == old_program && nand[kSettings][0] == 3 && !fs::exists("sd:/riftwii/priiloader"));
}

}  // namespace

s32 ISFS_Open(const char* path, u8) {
    if (nand.count(path) == 0) return -106;
    const s32 fd = handles.empty() ? 1 : handles.rbegin()->first + 1;
    handles[fd] = {path, 0};
    return fd;
}
s32 ISFS_Close(s32 fd) {
    CHECK(handles.count(fd) == 1);
    const bool fails = fault == Fault::CloseFails && handles[fd].path == bad_path;
    handles.erase(fd);
    return fails ? -1 : 0;
}
s32 ISFS_GetFileStats(s32 fd, fstats* stats) {
    stats->file_length = static_cast<u32>(nand[handles[fd].path].size());
    return 0;
}
s32 ISFS_Seek(s32 fd, s32 where, s32) {
    handles[fd].offset = static_cast<std::size_t>(where);
    return where;
}
s32 ISFS_Read(s32 fd, void* data, u32 size) {
    Handle& handle = handles[fd];
    const std::string& bytes = nand[handle.path];
    const std::size_t take = std::min<std::size_t>(size, bytes.size() - handle.offset);
    std::memcpy(data, bytes.data() + handle.offset, take);
    handle.offset += take;
    return static_cast<s32>(take);
}
s32 ISFS_Write(s32 fd, const void* data, u32 size) {
    Handle& handle = handles[fd];
    std::string& bytes = nand[handle.path];
    std::string incoming(static_cast<const char*>(data), size);
    if (handle.path == bad_path && fault == Fault::Damaged) incoming.back() ^= 1;
    if (handle.path == bad_path && fault == Fault::Short) incoming.pop_back();
    if (bytes.size() < handle.offset + incoming.size()) bytes.resize(handle.offset + incoming.size());
    bytes.replace(handle.offset, incoming.size(), incoming);
    handle.offset += size;
    check_start();
    return static_cast<s32>(size);
}
s32 ISFS_CreateFile(const char* path, u8, u8, u8, u8) {
    if (nand.count(path) != 0) return -105;
    nand[path] = "";
    check_start();
    return 0;
}
s32 ISFS_Delete(const char* path) {
    const bool there = nand.erase(path) != 0;
    check_start();
    return there ? 0 : -106;
}

namespace riftwii::wii {
s32 NandOpen() { return 0; }
void NandClose() {}
bool open_nand_permissions(const char*) { return true; }
void close_nand_permissions(const char*) {}
void logf(const char*, ...) {}
PriiloaderFound PriiloaderInstalled() { return PriiloaderFound::Yes; }
CardWriteHold::CardWriteHold() {}
CardWriteHold::~CardWriteHold() {}
}  // namespace riftwii::wii

int main() {
    on_and_off();
    bad_writes();
    damaged_installer();
    fs::remove_all("sd:");
    return failures ? 1 : 0;
}
