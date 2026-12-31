// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// WiiWare and Virtual Console titles on the Wii: which titles are games,
// a stored TMD's content records, and the NAND paths of their files.
#include "riftwii/byteorder.hpp"
#include "riftwii/nandchannel.hpp"

#include <algorithm>
#include <iostream>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

namespace {

std::uint64_t title(std::uint32_t upper, const char* code) {
    std::uint32_t lower = 0;
    for (int i = 0; i < 4; ++i) lower = (lower << 8) | static_cast<std::uint8_t>(code[i]);
    return (std::uint64_t(upper) << 32) | lower;
}

void put64(std::uint8_t* p, std::uint64_t v) {
    riftwii::put_be32(p, std::uint32_t(v >> 32));
    riftwii::put_be32(p + 4, std::uint32_t(v));
}

// A stored TMD (signature in front, as ES_GetStoredTMD gives it) with the
// given content records: {id, index, type, size}.
std::vector<std::uint8_t> make_tmd(std::uint64_t title_id, std::uint32_t ios, std::uint16_t boot,
                                   const std::vector<TmdContent>& contents) {
    std::vector<std::uint8_t> t(0x1E4 + contents.size() * 36, 0);
    put64(t.data() + 0x184, ios ? (0x100000000ull | ios) : 0);
    put64(t.data() + 0x18C, title_id);
    riftwii::put_be16(t.data() + 0x1DE, static_cast<std::uint16_t>(contents.size()));
    riftwii::put_be16(t.data() + 0x1E0, boot);
    t[0x198] = '0';
    t[0x199] = '1';
    for (std::size_t i = 0; i < contents.size(); ++i) {
        std::uint8_t* r = t.data() + 0x1E4 + i * 36;
        riftwii::put_be32(r, contents[i].id);
        riftwii::put_be16(r + 4, contents[i].index);
        riftwii::put_be16(r + 6, contents[i].type);
        put64(r + 8, contents[i].size);
    }
    return t;
}

void test_codes() {
    EXPECT_EQ(channel_code(title(kDownloadedChannels, "WBME")), std::string("WBME"));
    EXPECT_EQ(channel_code(title(kDownloadedChannels, "NAKE")), std::string("NAKE"));
    // Not letters and digits: no code.
    EXPECT_EQ(channel_code(title(kDownloadedChannels, "ab12")), std::string(""));
    EXPECT_EQ(channel_code(0x0001000100000002ull), std::string(""));
}

void test_classify() {
    // WiiWare and each Virtual Console letter.
    EXPECT_TRUE(classify_channel(title(kDownloadedChannels, "WBME")).kind == ChannelKind::WiiWare);
    const ChannelClass n64 = classify_channel(title(kDownloadedChannels, "NAKE"));
    EXPECT_TRUE(n64.kind == ChannelKind::VirtualConsole);
    EXPECT_EQ(n64.system, std::string("Nintendo 64"));
    EXPECT_EQ(classify_channel(title(kDownloadedChannels, "FAKE")).system, std::string("NES"));
    EXPECT_EQ(classify_channel(title(kDownloadedChannels, "JADE")).system, std::string("Super NES"));
    EXPECT_EQ(classify_channel(title(kDownloadedChannels, "MAPE")).system, std::string("Mega Drive"));
    EXPECT_TRUE(classify_channel(title(kDownloadedChannels, "WBME")).system.empty());

    // Nintendo's own channels (H), homebrew channels with VC letters and
    // RiftWii's channel are not games.
    EXPECT_TRUE(classify_channel(title(kDownloadedChannels, "LULZ")).kind == ChannelKind::None);
    EXPECT_TRUE(classify_channel(title(kDownloadedChannels, "JODI")).kind == ChannelKind::None);
    EXPECT_TRUE(classify_channel(title(kDownloadedChannels, "UFTW")).kind == ChannelKind::None);
    // A custom inject's code (a tester's "TIME") is its own kind, still to be
    // judged by the unlisted-channel rules.
    EXPECT_TRUE(classify_channel(title(kDownloadedChannels, "TIME")).kind == ChannelKind::Other);
    EXPECT_TRUE(classify_channel(title(kDownloadedChannels, "TIME")).system.empty());
    // Nintendo's own channels, whatever follows the H.
    for (const char* code : {"HAAA", "HABA", "HACA", "HADA", "HAEA", "HAFA", "HAGA", "HCFA", "HAYA", "HCCA"})
        EXPECT_TRUE(classify_channel(title(kDownloadedChannels, code)).kind == ChannelKind::None);
    EXPECT_EQ(channel_left_out_reason(title(kDownloadedChannels, "HABA")).substr(0, 29),
              std::string("its code starts with H, which"));
    EXPECT_TRUE(channel_left_out_reason(title(kDownloadedChannels, "LULZ")).find("homebrew") != std::string::npos);
    EXPECT_TRUE(channel_left_out_reason(title(kDownloadedChannels, "ab12")).find("four") != std::string::npos);
    EXPECT_EQ(channel_left_out_reason(title(kDownloadedChannels, "TIME")), std::string(""));
    EXPECT_EQ(channel_left_out_reason(title(kDownloadedChannels, "WBME")), std::string(""));
    // System channels (00010002), disc channels (00010004), DLC (00010005)
    // and hidden titles (00010008) are never scanned.
    for (std::uint32_t high : {0x00010002u, 0x00010004u, 0x00010005u, 0x00010008u}) {
        EXPECT_TRUE(classify_channel(title(high, "TIME")).kind == ChannelKind::None);
        EXPECT_EQ(channel_left_out_reason(title(high, "TIME")), std::string(""));
    }
    // Not a downloaded channel: a disc's data (00010000) or a system
    // channel (00010002) with a game-like code.
    EXPECT_TRUE(classify_channel(title(0x00010000, "WBME")).kind == ChannelKind::None);
    EXPECT_TRUE(classify_channel(title(0x00010002, "WBME")).kind == ChannelKind::None);
    // An unprintable code.
    EXPECT_TRUE(classify_channel(title(kDownloadedChannels, "w\x01zz")).kind == ChannelKind::None);
}

void test_tmd() {
    const std::uint64_t id = title(kDownloadedChannels, "WBME");
    const std::vector<std::uint8_t> t =
        make_tmd(id, 53, 1, {{0x00000000, 0, 1, 0x40000}, {0x00000003, 1, 1, 0x200000}, {0x00000007, 2, 0x8001, 0x1000}});
    TmdContents parsed;
    std::string error;
    EXPECT_TRUE(parse_tmd_contents(t.data(), t.size(), parsed, error));
    EXPECT_EQ(parsed.title_id, id);
    EXPECT_EQ(parsed.required_ios, 53u);
    EXPECT_EQ(parsed.boot_index, 1);
    EXPECT_EQ(parsed.maker, std::string("01"));
    EXPECT_EQ(channel_game_id("WBME", parsed.maker), std::string("WBME01"));
    EXPECT_EQ(channel_game_id("WBME", ""), std::string("WBME01"));
    EXPECT_EQ(channel_game_id("NAKE", "8P"), std::string("NAKE8P"));
    EXPECT_EQ(parsed.contents.size(), std::size_t(3));
    const TmdContent* boot = tmd_content_by_index(parsed, parsed.boot_index);
    EXPECT_TRUE(boot != nullptr);
    if (boot) {
        EXPECT_EQ(boot->id, 3u);
        EXPECT_EQ(boot->size, 0x200000ull);
    }
    EXPECT_TRUE(tmd_content_by_index(parsed, 9) == nullptr);

    // No IOS named (a sys_version that is not 1:NN).
    const std::vector<std::uint8_t> no_ios = make_tmd(id, 0, 0, {{0, 0, 1, 16}});
    EXPECT_TRUE(parse_tmd_contents(no_ios.data(), no_ios.size(), parsed, error));
    EXPECT_EQ(parsed.required_ios, 0u);
    // A group ID that is not two letters or digits: no maker.
    std::vector<std::uint8_t> odd = no_ios;
    odd[0x198] = 0;
    EXPECT_TRUE(parse_tmd_contents(odd.data(), odd.size(), parsed, error));
    EXPECT_TRUE(parsed.maker.empty());

    // Too small for its own count, and too small for the header.
    std::vector<std::uint8_t> cut = t;
    cut.resize(cut.size() - 1);
    EXPECT_TRUE(!parse_tmd_contents(cut.data(), cut.size(), parsed, error));
    EXPECT_TRUE(!parse_tmd_contents(t.data(), 0x100, parsed, error));
    EXPECT_TRUE(!parse_tmd_contents(nullptr, 0, parsed, error));
}

void test_wfs_game() {
    // Dragon Quest X's launcher: a disc channel (00010004) whose TMD's
    // title type has the WFS flag (0x20).
    const std::uint64_t id = title(kDiscChannels, "S4MJ");
    std::vector<std::uint8_t> t = make_tmd(id, 59, 0, {{0, 0, 1, 16}});
    TmdContents parsed;
    std::string error;
    EXPECT_TRUE(parse_tmd_contents(t.data(), t.size(), parsed, error));
    EXPECT_EQ(parsed.title_type, 0u);
    EXPECT_TRUE(!is_wfs_game(id, parsed.title_type));
    riftwii::put_be32(t.data() + 0x194, 0x21);
    EXPECT_TRUE(parse_tmd_contents(t.data(), t.size(), parsed, error));
    EXPECT_EQ(parsed.title_type, 0x21u);
    EXPECT_TRUE(is_wfs_game(id, parsed.title_type));
    // The flag on any other kind of title, or with no code, is not one.
    EXPECT_TRUE(!is_wfs_game(title(kDownloadedChannels, "S4MJ"), 0x21));
    EXPECT_TRUE(!is_wfs_game(title(0x00010000, "S4MJ"), 0x21));
    EXPECT_TRUE(!is_wfs_game(title(kDiscChannels, "ab12"), 0x21));
}

void test_cheat_code() {
    EXPECT_EQ(channel_cheat_code("NAAE01"), std::string("NAAE"));
    EXPECT_EQ(channel_cheat_code("WGOE5G"), std::string("WGOE"));
    EXPECT_EQ(channel_cheat_code("FABE01"), std::string("FABE"));
    // Disc games, Nintendo's own channels and homebrew keep their IDs.
    EXPECT_EQ(channel_cheat_code("RSBE01"), std::string(""));
    EXPECT_EQ(channel_cheat_code("GZLE01"), std::string(""));
    EXPECT_EQ(channel_cheat_code("HAAA01"), std::string(""));
    EXPECT_EQ(channel_cheat_code("UFTW01"), std::string(""));
    EXPECT_EQ(channel_cheat_code("NAAE"), std::string(""));
}

void test_paths() {
    EXPECT_EQ(nand_content_path(title(kDownloadedChannels, "WBME"), 0),
              std::string("/title/00010001/57424d45/content/00000000.app"));
    EXPECT_EQ(nand_content_path(title(kDownloadedChannels, "NAKE"), 0x1f),
              std::string("/title/00010001/4e414b45/content/0000001f.app"));

    // Priiloader's copy of the Wii Menu's program: the boot content's ID
    // with 1 for its first hex digit.
    const std::uint64_t wii_menu = 0x0000000100000002ull;
    const std::vector<std::uint8_t> t = make_tmd(wii_menu, 0, 1, {{0x00000001, 0, 1, 0x40000}, {0x0000009d, 1, 1, 0x80000}});
    TmdContents parsed;
    std::string error;
    EXPECT_TRUE(parse_tmd_contents(t.data(), t.size(), parsed, error));
    EXPECT_EQ(priiloader_copy_path(parsed), std::string("/title/00000001/00000002/content/1000009d.app"));
    // The boot index names no content: no path.
    parsed.boot_index = 7;
    EXPECT_EQ(priiloader_copy_path(parsed), std::string());
}

// A DOL header whose one text section loads at `address`, the entry at its start.
std::vector<std::uint8_t> dol_at(std::uint32_t address, std::uint32_t text_size = 0x1000) {
    std::vector<std::uint8_t> h(0x100, 0);
    riftwii::put_be32(h.data(), 0x100);
    riftwii::put_be32(h.data() + 0x48, address);
    riftwii::put_be32(h.data() + 0x90, text_size);
    riftwii::put_be32(h.data() + 0xE0, address);
    return h;
}

void test_program_compression() {
    std::string error;
    for (std::uint8_t type : {0x10, 0x11}) {
        std::vector<std::uint8_t> packed = {type, 0, 0, 0, 3, 0, 0, 0, 0, 'D', 'O', 'L'};
        EXPECT_TRUE(channel_program_compressed(packed.data(), packed.size()));
        std::vector<std::uint8_t> decoded = packed;
        EXPECT_TRUE(unpack_channel_program(decoded, error));
        EXPECT_TRUE((decoded == std::vector<std::uint8_t>{'D', 'O', 'L'}));

        std::vector<std::uint8_t> wrapped = {'L', 'Z', '7', '7'};
        wrapped.insert(wrapped.end(), packed.begin(), packed.end());
        EXPECT_TRUE(channel_program_compressed(wrapped.data(), wrapped.size()));
        EXPECT_TRUE(unpack_channel_program(wrapped, error));
        EXPECT_TRUE(wrapped == decoded);

        EXPECT_TRUE(!channel_program_compressed(packed.data(), 7));
        EXPECT_TRUE(!channel_program_compressed(packed.data(), 8));
        EXPECT_TRUE(!channel_program_compressed(packed.data(), packed.size(), 2));
        packed[4] = 0;
        EXPECT_TRUE(!channel_program_compressed(packed.data(), packed.size()));
        packed[7] = 2;
        EXPECT_TRUE(!channel_program_compressed(packed.data(), packed.size()));
    }
    EXPECT_TRUE(!channel_program_compressed(nullptr, 0));

    // A size there is no memory for is an error, not the end of RiftWii:
    // 1 GiB, past what checkedalloc.hpp lets one request ask for.
    std::vector<std::uint8_t> huge = {0x10, 0, 0, 0, 0, 0, 0, 0x40, 0, 'D', 'O', 'L'};
    error.clear();
    EXPECT_TRUE(!unpack_channel_program(huge, error, static_cast<std::size_t>(-1)));
    EXPECT_TRUE(error.find("not enough memory") != std::string::npos);

    TmdContents tmd;
    tmd.boot_index = 1;
    tmd.contents = {{1, 1, 1, 0x1000}, {2, 2, 1, 0x3000}};
    const std::vector<std::uint8_t> invalid = {0x11, 0, 0, 0, 0, 0, 0, 0};
    ChannelProgram program;
    EXPECT_TRUE(choose_channel_program(tmd, {{1, 0x1000, invalid}, {2, 0x3000, dol_at(0x80004000, 0x2000)}},
                                       program, error));
    EXPECT_EQ(program.index, 2);

    // A plausible compression header is not proof of a program, even at
    // index 1 where a validated compressed DOL receives boot priority.
    const std::vector<std::uint8_t> false_program = {0x10, 0, 0x30, 0, 0, 'X'};
    EXPECT_TRUE(choose_channel_program(tmd, {{1, 0x1000, false_program}, {2, 0x3000, dol_at(0x80004000, 0x2000)}},
                                       program, error));
    EXPECT_EQ(program.index, 2);

    // Literal-encode a real DOL. Selection only receives the first 4 KiB
    // of compressed input, as the Wii scanner does for large contents.
    std::vector<std::uint8_t> image = dol_at(0x80004000, 0x1000);
    image.resize(0x1100);
    std::vector<std::uint8_t> compressed = {0x10, 0, 0x11, 0};
    for (std::size_t at = 0; at < image.size(); at += 8) {
        compressed.push_back(0);
        const std::size_t end = std::min(at + 8, image.size());
        compressed.insert(compressed.end(), image.begin() + at, image.begin() + end);
    }
    compressed.resize(kProgramHeadBytes);
    EXPECT_TRUE(choose_channel_program(tmd, {{1, 0x2000, compressed}, {2, 0x3000, dol_at(0x80004000, 0x2000)}},
                                       program, error));
    EXPECT_EQ(program.index, 1);
    EXPECT_EQ(program.dol.image_size(), 0x1100u);
}

void test_compression_back_references() {
    struct Example {
        std::vector<std::uint8_t> packed;
        std::string plain;
    };
    const std::vector<Example> examples = {
        {{0x10, 9, 0, 0, 0x10, 'A', 'B', 'C', 0x30, 0x02}, "ABCABCABC"},
        {{0x10, 9, 0, 0, 0x40, 'A', 0x50, 0}, std::string(9, 'A')},
        {{0x11, 4, 0, 0, 0x40, 'A', 0x20, 0}, std::string(4, 'A')},
        {{0x11, 18, 0, 0, 0x40, 'A', 0, 0, 0}, std::string(18, 'A')},
        {{0x11, 0x12, 1, 0, 0x40, 'A', 0x10, 0, 0, 0}, std::string(274, 'A')},
        // All three length fields of the long form contribute to 0x1234 + 273.
        {{0x11, 0x46, 0x13, 0, 0x40, 'B', 0x11, 0x23, 0x40, 0}, std::string(4934, 'B')},
    };
    std::string error;
    for (const Example& example : examples) {
        std::vector<std::uint8_t> decoded = example.packed;
        EXPECT_TRUE(unpack_channel_program(decoded, error));
        EXPECT_TRUE(std::string(decoded.begin(), decoded.end()) == example.plain);
        // Every incomplete token must fail without replacing the input.
        for (std::size_t size = 4; size < example.packed.size(); ++size) {
            const std::vector<std::uint8_t> truncated(example.packed.begin(), example.packed.begin() + size);
            decoded = truncated;
            EXPECT_TRUE(!unpack_channel_program(decoded, error));
            EXPECT_TRUE(decoded == truncated);
        }
        decoded = example.packed;
        EXPECT_TRUE(!unpack_channel_program(decoded, error, example.plain.size() - 1));
        EXPECT_TRUE(decoded == example.packed);
    }
    std::vector<std::uint8_t> before_start = {0x11, 4, 0, 0, 0x80, 0x20, 0};
    EXPECT_TRUE(!unpack_channel_program(before_start, error));
}

void test_program() {
    TmdContents tmd;
    tmd.boot_index = 1;
    // 0 banner, 1 a small loader, 2 the game, 3 an archive, 4 shared.
    tmd.contents = {{0, 0, 1, 0x40000}, {1, 1, 1, 0x3000}, {2, 2, 1, 0x300000}, {3, 3, 1, 0x800000},
                    {4, 4, 0x8001, 0x900000}};
    std::vector<std::uint8_t> archive(0x100, 0);
    riftwii::put_be32(archive.data(), 0x55AA382D);
    std::vector<ContentStart> starts = {
        {0, 0x40000, dol_at(0x80004000, 0x1000)},  // the banner is never the program, DOL or not
        {1, 0x3000, dol_at(0x80004000, 0x2000)},
        {2, 0x300000, dol_at(0x80004000, 0x2FF000)},
        {3, 0x800000, archive},
        {4, 0x900000, dol_at(0x80004000, 0x8FF000)},  // shared: not the title's own
    };
    ChannelProgram program;
    std::string error;
    EXPECT_TRUE(choose_channel_program(tmd, starts, program, error));
    EXPECT_EQ(program.index, 2);
    EXPECT_TRUE(program.past_loader);
    EXPECT_EQ(program.dol.entry, 0x80004000u);

    // Only the boot content is a DOL (a Virtual Console emulator).
    starts.erase(starts.begin() + 2);
    EXPECT_TRUE(choose_channel_program(tmd, starts, program, error));
    EXPECT_EQ(program.index, 1);
    EXPECT_TRUE(!program.past_loader);

    // A header whose text runs past its file is not taken.
    starts[1].head = dol_at(0x80004000, 0x4000);
    EXPECT_TRUE(!choose_channel_program(tmd, starts, program, error));
    EXPECT_TRUE(!error.empty());

    // The error says what each content was instead.
    std::vector<std::uint8_t> elf(0x100, 0);
    elf[0] = 0x7F;
    elf[1] = 'E';
    elf[2] = 'L';
    elf[3] = 'F';
    EXPECT_TRUE(!choose_channel_program(tmd, {{1, 0x3000, elf}, {3, 0x800000, archive}}, program, error));
    EXPECT_TRUE(error.find("1: an ELF program") != std::string::npos);
    EXPECT_TRUE(error.find("3: a U8 archive") != std::string::npos);

    // A plain DOL wins over a bigger content read only leniently (two of
    // its sections overlap).
    {
        std::vector<std::uint8_t> loose = dol_at(0x80004000, 0x7FE000);
        riftwii::put_be32(loose.data() + 0x04, 0x100);       // a second text section...
        riftwii::put_be32(loose.data() + 0x4C, 0x80005000);  // ...over the first: the strict reading refuses it
        riftwii::put_be32(loose.data() + 0x94, 0x2000);
        EXPECT_TRUE(choose_channel_program(tmd, {{1, 0x3000, dol_at(0x80004000, 0x2000)}, {3, 0x800000, loose}}, program, error));
        EXPECT_EQ(program.index, 1);
        EXPECT_EQ(program.format, std::string("DOL"));
        EXPECT_TRUE(channel_codes_refusal(program).empty());

        // Alone, it is taken, but the cheats stay off for it: it may be a
        // loader that starts the game from elsewhere (Fluidity).
        EXPECT_TRUE(choose_channel_program(tmd, {{3, 0x800000, loose}}, program, error));
        EXPECT_EQ(program.index, 3);
        EXPECT_TRUE(dol_read_leniently(program.format));
        EXPECT_TRUE(!dol_read_leniently("DOL"));
        EXPECT_TRUE(channel_codes_refusal(program).find("content 3 was read only leniently") != std::string::npos);
    }

    // A content the TMD does not list is not taken either.
    EXPECT_TRUE(!choose_channel_program(tmd, {{7, 0x300000, dol_at(0x80004000, 0x1000)}}, program, error));
}

// A DOL packed as literal-only LZ77 (type 0x10), with the "LZ77" tag in front.
std::vector<std::uint8_t> lz77_wrapped(std::vector<std::uint8_t> image) {
    image.resize(0x1100);  // header + text, so the header's sections fit the file
    std::vector<std::uint8_t> packed = {'L', 'Z', '7', '7', 0x10,
                                        static_cast<std::uint8_t>(image.size() & 0xFF),
                                        static_cast<std::uint8_t>((image.size() >> 8) & 0xFF),
                                        static_cast<std::uint8_t>((image.size() >> 16) & 0xFF)};
    for (std::size_t at = 0; at < image.size(); at += 8) {
        packed.push_back(0);  // eight literals follow
        const std::size_t end = std::min(at + 8, image.size());
        packed.insert(packed.end(), image.begin() + at, image.begin() + end);
    }
    return packed;
}

// A channel with a banner (content 0) and one program (content 1, the boot
// index) of `program_size` bytes.
TmdContents one_program_channel(std::uint64_t program_size) {
    TmdContents tmd;
    tmd.boot_index = 1;
    tmd.contents = {{0, 0, 1, 0x40000}, {1, 1, 1, program_size}};
    return tmd;
}

// Where the extras' blobs may start in a channel game: above RiftWii,
// and above any of the program that loads past it.
void test_extras_floor() {
    constexpr std::uint32_t kLoaderEnd = 0x81200000;
    DolHeader dol;
    // The usual program, low in MEM1 (Bit.Trip Void's starts at 0x80003400):
    // the floor is RiftWii's end.
    dol.sections[0] = DolSection{0x100, 0x80003400, 0x200000, true};
    dol.sections[7] = DolSection{0x200100, 0x80203400, 0x40000, false};
    dol.bss_address = 0x80243400;
    dol.bss_size = 0x100000;
    EXPECT_EQ(channel_extras_floor(dol, kLoaderEnd), kLoaderEnd);

    // A data section above RiftWii: the blobs go above it, 32-byte aligned.
    dol.sections[8] = DolSection{0x240100, 0x81300000, 0x1001, false};
    EXPECT_EQ(channel_extras_floor(dol, kLoaderEnd), 0x81301020u);

    // A BSS that reaches higher still.
    dol.bss_address = 0x81301020;
    dol.bss_size = 0x20000;
    EXPECT_EQ(channel_extras_floor(dol, kLoaderEnd), 0x81321020u);

    // A program up to the top of MEM1 leaves no room at all.
    dol.bss_size = 0x81800000 - 0x81301020;
    EXPECT_EQ(channel_extras_floor(dol, kLoaderEnd), 0x81800000u);

    // MEM2 parts (refused by the loader anyway) and empty sections do not count.
    DolHeader mem2;
    mem2.sections[0] = DolSection{0x100, 0x80004000, 0x1000, true};
    mem2.sections[8] = DolSection{0x1100, 0x90000000, 0x100000, false};
    mem2.sections[9] = DolSection{0, 0x81700000, 0, false};
    EXPECT_EQ(channel_extras_floor(mem2, kLoaderEnd), kLoaderEnd);

    // An unaligned end of RiftWii's memory is rounded up too.
    EXPECT_EQ(channel_extras_floor(mem2, 0x81200004), 0x81200020u);
}

}  // namespace

