// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// CTGP-R's update container and rebuild stream (riftwii/ctgpupdate.hpp), with
// synthetic data built to the format the channel's own code reads.
#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <utility>
#include <iostream>
#include <list>
#include <map>
#include <string>
#include <vector>

#include "riftwii/ctgppackwrite.hpp"
#include "riftwii/ctgpupdate.hpp"
#include "riftwii/ctgpupdater.hpp"
#include "riftwii/ctgpyaz0.hpp"
#include "riftwii/sha1.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

namespace {

// Scratch files go in a folder this run created itself, so a file left by
// an interrupted run can't make a check pass or fail, and the clean-up at
// the end removes only what this run made. A name already taken (a leftover
// whose PID came round again) is skipped; any other failure stops the test.
std::string scratch_path(const char* name) {
    static const std::filesystem::path folder = [] {
        std::error_code ec;
        auto base = std::filesystem::temp_directory_path(ec);
        if (ec) base = ".";
        for (int attempt = 0; attempt < 1000; ++attempt) {
            auto dir = base / ("ctgpupdate_test_" + std::to_string(::getpid()) + "_" + std::to_string(attempt));
            ec.clear();
            if (std::filesystem::create_directory(dir, ec)) return dir;
            if (ec && ec != std::errc::file_exists) break;
            // create_directory gives false with no error for an existing
            // folder: someone else's, so try the next name.
        }
        std::cerr << "ctgpupdate: could not create a scratch folder" << std::endl;
        std::exit(1);
    }();
    return (folder / name).string();
}

// True only when the file is known to be gone: an error looking counts as
// still there.
bool scratch_gone(const std::string& path) {
    std::error_code ec;
    const bool there = std::filesystem::exists(path, ec);
    return !ec && !there;
}

void put32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(std::uint8_t(value >> 24));
    out.push_back(std::uint8_t(value >> 16));
    out.push_back(std::uint8_t(value >> 8));
    out.push_back(std::uint8_t(value));
}

void put_name(std::vector<std::uint8_t>& out, const char* name) {
    std::uint8_t field[8] = {};
    std::memcpy(field, name, std::min<std::size_t>(std::strlen(name), 8));
    out.insert(out.end(), field, field + 8);
}

std::vector<std::uint8_t> bytes(const std::string& text) {
    return std::vector<std::uint8_t>(text.begin(), text.end());
}

class MemoryBase : public CtgpBaseSource {
public:
    explicit MemoryBase(std::string data) : data_(std::move(data)) {}
    std::uint32_t size() const override { return std::uint32_t(data_.size()); }
    bool read(std::uint32_t offset, std::uint8_t* out, std::size_t length) const override {
        if (std::uint64_t(offset) + length > data_.size()) {
            return false;
        }
        std::memcpy(out, data_.data() + offset, length);
        return true;
    }

private:
    std::string data_;
};

// A base file the card will not give: right size, every read fails.
class UnreadableBase : public CtgpBaseSource {
public:
    std::uint32_t size() const override { return 7; }
    bool read(std::uint32_t, std::uint8_t*, std::size_t) const override { return false; }
};

bool collect(void* user, const std::uint8_t* data, std::size_t length) {
    auto* out = static_cast<std::vector<std::uint8_t>*>(user);
    out->insert(out->end(), data, data + length);
    return true;
}

// A DIF0 whose one entry rebuilds from a single base file.
std::vector<std::uint8_t> make_section(std::uint32_t unpacked, const std::vector<std::uint8_t>& stream,
                                       const std::string& path, const std::string& component = "CTGPR") {
    const std::uint32_t header = 0x30;
    const std::uint32_t path_table = header + std::uint32_t(stream.size());
    const std::uint32_t total = path_table + std::uint32_t(path.size()) + 1;
    std::vector<std::uint8_t> out;
    out.insert(out.end(), {'D', 'I', 'F', '0'});
    put32(out, total);
    put32(out, 0);
    put32(out, path_table);
    put32(out, header);
    put32(out, 0x00020001u);
    put32(out, unpacked);
    put32(out, 1);
    put_name(out, component.c_str());
    put32(out, path_table);
    put32(out, 1);
    out.insert(out.end(), stream.begin(), stream.end());
    out.insert(out.end(), path.begin(), path.end());
    out.push_back(0);
    return out;
}

// A DIF0 with the given flags word and base entries (component, entry
// flags); every entry names the section's own path, as CTGP-R's do when a
// file is rebuilt from its old self.
std::vector<std::uint8_t> make_section_flags(std::uint32_t unpacked, const std::vector<std::uint8_t>& stream,
                                             const std::string& path, std::uint32_t flags,
                                             const std::vector<std::pair<std::string, std::uint32_t>>& bases,
                                             const std::string& base_path = std::string()) {
    const std::uint32_t header = 0x20 + 16 * std::uint32_t(bases.size());
    const std::uint32_t path_table = header + std::uint32_t(stream.size());
    const std::uint32_t base_table = path_table + std::uint32_t(path.size()) + 1;
    const std::uint32_t total = base_table + (base_path.empty() ? 0 : std::uint32_t(base_path.size()) + 1);
    std::vector<std::uint8_t> out;
    out.insert(out.end(), {'D', 'I', 'F', '0'});
    put32(out, total);
    put32(out, 0);
    put32(out, path_table);
    put32(out, header);
    put32(out, flags);
    put32(out, unpacked);
    put32(out, std::uint32_t(bases.size()));
    for (const auto& base : bases) {
        put_name(out, base.first.c_str());
        put32(out, base_path.empty() ? path_table : base_table);
        put32(out, base.second);
    }
    out.insert(out.end(), stream.begin(), stream.end());
    out.insert(out.end(), path.begin(), path.end());
    out.push_back(0);
    if (!base_path.empty()) {
        out.insert(out.end(), base_path.begin(), base_path.end());
        out.push_back(0);
    }
    return out;
}

// A target over an in-memory pack of files, storing as it goes: a later
// section's base is what an earlier one stored.
class MapTarget : public CtgpUpdateTarget {
public:
    bool load_base(const std::string&, const std::string& path, bool, std::unique_ptr<CtgpBaseSource>& out,
                   const CtgpProgress&, CtgpUpdateFailure&, std::string& error) override {
        auto it = files.find(path);
        if (it == files.end()) {
            error = "no " + path;
            return false;
        }
        texts.push_back(std::string(it->second.begin(), it->second.end()));
        out = std::make_unique<MemoryBase>(texts.back());
        return true;
    }
    bool check_file(const std::string&, bool, const std::array<std::uint8_t, 20>&, std::string&) override {
        return true;
    }
    bool store_file(const std::string& path, const CtgpPieces& packed, const CtgpProgress&, std::string&) override {
        std::vector<std::uint8_t>& f = files[path];
        f.assign(packed.size(), 0);
        return packed.read(0, f.data(), f.size());
    }
    std::map<std::string, std::vector<std::uint8_t>> files;
    std::list<std::string> texts;
};

std::uint32_t be32_at(const std::vector<std::uint8_t>& d, std::size_t at) {
    return (std::uint32_t(d[at]) << 24) | (std::uint32_t(d[at + 1]) << 16) | (std::uint32_t(d[at + 2]) << 8) | d[at + 3];
}

// A DIA0 holding `sections` one after another. `listed` (when not 0) is the
// count its table claims, for a table that leaves sections out; the header's
// unpacked size is always the sum of all the sections'.
std::vector<std::uint8_t> make_dia(const std::vector<std::vector<std::uint8_t>>& sections, std::uint32_t listed = 0,
                                   const char* component = "CTGPR") {
    const std::uint32_t count = listed != 0 ? listed : std::uint32_t(sections.size());
    const std::uint32_t base_offset = 0x64;
    const std::uint32_t table_offset = base_offset + 16;
    const std::uint32_t first_section = table_offset + 8 * std::uint32_t(sections.size());
    std::uint32_t total = first_section;
    std::uint32_t unpacked = 0;
    for (const auto& section : sections) {
        total += std::uint32_t(section.size());
        unpacked += be32_at(section, 0x18);
    }
    std::vector<std::uint8_t> out;
    out.insert(out.end(), {'D', 'I', 'A', '0'});
    put32(out, total);
    put32(out, 0);
    put32(out, 0);
    put_name(out, component);
    put32(out, 0x01031193u);
    put32(out, unpacked);
    put32(out, 0);  // signature length
    while (out.size() < 0x54) {
        out.push_back(0);
    }
    put32(out, 1);            // base records
    put32(out, base_offset);
    put32(out, count);        // sections
    put32(out, table_offset);
    put_name(out, component);
    put32(out, 0x01031192u);
    put32(out, 0);
    std::uint32_t at = first_section;
    for (const auto& section : sections) {
        put32(out, at);
        put32(out, std::uint32_t(section.size()));
        at += std::uint32_t(section.size());
    }
    for (const auto& section : sections) out.insert(out.end(), section.begin(), section.end());
    return out;
}

