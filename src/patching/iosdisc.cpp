// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2008-2011 Waninkoko, WiiGator, Hermes, davebaol (d2x cIOS)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/iosdisc.hpp"

#include <algorithm>
#include <cstdio>

#include "riftwii/byteorder.hpp"

namespace riftwii {
namespace {

using namespace ios_disc;

constexpr std::uint32_t kTypeNotes = 4;
constexpr std::uint32_t kNotesHeaderBytes = 0x0C;
constexpr std::uint32_t kProcessBytes = 0x28;

std::string hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08x", static_cast<unsigned>(value));
    return text;
}

const IosSegment* segment_with(const std::vector<IosSegment>& segments, std::uint32_t address, std::uint32_t bytes) {
    for (const IosSegment& segment : segments) {
        if (segment.type != kIosSegmentLoaded || address < segment.virtual_address) continue;
        const std::uint32_t inside = address - segment.virtual_address;
        if (inside <= segment.file_size && segment.file_size - inside >= bytes) return &segment;
    }
    return nullptr;
}

// What the program has in its file for a virtual address. Null when that isn't
// in one piece of it.
const std::uint8_t* bytes_at(const std::uint8_t* data, const std::vector<IosSegment>& segments, std::uint32_t address,
                             std::uint32_t bytes) {
    const IosSegment* const segment = segment_with(segments, address, bytes);
    return segment ? data + segment->file_offset + (address - segment->virtual_address) : nullptr;
}

// Whether a Thumb instruction can't run elsewhere: it uses its own address,
// goes somewhere, or is not one the ARM926 has.
bool stays(std::uint16_t op) {
    if (op >= 0xD000) return true;               // branches, svc, bl
    if ((op & 0xF800) == 0x4800) return true;    // ldr rd, [pc, ...]
    if ((op & 0xF800) == 0xA000) return true;    // add rd, pc, ...
    if ((op & 0xFF00) == 0x4700) return true;    // bx, blx
    if ((op & 0xFC00) == 0x4400) return ((op >> 3) & 15) == 15 || ((op & 7) | ((op >> 4) & 8)) == 15;
    if ((op & 0xF000) == 0xB000) {
        // Of these only a change of the stack's address, push, and a pop that
        // doesn't return.
        return (op & 0xFF00) != 0xB000 && (op & 0xFE00) != 0xB400 && (op & 0xFF00) != 0xBC00;
    }
    return false;
}

// Goes over the loaded code once for both places. What goes into the middle of
// the moved instructions would land in the way out instead.
void find_references(const std::uint8_t* data, const std::vector<IosSegment>& segments, IosDiscPlace& place) {
    std::uint32_t into = 0;
    const auto goes_to = [&](std::uint32_t target) {
        if (target > place.address && target < place.address + kMovedBytes) ++into;
    };
    for (const IosSegment& segment : segments) {
        if (segment.type != kIosSegmentLoaded) continue;
        const std::uint8_t* const bytes = data + segment.file_offset;
        for (std::uint32_t at = 0; at + 4 <= segment.file_size; at += 4) {
            const std::uint32_t word = be32(bytes + at);
            if (word == (place.address | 1u)) ++place.pointers;
        }
        for (std::uint32_t at = 0; at + 2 <= segment.file_size; at += 2) {
            const std::uint32_t op = be16(bytes + at);
            const std::uint32_t pc = segment.virtual_address + at + 4;
            if ((op & 0xF800) == 0xE000) {
                goes_to(pc + ((op & 0x7FF) ^ 0x400) * 2 - 0x800);
            } else if ((op & 0xF000) == 0xD000 && (op & 0x0E00) != 0x0E00) {
                goes_to(pc + ((op & 0xFF) ^ 0x80) * 2 - 0x100);
            } else if ((op & 0xF800) == 0xF000 && at + 4 <= segment.file_size) {
                const std::uint32_t low = be16(bytes + at + 2);
                if ((low & 0xF800) != 0xF800) continue;
                const std::uint32_t high = (op & 0x7FF) ^ 0x400;
                const std::uint32_t target = pc + (high << 12) - 0x400000 + (low & 0x7FF) * 2;
                if (target == place.address) ++place.calls;
                goes_to(target);
            }
        }
    }
    if (place.problem.empty() && into != 0)
        place.problem = std::to_string(into) + " other places go into the middle of its start";
}

// Every known build's word, for the text about an unknown one.
std::string known_marks() {
    std::string out;
    for (const Build& build : kBuilds) out += (out.empty() ? "" : " or ") + hex(build.mark) + " of " + build.name;
    return out;
}

// Whether one loaded piece has all of it, in the file or only in memory.
bool has_memory(const std::vector<IosSegment>& segments, std::uint32_t address, std::uint32_t bytes) {
    for (const IosSegment& segment : segments) {
        if (segment.type == kIosSegmentLoaded && address >= segment.virtual_address && segment.memory_size >= bytes &&
            address - segment.virtual_address <= segment.memory_size - bytes)
            return true;
    }
    return false;
}

void read_place(const std::uint8_t* data, const std::vector<IosSegment>& segments, std::uint32_t address,
                IosDiscPlace& place) {
    place = IosDiscPlace{};
    place.address = address;
    const std::uint8_t* const bytes = bytes_at(data, segments, address, kMovedBytes);
    if (bytes == nullptr) {
        place.problem = "the program has nothing there";
        return;
    }
    for (std::uint32_t i = 0; i < kMovedWords; ++i) place.words[i] = be32(bytes + i * 4);
    place.problem = moved_thumb_problem(place.words);
    find_references(data, segments, place);
}

// Whether the two places that differ between the builds can be where the module's
// own build has them.
std::string check_build(const std::uint8_t* data, IosDiscModule& module) {
    if (module.build == nullptr) return "its build is not known";
    IosDiscPlace& read_hash = module.read_hash;
    read_hash.address = module.build->read_hash_at;
    find_references(data, module.segments, read_hash);
    read_hash.problem.clear();  // nothing of it is moved, so what goes into it is no matter
    const std::uint8_t* const start = bytes_at(data, module.segments, read_hash.address, 4);
    // push {..., lr}
    if (start == nullptr || (be16(start) & 0xFF00) != 0xB500) {
        read_hash.problem = "no routine starts there";
        return "what reads a disc's hash is not where it should be";
    }
    // Another routine than the one meant can start there too, but the program uses this one.
    if (read_hash.calls == 0 && read_hash.pointers == 0) {
        read_hash.problem = "nothing in the program goes there";
        return "nothing in it uses what should read a disc's hash";
    }
    if (!has_memory(module.segments, module.build->read_control_at, 2))
        return "it has no memory where it should keep what it knows of the disc";
    return "";
}

}  // namespace