void test_unlisted_verdict() {
    // A forwarder: small, with an app path inside.
    std::vector<std::uint8_t> forwarder(20000, 0);
    const char path[] = "sd:/apps/Nintendont/boot.dol";
    std::copy(path, path + sizeof path - 1, forwarder.begin() + 4000);
    const TmdContents small = one_program_channel(forwarder.size());
    const ChannelVerdict fwd = judge_unlisted_channel("WWND", small, {{1, forwarder.size(), forwarder}});
    EXPECT_TRUE(fwd.left_out);
    EXPECT_TRUE(fwd.reason.find("sd:/apps/Nintendont/boot.dol") != std::string::npos);

    // TIME, a tester's custom inject: a small low-loading DOL with no
    // forwarder text passes every rule and is listed; a known homebrew code
    // is left out by rule 1 whatever its program holds.
    const std::vector<std::uint8_t> inject_program = dol_at(0x80004000);
    const TmdContents inject = one_program_channel(inject_program.size());
    EXPECT_TRUE(!judge_unlisted_channel("TIME", inject, {{1, inject_program.size(), inject_program}}).left_out);
    const ChannelVerdict homebrew = judge_unlisted_channel("LULZ", inject, {{1, inject_program.size(), inject_program}});
    EXPECT_TRUE(homebrew.left_out);
    EXPECT_TRUE(homebrew.rule == 1);

    // A missing program: nothing read for the boot content, a boot index the
    // TMD does not list, or a shared one. Left out, whatever the code.
    EXPECT_TRUE(judge_unlisted_channel("NZLX", small, {}).left_out);
    EXPECT_TRUE(judge_unlisted_channel("NZLX", small, {}).reason.find("not on the Wii") != std::string::npos);
    EXPECT_TRUE(judge_unlisted_channel("NZLX", small, {}).rule == 2);
    EXPECT_TRUE(judge_unlisted_channel("NZLX", small, {}).unread_content_id != 0);
    EXPECT_TRUE(judge_unlisted_channel("NZLX", small, {{1, 0, {}}}).left_out);  // read, but empty
    EXPECT_TRUE(judge_unlisted_channel("NZLX", small, {{0, 0x40000, dol_at(0x80004000)}}).left_out);  // only the banner
    TmdContents no_boot = small;
    no_boot.boot_index = 5;
    EXPECT_TRUE(judge_unlisted_channel("NZLX", no_boot, {{1, forwarder.size(), forwarder}}).left_out);
    TmdContents shared = small;
    shared.contents[1].type = 0x8001;
    EXPECT_TRUE(judge_unlisted_channel("NZLX", shared, {{1, forwarder.size(), forwarder}}).left_out);

    // Retro Rewind's channel: a 3 MB DOL loading at 0x81000000. Too big to be
    // a forwarder, but homebrew by where it loads.
    const TmdContents big = one_program_channel(3u << 20);
    const ChannelVerdict loader = judge_unlisted_channel("WRET", big, {{1, 3u << 20, dol_at(0x81000000)}});
    EXPECT_TRUE(loader.left_out);
    EXPECT_TRUE(loader.reason.find("0x81000000") != std::string::npos);
    // Any section counts, a data one too (the third data slot, at 0x48 + 7*4 + ...).
    std::vector<std::uint8_t> data_high = dol_at(0x80004000);
    riftwii::put_be32(data_high.data() + 0x1C, 0x2000);   // a data section's file offset
    riftwii::put_be32(data_high.data() + 0x64, 0x80A00000);
    riftwii::put_be32(data_high.data() + 0xAC, 0x100);
    EXPECT_TRUE(judge_unlisted_channel("WRET", big, {{1, 3u << 20, data_high}}).left_out);
    // The loader a past-loader program sits behind is what is judged: a small
    // boot DOL low, the real program (the biggest DOL) high.
    TmdContents behind;
    behind.boot_index = 1;
    behind.contents = {{0, 0, 1, 0x40000}, {1, 1, 1, 0x3000}, {2, 2, 1, 3u << 20}};
    EXPECT_TRUE(judge_unlisted_channel("WRET", behind, {{1, 0x3000, dol_at(0x80004000, 0x1000)},
                                                         {2, 3u << 20, dol_at(0x81000000)}})
                    .left_out);

    // A forwarder in two stages, as Nintendont's own channel (WWND) on a
    // player's vWii: a 4,800-byte boot DOL with no path, which starts a
    // 553,600-byte DOL naming "%s:/apps/Nintendont/boot.dol" 477 KB in.
    TmdContents staged;
    staged.boot_index = 1;
    staged.contents = {{0, 0, 1, 0x40000}, {1, 1, 1, 4800}, {2, 2, 1, 553600}};
    std::vector<std::uint8_t> first_stage = dol_at(0x80004000, 0x1000);
    first_stage.resize(4800);
    std::vector<std::uint8_t> second_stage = dol_at(0x80004000, 0x80000);
    second_stage.resize(553600);
    const char nintendont[] = "%s:/apps/Nintendont/boot.dol";
    std::copy(nintendont, nintendont + sizeof nintendont - 1, second_stage.begin() + 0x77428);
    std::vector<std::uint8_t> second_head(second_stage.begin(), second_stage.begin() + 0x100);
    // With only the second stage's header (what the listing reads first), it
    // is the content to read whole, and not yet a forwarder (the path is past it).
    EXPECT_EQ(forwarder_second_stage(staged, {{1, 4800, first_stage}, {2, 553600, second_head}}), 2);
    EXPECT_TRUE(!judge_unlisted_channel("WWND", staged, {{1, 4800, first_stage}, {2, 553600, second_head}}).left_out);
    // Read whole: left out by rule 4, naming the app.
    const ChannelVerdict two_stage =
        judge_unlisted_channel("WWND", staged, {{1, 4800, first_stage}, {2, 553600, second_stage}});
    EXPECT_TRUE(two_stage.left_out);
    EXPECT_EQ(two_stage.rule, 4);
    EXPECT_TRUE(two_stage.reason.find("/apps/Nintendont/boot.dol") != std::string::npos);
    // A second stage naming "boot.dol" but not under /apps/ is a game's text.
    std::vector<std::uint8_t> no_apps = second_stage;
    const char loose[] = "data/boot.dol\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0";
    std::copy(loose, loose + sizeof loose - 1, no_apps.begin() + 0x77428);
    EXPECT_TRUE(!judge_unlisted_channel("WWND", staged, {{1, 4800, first_stage}, {2, 553600, no_apps}}).left_out);
    // A WiiWare game behind a small loader: its program is megabytes, never read
    // whole, never a forwarder, even with a path in it.
    TmdContents wiiware = staged;
    wiiware.contents[2].size = 3u << 20;
    EXPECT_EQ(forwarder_second_stage(wiiware, {{1, 4800, first_stage}, {2, 3u << 20, second_head}}), -1);
    EXPECT_TRUE(!judge_unlisted_channel("WGOE", wiiware, {{1, 4800, first_stage}, {2, 3u << 20, second_stage}}).left_out);
    // A boot content over kForwarderMaxBytes is no forwarder's first stage.
    TmdContents big_boot = staged;
    big_boot.contents[1].size = 300000;
    EXPECT_EQ(forwarder_second_stage(big_boot, {{1, 300000, first_stage}, {2, 553600, second_head}}), -1);
    // A single-stage program has no second stage.
    EXPECT_EQ(forwarder_second_stage(small, {{1, forwarder.size(), forwarder}}), -1);

    // A Virtual Console inject: a 3 MB DOL at 0x80004000, no path. A game.
    EXPECT_TRUE(!judge_unlisted_channel("NZLX", big, {{1, 3u << 20, dol_at(0x80004000)}}).left_out);
    // Just under the line is still a game; a bigger emulator reaching 0x809FFFFF too.
    EXPECT_TRUE(!judge_unlisted_channel("NZLX", big, {{1, 3u << 20, dol_at(0x80900000)}}).left_out);
    // Even a program holding the text of a path is a game when it is big.
    std::vector<std::uint8_t> with_path = dol_at(0x80004000);
    with_path.resize(0x1000);
    std::copy(path, path + sizeof path - 1, with_path.begin() + 0x200);
    EXPECT_TRUE(!judge_unlisted_channel("NZLX", big, {{1, 3u << 20, with_path}}).left_out);

    // 0x80003100 is libogc's default start for homebrew, but nothing shows
    // retail never uses it, so it counts as a game.
    EXPECT_TRUE(!judge_unlisted_channel("NZLX", big, {{1, 3u << 20, dol_at(0x80003100)}}).left_out);

    // A small program without any path is a game too (not a DOL, too).
    std::vector<std::uint8_t> plain(20000, 0x41);
    EXPECT_TRUE(!judge_unlisted_channel("NZLX", small, {{1, plain.size(), plain}}).left_out);

    // An ELF is judged by the path rule only.
    std::vector<std::uint8_t> elf(20000, 0);
    elf[0] = 0x7F;
    elf[1] = 'E';
    elf[2] = 'L';
    elf[3] = 'F';
    EXPECT_TRUE(!judge_unlisted_channel("NZLX", small, {{1, elf.size(), elf}}).left_out);
    std::copy(path, path + sizeof path - 1, elf.begin() + 3000);
    EXPECT_TRUE(judge_unlisted_channel("NZLX", small, {{1, elf.size(), elf}}).left_out);

    // A loader packed as LZ77 is judged by where it loads, like a plain DOL;
    // a normal game DOL, packed the same way, is still listed.
    for (std::uint32_t address : {0x80d38900u, 0x81000000u}) {
        const std::vector<std::uint8_t> packed = lz77_wrapped(dol_at(address));
        const ChannelVerdict packed_loader = judge_unlisted_channel("WRET", big, {{1, packed.size(), packed}});
        EXPECT_TRUE(packed_loader.left_out);
        EXPECT_TRUE(packed_loader.rule == 3);
    }
    const std::vector<std::uint8_t> packed_game = lz77_wrapped(dol_at(0x80004000));
    EXPECT_TRUE(!judge_unlisted_channel("NZLX", big, {{1, packed_game.size(), packed_game}}).left_out);

    // Known homebrew codes, whatever the program.
    EXPECT_TRUE(judge_unlisted_channel("LULZ", big, {{1, 3u << 20, dol_at(0x80004000)}}).left_out);
    EXPECT_TRUE(is_homebrew_code("UFTW"));
    // The Homebrew Channel under the title ID OHBC.
    EXPECT_TRUE(is_homebrew_code("OHBC"));
    // The Discross channel: a small, plain program that no section rule catches.
    EXPECT_TRUE(is_homebrew_code("CORD"));
    {
        const ChannelVerdict cord = judge_unlisted_channel("CORD", small, {{1, plain.size(), plain}});
        EXPECT_TRUE(cord.left_out);
        EXPECT_TRUE(cord.rule == 1);
    }
    // A GameTDB-listed game never reaches the verdict, and its code is no homebrew's.
    EXPECT_TRUE(!is_homebrew_code("WBME"));

    // The path shown is bounded.
    std::vector<std::uint8_t> endless(5000, 'a');
    std::copy(path, path + sizeof path - 1, endless.begin() + 2500);
    EXPECT_TRUE(forwarder_app_path(endless.data(), endless.size()).size() <= 60);
    EXPECT_EQ(forwarder_app_path(nullptr, 0), std::string());
}