std::vector<std::uint8_t> make_dia(const std::vector<std::uint8_t>& section) {
    return make_dia(std::vector<std::vector<std::uint8_t>>{section});
}

void test_yaz0_round_trip() {
    std::string text;
    for (int i = 0; i < 400; ++i) {
        text.push_back(char('A' + (i % 7)));
        if (i % 23 == 0) {
            text += "the quick brown fox";
        }
    }
    const auto input = bytes(text);
    std::vector<std::uint8_t> packed;
    std::string error;
    EXPECT_TRUE(ctgp_yaz0_encode_exact(input.data(), input.size(), packed, error));
    std::vector<std::uint8_t> unpacked;
    EXPECT_TRUE(ctgp_yaz0_decode_nintendo(packed.data(), packed.size(), unpacked, error));
    EXPECT_TRUE(unpacked == input);
}

void test_dia_parse() {
    const std::vector<std::uint8_t> stream = {0x40, 'h', 'e', 'l', 'l', 'o'};
    const auto section = make_section(5, stream, "NEW.SZS");
    const auto dia = make_dia(section);
    CtgpDia parsed;
    std::string error;
    EXPECT_TRUE(ctgp_dia_parse(dia.data(), dia.size(), parsed, error));
    EXPECT_EQ(parsed.component, std::string("CTGPR"));
    EXPECT_EQ(parsed.version, 0x01031193u);
    EXPECT_EQ(parsed.bases.size(), std::size_t(1));
    EXPECT_EQ(parsed.sections.size(), std::size_t(1));
    // Stop here rather than index a list the parser left short.
    if (parsed.bases.size() != 1 || parsed.sections.size() != 1) return;
    EXPECT_EQ(parsed.bases[0].component, std::string("CTGPR"));
    EXPECT_EQ(parsed.bases[0].version, 0x01031192u);
    EXPECT_EQ(parsed.sections[0].offset, 0x7Cu);
    EXPECT_EQ(parsed.sections[0].size, std::uint32_t(section.size()));
    // A truncated download is refused.
    CtgpDia again;
    EXPECT_TRUE(!ctgp_dia_parse(dia.data(), dia.size() - 1, again, error));

    // Two files, and a table whose count says one: the length and the first
    // section still check out, but the second file's bytes are left over, so
    // the update is refused rather than installed with a file missing.
    const auto second = make_section(5, stream, "TWO.SZS");
    const auto both = make_dia({section, second});
    EXPECT_TRUE(ctgp_dia_parse(both.data(), both.size(), again, error));
    EXPECT_EQ(again.sections.size(), std::size_t(2));
    const auto short_table = make_dia({section, second}, 1);
    EXPECT_TRUE(!ctgp_dia_parse(short_table.data(), short_table.size(), again, error));
    // Sections that overlap or leave a gap are refused too.
    // The second section starts one byte late and is one byte shorter, so it
    // still ends at the file's last byte: only the gap before it is wrong.
    auto gap = both;
    const auto set32 = [](std::vector<std::uint8_t>& v, std::size_t at, std::uint32_t value) {
        v[at] = std::uint8_t(value >> 24);
        v[at + 1] = std::uint8_t(value >> 16);
        v[at + 2] = std::uint8_t(value >> 8);
        v[at + 3] = std::uint8_t(value);
    };
    const std::size_t second_entry = 0x74 + 8;
    set32(gap, second_entry, be32_at(gap, second_entry) + 1);
    set32(gap, second_entry + 4, be32_at(gap, second_entry + 4) - 1);
    EXPECT_TRUE(!ctgp_dia_parse(gap.data(), gap.size(), again, error));
    EXPECT_TRUE(error.find("follow") != std::string::npos);
}

void test_apply() {
    // hello + seven bytes of base + five repeats of the last base byte (a
    // window copy with no distance set repeats the previous byte).
    std::vector<std::uint8_t> stream = {0x40, 'h', 'e', 'l', 'l', 'o',
                                        0x14, 1,
                                        0x33};
    const auto section = make_section(17, stream, "NEW.SZS");
    CtgpDif dif;
    std::string error;
    EXPECT_TRUE(ctgp_dif_parse(section.data(), section.size(), dif, error));
    EXPECT_EQ(dif.unpacked_size, 17u);
    EXPECT_EQ(dif.entries.size(), std::size_t(1));
    if (dif.entries.size() != 1) return;
    EXPECT_EQ(ctgp_dif_path(section.data(), section.size(), dif.path_table), std::string("NEW.SZS"));
    EXPECT_EQ(ctgp_dif_path(section.data(), section.size(), dif.entries[0].path_offset), std::string("NEW.SZS"));

    MemoryBase base("ABCDEFG");
    std::vector<const CtgpBaseSource*> bases = {&base};
    std::vector<std::uint8_t> output;
    EXPECT_TRUE(ctgp_dif_apply(section.data(), section.size(), dif, bases, collect, &output, error));
    EXPECT_EQ(output, bytes("helloABCDEFGGGGGG"));
}

void test_apply_distance() {
    // A window copy reads from the distance + 1 bytes back, and the distance
    // lasts for one copy: "abc", distance 2 then copy 3 gives "abc" again;
    // the next copy, with no distance, repeats the last byte; a literal also
    // clears it.
    std::vector<std::uint8_t> stream = {0x20, 'a', 'b', 'c',
                                        0x18, 0x13,          // distance 2, copy 3: abc
                                        0x13,                // copy 3 of the last byte: ccc
                                        0x28, 0x00, 'q',     // distance 3, then a literal clears it
                                        0x13};               // qqq
    const std::uint32_t size = 3 + 3 + 3 + 1 + 3;
    auto section = make_section(size, stream, "NEW.SZS");
    CtgpDif dif;
    std::string error;
    EXPECT_TRUE(ctgp_dif_parse(section.data(), section.size(), dif, error));
    MemoryBase base("unused");
    std::vector<const CtgpBaseSource*> bases = {&base};
    std::vector<std::uint8_t> output;
    EXPECT_TRUE(ctgp_dif_apply(section.data(), section.size(), dif, bases, collect, &output, error));
    EXPECT_EQ(output, bytes("abcabccccqqqq"));

    // A distance that reaches before the start is refused.
    stream = {0x00, 'a', 0x18, 0x13};
    section = make_section(4, stream, "NEW.SZS");
    EXPECT_TRUE(ctgp_dif_parse(section.data(), section.size(), dif, error));
    output.clear();
    EXPECT_TRUE(!ctgp_dif_apply(section.data(), section.size(), dif, bases, collect, &output, error));

    // A four-byte literal length whose bias carries past 32 bits (FEFEFEEF +
    // 1010111 = 2^32) is refused as given, not taken as a wrapped length of 0.
    stream = {0x31, 0xFE, 0xFE, 0xFE, 0xEF, 0x40, 'h', 'e', 'l', 'l', 'o'};
    section = make_section(5, stream, "NEW.SZS");
    EXPECT_TRUE(ctgp_dif_parse(section.data(), section.size(), dif, error));
    output.clear();
    EXPECT_TRUE(!ctgp_dif_apply(section.data(), section.size(), dif, bases, collect, &output, error));
}

void test_apply_full_window() {
    // A copy may reach back exactly the window's size (8192 bytes; distance
    // 8191, set with the 0xA form), but not one byte further.
    std::vector<std::uint8_t> stream = {0x11, 0x1E, 0xEF};  // a literal of 0x111 + 0x1EEF = 8192 bytes
    for (std::uint32_t i = 0; i < kCtgpUpdateWindowBytes; ++i) stream.push_back(std::uint8_t(i * 7 + 3));
    const std::size_t literal_end = stream.size();
    stream.insert(stream.end(), {0x0A, 0x1E, 0xFE, 0x23});  // distance 0x101 + 0x1EFE = 8191, copy 4
    auto section = make_section(kCtgpUpdateWindowBytes + 4, stream, "NEW.SZS");
    CtgpDif dif;
    std::string error;
    EXPECT_TRUE(ctgp_dif_parse(section.data(), section.size(), dif, error));
    MemoryBase base("unused");
    std::vector<const CtgpBaseSource*> bases = {&base};
    std::vector<std::uint8_t> output;
    EXPECT_TRUE(ctgp_dif_apply(section.data(), section.size(), dif, bases, collect, &output, error));
    EXPECT_EQ(output.size(), std::size_t(kCtgpUpdateWindowBytes + 4));
    if (output.size() == kCtgpUpdateWindowBytes + 4) {
        EXPECT_TRUE(std::equal(output.begin(), output.begin() + 4, output.begin() + kCtgpUpdateWindowBytes));
    }

    // Distance 8192: one byte past the window. One more byte of history goes
    // first, so the copy is refused by the window's size alone, not by
    // reaching before the start.
    stream.insert(stream.begin() + std::ptrdiff_t(literal_end), {0x00, 0x5A});  // a 1-byte literal
    stream[literal_end + 2 + 2] = 0xFF;
    section = make_section(kCtgpUpdateWindowBytes + 1 + 4, stream, "NEW.SZS");
    EXPECT_TRUE(ctgp_dif_parse(section.data(), section.size(), dif, error));
    output.clear();
    EXPECT_TRUE(!ctgp_dif_apply(section.data(), section.size(), dif, bases, collect, &output, error));
}

