// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/dlcfiles.hpp"

namespace riftwii {
namespace {

char lower_ascii(char value) {
    if (value >= 'A' && value <= 'Z') return static_cast<char>(value + ('a' - 'A'));
    return value;
}

bool has_suffix(const std::string& name, const char* suffix) {
    if (name.size() < 4) return false;
    const std::size_t start = name.size() - 4;
    for (std::size_t i = 0; i < 4; ++i) {
        if (lower_ascii(name[start + i]) != suffix[i]) return false;
    }
    return true;
}

}  // namespace

bool parse_dlc_content_name(const std::string& name, DlcContentName& out) {
    const bool by_index = name.size() == 7 && has_suffix(name, ".bin");
    const bool by_id = name.size() == 12 && has_suffix(name, ".app");
    if (!by_index && !by_id) return false;
    const std::size_t digits = name.size() - 4;
    const std::uint32_t base = by_id ? 16u : 10u;
    std::uint32_t number = 0;
    for (std::size_t i = 0; i < digits; ++i) {
        const char digit = lower_ascii(name[i]);
        std::uint32_t value;
        if (digit >= '0' && digit <= '9') {
            value = static_cast<std::uint32_t>(digit - '0');
        } else if (by_id && digit >= 'a' && digit <= 'f') {
            value = static_cast<std::uint32_t>(digit - 'a' + 10);
        } else {
            return false;
        }
        number = number * base + value;
    }
    out.by_id = by_id;
    out.number = number;
    return true;
}

std::size_t dlc_content_record(const DlcContentName& name, const std::vector<DlcContentRecord>& records) {
    for (std::size_t i = 0; i < records.size(); ++i) {
        const std::uint32_t number = name.by_id ? records[i].id : records[i].index;
        if (number == name.number) return i;
    }
    return kDlcNoRecord;
}

DlcContentChoice choose_dlc_content(const std::vector<Fat32Entry>& files, const DlcContentRecord& record) {
    const Fat32Entry* indexed = nullptr;
    const Fat32Entry* identified = nullptr;
    for (const Fat32Entry& file : files) {
        DlcContentName name;
        if (file.is_directory || !parse_dlc_content_name(file.name, name)) continue;
        if (name.by_id && name.number == record.id) identified = &file;
        if (!name.by_id && name.number == record.index) indexed = &file;
    }
    DlcContentChoice choice;
    choice.file = indexed != nullptr ? indexed : identified;
    if (indexed != nullptr) choice.alternate = identified;
    return choice;
}

bool choose_dlc_tmd(const std::vector<Fat32Entry>& files, const Fat32Entry*& out, std::string& error) {
    out = nullptr;
    error.clear();
    std::size_t count = 0;
    std::string names;
    for (const Fat32Entry& file : files) {
        if (file.is_directory || !has_suffix(file.name, ".tmd")) continue;
        if (file.name.size() == 9) {
            bool title = true;
            const char* expected = "title";
            for (std::size_t i = 0; i < 5; ++i) {
                if (lower_ascii(file.name[i]) != expected[i]) title = false;
            }
            if (title) {
                out = &file;
                return true;
            }
        }
        ++count;
        out = &file;
        if (!names.empty()) names += ", ";
        names += file.name;
    }
    if (count == 1) return true;
    out = nullptr;
    if (count == 0) {
        error = "has no title.tmd or other .tmd file to list its contents";
    } else {
        error = "holds several title metadata files (" + names + "): name the one to use title.tmd";
    }
    return false;
}

}  // namespace riftwii