void test_channel_bi2() {
    DolHeader program;
    program.sections[0] = {0x100, 0x80004000, 0x500000};
    program.bss_address = 0x80504000;
    program.bss_size = 0x100000;
    EXPECT_EQ(channel_bi2_address(program, 0x81300000), 0x817FE000u);

    // The reserved region is above both the live loader and the game's
    // BSS, including a BSS which reaches exactly to its lower boundary.
    program.bss_address = 0x817FC000;
    program.bss_size = 0x2000;
    EXPECT_EQ(channel_bi2_address(program, 0x81300000), 0x817FE000u);
    program.bss_size += 1;
    EXPECT_EQ(channel_bi2_address(program, 0x81300000), 0u);
    program.bss_size = 0;
    EXPECT_EQ(channel_bi2_address(program, 0x817FE001), 0u);

    // A section reaching into the region must never be zeroed for BI2.
    program.sections[1] = {0x500100, 0x817FE000, 32};
    EXPECT_EQ(channel_bi2_address(program, 0x81300000), 0u);
}

// The ticket offered when ES refuses the installed one: that title, no
// console, a zeroed signature over a part whose SHA-1 starts with zero.
void test_identify_ticket() {
    const std::uint64_t sm64 = title(kDownloadedChannels, "NAAE");
    const auto signed_part_hash = [](const std::vector<std::uint8_t>& t) {
        return sha1(t.data() + 0x140, t.size() - 0x140);
    };
    const auto all_zero = [](const std::vector<std::uint8_t>& t, std::size_t from, std::size_t count) {
        return std::all_of(t.begin() + from, t.begin() + from + count, [](std::uint8_t b) { return b == 0; });
    };

    // No installed ticket: the generic one, with the title filled in.
    const auto generic = make_identify_ticket({}, sm64);
    EXPECT_EQ(generic.size(), kSignedTicketBytes);
    EXPECT_EQ(riftwii::be64(generic.data() + 0x1DC), sm64);
    EXPECT_TRUE(all_zero(generic, 0x004, 0x100));
    EXPECT_EQ(signed_part_hash(generic)[0], 0);

    // Another console's ticket, two to the file: the first, with its
    // title key kept and its console and key exchange data cleared.
    std::vector<std::uint8_t> installed(kSignedTicketBytes * 2, 0x5A);
    riftwii::put_be32(installed.data(), 0x00010001);
    put64(installed.data() + 0x1DC, sm64);
    const auto made = make_identify_ticket(installed, sm64);
    EXPECT_EQ(made.size(), kSignedTicketBytes);
    EXPECT_EQ(riftwii::be64(made.data() + 0x1DC), sm64);
    EXPECT_TRUE(all_zero(made, 0x004, 0x100));
    EXPECT_TRUE(all_zero(made, 0x180, 0x3C));
    EXPECT_TRUE(all_zero(made, 0x1D8, 4));
    EXPECT_TRUE(std::equal(made.begin() + 0x1BF, made.begin() + 0x1CF, installed.begin() + 0x1BF));
    EXPECT_EQ(signed_part_hash(made)[0], 0);

    // Apart from identity and signature fields, preserve the installed
    // ticket byte for byte. In particular, changing the common-key index
    // without re-encrypting the title key would give ES the wrong key.
    for (std::uint8_t key_index : {0, 1, 2}) {
        installed[0x1F1] = key_index;
        const auto preserved = make_identify_ticket(installed, sm64);
        EXPECT_EQ(preserved[0x1F1], key_index);
        EXPECT_EQ(riftwii::be64(preserved.data() + 0x1D0), riftwii::be64(installed.data() + 0x1D0));
        EXPECT_EQ(preserved[0x1F4], installed[0x1F4]);
        EXPECT_EQ(preserved[0x21F], installed[0x21F]);
        EXPECT_EQ(preserved[0x222], installed[0x222]);
        EXPECT_EQ(signed_part_hash(preserved)[0], 0);
        for (std::size_t offset = 0; offset < kSignedTicketBytes; ++offset) {
            const bool changed_field = (offset >= 0x004 && offset < 0x104) ||
                                       (offset >= 0x180 && offset < 0x1BC) ||
                                       (offset >= 0x1D8 && offset < 0x1E4) ||
                                       (offset >= 0x220 && offset < 0x222);
            if (!changed_field) EXPECT_EQ(preserved[offset], installed[offset]);
        }
    }
    EXPECT_TRUE(std::all_of(generic.begin() + 0x222, generic.begin() + 0x262,
                           [](std::uint8_t byte) { return byte == 0xFF; }));
    EXPECT_EQ(generic[0x262], 0);
    EXPECT_EQ(generic[0x263], 0);
    EXPECT_TRUE(make_identify_ticket({0x5A}, sm64) == generic);

    // A ticket for another title takes the launched one's.
    put64(installed.data() + 0x1DC, title(kDownloadedChannels, "WA4E"));
    EXPECT_EQ(riftwii::be64(make_identify_ticket(installed, sm64).data() + 0x1DC), sm64);
}