// A two-file DIA0 for the signature tests, signed (by sign_test_dia) with a
// throwaway DSA test key: CTGP-R's own key can only check, never sign.
std::vector<std::uint8_t> signed_test_dia_unsigned() {
    const std::vector<std::uint8_t> stream = {0x40, 'h', 'e', 'l', 'l', 'o'};
    return make_dia({make_section(5, stream, "NEW.SZS"), make_section(5, stream, "TWO.SZS")});
}

std::vector<std::uint8_t> from_hex(const char* text) {
    std::vector<std::uint8_t> out;
    for (; text[0] && text[1]; text += 2) {
        auto nibble = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
        out.push_back(std::uint8_t(nibble(text[0]) * 16 + nibble(text[1])));
    }
    return out;
}

// The throwaway test key's public half (p, q, g, y) and its signature of
// signed_test_dia_unsigned(), made once off-line for this test.
const char* const kTestDsaP =
        "801256947dfccd8ff8147518fd464cf127cb4932af3e0a7d6a810574adadc4c8"
        "ea97f69a4d2a6b77d134f32db2e4101a3fbec2d27507aabd342a51ceb6560107";
const char* const kTestDsaQ = "9b53fa398b9f3e4d3ff352b16b6c6df7268ce515";
const char* const kTestDsaG =
        "5b6a18977e127b870fab45bec39e8df659f1c212b2f9ad5c32e9e6f24eabb7d5"
        "d454f24fb029e78c4a96fce217a6f8f351e742a78ff53f2bf7cbd46e1296a7c4";
const char* const kTestDsaY =
        "21f92ddc1dd7f75d9229d5cb540591bf9a9e813fa53a991753e489589b379de2"
        "4891ba55c7cda314944aed1ec019760f1aafcedd1429b9fa86f7664e8ae08f25";
const char* const kTestDiaSignature =
        "302c0214768a3b024fababfce9bde832020560704baf9ec0021401c9efcfcc37"
        "962239fee2e667d38695ab4ec32c";

void test_dia_signature() {
    CtgpDsaKey key{};
    const auto p = from_hex(kTestDsaP), q = from_hex(kTestDsaQ), g = from_hex(kTestDsaG), y = from_hex(kTestDsaY);
    std::memcpy(key.p, p.data(), 64);
    std::memcpy(key.q, q.data(), 20);
    std::memcpy(key.g, g.data(), 64);
    std::memcpy(key.y, y.data(), 64);
    const auto signature = from_hex(kTestDiaSignature);
    auto dia = signed_test_dia_unsigned();
    dia[0x23] = std::uint8_t(signature.size());
    std::copy(signature.begin(), signature.end(), dia.begin() + 0x24);
    auto verify = [&](const std::vector<std::uint8_t>& file, const CtgpDsaKey& with) {
        std::string error;
        const CtgpUpdateRead read = [&file](std::uint64_t offset, std::uint8_t* out, std::size_t length) {
            if (offset + length > file.size()) return false;
            std::memcpy(out, file.data() + offset, length);
            return true;
        };
        return ctgp_dia_verify_signature(read, file.size(), with, nullptr, error);
    };
    EXPECT_TRUE(verify(dia, key));
    // Another key (CTGP-R's own) does not vouch for it.
    EXPECT_TRUE(!verify(dia, ctgp_signing_key()));

    // The change review found the table checks alone let through: the table
    // moved up and cut to one entry, that section stretched over the rest of
    // the file, and its own size field to match. The tables still tile the
    // file and the first file still checks out, so it parses; the signature
    // is what refuses it.
    auto tampered = dia;
    const std::uint32_t total = std::uint32_t(tampered.size());
    auto set32 = [&](std::size_t at, std::uint32_t value) {
        tampered[at] = std::uint8_t(value >> 24); tampered[at + 1] = std::uint8_t(value >> 16);
        tampered[at + 2] = std::uint8_t(value >> 8); tampered[at + 3] = std::uint8_t(value);
    };
    set32(0x5C, 1);                    // one section
    set32(0x60, 0x7C);                 // the table, moved up to end where the first section starts
    set32(0x7C, 0x84);                 // that section's offset
    set32(0x80, total - 0x84);         // stretched to the end of the file
    set32(0x84 + 4, total - 0x84);     // and its DIF0 size field to match
    CtgpDia parsed;
    std::string error;
    EXPECT_TRUE(ctgp_dia_parse(tampered.data(), tampered.size(), parsed, error));
    EXPECT_EQ(parsed.sections.size(), std::size_t(1));
    EXPECT_TRUE(!verify(tampered, key));

    // The other change review found: the second file left out, its table
    // entry dropped, the rest moved up and every size fixed to match. The
    // shortened file is a well-formed one-file update (it parses), but it is
    // not what CTGP-R signed.
    const std::vector<std::uint8_t> stream = {0x40, 'h', 'e', 'l', 'l', 'o'};
    auto compacted = make_dia({make_section(5, stream, "NEW.SZS")});
    compacted[0x23] = std::uint8_t(signature.size());
    std::copy(signature.begin(), signature.end(), compacted.begin() + 0x24);
    EXPECT_TRUE(ctgp_dia_parse(compacted.data(), compacted.size(), parsed, error));
    EXPECT_TRUE(!verify(compacted, key));

    // Any other change is refused too: a byte of the last file, the count
    // alone, a byte added, and no signature at all.
    auto changed = dia;
    changed.back() ^= 0x01;
    EXPECT_TRUE(!verify(changed, key));
    changed = dia;
    changed[0x5F] = 1;
    EXPECT_TRUE(!verify(changed, key));
    changed = dia;
    changed.push_back(0);
    EXPECT_TRUE(!verify(changed, key));
    changed = dia;
    changed[0x23] = 0;
    EXPECT_TRUE(!verify(changed, key));
}

class MemoryTarget : public CtgpUpdateTarget {
public:
    bool load_base(const std::string& component, const std::string& path, bool packed,
                   std::unique_ptr<CtgpBaseSource>& out, const CtgpProgress& progress,
                   CtgpUpdateFailure& failure, std::string& error) override {
        base_packed.push_back(packed);
        if (component != "CTGPR") {
            // As the pack's target: a package it can never read.
            error = "unknown package " + component;
            failure = CtgpUpdateFailure::Unsupported;
            return false;
        }
        if (path != expected_path) {
            error = "unexpected base " + component + " " + path;
            return false;
        }
        if (fail_load) {
            error = "no room for a scratch file";  // left Temporary
            return false;
        }
        if (progress) progress(7, 7);
        if (fail_base_reads) {
            out = std::make_unique<UnreadableBase>();
        } else {
            out = std::make_unique<MemoryBase>(base_text);
        }
        return true;
    }
    bool check_file(const std::string& path, bool packed, const std::array<std::uint8_t, 20>& digest,
                    std::string& error) override {
        checked.push_back(path);
        checked_packed.push_back(packed);
        last_digest = digest;
        if (refuse) {
            error = "refused";
            return false;
        }
        return true;
    }
    bool store_file(const std::string& path, const CtgpPieces& packed, const CtgpProgress& progress,
                    std::string& error) override {
        if (progress) progress(packed.size(), packed.size());
        if (path != expected_path) {
            error = "unexpected output " + path;
            return false;
        }
        stored.assign(packed.size(), 0);
        return packed.read(0, stored.data(), stored.size());
    }
    std::vector<std::uint8_t> stored;
    std::vector<std::string> checked;
    std::vector<bool> checked_packed;
    std::vector<bool> base_packed;
    std::string expected_path = "/Race/Course/NEW.szs";
    std::string packed_scratch_path() const override { return scratch; }
    bool base_unpacked_size(const std::string&, const std::string& path, bool, std::uint32_t& size) override {
        sized.push_back(path);
        size = base_size;
        return base_size != 0;
    }
    std::uint32_t base_size = 0;  // 0: can't say (the bar weighs by sections)
    std::vector<std::string> sized;
    std::array<std::uint8_t, 20> last_digest{};
    bool refuse = false;
    bool fail_base_reads = false;
    bool fail_load = false;
    std::string base_text = "ABCDEFG";
    std::string scratch;
};

