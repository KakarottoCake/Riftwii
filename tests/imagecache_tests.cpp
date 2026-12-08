// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The scan's cache of opened game images (riftwii/imagecache.hpp): written
// and read back, and every way a damaged file gives no entries at all.
#include "riftwii/imagecache.hpp"

#include <iostream>

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { \
    std::cerr << "Failed: " #condition " at line " << __LINE__ << '\n'; \
    ++failures; \
} } while (0)

using riftwii::CachedImage;

static std::vector<CachedImage> Sample() {
    CachedImage wii;
    wii.size = 4699979776ull;
    wii.modified = 1767225600ull;
    wii.id = "RMCE01";
    wii.revision = 1;
    wii.title = "MARIO KART WII";
    wii.path = "usb1:/games/Mario Kart.iso";
    CachedImage gamecube;
    gamecube.size = 1459978240ull;
    gamecube.modified = 1767225601ull;
    gamecube.id = "GALE01";
    gamecube.revision = 2;
    gamecube.disc_number = 1;
    gamecube.gamecube = true;
    gamecube.path = "sd:/wbfs/Melee/game.iso";
    return {wii, gamecube};
}

static void RoundTrip() {
    const std::vector<CachedImage> written = Sample();
    std::vector<CachedImage> read;
    CHECK(riftwii::parse_image_cache(riftwii::serialize_image_cache(written), read));
    CHECK(read.size() == 2);
    if (read.size() != 2) return;
    for (std::size_t i = 0; i < 2; ++i) {
        CHECK(read[i].size == written[i].size);
        CHECK(read[i].modified == written[i].modified);
        CHECK(read[i].id == written[i].id);
        CHECK(read[i].revision == written[i].revision);
        CHECK(read[i].disc_number == written[i].disc_number);
        CHECK(read[i].gamecube == written[i].gamecube);
        CHECK(read[i].title == written[i].title);
        CHECK(read[i].path == written[i].path);
    }
}

// Every field at its longest: the line is still one the reader takes back.
static void LongestEntryRoundTrips() {
    CachedImage longest;
    longest.size = 18446744073709551615ull;
    longest.modified = 18446744073709551615ull;
    longest.id = "RMCE01";
    longest.revision = 255;
    longest.disc_number = 255;
    longest.title = std::string(64, 'T');
    longest.path = "usb1:/" + std::string(1024 - 6, 'p');
    std::vector<CachedImage> read;
    CHECK(riftwii::parse_image_cache(riftwii::serialize_image_cache({longest}), read));
    CHECK(read.size() == 1);
    if (read.size() == 1) CHECK(read[0].path == longest.path && read[0].title == longest.title);
}

static void InvalidEntriesLeftOut() {
    std::vector<CachedImage> entries = Sample();
    entries[0].title = "TAB\tINSIDE";
    entries.push_back(entries[1]);
    entries.back().id = "TOOLONGID";
    std::vector<CachedImage> read;
    CHECK(riftwii::parse_image_cache(riftwii::serialize_image_cache(entries), read));
    CHECK(read.size() == 1);
    if (!read.empty()) CHECK(read[0].id == "GALE01");
}

static void DamagedFilesGiveNothing() {
    const std::string good = riftwii::serialize_image_cache(Sample());
    std::vector<CachedImage> read;
    // Cut short: the last line is missing, or the file ends mid-line.
    const std::size_t end = good.rfind("end ");
    CHECK(!riftwii::parse_image_cache(good.substr(0, end), read) && read.empty());
    CHECK(!riftwii::parse_image_cache(good.substr(0, good.size() - 1), read) && read.empty());
    // A count that does not match, a wrong first line, an unknown mark.
    std::string wrong_count = good;
    wrong_count.replace(end, std::string::npos, "end 3\n");
    CHECK(!riftwii::parse_image_cache(wrong_count, read));
    CHECK(!riftwii::parse_image_cache("imagecache 1\nend 0\n", read));  // an older format: opened again
    std::string bad_mark = good;
    bad_mark.replace(bad_mark.find("\t-\t"), 3, "\tx\t");
    CHECK(!riftwii::parse_image_cache(bad_mark, read));
    // Lines after the last one, and a size past 64 bits.
    CHECK(!riftwii::parse_image_cache(good + "extra\n", read));
    CHECK(!riftwii::parse_image_cache(
        "imagecache 2\n18446744073709551616\t0\tRMCE01\t0\t0\t-\tX\tsd:/a.iso\nend 1\n", read));
    CHECK(riftwii::parse_image_cache("imagecache 2\nend 0\n", read) && read.empty());
}

// 8000 entries with long paths are over the byte limit: the newest that fit
// are written, and the file reads back.
static void ByteLimitHonored() {
    std::vector<riftwii::CachedImage> entries;
    for (int i = 0; i < 8000; ++i) {
        riftwii::CachedImage e;
        e.size = 1000 + i;
        e.id = "RMCE01";
        e.title = std::string(64, 't');
        e.path = "sd:/" + std::string(250, 'p') + std::to_string(i);
        entries.push_back(e);
    }
    const std::string text = riftwii::serialize_image_cache(entries);
    std::vector<riftwii::CachedImage> read;
    CHECK(text.size() <= riftwii::kImageCacheMaxBytes);
    CHECK(riftwii::parse_image_cache(text, read));
    CHECK(!read.empty() && read.size() < entries.size());
    CHECK(!read.empty() && read.back().size == entries.back().size);
}

// Full-size discs share one size: only the path and the written time tell
// a swapped file from the one that was opened. GameCube entries match the
// same way, marked as GameCube.
static void LookupTellsSwappedFilesApart() {
    const std::vector<CachedImage> entries = Sample();
    const CachedImage& wii = entries[0];
    const CachedImage* hit = riftwii::find_cached_image(entries, wii.path, wii.size, wii.modified);
    CHECK(hit != nullptr && hit->id == "RMCE01");
    CHECK(riftwii::find_cached_image(entries, wii.path, wii.size, wii.modified + 1) == nullptr);  // swapped, same size
    CHECK(riftwii::find_cached_image(entries, wii.path, wii.size + 1, wii.modified) == nullptr);
    CHECK(riftwii::find_cached_image(entries, "usb1:/games/Other.iso", wii.size, wii.modified) == nullptr);
    const CachedImage& gc = entries[1];
    const CachedImage* gc_hit = riftwii::find_cached_image(entries, gc.path, gc.size, gc.modified);
    CHECK(gc_hit != nullptr && gc_hit->gamecube && gc_hit->id == "GALE01" && gc_hit->disc_number == 1);
    CHECK(riftwii::find_cached_image(entries, gc.path, gc.size, gc.modified + 1) == nullptr);
}

int main() {
    LookupTellsSwappedFilesApart();
    ByteLimitHonored();
    RoundTrip();
    LongestEntryRoundTrips();
    InvalidEntriesLeftOut();
    DamagedFilesGiveNothing();
    if (failures == 0) std::cout << "imagecache tests passed\n";
    return failures == 0 ? 0 : 1;
}