// Every content but the optional ones (downloadable extras) is checked
// after ES_Identify: normal and shared contents both count.
void test_required_contents() {
    TmdContents tmd;
    tmd.contents = {{0, 0, 0x0001, 0, {}}, {1, 1, 0x0001, 0, {}}, {2, 5, 0x8001, 0, {}},
                    {3, 6, 0x4001, 0, {}}, {4, 7, 0x0001, 0, {}}};
    const auto needed = required_content_indexes(tmd);
    EXPECT_TRUE((needed == std::vector<std::uint16_t>{0, 1, 5, 7}));
    EXPECT_TRUE(required_content_indexes(TmdContents{}).empty());
}

// The Wii Menu's delete takes a channel's own contents and leaves its TMD.
void test_contents_deleted() {
    TmdContents tmd;
    tmd.contents = {{0, 0, 0x0001, 0, {}}, {1, 1, 0x0001, 0, {}}, {2, 2, 0x8001, 0, {}}};
    int results[3] = {-106, -106, 5};
    const auto open_content = [&](const TmdContent& content) { return results[content.index]; };
    // The shared content is another title's too: it says nothing.
    EXPECT_TRUE(channel_contents_deleted(tmd, open_content));
    // A file the Wii refuses to show is there.
    results[1] = -102;
    EXPECT_TRUE(!channel_contents_deleted(tmd, open_content));
    // Only the banner is left: broken, not deleted.
    results[0] = 3;
    results[1] = -106;
    EXPECT_TRUE(!channel_contents_deleted(tmd, open_content));
    // Nothing of its own to go by.
    tmd.contents = {{2, 2, 0x8001, 0, {}}};
    results[2] = -106;
    EXPECT_TRUE(!channel_contents_deleted(tmd, open_content));
    EXPECT_TRUE(!channel_contents_deleted(TmdContents{}, open_content));
}

int main() {
    test_contents_deleted();
    test_required_contents();
    test_identify_ticket();
    test_channel_bi2();
    test_extras_floor();
    test_codes();
    test_classify();
    test_tmd();
    test_wfs_game();
    test_paths();
    test_program();
    test_program_compression();
    test_compression_back_references();
    test_cheat_code();
    test_unlisted_verdict();
    if (g_failures == 0) std::cout << "nandchannel tests passed" << std::endl;
    return g_failures == 0 ? 0 : 1;
}