// Why an apply failed: a section whose commands are broken is the update's
// own fault (set it aside); a base file the card could not read is not.
void test_apply_failure_kind() {
    std::string error;
    auto run = [&error](const std::vector<std::uint8_t>& stream, std::uint32_t size, MemoryTarget& target,
                        CtgpUpdateFailure& failure, const std::string& component = "CTGPR",
                        const std::string& path = "/Race/Course/NEW.szs") {
        const auto dia = make_dia(make_section(size, stream, path, component));
        const CtgpUpdateRead read = [&dia](std::uint64_t offset, std::uint8_t* out, std::size_t length) {
            if (offset + length > dia.size()) return false;
            std::memcpy(out, dia.data() + offset, length);
            return true;
        };
        error.clear();
        return ctgp_update_apply(read, dia.size(), target, nullptr, CtgpUpdateFileDone(), CtgpUpdateStep(), failure,
                                 error);
    };
    const std::vector<std::uint8_t> good = {0x40, 'h', 'e', 'l', 'l', 'o', 0x14, 1, 0x33};
    CtgpUpdateFailure failure = CtgpUpdateFailure::Temporary;
    MemoryTarget fine;
    fine.base_size = 7;  // could say, but with no progress callback is never asked
    EXPECT_TRUE(run(good, 17, fine, failure));
    EXPECT_TRUE(failure == CtgpUpdateFailure::None);
    EXPECT_TRUE(fine.sized.empty());

    // A path that leaves the update's own package is the update's fault, and
    // no file is asked for or stored. Dots inside a name are just a name.
    for (const char* path : {"/../X", "/..", "/Race/../../CORE/X", "/./X"}) {
        MemoryTarget outside;
        outside.expected_path = path;
        EXPECT_TRUE(!run(good, 17, outside, failure, "CTGPR", path));
        EXPECT_TRUE(failure == CtgpUpdateFailure::BadUpdate);
        EXPECT_TRUE(outside.stored.empty() && outside.checked.empty() && outside.base_packed.empty());
    }
    MemoryTarget dotted;
    dotted.expected_path = "/Race/..NEW.szs";
    EXPECT_TRUE(run(good, 17, dotted, failure, "CTGPR", "/Race/..NEW.szs"));

    MemoryTarget broken;
    EXPECT_TRUE(!run({0x55}, 1, broken, failure));  // no such opcode
    EXPECT_TRUE(failure == CtgpUpdateFailure::BadUpdate);
    EXPECT_TRUE(broken.stored.empty());
    // A copy past the end of the base file: the (signed) commands expect a
    // longer base, so the base is damaged, and that can be put right.
    EXPECT_TRUE(!run({0x14, 200}, 207, broken, failure));
    EXPECT_TRUE(failure == CtgpUpdateFailure::Temporary);
    EXPECT_TRUE(error.find("shorter than the update expects") != std::string::npos);
    MemoryTarget damaged;  // a base that unpacks to fewer bytes than the good update reads
    damaged.base_text = "A";
    EXPECT_TRUE(!run(good, 17, damaged, failure));
    EXPECT_TRUE(failure == CtgpUpdateFailure::Temporary);
    EXPECT_TRUE(error.find("shorter than the update expects") != std::string::npos);
    EXPECT_TRUE(damaged.stored.empty());

    // A signed update asking for a package no target can read: never
    // installable here, but genuine: CTGP-R's channel installs it.
    MemoryTarget other;
    EXPECT_TRUE(!run(good, 17, other, failure, "MKWII"));
    EXPECT_TRUE(failure == CtgpUpdateFailure::Unsupported);
    // An update for another package (CORE) whose base files are all CTGPR's:
    // refused as permanent before any base file is asked for.
    {
        const auto core = make_dia({make_section(17, good, "/Race/Course/NEW.szs")}, 0, "CORE");
        CtgpDia parsed;
        std::string why;
        EXPECT_TRUE(ctgp_dia_parse(core.data(), core.size(), parsed, why));
        EXPECT_TRUE(parsed.component == "CORE" && parsed.bases.size() == 1);
        EXPECT_TRUE(!ctgp_dia_supported(parsed, why));
        EXPECT_TRUE(why.find("CORE") != std::string::npos);
        const CtgpUpdateRead read = [&core](std::uint64_t offset, std::uint8_t* out, std::size_t length) {
            if (offset + length > core.size()) return false;
            std::memcpy(out, core.data() + offset, length);
            return true;
        };
        MemoryTarget unsupported;
        unsupported.fail_load = true;  // a base asked for would show as Temporary
        failure = CtgpUpdateFailure::None;
        EXPECT_TRUE(!ctgp_update_apply(read, core.size(), unsupported, nullptr, CtgpUpdateFileDone(),
                                       CtgpUpdateStep(), failure, why));
        EXPECT_TRUE(failure == CtgpUpdateFailure::BadUpdate);
        EXPECT_TRUE(unsupported.stored.empty() && unsupported.checked.empty());
        EXPECT_TRUE(!ctgp_update_apply(core.data(), core.size(), unsupported, nullptr, why));
        // The CTGPR update with the same sections is supported.
        const auto ctgpr = make_dia({make_section(17, good, "/Race/Course/NEW.szs")});
        EXPECT_TRUE(ctgp_dia_parse(ctgpr.data(), ctgpr.size(), parsed, why) && ctgp_dia_supported(parsed, why));
    }
    // The pack's own target says the same for a package it doesn't know, and
    // asks the card for nothing first.
    {
        CtgpPackWriter pack;
        CtgpPackUpdateTarget pack_target(pack, CtgpDiscBase(), {}, scratch_path("unused-"));
        std::unique_ptr<CtgpBaseSource> base;
        CtgpUpdateFailure why = CtgpUpdateFailure::Temporary;
        std::string reason;
        EXPECT_TRUE(!pack_target.load_base("MKWII", "/x.szs", true, base, CtgpProgress(), why, reason));
        EXPECT_TRUE(why == CtgpUpdateFailure::Unsupported);
        EXPECT_TRUE(reason.find("MKWII") != std::string::npos);
        // The disc is needed and missing: that is not the update's fault.
        why = CtgpUpdateFailure::Temporary;
        EXPECT_TRUE(!pack_target.load_base("RMC", "/x.szs", true, base, CtgpProgress(), why, reason));
        EXPECT_TRUE(why == CtgpUpdateFailure::Temporary);
    }
    // A base the card could not give (no room for its scratch file): temporary.
    MemoryTarget full;
    full.fail_load = true;
    EXPECT_TRUE(!run(good, 17, full, failure));
    EXPECT_TRUE(failure == CtgpUpdateFailure::Temporary);

    MemoryTarget card;
    card.fail_base_reads = true;
    EXPECT_TRUE(!run(good, 17, card, failure));
    EXPECT_TRUE(failure == CtgpUpdateFailure::Temporary);
    EXPECT_TRUE(card.stored.empty());

    MemoryTarget strict;  // the hash list does not vouch for it: maybe a newer list will
    strict.refuse = true;
    EXPECT_TRUE(!run(good, 17, strict, failure));
    EXPECT_TRUE(failure == CtgpUpdateFailure::Temporary);
}

