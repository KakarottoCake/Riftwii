// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2008-2019 DacoTaco and crediar (Priiloader's settings and installed-file layouts, read as documentation)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/priiloaderboot.hpp"

#include <algorithm>
#include <array>
#include <cstring>

#include "riftwii/dol.hpp"
#include "riftwii/nandchannel.hpp"
#include "riftwii/sha1.hpp"

namespace riftwii {
namespace {

std::uint32_t read_be32(const std::uint8_t* p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
}

// The channel package's header (tools/make_channel.py): "RWCH", its
// format, the title ID, the channel's version and the part count, then
// each part's offset (from the package's start) and size. The parts are
// the TMD, the ticket and the contents; the vWii package's contents are
// the banner, the boot program and the forwarder.
constexpr char kPackageMagic[4] = {'R', 'W', 'C', 'H'};
constexpr std::uint32_t kPackageFormat = 1;
constexpr std::size_t kPackageHeaderBytes = 0x18;
constexpr std::uint32_t kVwiiPackageParts = 5;
constexpr std::uint32_t kVwiiForwarderPart = 4;

// From the forwarder's screen when RiftWii is missing
// (channel/forwarder/main.c): only the forwarder shows it. Kept here with
// every byte XORed with kLineKey and put back only for the search, so
// RiftWii's own program never holds the line: unpacked (PACK=0, or once
// tools/pack_dol.py's output is unpacked in memory) it would otherwise
// pass for the forwarder when a player installs it in Priiloader by hand.
constexpr std::uint8_t kLineKey = 0x5A;
constexpr std::size_t kForwarderLineBytes = 61;

constexpr std::array<std::uint8_t, kForwarderLineBytes> scramble(const char (&line)[kForwarderLineBytes + 1]) {
    std::array<std::uint8_t, kForwarderLineBytes> out{};
    for (std::size_t i = 0; i < kForwarderLineBytes; ++i) out[i] = static_cast<std::uint8_t>(line[i]) ^ kLineKey;
    return out;
}
// constexpr: only the scrambled bytes reach the object file.
constexpr std::array<std::uint8_t, kForwarderLineBytes> kForwarderLineScrambled =
    scramble("apps/riftwii/boot.dol is not on the SD card or the USB drive.");

// The forwarder in the package at `at`, if it is a vWii package whose
// parts all lie inside the file.
bool forwarder_in_package(const std::uint8_t* file, std::size_t size, std::size_t at, std::size_t& offset,
                          std::size_t& length) {
    const std::size_t room = size - at;
    if (room < kPackageHeaderBytes + 8 * kVwiiPackageParts) return false;
    const std::uint8_t* package = file + at;
    if (read_be32(package + 4) != kPackageFormat) return false;
    if (read_be32(package + 0x14) != kVwiiPackageParts) return false;
    for (std::uint32_t part = 0; part < kVwiiPackageParts; ++part) {
        const std::uint32_t part_at = read_be32(package + kPackageHeaderBytes + 8 * part);
        const std::uint32_t part_size = read_be32(package + kPackageHeaderBytes + 8 * part + 4);
        if (part_at > room || part_size > room - part_at) return false;
        if (part == kVwiiForwarderPart) {
            offset = at + part_at;
            length = part_size;
        }
    }
    return true;
}

// Whether the forwarder has the size and SHA-1 its package's own TMD (its
// first part) gives for it: the third content, after the banner and the
// boot program.
constexpr std::uint16_t kVwiiForwarderContent = 2;
bool forwarder_matches_tmd(const std::uint8_t* package, const std::uint8_t* forwarder, std::size_t length) {
    TmdContents tmd;
    std::string ignored;
    if (!parse_tmd_contents(package + read_be32(package + kPackageHeaderBytes),
                            read_be32(package + kPackageHeaderBytes + 4), tmd, ignored)) {
        return false;
    }
    const TmdContent* content = tmd_content_by_index(tmd, kVwiiForwarderContent);
    return content != nullptr && content->size == length && content->sha1 == sha1(forwarder, length);
}

}  // namespace

int priiloader_autoboot(const std::vector<std::uint8_t>& settings) {
    if (settings.size() != kPriiloaderSettingsBytes) return -1;
    return settings[0];
}

bool set_priiloader_autoboot(std::vector<std::uint8_t>& settings, PriiloaderAutoboot value) {
    if (settings.size() != kPriiloaderSettingsBytes) return false;
    settings[0] = static_cast<std::uint8_t>(value);
    return true;
}

PriiloaderAutoboot priiloader_autoboot_or_wii_menu(int value) {
    if (value < 0 || value > static_cast<int>(PriiloaderAutoboot::InstalledFile)) return PriiloaderAutoboot::WiiMenu;
    return static_cast<PriiloaderAutoboot>(value);
}

std::vector<std::uint8_t> priiloader_program_info(bool keep_hardware_access) {
    // Priiloader counts the line's closing 0 in its length even when there
    // are no arguments, and reads at least these 6 header bytes.
    const std::uint8_t access = keep_hardware_access ? 1 : 0;
    const std::uint8_t argument_count = 0;
    const std::uint8_t line_length[4] = {0, 0, 0, 1};
    const std::uint8_t empty_line = 0;
    return {access, argument_count, line_length[0], line_length[1], line_length[2], line_length[3], empty_line};
}

namespace {

bool holds_forwarder_line(const std::uint8_t* program, std::size_t size) {
    if (program == nullptr) return false;
    std::array<std::uint8_t, kForwarderLineBytes> line{};
    for (std::size_t i = 0; i < kForwarderLineBytes; ++i) line[i] = kForwarderLineScrambled[i] ^ kLineKey;
    return std::search(program, program + size, line.begin(), line.end()) != program + size;
}

// Whether `file` carries a whole vWii channel package: the channel
// installer does (the forwarder is one of its parts), the forwarder doesn't.
bool holds_channel_package(const std::uint8_t* file, std::size_t size) {
    const std::uint8_t* magic = reinterpret_cast<const std::uint8_t*>(kPackageMagic);
    const std::uint8_t* end = file + size;
    for (const std::uint8_t* at = file; (at = std::search(at, end, magic, magic + sizeof kPackageMagic)) != end;
         ++at) {
        std::size_t offset = 0;
        std::size_t length = 0;
        if (forwarder_in_package(file, size, static_cast<std::size_t>(at - file), offset, length)) return true;
    }
    return false;
}

}  // namespace

bool is_riftwii_forwarder(const std::uint8_t* program, std::size_t size) {
    // The installer holds the line too, inside the forwarder it carries.
    return holds_forwarder_line(program, size) && !holds_channel_package(program, size);
}

bool find_channel_forwarder(const std::uint8_t* installer, std::size_t size, std::size_t& offset,
                            std::size_t& length, std::string& error) {
    offset = 0;
    length = 0;
    if (installer == nullptr || size < sizeof kPackageMagic) {
        error = "the channel installer is empty";
        return false;
    }
    // The four letters may also turn up elsewhere in the program: every
    // place is tried until one holds a whole vWii package.
    const std::uint8_t* magic = reinterpret_cast<const std::uint8_t*>(kPackageMagic);
    const std::uint8_t* end = installer + size;
    for (const std::uint8_t* at = installer;
         (at = std::search(at, end, magic, magic + sizeof kPackageMagic)) != end; ++at) {
        std::size_t found_at = 0;
        std::size_t found_size = 0;
        if (!forwarder_in_package(installer, size, static_cast<std::size_t>(at - installer), found_at, found_size)) {
            continue;
        }
        DolHeader header;
        std::string dol_error;
        if (!parse_dol_header(installer + found_at, found_size, header, dol_error) ||
            header.image_size() > found_size) {
            error = "the forwarder in the channel installer is not a whole program (" + dol_error + ")";
            return false;
        }
        if (!is_riftwii_forwarder(installer + found_at, found_size)) {
            error = "the channel installer holds a program that is not RiftWii's forwarder";
            return false;
        }
        // It becomes what the Wii starts at power-on: every byte counts.
        if (!forwarder_matches_tmd(at, installer + found_at, found_size)) {
            error = "the forwarder in the channel installer does not match its hash (a damaged file)";
            return false;
        }
        offset = found_at;
        length = found_size;
        return true;
    }
    error = "the channel installer holds no channel package (is it from another program?)";
    return false;
}

}  // namespace riftwii