const Build* ios_disc::find_build(std::uint32_t mark) {
    for (const Build& build : kBuilds)
        if (build.mark == mark) return &build;
    return nullptr;
}

std::string moved_thumb_problem(const std::uint32_t (&words)[kMovedWords]) {
    for (std::uint32_t i = 0; i < kMovedWords * 2; ++i) {
        const std::uint16_t op = static_cast<std::uint16_t>(i % 2 == 0 ? words[i / 2] >> 16 : words[i / 2]);
        // push {..., lr}
        if (i == 0 && (op & 0xFF00) != 0xB500) return "it does not start as a routine does";
        if (stays(op)) return "its instruction " + std::to_string(i + 1) + " can't run elsewhere";
    }
    return "";
}

bool is_ios_disc_module(const std::uint8_t* data, std::size_t size) {
    std::vector<IosSegment> segments;
    std::string ignored;
    return is_ios_module(data, size) && parse_ios_module(data, size, segments, ignored) &&
           segment_with(segments, kAddress, 4) != nullptr;
}

bool read_ios_disc_module(const std::uint8_t* data, std::size_t size, IosDiscModule& out, std::string& error) {
    out = IosDiscModule{};
    if (!parse_ios_module(data, size, out.segments, error)) return false;
    out.entry = be32(data + 24);
    if (const std::uint8_t* const mark = bytes_at(data, out.segments, kMarkAt, 4)) out.mark = be32(mark);
    out.build = find_build(out.mark);
    for (const IosSegment& segment : out.segments) {
        if (segment.type != kTypeNotes || segment.file_size < kNotesHeaderBytes + kProcessBytes) continue;
        out.processes = (segment.file_size - kNotesHeaderBytes) / kProcessBytes;
        const std::uint8_t* const process = data + segment.file_offset + kNotesHeaderBytes;
        out.process = be32(process + 4);
        out.priority = be32(process + 20);
        out.stack_bytes = be32(process + 28);
    }
    read_place(data, out.segments, kIoctlAt, out.ioctl);
    read_place(data, out.segments, kCommandAt, out.command);
    for (const IosSegment& segment : out.segments) {
        if (segment.type != kIosSegmentLoaded || segment.memory_size == 0) continue;
        const std::uint32_t end = segment.virtual_address + segment.memory_size;
        if (out.memory_to == 0 || segment.virtual_address < out.memory_from) out.memory_from = segment.virtual_address;
        out.memory_to = std::max(out.memory_to, end);
    }
    out.image_problem = check_build(data, out);
    error.clear();
    return true;
}

std::string ios_disc_problem(const IosDiscModule& module) {
    if (module.segments.empty()) return "RiftWii finds no disc drive program among its files";
    if (module.build == nullptr || module.build->mark != module.mark)
        return "it is another build than those RiftWii knows (" + hex(module.mark) + ", not " + known_marks() + ")";
    if (!module.ioctl.problem.empty()) return "what answers its requests: " + module.ioctl.problem;
    if (!module.command.problem.empty()) return "what commands the drive: " + module.command.problem;
    if (!module.image_problem.empty())
        return std::string("it has the word of ") + module.build->name + ", but " + module.image_problem;
    return "";
}

}  // namespace riftwii