void test_update_apply() {
    std::vector<std::uint8_t> stream = {0x40, 'h', 'e', 'l', 'l', 'o', 0x14, 1, 0x33};
    const auto section = make_section(17, stream, "/Race/Course/NEW.szs");
    const auto dia = make_dia(section);
    MemoryTarget target;
    std::string error;
    std::vector<std::string> lines;
    EXPECT_TRUE(ctgp_update_apply(dia.data(), dia.size(), target,
                                  [&](const std::string& line) { lines.push_back(line); }, error));
    std::vector<std::uint8_t> unpacked;
    EXPECT_TRUE(ctgp_yaz0_decode_nintendo(target.stored.data(), target.stored.size(), unpacked, error));
    EXPECT_EQ(unpacked, bytes("helloABCDEFGGGGGG"));
    EXPECT_TRUE(lines.size() >= 2);
    EXPECT_EQ(target.checked.size(), std::size_t(1));
    // The digest checked is the one of the bytes stored.
    EXPECT_TRUE(target.last_digest == sha1(target.stored.data(), target.stored.size()));

    // Kept in a scratch file until it is stored: the same bytes, and the
    // file is gone afterwards.
    MemoryTarget spilled;
    spilled.scratch = scratch_path("ctgpupdate-packed.tmp");
    EXPECT_TRUE(ctgp_update_apply(dia.data(), dia.size(), spilled, [](const std::string&) {}, error));
    EXPECT_TRUE(spilled.stored == target.stored);
    EXPECT_TRUE(scratch_gone(spilled.scratch));

    // A header whose unpacked size is not the sum of its files' is refused.
    auto wrong_size = dia;
    wrong_size[0x1F] ^= 0x01;
    MemoryTarget sized;
    EXPECT_TRUE(!ctgp_update_apply(wrong_size.data(), wrong_size.size(), sized, [](const std::string&) {}, error));

    // A file the target's check refuses is never stored.
    MemoryTarget strict;
    strict.refuse = true;
    EXPECT_TRUE(!ctgp_update_apply(dia.data(), dia.size(), strict, [](const std::string&) {}, error));
    EXPECT_TRUE(strict.stored.empty());

    // The streaming path reads only the header and the section.
    std::size_t bytes_read = 0;
    target.stored.clear();
    EXPECT_TRUE(ctgp_update_apply(
        [&](std::uint64_t offset, std::uint8_t* out, std::size_t length) {
            if (offset + length > dia.size()) return false;
            std::memcpy(out, dia.data() + offset, length);
            bytes_read += length;
            return true;
        },
        dia.size(), target, [](const std::string&) {}, CtgpUpdateFileDone(), error));
    EXPECT_TRUE(bytes_read <= dia.size() + kCtgpDiaPrefixBytes);
    std::vector<std::uint8_t> streamed;
    EXPECT_TRUE(ctgp_yaz0_decode_nintendo(target.stored.data(), target.stored.size(), streamed, error));
    EXPECT_EQ(streamed, bytes("helloABCDEFGGGGGG"));

    // The bar inside the file only moves forward and ends full.
    std::vector<double> parts;
    target.stored.clear();
    EXPECT_TRUE(ctgp_update_apply(
        [&](std::uint64_t offset, std::uint8_t* out, std::size_t length) {
            if (offset + length > dia.size()) return false;
            std::memcpy(out, dia.data() + offset, length);
            return true;
        },
        dia.size(), target, [](const std::string&) {}, CtgpUpdateFileDone(),
        [&](std::size_t index, std::size_t total, const std::string& path, double part, double overall) {
            EXPECT_EQ(index, std::size_t(0));
            EXPECT_EQ(total, std::size_t(1));
            EXPECT_TRUE(path == "/Race/Course/NEW.szs");
            EXPECT_TRUE(overall > part - 1e-9 && overall < part + 1e-9);  // one file: the whole
            parts.push_back(part);
        },
        error));
    EXPECT_TRUE(parts.size() >= 3);
    for (std::size_t i = 1; i < parts.size(); ++i) EXPECT_TRUE(parts[i] >= parts[i - 1]);
    EXPECT_TRUE(!parts.empty() && parts.front() == 0.0 && parts.back() == 1.0);
}

// Two files of 17 and 13 bytes: the whole moves by each file's weight, 3.45
// times its section's size plus its unpacked size, the same in both.
void test_update_step_weighted() {
    const std::vector<std::uint8_t> seventeen = {0x40, 'h', 'e', 'l', 'l', 'o', 0x14, 1, 0x33};
    const std::vector<std::uint8_t> thirteen = {0x20, 'a', 'b', 'c', 0x18, 0x13, 0x13, 0x28, 0x00, 'q', 0x13};
    const auto first = make_section(17, seventeen, "/Race/Course/NEW.szs");
    const auto second = make_section(13, thirteen, "/Race/Course/NEW.szs");
    const auto dia = make_dia({first, second});
    const double w1 = 3.45 * double(first.size()) + 17, w2 = 3.45 * double(second.size()) + 13;
    const double s1 = w1 / (w1 + w2), s2 = w2 / (w1 + w2);
    MemoryTarget target;
    std::string error;
    std::vector<std::pair<std::size_t, double>> seen;  // file, overall
    std::vector<double> parts;
    EXPECT_TRUE(ctgp_update_apply(
        [&](std::uint64_t offset, std::uint8_t* out, std::size_t length) {
            if (offset + length > dia.size()) return false;
            std::memcpy(out, dia.data() + offset, length);
            return true;
        },
        dia.size(), target, [](const std::string&) {}, CtgpUpdateFileDone(),
        [&](std::size_t index, std::size_t, const std::string&, double part, double overall) {
            seen.emplace_back(index, overall);
            parts.push_back(part);
        },
        error));
    EXPECT_TRUE(seen.size() >= 6);
    for (std::size_t i = 1; i < seen.size(); ++i) EXPECT_TRUE(seen[i].second >= seen[i - 1].second);
    for (std::size_t i = 0; i < seen.size(); ++i) {
        const double want = seen[i].first == 0 ? s1 * parts[i] : s1 + s2 * parts[i];
        EXPECT_TRUE(seen[i].second > want - 1e-9 && seen[i].second < want + 1e-9);
    }
    EXPECT_TRUE(!seen.empty() && seen.front().second == 0.0 && seen.back().second == 1.0);
}

// With the bases' sizes known, each file weighs 1.63/10.83 of its bases'
// unpacked bytes plus its own plus 120000 for being a file, and the bases'
// part of its bar is 1.99/9.11 of their bytes against its own.
void test_update_step_by_bases() {
    const std::vector<std::uint8_t> seventeen = {0x40, 'h', 'e', 'l', 'l', 'o', 0x14, 1, 0x33};
    const std::vector<std::uint8_t> thirteen = {0x20, 'a', 'b', 'c', 0x18, 0x13, 0x13, 0x28, 0x00, 'q', 0x13};
    const auto dia = make_dia({make_section(17, seventeen, "/Race/Course/NEW.szs"),
                               make_section(13, thirteen, "/Race/Course/NEW.szs")});
    MemoryTarget target;
    target.base_size = 7000;
    const double k = 1.63 / 10.83;
    const double w1 = k * 7000 + 17 + 120000, w2 = k * 17 + 13 + 120000;
    const double s1 = w1 / (w1 + w2);
    std::string error;
    std::vector<std::pair<std::size_t, double>> seen;
    std::vector<double> parts;
    EXPECT_TRUE(ctgp_update_apply(
        [&](std::uint64_t offset, std::uint8_t* out, std::size_t length) {
            if (offset + length > dia.size()) return false;
            std::memcpy(out, dia.data() + offset, length);
            return true;
        },
        dia.size(), target, [](const std::string&) {}, CtgpUpdateFileDone(),
        [&](std::size_t index, std::size_t, const std::string&, double part, double overall) {
            seen.emplace_back(index, overall);
            parts.push_back(part);
        },
        error));
    for (std::size_t i = 0; i < seen.size(); ++i) {
        const double want = seen[i].first == 0 ? s1 * parts[i] : s1 + (1 - s1) * parts[i];
        EXPECT_TRUE(seen[i].second > want - 1e-9 && seen[i].second < want + 1e-9);
    }
    // Both files rebuild from /Race/Course/NEW.szs, which the first one
    // replaces: the second's base is sized from the first section (17), not
    // asked of the target.
    EXPECT_EQ(target.sized.size(), std::size_t(1));
    for (std::size_t i = 1; i < seen.size(); ++i) EXPECT_TRUE(seen[i].second >= seen[i - 1].second);
    EXPECT_TRUE(!seen.empty() && seen.back().second == 1.0);
    // The first file's bases end at their share of it.
    const double t = 1.99 / 9.11;
    const double base_end = t * 7000 / (t * 7000 + 17);
    bool found = false;
    for (double part : parts) found = found || (part > base_end - 1e-9 && part < base_end + 1e-9);
    EXPECT_TRUE(found);
    // Rebuilding takes a fifth of the rest, storing the other four fifths.
    const double rebuilt_end = base_end + (1 - base_end) * 0.2;
    found = false;
    for (double part : parts) found = found || (part > rebuilt_end - 1e-9 && part < rebuilt_end + 1e-9);
    EXPECT_TRUE(found);
}

// A size the target can't give, or a header ctgp_dif_parse would refuse:
// the bar falls back to the sections, and a damaged header asks nothing.
void test_update_step_by_bases_fallback() {
    const std::vector<std::uint8_t> seventeen = {0x40, 'h', 'e', 'l', 'l', 'o', 0x14, 1, 0x33};
    auto section = make_section(17, seventeen, "/Race/Course/NEW.szs");
    std::vector<std::string> lines;
    MemoryTarget target;
    target.base_size = 0;  // can't say
    auto dia = make_dia(section);
    std::string error;
    // The bar is only weighed for a caller that shows progress.
    const auto apply_with_bar = [&error](const std::vector<std::uint8_t>& file, MemoryTarget& to,
                                         const std::function<void(const std::string&)>& log) {
        const CtgpUpdateRead read = [&file](std::uint64_t offset, std::uint8_t* out, std::size_t length) {
            if (offset + length > file.size()) return false;
            std::memcpy(out, file.data() + offset, length);
            return true;
        };
        return ctgp_update_apply(read, file.size(), to, log, CtgpUpdateFileDone(),
                                 [](std::size_t, std::size_t, const std::string&, double, double) {}, error);
    };
    EXPECT_TRUE(apply_with_bar(dia, target, [&](const std::string& l) { lines.push_back(l); }));
    bool fell_back = false;
    for (const auto& l : lines) fell_back = fell_back || l.find("weighs each file by its section") != std::string::npos;
    EXPECT_TRUE(fell_back);
    // A section whose declared size is wrong: no base is asked for.
    section[7] ^= 1;
    dia = make_dia(section);
    MemoryTarget damaged;
    damaged.base_size = 7000;
    EXPECT_TRUE(!apply_with_bar(dia, damaged, nullptr));
    EXPECT_TRUE(damaged.sized.empty());
}

