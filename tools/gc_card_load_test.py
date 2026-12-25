# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the GameCube loader's card-open block with failing host stdio.

    python3 tools/gc_card_load_test.py --cxx g++

Compile the actual block in isolation: the rest of gcnative.cpp needs Wii
hardware and libogc. Only its stdio and console dependencies are substituted.
No card image is created or modified by this test.
"""

import argparse
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
HARNESS = r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <sys/stat.h>

#include "riftwii/checkedalloc.hpp"

using riftwii::try_reserve;

constexpr unsigned GC_CARD_BYTES = 0x200000;
constexpr unsigned GC_CARD_MAX_RUNS = 64;
constexpr std::uint32_t RWP_GC_ERROR_CARD_MEMORY = 1;
struct Image {
    std::string id;
    bool shared_card = false;
    std::string card_path;  // a named card's file; empty: gc_card_path
};
struct Extras {
    bool netplay_role = false;
};
struct gc_card_run {
    std::uint32_t at, sector, count;
};
struct Fragment {
    std::uint64_t sector, sector_count;
};
struct Fat32File {
    std::vector<Fragment> fragments;
};

bool can_open;
bool on_disk;
long file_size;
std::size_t read_bytes;
unsigned writes;
unsigned formats;
bool erased_header;
std::string card_path;     // the launch's card_path for the next load
std::string opened_path;   // the last path opened
std::string made_folder;   // the last folder made
bool mapped;               // the last load found every sector of the card's file

std::string gc_card_path(const std::string&, bool) { return "card.raw"; }
bool gc_card_shift_jis(const std::string&) { return false; }
void logf(const char*, ...) {}
void forget_sd_layout() {}
// The card's file in two pieces, the second longer than the card needs.
bool resolve_sd_file(const std::string&, Fat32File& out, std::string&, unsigned) {
    out.fragments = {{1000, 8}, {5000, GC_CARD_BYTES / 512u}};
    return true;
}
void format_card(std::vector<std::uint8_t>&, bool) { ++formats; }

int test_mkdir(const char* folder, int) {
    made_folder = folder;
    return 0;
}
std::FILE* test_open(const char* path, const char* mode) {
    opened_path = path;
    if (mode[0] == 'w') {
        ++writes;
        return reinterpret_cast<std::FILE*>(1);
    }
    return can_open ? reinterpret_cast<std::FILE*>(1) : nullptr;
}
int test_stat(const char*, struct stat* out) {
    if (!on_disk) return -1;
    std::memset(out, 0, sizeof(*out));
    out->st_size = file_size < 0 ? 0 : file_size;
    return 0;
}
int test_seek(std::FILE*, long, int) { return 0; }
long test_tell(std::FILE*) { return file_size; }
int test_close(std::FILE*) { return 0; }
std::size_t test_read(void* buffer, std::size_t, std::size_t count, std::FILE*) {
    const auto bytes = std::min(count, read_bytes);
    std::memset(buffer, erased_header ? 0xFF : 0x53, bytes);
    return bytes;
}
std::size_t test_write(const void*, std::size_t, std::size_t count, std::FILE*) {
    return count;
}

bool load() {
    Image image;
    image.card_path = card_path;
    const Extras extras;
    std::string error;
    std::uint32_t* error_code = nullptr;
    std::vector<std::uint8_t> card_image;
    std::vector<gc_card_run> card_runs;
    // LOADER_BLOCK
    std::uint32_t sectors = 0;
    for (const gc_card_run& run : card_runs) sectors += run.count;
    mapped = sectors == GC_CARD_BYTES / 512u;
    return ready;
}

void check(bool opens, long size, std::size_t bytes, bool erased, bool should_format, bool ready,
           bool exists = true) {
    can_open = opens;
    on_disk = opens || exists;
    file_size = size;
    read_bytes = bytes;
    erased_header = erased;
    writes = 0;
    formats = 0;
    assert(load() == ready);
    // Only a card that was read whole gets its saves written back.
    assert(mapped == ready);
    assert(writes == unsigned(should_format));
    assert(formats == unsigned(should_format));
}

int main() {
    // Failed reads must never truncate an existing, correctly sized card.
    for (const auto bytes : {0u, 128u, 512u, GC_CARD_BYTES - 1}) {
        check(true, GC_CARD_BYTES, bytes, false, false, false);
        check(true, GC_CARD_BYTES, bytes, true, false, false);
    }
    check(true, GC_CARD_BYTES, GC_CARD_BYTES, false, false, true);
    check(true, GC_CARD_BYTES, GC_CARD_BYTES, true, true, true);
    check(true, 0, 0, false, true, true);
    // Missing: formatted. There but its read-open fails: never touched.
    check(false, -1, 0, false, true, true, false);
    check(false, GC_CARD_BYTES, 0, false, false, false, true);
    check(true, 0x80000, 0, false, false, false);
    check(true, -1, 0, false, false, false);
    // A named card (the launch's card_path) is the file used, its folder made.
    card_path = "sd:/riftwii/gc/cards/named/Trades.raw";
    check(false, -1, 0, false, true, true, false);
    assert(opened_path == card_path);
    assert(made_folder == "sd:/riftwii/gc/cards/named");
    card_path.clear();
    std::puts("GameCube card load: failed reads preserve the file; only new, empty or erased cards format");
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default="g++")
    args = parser.parse_args()
    source = (ROOT / "plugins/gamecube/gcnative.cpp").read_text()
    card_start = source.index("    std::vector<std::uint8_t> card_image;")
    start = source.index("            const std::string path = ", card_start)
    end = source.index("        // The unlocked emulated card", start)
    block = source[start:end]
    for name in ("fopen", "fseek", "ftell", "fclose", "fread", "fwrite"):
        substitute = {"fopen": "open", "fseek": "seek", "ftell": "tell",
                      "fclose": "close", "fread": "read", "fwrite": "write"}[name]
        block = block.replace(f"std::{name}", f"test_{substitute}")
    block = block.replace("stat(path.c_str()", "test_stat(path.c_str()")
    block = block.replace("mkdir(", "test_mkdir(")
    with tempfile.TemporaryDirectory(prefix="riftwii-gc-card-") as directory:
        temporary = Path(directory)
        test = temporary / "card.cpp"
        binary = temporary / "card.exe"
        test.write_text(HARNESS.replace("// LOADER_BLOCK", block))
        subprocess.run([args.cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                        f"-I{ROOT / 'include'}", str(test), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
