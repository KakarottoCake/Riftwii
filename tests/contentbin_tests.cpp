// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// content.bin, a channel the Wii Menu moved to the SD card: finding the
// "Bk" header past the encrypted banner parts, which contents follow, each
// decrypted with the console's key, and a BootMii keys.bin. The keys are
// made up here: RiftWii carries no Nintendo key, and these tests need none.
#include "riftwii/byteorder.hpp"
#include "riftwii/contentbin.hpp"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

namespace {

void put64(std::uint8_t* p, std::uint64_t v) {
    riftwii::put_be32(p, std::uint32_t(v >> 32));
    riftwii::put_be32(p + 4, std::uint32_t(v));
}
void pad_to_64(std::vector<std::uint8_t>& v) { v.resize((v.size() + 63) & ~std::size_t(63), 0); }

const std::uint8_t kPrngKey[16] = {0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57,
                                   0x58, 0x59, 0x5A, 0x5B, 0x5C, 0x5D, 0x5E, 0x5F};
constexpr std::uint32_t kConsoleId = 0x0403AC68;
constexpr std::uint64_t kTitle = 0x0001000157424D45ull;  // WBME

struct Built {
    std::vector<std::uint8_t> file;
    std::vector<std::vector<std::uint8_t>> plain;  // each content's own bytes
};

// A content.bin of three content records: a banner, a shared content left
// out (as the Wii Menu leaves /shared1 on the Wii) and a program.
// `icon_bytes` is part B's size, which only the encrypted part A says.
Built build_content_bin(std::size_t icon_bytes) {
    Built b;
    b.plain.push_back(std::vector<std::uint8_t>(0x30, 0x11));
    b.plain.push_back(std::vector<std::uint8_t>(0x50, 0x22));
    std::vector<std::uint8_t> program(0x123);
    for (std::size_t i = 0; i < program.size(); ++i) program[i] = static_cast<std::uint8_t>(i * 7);
    b.plain.push_back(program);
    const std::uint16_t types[3] = {1, 0x8001, 1};

    std::vector<std::uint8_t> tmd(0x1E4 + 3 * 36, 0);
    put64(tmd.data() + 0x18C, kTitle);
    riftwii::put_be16(tmd.data() + 0x1DE, 3);
    riftwii::put_be16(tmd.data() + 0x1E0, 2);
    for (std::size_t i = 0; i < 3; ++i) {
        std::uint8_t* r = tmd.data() + 0x1E4 + i * 36;
        riftwii::put_be32(r, static_cast<std::uint32_t>(0x10 + i));
        riftwii::put_be16(r + 4, static_cast<std::uint16_t>(i));
        riftwii::put_be16(r + 6, types[i]);
        put64(r + 8, b.plain[i].size());
        const Sha1Digest h = sha1(b.plain[i].data(), b.plain[i].size());
        std::memcpy(r + 16, h.data(), 20);
    }

    std::vector<std::uint8_t> data;
    for (std::size_t i = 0; i < 3; ++i) {
        if (types[i] & 0x8000) continue;
        std::vector<std::uint8_t> c = b.plain[i];
        c.resize((c.size() + 15) & ~std::size_t(15), 0);
        std::uint8_t iv[16] = {};
        riftwii::put_be16(iv, static_cast<std::uint16_t>(i));
        Aes128(kPrngKey).cbc_encrypt(iv, c.data(), c.data(), c.size());
        data.insert(data.end(), c.begin(), c.end());
        pad_to_64(data);
    }

    // Parts A and B: noise, as they would read without the SD key. One
    // stretch looks like the "Bk" magic, to show the size check is needed.
    std::vector<std::uint8_t> parts_ab(0x640 + icon_bytes);
    for (std::size_t i = 0; i < parts_ab.size(); ++i) parts_ab[i] = static_cast<std::uint8_t>(i * 13 + 5);
    const std::uint8_t fake_magic[8] = {0, 0, 0, 0x70, 'B', 'k', 0, 1};
    std::memcpy(parts_ab.data() + 0x640, fake_magic, 8);
    pad_to_64(parts_ab);

    std::vector<std::uint8_t> certs(0x340, 0xCE);
    std::vector<std::uint8_t> bk(0x80, 0);
    riftwii::put_be32(bk.data(), 0x70);
    bk[4] = 'B';
    bk[5] = 'k';
    riftwii::put_be16(bk.data() + 6, 1);
    riftwii::put_be32(bk.data() + 0x08, kConsoleId);
    riftwii::put_be32(bk.data() + 0x14, static_cast<std::uint32_t>(tmd.size()));
    riftwii::put_be32(bk.data() + 0x18, static_cast<std::uint32_t>(data.size()));
    // Records 0 and 2 are in the file; the shared one (1) is not.
    bk[0x20] = 0x05;
    std::vector<std::uint8_t> padded_tmd = tmd;
    pad_to_64(padded_tmd);
    riftwii::put_be32(bk.data() + 0x1C, static_cast<std::uint32_t>(bk.size() + padded_tmd.size() + data.size() + certs.size()));

    for (const auto* part : {&parts_ab, &bk, &padded_tmd, &data, &certs})
        b.file.insert(b.file.end(), part->begin(), part->end());
    return b;
}

void test_layout_and_contents() {
    for (std::size_t icon : {std::size_t(0x40), std::size_t(0x1234), std::size_t(0x9000)}) {
        const Built b = build_content_bin(icon);
        ContentBinLayout layout;
        std::string error;
        EXPECT_TRUE(find_content_bin_layout(b.file.data(), b.file.size(), b.file.size(), layout, error));
        EXPECT_EQ(layout.bk_offset, (0x640 + icon + 63) & ~std::uint64_t(63));
        EXPECT_EQ(layout.console_id, kConsoleId);
        EXPECT_TRUE(content_bin_includes(layout, 0));
        EXPECT_TRUE(!content_bin_includes(layout, 1));
        EXPECT_TRUE(content_bin_includes(layout, 2));
        EXPECT_TRUE(!content_bin_includes(layout, 999));

        TmdContents tmd;
        EXPECT_TRUE(parse_tmd_contents(b.file.data() + layout.tmd_offset, layout.tmd_size, tmd, error));
        EXPECT_EQ(tmd.title_id, kTitle);
        std::vector<WadContentPlace> places;
        EXPECT_TRUE(content_bin_places(layout, tmd, places, error));
        EXPECT_EQ(places.size(), std::size_t(2));
        const std::size_t plain_of[2] = {0, 2};
        for (std::size_t i = 0; i < places.size() && i < 2; ++i) {
            std::vector<std::uint8_t> bytes(b.file.begin() + static_cast<long>(places[i].offset),
                                            b.file.begin() + static_cast<long>(places[i].offset + places[i].stored));
            WadContentDecrypter decrypter(kPrngKey, places[i].content);
            const std::size_t own = decrypter.decrypt(bytes.data(), bytes.size());
            const std::vector<std::uint8_t>& want = b.plain[plain_of[i]];
            EXPECT_EQ(own, want.size());
            EXPECT_TRUE(std::memcmp(bytes.data(), want.data(), want.size()) == 0);
            EXPECT_TRUE(decrypter.matches());
        }
    }
}

void test_bad_files() {
    const Built b = build_content_bin(0x200);
    ContentBinLayout layout;
    std::string error;
    // Cut short: the backup size no longer reaches the end.
    EXPECT_TRUE(!find_content_bin_layout(b.file.data(), b.file.size() - 64, b.file.size() - 64, layout, error));
    // The "Bk" header past the part of the file searched.
    EXPECT_TRUE(!find_content_bin_layout(b.file.data(), 0x700, b.file.size(), layout, error));
    // Not a content.bin at all.
    const std::vector<std::uint8_t> zeros(0x2000, 0);
    EXPECT_TRUE(!find_content_bin_layout(zeros.data(), zeros.size(), zeros.size(), layout, error));
    EXPECT_TRUE(!find_content_bin_layout(nullptr, 0, 0, layout, error));

    // A TMD whose program is bigger than the content data.
    EXPECT_TRUE(find_content_bin_layout(b.file.data(), b.file.size(), b.file.size(), layout, error));
    TmdContents tmd;
    EXPECT_TRUE(parse_tmd_contents(b.file.data() + layout.tmd_offset, layout.tmd_size, tmd, error));
    tmd.contents[2].size = 0x100000;
    std::vector<WadContentPlace> places;
    EXPECT_TRUE(!content_bin_places(layout, tmd, places, error));
    tmd.contents[2].size = 0xFFFFFFFFFFFFFFF0ull;
    EXPECT_TRUE(!content_bin_places(layout, tmd, places, error));

    // Another Wii's key: the hashes do not match.
    EXPECT_TRUE(parse_tmd_contents(b.file.data() + layout.tmd_offset, layout.tmd_size, tmd, error));
    EXPECT_TRUE(content_bin_places(layout, tmd, places, error));
    const std::uint8_t other[16] = {9};
    std::vector<std::uint8_t> bytes(b.file.begin() + static_cast<long>(places[1].offset),
                                    b.file.begin() + static_cast<long>(places[1].offset + places[1].stored));
    WadContentDecrypter bad(other, places[1].content);
    bad.decrypt(bytes.data(), bytes.size());
    EXPECT_TRUE(!bad.matches());
}

// The piece-at-a-time search over `file`'s first `searched` bytes, pieces
// of `piece_bytes`, as MovedChannel::open runs it.
ContentBinPiece search_in_pieces(const std::vector<std::uint8_t>& file, std::size_t searched, std::size_t piece_bytes,
                                 ContentBinLayout& layout, std::string& error) {
    std::uint64_t offset = 0;
    for (;;) {
        const std::size_t length = std::min<std::size_t>(piece_bytes, searched - static_cast<std::size_t>(offset));
        std::uint64_t next_offset = 0;
        const ContentBinPiece found =
            search_content_bin_piece(file.data() + offset, length, offset, file.size(), layout, next_offset, error);
        if (found != ContentBinPiece::kKeepLooking || offset + length >= searched) return found;
        EXPECT_TRUE(next_offset > offset);
        // At most to the piece's end, or to part A's end, where headers start.
        EXPECT_TRUE(next_offset <= std::max<std::uint64_t>(offset + length, kContentBinPartABytes));
        // The same stops as MovedChannel's loop.
        if (next_offset <= offset || next_offset >= searched) return found;
        offset = next_offset;
    }
}

void test_search_in_pieces() {
    // Wherever the header lies against the pieces' ends, the pieces find
    // the same header as one search over the whole start.
    const std::size_t piece_sizes[] = {0xC0, 0x100, 0x1000, 0x1234, 0x10000};
    for (std::size_t icon = 0x40; icon <= 0x2000; icon += 0x40) {
        const Built b = build_content_bin(icon);
        ContentBinLayout whole;
        std::string error;
        EXPECT_TRUE(find_content_bin_layout(b.file.data(), b.file.size(), b.file.size(), whole, error));
        for (const std::size_t piece : piece_sizes) {
            ContentBinLayout layout;
            EXPECT_TRUE(search_in_pieces(b.file, b.file.size(), piece, layout, error) == ContentBinPiece::kFound);
            EXPECT_EQ(layout.bk_offset, whole.bk_offset);
            EXPECT_EQ(layout.tmd_size, whole.tmd_size);
            EXPECT_EQ(layout.data_size, whole.data_size);
        }
    }

    // A header that ends one byte past the part searched is not found.
    const Built b = build_content_bin(0x1000);
    ContentBinLayout layout;
    std::string error;
    EXPECT_TRUE(find_content_bin_layout(b.file.data(), b.file.size(), b.file.size(), layout, error));
    const std::size_t short_of_header = static_cast<std::size_t>(layout.bk_offset + kContentBinBkBytes - 1);
    for (const std::size_t piece : piece_sizes) {
        EXPECT_TRUE(search_in_pieces(b.file, short_of_header, piece, layout, error) == ContentBinPiece::kKeepLooking);
        EXPECT_TRUE(error.find("not found") != std::string::npos);
        EXPECT_TRUE(search_in_pieces(b.file, short_of_header + 1, piece, layout, error) == ContentBinPiece::kFound);
    }

    // The first header whose backup size fits decides, as in one search:
    // one with an impossible TMD size before the real header fails the
    // file even when the two are in different pieces, or it straddles two.
    for (const std::size_t decoy : {std::size_t(0x680), std::size_t(0xFC0), std::size_t(0x1000)}) {
        Built bad = build_content_bin(0x1000);
        std::uint8_t* fake = bad.file.data() + decoy;
        const std::uint8_t magic[8] = {0, 0, 0, 0x70, 'B', 'k', 0, 1};
        std::memcpy(fake, magic, sizeof magic);
        riftwii::put_be32(fake + 0x14, 0x10);  // no TMD is this small
        riftwii::put_be32(fake + 0x1C, static_cast<std::uint32_t>(bad.file.size() - decoy));
        EXPECT_TRUE(!find_content_bin_layout(bad.file.data(), bad.file.size(), bad.file.size(), layout, error));
        const std::string whole_error = error;
        for (const std::size_t piece : piece_sizes) {
            EXPECT_TRUE(search_in_pieces(bad.file, bad.file.size(), piece, layout, error) == ContentBinPiece::kNotOne);
            EXPECT_EQ(error, whole_error);
        }
    }

    // A file too small to be one says so from its first piece.
    const std::vector<std::uint8_t> tiny(0x100, 0);
    EXPECT_TRUE(search_in_pieces(tiny, tiny.size(), 0x1000, layout, error) == ContentBinPiece::kNotOne);
}

void test_bootmii_keys() {
    std::vector<std::uint8_t> keys(0x400, 0);
    const char header[] = "BackupMii v1, ConsoleID: 0403ac68\n";
    std::memcpy(keys.data(), header, sizeof header - 1);
    riftwii::put_be32(keys.data() + 0x100 + 0x24, kConsoleId);
    std::memcpy(keys.data() + 0x100 + 0x68, kPrngKey, 16);
    BackupKey key;
    EXPECT_TRUE(parse_bootmii_keys(keys.data(), keys.size(), key));
    EXPECT_EQ(key.console_id, kConsoleId);
    EXPECT_TRUE(std::memcmp(key.prng, kPrngKey, 16) == 0);
    EXPECT_TRUE(!parse_bootmii_keys(keys.data(), 0x150, key));
    std::vector<std::uint8_t> blank(0x400, 0);
    EXPECT_TRUE(!parse_bootmii_keys(blank.data(), blank.size(), key));

    // Dolphin's default console: a real console ID with an all-zero PRNG key.
    std::vector<std::uint8_t> dolphin(0x400, 0);
    std::memcpy(dolphin.data(), header, sizeof header - 1);
    riftwii::put_be32(dolphin.data() + 0x100 + 0x24, kConsoleId);
    BackupKey zero_key;
    EXPECT_TRUE(parse_bootmii_keys(dolphin.data(), dolphin.size(), zero_key));
    EXPECT_EQ(zero_key.console_id, kConsoleId);
    const std::uint8_t zeros[16] = {};
    EXPECT_TRUE(std::memcmp(zero_key.prng, zeros, 16) == 0);
}

void test_matches_tmd() {
    const Built b = build_content_bin(0x200);
    ContentBinLayout layout;
    std::string error;
    EXPECT_TRUE(find_content_bin_layout(b.file.data(), b.file.size(), b.file.size(), layout, error));
    TmdContents moved;
    EXPECT_TRUE(parse_tmd_contents(b.file.data() + layout.tmd_offset, layout.tmd_size, moved, error));
    TmdContents installed = moved;
    EXPECT_TRUE(content_bin_matches_tmd(moved, installed, error));
    // The channel was updated on the Wii after it was moved.
    installed.contents[2].sha1[0] ^= 1;
    EXPECT_TRUE(!content_bin_matches_tmd(moved, installed, error));
    installed = moved;
    installed.contents[2].size += 0x10;
    EXPECT_TRUE(!content_bin_matches_tmd(moved, installed, error));
    installed = moved;
    installed.contents[0].id = 0x99;
    EXPECT_TRUE(!content_bin_matches_tmd(moved, installed, error));
    installed = moved;
    installed.contents[1].type = 1;
    EXPECT_TRUE(!content_bin_matches_tmd(moved, installed, error));
    installed = moved;
    installed.contents.pop_back();
    EXPECT_TRUE(!content_bin_matches_tmd(moved, installed, error));
    installed = moved;
    installed.title_id ^= 1;
    EXPECT_TRUE(!content_bin_matches_tmd(moved, installed, error));
}

void test_staged_paths() {
    std::uint64_t title = 0;
    std::uint32_t content = 0;
    EXPECT_TRUE(parse_staged_content_path("/title/00010001/57424d45/content/0000001a.app", title, content));
    EXPECT_EQ(title, kTitle);
    EXPECT_EQ(content, 0x1Au);
    EXPECT_TRUE(!parse_staged_content_path("/title/00010001/57424d45/content/title.tmd", title, content));
    EXPECT_TRUE(!parse_staged_content_path("/title/00010001/57424d45/content/00000002.app.bak", title, content));
    EXPECT_TRUE(!parse_staged_content_path("/title/00010001/57424d45/content/2.app", title, content));
    EXPECT_TRUE(!parse_staged_content_path("/title/00010001/57424D45/content/00000002.app", title, content));
    EXPECT_TRUE(!parse_staged_content_path("/title/00010001/57424d45/data/00000002.app", title, content));
    // Not a channel: a system title (IOS 58) or a disc game's.
    EXPECT_TRUE(!parse_staged_content_path("/title/00000001/0000003a/content/00000002.app", title, content));
    EXPECT_TRUE(!parse_staged_content_path("/title/00010000/52534245/content/00000002.app", title, content));
    EXPECT_TRUE(!parse_staged_content_path("", title, content));

    // All channel types and the full 32-bit range round-trip through the
    // writer. This includes leading zeros and letters in both fields.
    constexpr std::uint32_t values[] = {0, 1, 0x1234ABCDu, 0x7FFFFFFFu, 0xFFFFFFFFu};
    for (const std::uint32_t type : kChannelTitleTypes) {
        for (const std::uint32_t lower : values) {
            const std::uint64_t expected_title = (std::uint64_t(type) << 32) | lower;
            for (const std::uint32_t expected_content : values) {
                const std::string path = nand_content_path(expected_title, expected_content);
                EXPECT_TRUE(parse_staged_content_path(path, title, content));
                EXPECT_EQ(title, expected_title);
                EXPECT_EQ(content, expected_content);
            }
        }
    }

    // A damaged cleanup-list entry must never become another file to
    // delete. Reject truncation and invalid bytes anywhere, including NUL.
    const std::string canonical = nand_content_path(kTitle, 0x1Au);
    title = kTitle;
    content = 0x1Au;
    for (std::size_t length = 0; length < canonical.size(); ++length) {
        EXPECT_TRUE(!parse_staged_content_path(canonical.substr(0, length), title, content));
    }
    constexpr char invalid_bytes[] = {'\0', ' ', '+', 'g', 'A'};
    for (std::size_t at = 0; at < canonical.size(); ++at) {
        for (const char invalid : invalid_bytes) {
            std::string damaged = canonical;
            damaged[at] = invalid;
            EXPECT_TRUE(!parse_staged_content_path(damaged, title, content));
            EXPECT_EQ(title, kTitle);
            EXPECT_EQ(content, 0x1Au);
        }
    }
}

void test_card_check_notes() {
    StagedCardCheck check;
    check.path = "/title/00010001/57424d45/content/00000010.app";
    check.console_id = 0x0403AC68;
    check.key_check = 0x01234567;
    check.index = 0x0102;
    check.offset = 0x1A40;
    check.size = 0x123450;
    check.crc32 = 0xDEADBEEF;
    for (std::size_t i = 0; i < check.sha1.size(); ++i) check.sha1[i] = static_cast<std::uint8_t>(i * 17);
    const std::string line = format_staged_card_check(check);
    EXPECT_EQ(line, std::string("/title/00010001/57424d45/content/00000010.app 0403ac68 01234567 00000102 00001a40 "
                                "00123450 deadbeef 00112233445566778899aabbccddeeff10213243"));
    EXPECT_EQ(line.size(), kStagedCardCheckBytes);
    StagedCardCheck back;
    EXPECT_TRUE(parse_staged_card_check(line, back));
    EXPECT_EQ(back.path, check.path);
    EXPECT_EQ(back.console_id, check.console_id);
    EXPECT_EQ(back.key_check, check.key_check);
    EXPECT_EQ(back.index, check.index);
    EXPECT_EQ(back.offset, check.offset);
    EXPECT_EQ(back.size, check.size);
    EXPECT_EQ(back.crc32, check.crc32);
    EXPECT_TRUE(back.sha1 == check.sha1);

    // Anything else is not a note: a cleanup that can't read one reads the
    // card's copy back in full.
    EXPECT_TRUE(!parse_staged_card_check("", back));
    EXPECT_TRUE(!parse_staged_card_check(line.substr(0, line.size() - 1), back));
    EXPECT_TRUE(!parse_staged_card_check(line + "0", back));
    EXPECT_TRUE(!parse_staged_card_check(line + " ", back));
    std::string upper = line;
    upper[upper.size() - 1] = 'F';
    EXPECT_TRUE(!parse_staged_card_check(upper, back));
    std::string no_space = line;
    no_space[check.path.size()] = '_';
    EXPECT_TRUE(!parse_staged_card_check(no_space, back));
    std::string big_index = line;
    big_index[check.path.size() + 1 + 2 * 9] = '1';  // an index past 16 bits
    EXPECT_TRUE(!parse_staged_card_check(big_index, back));
    std::string other_title = line;
    other_title[7] = '9';  // not a channel's title type
    EXPECT_TRUE(!parse_staged_card_check(other_title, back));

    // The key check tells keys apart. FIPS-197's AES-128 example: the
    // all-zero key encrypts a zero block to 66e94bd4ef8a2c3b...
    const std::uint8_t zero_key[16] = {};
    EXPECT_EQ(content_key_check(zero_key), 0x66E94BD4u);
    std::uint8_t other_key[16] = {};
    other_key[15] = 1;
    EXPECT_TRUE(content_key_check(other_key) != content_key_check(zero_key));

    // A field that does not fit, or a path staging never writes, gives no line.
    StagedCardCheck far = check;
    far.offset = 0x100000000ull;
    EXPECT_TRUE(format_staged_card_check(far).empty());
    StagedCardCheck elsewhere = check;
    elsewhere.path = "/shared1/00000010.app";
    EXPECT_TRUE(format_staged_card_check(elsewhere).empty());
}

void test_path() {
    EXPECT_EQ(content_bin_path("WBME"), std::string("/private/wii/title/WBME/content.bin"));
}

}  // namespace

int main() {
    test_layout_and_contents();
    test_bad_files();
    test_search_in_pieces();
    test_bootmii_keys();
    test_matches_tmd();
    test_staged_paths();
    test_card_check_notes();
    test_path();
    if (g_failures == 0) std::cout << "contentbin tests passed" << std::endl;
    return g_failures == 0 ? 0 : 1;
}