// Nintendo's Yaz0, built by hand: header, then a flag byte and its items.
std::vector<std::uint8_t> nintendo_yaz0(std::uint32_t unpacked, const std::vector<std::uint8_t>& body) {
    std::vector<std::uint8_t> out = bytes("Yaz0");
    put32(out, unpacked);
    put32(out, 0);
    put32(out, 0);
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

void test_yaz0_nintendo_matches() {
    std::string error;
    std::vector<std::uint8_t> out;

    // Two literals, then a short match (first byte 0x20: length 4, distance 1)
    // that repeats the last byte.
    auto file = nintendo_yaz0(6, {0xC0, 'A', 'B', 0x20, 0x00});
    EXPECT_TRUE(ctgp_yaz0_decode_nintendo(file.data(), file.size(), out, error));
    EXPECT_EQ(out, bytes("ABBBBB"));

    // A long match: high nibble 0, then a third byte 0x02 gives 2 + 0x12 = 20
    // bytes at distance 2, then one more literal. Without the third-byte form
    // the decoder would read 0x02 as the next flag byte and lose its place.
    file = nintendo_yaz0(23, {0xD0, 'x', 'y', 0x00, 0x01, 0x02, 'z'});
    EXPECT_TRUE(ctgp_yaz0_decode_nintendo(file.data(), file.size(), out, error));
    EXPECT_EQ(out, bytes("xyxyxyxyxyxyxyxyxyxyxyz"));

    // The longest form: 0xFF + 0x12 = 273 bytes.
    file = nintendo_yaz0(274, {0x80, 'q', 0x00, 0x00, 0xFF});
    EXPECT_TRUE(ctgp_yaz0_decode_nintendo(file.data(), file.size(), out, error));
    EXPECT_EQ(out, std::vector<std::uint8_t>(274, 'q'));

    // A long match whose third byte is missing.
    file = nintendo_yaz0(30, {0x80, 'q', 0x00, 0x00});
    EXPECT_TRUE(!ctgp_yaz0_decode_nintendo(file.data(), file.size(), out, error));

    // A match that reaches back before the start of the file.
    file = nintendo_yaz0(5, {0x80, 'q', 0x20, 0x01});
    EXPECT_TRUE(!ctgp_yaz0_decode_nintendo(file.data(), file.size(), out, error));
    file = nintendo_yaz0(4, {0x00, 0x20, 0x00});
    EXPECT_TRUE(!ctgp_yaz0_decode_nintendo(file.data(), file.size(), out, error));
}

// The stream decoder gives the same bytes as the whole-file one, however
// the input is cut, and refuses what the whole-file one refuses.
bool stream_decode(const std::vector<std::uint8_t>& file, std::size_t piece, std::vector<std::uint8_t>& out,
                   std::string& error) {
    out.clear();
    CtgpYaz0StreamDecoder decoder([&](const std::uint8_t* d, std::size_t n) {
        out.insert(out.end(), d, d + n);
        return true;
    });
    for (std::size_t at = 0; at < file.size(); at += piece) {
        const std::size_t take = std::min(piece, file.size() - at);
        if (!decoder.feed(file.data() + at, take, error)) return false;
    }
    return decoder.finish(error);
}

void test_yaz0_stream_decoder() {
    std::vector<std::uint8_t> input;
    std::uint32_t seed = 12345;
    for (int i = 0; i < 200000; ++i) {
        seed = seed * 1103515245u + 12345u;
        // Runs and repeats so the packer makes short and long matches.
        if ((seed >> 20) % 5 == 0 && input.size() > 300) {
            const std::size_t back = 1 + (seed >> 8) % 280;
            const std::size_t len = 3 + (seed >> 4) % 290;
            for (std::size_t k = 0; k < len; ++k) input.push_back(input[input.size() - back]);
        } else {
            input.push_back(std::uint8_t(seed >> 24));
        }
    }
    std::vector<std::uint8_t> packed;
    std::string error;
    EXPECT_TRUE(ctgp_yaz0_encode_exact(input.data(), input.size(), packed, error));
    packed.insert(packed.end(), 13, 0);  // padding after the file is ignored
    for (std::size_t piece : {std::size_t(1), std::size_t(2), std::size_t(7), std::size_t(24), std::size_t(25),
                              std::size_t(4096), std::size_t(65536), packed.size()}) {
        std::vector<std::uint8_t> out;
        EXPECT_TRUE(stream_decode(packed, piece, out, error));
        EXPECT_TRUE(out == input);
    }

    // The hand-built cases, a byte at a time.
    const std::vector<std::pair<std::vector<std::uint8_t>, std::string>> good = {
        {nintendo_yaz0(6, {0xC0, 'A', 'B', 0x20, 0x00}), "ABBBBB"},
        {nintendo_yaz0(23, {0xD0, 'x', 'y', 0x00, 0x01, 0x02, 'z'}), "xyxyxyxyxyxyxyxyxyxyxyz"},
        {nintendo_yaz0(0, {}), ""},
    };
    for (const auto& [file, want] : good) {
        std::vector<std::uint8_t> out;
        EXPECT_TRUE(stream_decode(file, 1, out, error));
        EXPECT_EQ(out, bytes(want));
    }
    const std::vector<std::vector<std::uint8_t>> bad = {
        nintendo_yaz0(30, {0x80, 'q', 0x00, 0x00}),  // third byte missing
        nintendo_yaz0(5, {0x80, 'q', 0x20, 0x01}),   // before the start
        nintendo_yaz0(4, {0x00, 0x20, 0x00}),
        nintendo_yaz0(9, {0xFF, 'a', 'b'}),          // cut short
        bytes("Yaz1"),
        bytes("Yaz0"),
    };
    for (const auto& file : bad) {
        std::vector<std::uint8_t> out;
        for (std::size_t piece : {std::size_t(1), std::size_t(64)}) {
            EXPECT_TRUE(!stream_decode(file, piece, out, error));
        }
    }
}

void test_pieces(bool in_file) {
    CtgpPieces pieces;
    const std::string scratch = scratch_path("ctgpupdate-pieces.tmp");
    std::string error;
    if (in_file) EXPECT_TRUE(pieces.use_file(scratch, error));
    std::vector<std::uint8_t> all;
    std::uint32_t seed = 7;
    for (std::size_t chunk : {std::size_t(1), std::size_t(65535), std::size_t(2), std::size_t(200000),
                              std::size_t(65536)}) {
        std::vector<std::uint8_t> part(chunk);
        for (auto& b : part) b = std::uint8_t((seed = seed * 69069u + 1u) >> 24);
        EXPECT_TRUE(pieces.append(part.data(), part.size()));
        all.insert(all.end(), part.begin(), part.end());
    }
    EXPECT_EQ(pieces.size(), all.size());
    std::vector<std::uint8_t> back(all.size());
    EXPECT_TRUE(pieces.read(0, back.data(), back.size()));
    EXPECT_TRUE(back == all);
    std::vector<std::uint8_t> middle(70000);
    EXPECT_TRUE(pieces.read(65530, middle.data(), middle.size()));
    EXPECT_TRUE(std::equal(middle.begin(), middle.end(), all.begin() + 65530));
    EXPECT_TRUE(!pieces.read(all.size() - 1, middle.data(), 2));
    pieces.clear();
    EXPECT_EQ(pieces.size(), std::size_t(0));
    // The scratch file goes with clear() (only the file-backed case has one).
    if (in_file) EXPECT_TRUE(scratch_gone(scratch));
}

void test_apply_rejects_bad_stream() {
    std::vector<std::uint8_t> stream = {0x55};  // no such opcode
    auto section = make_section(1, stream, "NEW.SZS");
    CtgpDif dif;
    std::string error;
    EXPECT_TRUE(ctgp_dif_parse(section.data(), section.size(), dif, error));
    MemoryBase base("ABCDEFG");
    std::vector<const CtgpBaseSource*> bases = {&base};
    std::vector<std::uint8_t> output;
    EXPECT_TRUE(!ctgp_dif_apply(section.data(), section.size(), dif, bases, collect, &output, error));

    // A base copy past the end of the base file is refused.
    stream = {0x14, 200};
    section = make_section(207, stream, "NEW.SZS");
    EXPECT_TRUE(ctgp_dif_parse(section.data(), section.size(), dif, error));
    output.clear();
    EXPECT_TRUE(!ctgp_dif_apply(section.data(), section.size(), dif, bases, collect, &output, error));
}

}  // namespace

