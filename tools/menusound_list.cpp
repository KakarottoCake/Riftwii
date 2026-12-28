// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "riftwii/checkedalloc.hpp"
#include "riftwii/wiisound.hpp"

namespace {

bool inspect(riftwii::SoundBytes bytes, const std::string& path, unsigned depth,
             std::size_t& entries_left, bool& recognized) {
    if (depth > 4) return true;
    std::string error;
    if (bytes.contains(0, 4) && std::memcmp(bytes.data, "RSAR", 4) == 0) {
        riftwii::WiiSoundArchive archive;
        std::vector<riftwii::ArchiveSound> sounds;
        if (!archive.load(bytes, error) || !archive.sounds(sounds, error)) {
            std::fprintf(stderr, "%s: %s\n", path.c_str(), error.c_str());
            return false;
        }
        recognized = true;
        for (const auto& sound : sounds) {
            if (entries_left == 0) {
                std::fprintf(stderr, "Listing exceeds 10000 resources and sound names.\n");
                return false;
            }
            --entries_left;
            riftwii::SoundBytes file, audio;
            if (!archive.file(sound.file_id, file, audio, error)) {
                std::fprintf(stderr, "%s: %s\n", sound.name.c_str(), error.c_str());
                return false;
            }
            std::printf("  %s type=%u volume=%u file=%u %.4s header=%zu audio=%zu\n",
                        sound.name.c_str(), sound.type, sound.volume, sound.file_id,
                        file.size >= 4 ? reinterpret_cast<const char*>(file.data) : "????", file.size, audio.size);
        }
        return true;
    }
    if (!bytes.contains(0, 4) || std::memcmp(bytes.data, "\x55\xaa\x38\x2d", 4) != 0) return true;
    std::vector<riftwii::SoundResource> files;
    if (!riftwii::list_sound_u8(bytes, files, error)) {
        std::fprintf(stderr, "%s: %s\n", path.c_str(), error.c_str());
        return false;
    }
    recognized = true;
    for (const auto& file : files) {
        if (entries_left == 0) {
            std::fprintf(stderr, "Nested listing exceeds 10000 resources.\n");
            return false;
        }
        --entries_left;
        const std::string name = path + "/" + file.name;
        std::printf("%s: %zu bytes, magic %02x %02x %02x %02x\n", name.c_str(), file.bytes.size,
                    file.bytes.size > 0 ? file.bytes.data[0] : 0, file.bytes.size > 1 ? file.bytes.data[1] : 0,
                    file.bytes.size > 2 ? file.bytes.data[2] : 0, file.bytes.size > 3 ? file.bytes.data[3] : 0);
        if (!inspect(file.bytes, name, depth + 1, entries_left, recognized)) return false;
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "Usage: menusound_list content.app\nLists only; never extracts audio.\n");
        return 2;
    }
    FILE* file = std::fopen(argv[1], "rb");
    if (!file) {
        std::perror(argv[1]);
        return 1;
    }
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::rewind(file);
    std::vector<std::uint8_t> bytes;
    if (size <= 0 || size > 16 * 1024 * 1024 || !riftwii::try_resize(bytes, static_cast<std::size_t>(size))) {
        std::fclose(file);
        std::fprintf(stderr, "Content must be between one byte and 16 MiB.\n");
        return 1;
    }
    const bool read = std::fread(bytes.data(), 1, bytes.size(), file) == bytes.size();
    std::fclose(file);
    std::size_t entries_left = 10000;
    bool recognized = false;
    if (!read) {
        std::fprintf(stderr, "%s: could not read the complete file.\n", argv[1]);
        return 1;
    }
    if (!inspect({bytes.data(), bytes.size()}, argv[1], 0, entries_left, recognized)) return 1;
    if (!recognized) {
        std::fprintf(stderr, "%s: no supported RSAR or U8 archive was recognized.\n", argv[1]);
        return 1;
    }
    return 0;
}
