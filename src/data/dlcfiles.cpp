// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/dlcfiles.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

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

std::string dlc_content_file_name(std::uint16_t index, std::uint32_t id) {
    char name[16];
    if (index <= 999) {
        std::snprintf(name, sizeof name, "%03u.bin", static_cast<unsigned>(index));
    } else {
        std::snprintf(name, sizeof name, "%08x.app", static_cast<unsigned>(id));
    }
    return name;
}

namespace {

constexpr std::size_t kTmdHeaderBytes = 0x1E4;  // an RSA-2048 TMD up to its first record
constexpr std::size_t kTmdRecordBytes = 36;
constexpr std::size_t kMaxMergedContents = 512;

std::uint32_t read_be(const std::vector<std::uint8_t>& bytes, std::size_t at, unsigned count) {
    std::uint32_t value = 0;
    for (unsigned i = 0; i < count; ++i) value = (value << 8) | bytes[at + i];
    return value;
}

// The TMD's record count, or false when its bytes don't hold them.
bool tmd_count(const std::vector<std::uint8_t>& tmd, std::size_t& count) {
    if (tmd.size() < kTmdHeaderBytes || read_be(tmd, 0, 4) != 0x10001) return false;
    count = read_be(tmd, 0x1DE, 2);
    return tmd.size() >= kTmdHeaderBytes + count * kTmdRecordBytes;
}

std::uint16_t record_index(const std::vector<std::uint8_t>& tmd, std::size_t record) {
    return static_cast<std::uint16_t>(read_be(tmd, kTmdHeaderBytes + record * kTmdRecordBytes + 4, 2));
}

}  // namespace

bool merge_dlc_tmds(const std::vector<std::uint8_t>& installed, const std::vector<std::uint8_t>& incoming,
                    std::vector<std::uint8_t>& out, std::string& error) {
    std::size_t installed_count = 0;
    std::size_t incoming_count = 0;
    if (!tmd_count(installed, installed_count) || !tmd_count(incoming, incoming_count)) {
        error = "the installed title.tmd or the WAD's TMD is damaged";
        return false;
    }
    if (std::memcmp(installed.data() + 0x18C, incoming.data() + 0x18C, 8) != 0) {
        error = "the folder already holds another title's content (the SD card ignores upper and lower case, so the "
                "two can't share it)";
        return false;
    }
    const std::uint32_t installed_version = read_be(installed, 0x1DC, 2);
    const std::uint32_t incoming_version = read_be(incoming, 0x1DC, 2);
    const bool incoming_is_base = incoming_version != installed_version ? incoming_version > installed_version
                                                                        : incoming_count >= installed_count;
    const std::vector<std::uint8_t>& base = incoming_is_base ? incoming : installed;
    const std::vector<std::uint8_t>& other = incoming_is_base ? installed : incoming;
    const std::size_t base_count = incoming_is_base ? incoming_count : installed_count;
    const std::size_t other_count = incoming_is_base ? installed_count : incoming_count;

    // Every record, the base's first: (index, where its bytes are).
    std::vector<std::pair<std::uint16_t, const std::uint8_t*>> records;
    for (std::size_t i = 0; i < base_count; ++i)
        records.push_back({record_index(base, i), base.data() + kTmdHeaderBytes + i * kTmdRecordBytes});
    bool added = false;
    for (std::size_t i = 0; i < other_count; ++i) {
        const std::uint16_t index = record_index(other, i);
        const bool known = std::any_of(records.begin(), records.end(),
            [&](const std::pair<std::uint16_t, const std::uint8_t*>& record) { return record.first == index; });
        if (known) continue;
        records.push_back({index, other.data() + kTmdHeaderBytes + i * kTmdRecordBytes});
        added = true;
    }
    if (!added) {
        out = base;
        error.clear();
        return true;
    }
    if (records.size() > kMaxMergedContents) {
        error = "together the installed content and this WAD list more than 512 contents";
        return false;
    }
    std::stable_sort(records.begin(), records.end(),
        [](const std::pair<std::uint16_t, const std::uint8_t*>& a, const std::pair<std::uint16_t, const std::uint8_t*>& b) {
            return a.first < b.first;
        });
    std::vector<std::uint8_t> merged(base.begin(), base.begin() + kTmdHeaderBytes);
    merged[0x1DE] = static_cast<std::uint8_t>(records.size() >> 8);
    merged[0x1DF] = static_cast<std::uint8_t>(records.size());
    for (const auto& record : records) merged.insert(merged.end(), record.second, record.second + kTmdRecordBytes);
    out.swap(merged);
    error.clear();
    return true;
}

bool dlc_title_for_game(const std::string& game_id, const std::string& code) {
    if (game_id.size() < 4 || code.size() != 4) return false;
    return lower_ascii(game_id[0]) == lower_ascii(code[0]) && game_id[1] == code[1] && game_id[3] == code[3];
}

std::vector<std::string> installed_dlc_for_game(const std::string& game_id,
                                                const std::vector<InstalledDlcFolder>& folders) {
    std::vector<std::string> names;
    for (const InstalledDlcFolder& folder : folders) {
        if (!folder.is_directory || !folder.has_marker || !folder.has_tmd) continue;
        if (!dlc_title_for_game(game_id, folder.name)) continue;
        names.push_back(folder.name);
    }
    std::sort(names.begin(), names.end());
    return names;
}

InstalledDlcUse choose_installed_dlc_use(bool installed, const std::string& pack_dlc_dir, bool d2x_keeps_card) {
    if (!installed) return InstalledDlcUse::None;
    // A pack's <dlc> is what the player picked for this launch: it wins.
    if (!pack_dlc_dir.empty()) return InstalledDlcUse::PackWins;
    if (d2x_keeps_card) return InstalledDlcUse::CardTaken;
    return InstalledDlcUse::Served;
}

}  // namespace riftwii