// The word at +0x14 is CTGP-R's flags: bit 0 = stored packed. 0x00020000
// (CTGPR 1194's unpacked files) and 0 (HASH) are known; any other bit is a
// feature RiftWii doesn't know, told apart from a damaged header.
void test_dif_flags() {
    std::string error;
    CtgpDif dif;
    bool unsupported = true;
    const std::vector<std::uint8_t> hello = {0x40, 'h', 'e', 'l', 'l', 'o'};
    const auto whole = make_section_flags(5, hello, "/changelog.bin", 0x00020000u, {});
    EXPECT_TRUE(ctgp_dif_parse(whole.data(), whole.size(), dif, &unsupported, error));
    EXPECT_TRUE(!unsupported);
    EXPECT_EQ(dif.flags, 0x00020000u);
    EXPECT_TRUE(dif.entries.empty());
    std::vector<std::uint8_t> out;
    EXPECT_TRUE(ctgp_dif_apply(whole.data(), whole.size(), dif, {}, collect, &out, error));
    EXPECT_EQ(out, bytes("hello"));

    // A plain base (entry flag 0) and a packed one (1).
    const auto two = make_section_flags(5, hello, "/x.bmg", 0x00020000u, {{"CTGPR", 0}, {"RMC", 1}});
    EXPECT_TRUE(ctgp_dif_parse(two.data(), two.size(), dif, &unsupported, error));
    EXPECT_EQ(dif.entries.size(), std::size_t(2));
    if (dif.entries.size() != 2) return;
    EXPECT_TRUE(!dif.entries[0].packed);
    EXPECT_TRUE(dif.entries[1].packed);

    // HASH's lists: flags 0.
    const auto hash = make_section_flags(5, hello, "/ctgpr.hsh", 0, {});
    EXPECT_TRUE(ctgp_dif_parse(hash.data(), hash.size(), dif, &unsupported, error));
    EXPECT_EQ(dif.flags, 0u);

    // A bit RiftWii doesn't know, in the section or in an entry.
    const auto skip = make_section_flags(5, hello, "/x.bin", 0x00020004u, {});
    EXPECT_TRUE(!ctgp_dif_parse(skip.data(), skip.size(), dif, &unsupported, error));
    EXPECT_TRUE(unsupported);
    EXPECT_TRUE(error.find("00020004") != std::string::npos);
    const auto odd_entry = make_section_flags(5, hello, "/x.bin", 0x00020001u, {{"CTGPR", 3}});
    EXPECT_TRUE(!ctgp_dif_parse(odd_entry.data(), odd_entry.size(), dif, &unsupported, error));
    EXPECT_TRUE(unsupported);
    // A damaged header with an odd flag is damaged, not new.
    auto damaged = skip;
    damaged[0x13] = 0x10;  // header longer than the path table allows
    damaged[0x12] = 0x7F;
    EXPECT_TRUE(!ctgp_dif_parse(damaged.data(), damaged.size(), dif, &unsupported, error));
    EXPECT_TRUE(!unsupported);
}

// CTGPR 1194's form: small files stored unpacked (whole, or rebuilt from
// their old unpacked selves) beside the packed courses.
void test_update_plain_files() {
    std::string error;
    const auto apply = [&error](const std::vector<std::uint8_t>& dia, MemoryTarget& target, CtgpUpdateFailure& failure) {
        const CtgpUpdateRead read = [&dia](std::uint64_t offset, std::uint8_t* out, std::size_t length) {
            if (offset + length > dia.size()) return false;
            std::memcpy(out, dia.data() + offset, length);
            return true;
        };
        error.clear();
        return ctgp_update_apply(read, dia.size(), target, nullptr, CtgpUpdateFileDone(), CtgpUpdateStep(), failure,
                                 error);
    };
    const auto apply_map = [&error](const std::vector<std::uint8_t>& dia, MapTarget& target,
                                    CtgpUpdateFailure& failure) {
        const CtgpUpdateRead read = [&dia](std::uint64_t offset, std::uint8_t* out, std::size_t length) {
            if (offset + length > dia.size()) return false;
            std::memcpy(out, dia.data() + offset, length);
            return true;
        };
        error.clear();
        return ctgp_update_apply(read, dia.size(), target, nullptr, CtgpUpdateFileDone(), CtgpUpdateStep(), failure,
                                 error);
    };
    CtgpUpdateFailure failure = CtgpUpdateFailure::Temporary;
    {
        // Whole: stored as it is, checked as unpacked.
        MemoryTarget target;
        target.expected_path = "/changelog.bin";
        const auto dia = make_dia(make_section_flags(5, {0x40, 'h', 'e', 'l', 'l', 'o'}, "/changelog.bin",
                                                     0x00020000u, {}));
        EXPECT_TRUE(apply(dia, target, failure));
        EXPECT_TRUE(failure == CtgpUpdateFailure::None);
        EXPECT_EQ(target.stored, bytes("hello"));
        EXPECT_EQ(target.checked_packed.size(), std::size_t(1));
        if (target.checked_packed.size() != 1) return;
        EXPECT_TRUE(!target.checked_packed[0]);
        const Sha1Digest want = sha1(target.stored.data(), target.stored.size());
        EXPECT_TRUE(std::memcmp(want.data(), target.last_digest.data(), 20) == 0);
    }
    {
        // From its old unpacked self: the target is told the base is plain.
        MemoryTarget target;
        target.expected_path = "/trackNames-EN.bmg";
        const auto dia = make_dia(make_section_flags(17, {0x40, 'h', 'e', 'l', 'l', 'o', 0x14, 1, 0x33},
                                                     "/trackNames-EN.bmg", 0x00020000u, {{"CTGPR", 0}}));
        EXPECT_TRUE(apply(dia, target, failure));
        EXPECT_EQ(target.stored, bytes("helloABCDEFGGGGGG"));
        EXPECT_EQ(target.base_packed.size(), std::size_t(1));
        if (target.base_packed.size() != 1) return;
        EXPECT_TRUE(!target.base_packed[0]);
    }
    {
        // A course beside them is still packed and checked as packed.
        MemoryTarget target;
        const auto dia = make_dia(make_section(17, {0x40, 'h', 'e', 'l', 'l', 'o', 0x14, 1, 0x33},
                                               "/Race/Course/NEW.szs"));
        EXPECT_TRUE(apply(dia, target, failure));
        EXPECT_TRUE(!target.base_packed.empty() && !target.checked_packed.empty());
        if (target.base_packed.empty() || target.checked_packed.empty()) return;
        EXPECT_TRUE(target.base_packed[0] && target.checked_packed[0]);
        std::vector<std::uint8_t> unpacked;
        EXPECT_TRUE(ctgp_yaz0_decode_nintendo(target.stored.data(), target.stored.size(), unpacked, error));
    }
    {
        // A command cut off after an unpacked pack base was read fine: the
        // base's bytes can't cut a command off, so still a bad update.
        MemoryTarget target;
        target.expected_path = "/trackNames-EN.bmg";
        const auto dia =
            make_dia(make_section_flags(8, {0x14, 1, 0x55}, "/trackNames-EN.bmg", 0x00020000u, {{"CTGPR", 0}}));
        EXPECT_TRUE(!apply(dia, target, failure));
        EXPECT_TRUE(failure == CtgpUpdateFailure::BadUpdate);
        EXPECT_TRUE(target.stored.empty());
    }
    {
        // A command cut off before the base is read at all: the update's
        // own commands, not the base, so a bad update.
        MemoryTarget target;
        target.expected_path = "/trackNames-EN.bmg";
        const auto dia = make_dia(make_section_flags(1, {0x55}, "/trackNames-EN.bmg", 0x00020000u, {{"CTGPR", 0}}));
        EXPECT_TRUE(!apply(dia, target, failure));
        EXPECT_TRUE(failure == CtgpUpdateFailure::BadUpdate);
        EXPECT_TRUE(target.stored.empty());
    }
    {
        // A file rebuilt from another that an earlier section of the same
        // update replaced (CTGPR 1194's C2.szs from its new 29.szs) reads the
        // new one: sections are applied and stored in order.
        MapTarget target;
        target.files["/A.bin"] = bytes("OLDOLDO");
        const auto dia = make_dia({make_section_flags(7, {0x60, 'N', 'E', 'W', 'N', 'E', 'W', 'N'}, "/A.bin",
                                                      0x00020000u, {}),
                                   make_section_flags(9, {0x10, 'x', 'y', 0x14, 1}, "/B.bin", 0x00020000u,
                                                      {{"CTGPR", 0}}, "/A.bin")});
        EXPECT_TRUE(apply_map(dia, target, failure));
        EXPECT_EQ(target.files["/A.bin"], bytes("NEWNEWN"));
        EXPECT_EQ(target.files["/B.bin"], bytes("xyNEWNEWN"));
    }
    {
        // The same in a later section: found before the first section is
        // rebuilt, so nothing is asked for or stored.
        MemoryTarget target;
        const auto dia = make_dia({make_section(17, {0x40, 'h', 'e', 'l', 'l', 'o', 0x14, 1, 0x33},
                                                "/Race/Course/NEW.szs"),
                                   make_section_flags(5, {0x40, 'h', 'e', 'l', 'l', 'o'}, "/x.bin", 0x00020000u,
                                                      {{"CTGPR", 2}})});
        EXPECT_TRUE(!apply(dia, target, failure));
        EXPECT_TRUE(failure == CtgpUpdateFailure::Unsupported);
        EXPECT_TRUE(target.stored.empty() && target.checked.empty() && target.base_packed.empty());
    }
    {
        // A flag RiftWii doesn't know: Unsupported, nothing asked or stored.
        MemoryTarget target;
        target.expected_path = "/x.bin";
        const auto dia = make_dia(make_section_flags(5, {0x40, 'h', 'e', 'l', 'l', 'o'}, "/x.bin", 0x00020004u, {}));
        EXPECT_TRUE(!apply(dia, target, failure));
        EXPECT_TRUE(failure == CtgpUpdateFailure::Unsupported);
        EXPECT_TRUE(target.stored.empty() && target.checked.empty() && target.base_packed.empty());
    }
    {
        // An unknown flag in a later section whose header is also damaged:
        // damaged, as the parse says, not a new feature.
        MapTarget target;
        auto second = make_section_flags(5, {0x40, 'h', 'e', 'l', 'l', 'o'}, "/B.bin", 0x00020004u, {});
        second[0x12] = 0x7F;  // header longer than the path table allows
        second[0x13] = 0x10;
        const auto dia = make_dia({make_section_flags(5, {0x40, 'w', 'o', 'r', 'l', 'd'}, "/A.bin", 0x00020000u, {}),
                                   second});
        EXPECT_TRUE(!apply_map(dia, target, failure));
        EXPECT_TRUE(failure == CtgpUpdateFailure::BadUpdate);
        EXPECT_TRUE(error.find("malformed") != std::string::npos);
    }
    {
        // A later section whose header can't be read before the install
        // starts: Temporary, and nothing is stored, so a retry starts from
        // the same files.
        MemoryTarget target;
        target.expected_path = "/x.bin";
        const auto dia = make_dia({make_section_flags(5, {0x40, 'h', 'e', 'l', 'l', 'o'}, "/x.bin", 0x00020000u, {}),
                                   make_section_flags(5, {0x40, 'h', 'e', 'l', 'l', 'o'}, "/x.bin", 0x00020000u, {})});
        const std::uint32_t second_at = be32_at(dia, 0x74 + 8);
        const CtgpUpdateRead read = [&dia, second_at](std::uint64_t offset, std::uint8_t* out, std::size_t length) {
            if (offset >= second_at || offset + length > dia.size()) return false;
            std::memcpy(out, dia.data() + offset, length);
            return true;
        };
        error.clear();
        EXPECT_TRUE(!ctgp_update_apply(read, dia.size(), target, nullptr, CtgpUpdateFileDone(), CtgpUpdateStep(),
                                       failure, error));
        EXPECT_TRUE(failure == CtgpUpdateFailure::Temporary);
        EXPECT_TRUE(target.stored.empty());
    }
}

// An update whose largest section is bigger than the memory a Wii could ever
// give (the size is only what the file's table claims) stops with a normal
// failure the player can retry: nothing is written, and the plugin's
// emergency exit is not reached (checkedalloc.hpp).
void test_apply_section_without_room() {
    const std::vector<std::uint8_t> stream = {0x40, 'h', 'e', 'l', 'l', 'o'};
    auto dia = make_dia(make_section(5, stream, "/Race/Course/NEW.szs"));
    const std::uint32_t table_entry_size_at = 0x74 + 4;
    const std::uint32_t first_section = be32_at(dia, 0x74);
    const std::uint32_t huge = 0x20000000u;  // 512 MB
    auto set32 = [&dia](std::size_t at, std::uint32_t value) {
        for (int i = 0; i < 4; ++i) dia[at + i] = std::uint8_t(value >> (24 - 8 * i));
    };
    set32(table_entry_size_at, huge);
    set32(4, first_section + huge);
    // The file is only as long as its small real part; the rest reads as
    // zeros (the prefix read can reach past it).
    const CtgpUpdateRead read = [&dia](std::uint64_t offset, std::uint8_t* out, std::size_t length) {
        for (std::size_t i = 0; i < length; ++i) out[i] = offset + i < dia.size() ? dia[offset + i] : 0;
        return true;
    };
    MemoryTarget target;
    CtgpUpdateFailure failure = CtgpUpdateFailure::None;
    std::string error;
    EXPECT_TRUE(!ctgp_update_apply(read, first_section + huge, target, nullptr, CtgpUpdateFileDone(), CtgpUpdateStep(),
                                   failure, error));
    EXPECT_TRUE(failure == CtgpUpdateFailure::Temporary);
    EXPECT_TRUE(error.find("not enough free memory") != std::string::npos);
    EXPECT_TRUE(target.stored.empty());
}

// A whole update whose list in jelly.bin has a good inner checksum but not
// CTGP-R's signature: the file is rebuilt, the list refuses it, and the pack
// is never written (store_file is not reached), however plain the file.
class CountingPackTarget : public CtgpPackUpdateTarget {
public:
    using CtgpPackUpdateTarget::CtgpPackUpdateTarget;
    bool store_file(const std::string&, const CtgpPieces&, const CtgpProgress&, std::string&) override {
        ++stores;
        return true;
    }
    int stores = 0;
};

void test_unsigned_hash_list_blocks_writes() {
    CtgpPackWriter pack;
    // Only the signature is wrong about this list: its header, name and body
    // digest are in order (the body an empty table: a root folder and an
    // empty name), so the list's own checks pass and the unpacked file,
    // which the list does not name, is taken as the channel takes it.
    std::vector<std::uint8_t> list(0x60 + 13, 0);
    list[0] = 'H'; list[1] = 'a'; list[2] = 'h'; list[3] = '0';
    list[7] = std::uint8_t(list.size());
    std::memcpy(list.data() + 0x20, "CTGPR", 5);
    list[0x60] = 1;       // the root is a folder
    list[0x60 + 11] = 1;  // of one entry, itself
    const Sha1Digest body = sha1(list.data() + 0x60, list.size() - 0x60);
    std::memcpy(list.data() + 0x0C, body.data(), 20);
    CountingPackTarget target(pack, CtgpDiscBase(), list, scratch_path("hash-list-"));
    const auto dia = make_dia(make_section_flags(5, {0x40, 'h', 'e', 'l', 'l', 'o'}, "/changelog.bin", 0x00020000u, {}));
    const CtgpUpdateRead read = [&dia](std::uint64_t offset, std::uint8_t* out, std::size_t length) {
        if (offset + length > dia.size()) return false;
        std::memcpy(out, dia.data() + offset, length);
        return true;
    };
    CtgpUpdateFailure failure = CtgpUpdateFailure::None;
    std::string error;
    EXPECT_TRUE(!ctgp_update_apply(read, dia.size(), target, nullptr, CtgpUpdateFileDone(), CtgpUpdateStep(), failure,
                                   error));
    EXPECT_TRUE(error.find("signed") != std::string::npos);
    EXPECT_EQ(target.stores, 0);
    // With the signature check skipped (a test-only switch) the same update
    // goes through to the one store, so the refusal above was the
    // signature's and nothing else's.
    CountingPackTarget allowed(pack, CtgpDiscBase(), list, scratch_path("hash-list-"));
    allowed.skip_list_signature_for_tests();
    error.clear();
    failure = CtgpUpdateFailure::None;
    EXPECT_TRUE(ctgp_update_apply(read, dia.size(), allowed, nullptr, CtgpUpdateFileDone(), CtgpUpdateStep(), failure,
                                  error));
    EXPECT_TRUE(failure == CtgpUpdateFailure::None);
    EXPECT_EQ(allowed.stores, 1);
}

int main() {
    test_dif_flags();
    test_update_step_by_bases();
    test_update_step_by_bases_fallback();
    test_update_plain_files();
    test_yaz0_round_trip();
    test_dia_parse();
    test_apply();
    test_apply_distance();
    test_apply_full_window();
    test_dia_signature();
    test_apply_failure_kind();
    test_apply_section_without_room();
    test_unsigned_hash_list_blocks_writes();
    test_update_apply();
    test_update_step_weighted();
    test_apply_rejects_bad_stream();
    test_yaz0_nintendo_matches();
    test_yaz0_stream_decoder();
    test_pieces(false);
    test_pieces(true);
    {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path(scratch_path("x")).parent_path(), ec);
    }
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "ctgpupdate: all tests passed" << std::endl;
    return 0;
}
