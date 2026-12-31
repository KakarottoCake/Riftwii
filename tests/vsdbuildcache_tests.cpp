// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The list of code builds inside each virtual SD card
// (riftwii/vsdbuildcache.hpp): written and read back, matched only by an
// unchanged image, and every way a damaged file gives no entries at all.
#include "riftwii/vsdbuildcache.hpp"

#include <iostream>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { \
    std::cerr << "Failed: " #condition " at line " << __LINE__ << '\n'; \
    ++failures; \
} } while (0)

using riftwii::VsdBuildCacheEntry;

static std::vector<VsdBuildCacheEntry> Sample() {
    VsdBuildCacheEntry pm;
    pm.location = "sd:/riftwii/pm.raw";
    pm.stamp = riftwii::vsd_build_cache_file_stamp(1073741824ull, 1767225600ull);
    pm.gcts = {"Project+/codes/RSBE01.gct"};
    VsdBuildCacheEntry rex;
    rex.location = "sd:/riftwii/rex.raw";
    rex.stamp = riftwii::vsd_build_cache_file_stamp(2147483648ull, 1767225600ull, true) + "," +
                riftwii::vsd_build_cache_file_stamp(1048576ull, 1767225602ull, true);
    rex.gcts = {"rex_/RSBE01.GCT", "codes/RMCE01.gct"};
    VsdBuildCacheEntry empty;  // an image with no code builds is remembered too
    empty.location = "sd:/riftwii/sd.raw";
    empty.stamp = riftwii::vsd_build_cache_file_stamp(536870912ull, 1767225604ull);
    return {pm, rex, empty};
}

static bool Same(const VsdBuildCacheEntry& a, const VsdBuildCacheEntry& b) {
    return a.location == b.location && a.stamp == b.stamp && a.gcts == b.gcts;
}

static void RoundTrip() {
    const std::vector<VsdBuildCacheEntry> written = Sample();
    const std::string text = riftwii::serialize_vsd_build_cache(written);
    CHECK(text ==
          "vsdbuilds 1\n"
          "sd:/riftwii/pm.raw\t1073741824:1767225600\tProject+/codes/RSBE01.gct\n"
          "sd:/riftwii/rex.raw\tp2147483648:1767225600,p1048576:1767225602\trex_/RSBE01.GCT\tcodes/RMCE01.gct\n"
          "sd:/riftwii/sd.raw\t536870912:1767225604\n"
          "end 3\n");
    std::vector<VsdBuildCacheEntry> read;
    CHECK(riftwii::parse_vsd_build_cache(text, read));
    CHECK(read.size() == 3);
    for (std::size_t i = 0; i < read.size() && i < written.size(); ++i) CHECK(Same(read[i], written[i]));

    std::vector<VsdBuildCacheEntry> none;
    CHECK(riftwii::parse_vsd_build_cache(riftwii::serialize_vsd_build_cache(none), read));
    CHECK(read.empty());
}

static void OnlyAnUnchangedImageMatches() {
    const std::vector<VsdBuildCacheEntry> entries = Sample();
    const std::string pm_stamp = riftwii::vsd_build_cache_file_stamp(1073741824ull, 1767225600ull);
    const VsdBuildCacheEntry* found = riftwii::find_vsd_build_cache(entries, "sd:/riftwii/pm.raw", pm_stamp);
    CHECK(found && found->gcts.size() == 1);
    // FAT names have no case.
    CHECK(riftwii::find_vsd_build_cache(entries, "sd:/riftwii/PM.RAW", pm_stamp) == found);
    // Rewritten: a new time, or the same time with another size.
    CHECK(!riftwii::find_vsd_build_cache(entries, "sd:/riftwii/pm.raw",
                                         riftwii::vsd_build_cache_file_stamp(1073741824ull, 1767225700ull)));
    CHECK(!riftwii::find_vsd_build_cache(entries, "sd:/riftwii/pm.raw",
                                         riftwii::vsd_build_cache_file_stamp(2147483648ull, 1767225600ull)));
    // A split image that lost or gained a part.
    CHECK(!riftwii::find_vsd_build_cache(entries, "sd:/riftwii/rex.raw",
                                         riftwii::vsd_build_cache_file_stamp(2147483648ull, 1767225600ull)));
    CHECK(!riftwii::find_vsd_build_cache(entries, "sd:/riftwii/other.raw", pm_stamp));
    // The image's one part, of the same size and time as the image whole was.
    CHECK(riftwii::vsd_build_cache_file_stamp(1073741824ull, 1767225600ull, true) == "p1073741824:1767225600");
    CHECK(!riftwii::find_vsd_build_cache(entries, "sd:/riftwii/pm.raw",
                                         riftwii::vsd_build_cache_file_stamp(1073741824ull, 1767225600ull, true)));
}

static void UnsafeEntriesLeftOut() {
    std::vector<VsdBuildCacheEntry> entries = Sample();
    VsdBuildCacheEntry bad = entries[0];
    const auto rejected = [&](const VsdBuildCacheEntry& entry) {
        std::vector<VsdBuildCacheEntry> one = {entry};
        std::vector<VsdBuildCacheEntry> read;
        return riftwii::parse_vsd_build_cache(riftwii::serialize_vsd_build_cache(one), read) && read.empty();
    };
    bad.location = "usb:/riftwii/pm.raw";  // only the SD card's images
    CHECK(rejected(bad));
    bad.location = "sd:/riftwii/sub/pm.raw";
    CHECK(rejected(bad));
    bad.location = "sd:/riftwii/pm.img";
    CHECK(rejected(bad));
    bad = entries[0];
    bad.stamp = "";
    CHECK(rejected(bad));
    bad.stamp = "12:";
    CHECK(rejected(bad));
    bad.stamp = "012:5";
    CHECK(rejected(bad));
    bad.stamp = "18446744073709551616:5";  // one more than 64 bits hold
    CHECK(rejected(bad));
    bad.stamp = "12:5,13:6";  // the image whole is one file
    CHECK(rejected(bad));
    bad.stamp = "p12:5,13:6";  // parts are each marked
    CHECK(rejected(bad));
    bad.stamp = "12:5,p13:6";
    CHECK(rejected(bad));
    bad.stamp = "p:5";
    CHECK(rejected(bad));
    bad = entries[0];
    bad.gcts = {"../RSBE01.gct"};
    CHECK(rejected(bad));
    bad.gcts = {"RSBE01.gct"};  // at the top of the card, where the scan never looks
    CHECK(rejected(bad));
    bad.gcts = {"Project+//RSBE01.gct"};
    CHECK(rejected(bad));
    bad.gcts = {"Project+/codes/codes.gct"};  // not named after a game
    CHECK(rejected(bad));
    bad.gcts = {"Project+/codes/RSB-01.gct"};
    CHECK(rejected(bad));
    bad.gcts = {"Project+/codes/RSBE01.txt"};
    CHECK(rejected(bad));
    bad.gcts = {"C:\\RSBE01.gct"};
    CHECK(rejected(bad));
    bad.gcts.assign(riftwii::kVsdBuildCacheMaxBuilds + 1, "codes/RSBE01.gct");
    CHECK(rejected(bad));

    // The good entries around a bad one are still written.
    entries.insert(entries.begin() + 1, bad);
    std::vector<VsdBuildCacheEntry> read;
    CHECK(riftwii::parse_vsd_build_cache(riftwii::serialize_vsd_build_cache(entries), read));
    CHECK(read.size() == 3);

    // No more images than the menu lists.
    std::vector<VsdBuildCacheEntry> many;
    for (std::size_t i = 0; i <= riftwii::kVsdBuildCacheMaxImages; ++i) {
        VsdBuildCacheEntry e = entries[0];
        e.location = "sd:/riftwii/image" + std::to_string(i) + ".raw";
        many.push_back(e);
    }
    CHECK(riftwii::parse_vsd_build_cache(riftwii::serialize_vsd_build_cache(many), read));
    CHECK(read.size() == riftwii::kVsdBuildCacheMaxImages);
}

static void ByteLimitHonored() {
    // 32 images, each with 32 builds in a long folder: far past the limit.
    std::vector<VsdBuildCacheEntry> big;
    const std::string folder(250, 'x');
    for (std::size_t i = 0; i < riftwii::kVsdBuildCacheMaxImages; ++i) {
        VsdBuildCacheEntry e;
        e.location = "sd:/riftwii/image" + std::to_string(i) + ".raw";
        e.stamp = riftwii::vsd_build_cache_file_stamp(1, 1);
        e.gcts.assign(riftwii::kVsdBuildCacheMaxBuilds, folder + "/codes/RSBE01.gct");
        big.push_back(e);
    }
    const std::string text = riftwii::serialize_vsd_build_cache(big);
    CHECK(!text.empty() && text.size() <= riftwii::kVsdBuildCacheMaxBytes);
    std::vector<VsdBuildCacheEntry> read;
    CHECK(riftwii::parse_vsd_build_cache(text, read));
    CHECK(!read.empty() && read.size() < big.size());
    CHECK(read.front().location == big.front().location);  // the first ones are kept

    // A long folder name in UTF-8 (255 characters of three bytes) still fits.
    VsdBuildCacheEntry wide = Sample()[0];
    std::string name;
    for (int i = 0; i < 255; ++i) name += "\xE3\x81\x82";
    wide.gcts = {name + "/codes/RSBE01.gct"};
    std::vector<VsdBuildCacheEntry> one = {wide};
    CHECK(riftwii::parse_vsd_build_cache(riftwii::serialize_vsd_build_cache(one), read));
    CHECK(read.size() == 1 && read[0].gcts == wide.gcts);
}

static void DamagedFilesGiveNothing() {
    const std::string good = riftwii::serialize_vsd_build_cache(Sample());
    std::vector<VsdBuildCacheEntry> read;
    const auto nothing = [&](const std::string& text) {
        read.assign(1, VsdBuildCacheEntry{});
        return !riftwii::parse_vsd_build_cache(text, read) && read.empty();
    };
    CHECK(nothing(""));
    CHECK(nothing(good.substr(0, good.size() - 1)));          // the last line cut short
    CHECK(nothing(good.substr(0, good.find("end "))));        // no last line
    CHECK(nothing("vsdbuilds 2\nend 0\n"));                   // another version
    CHECK(nothing("vsdbuilds 1\nend 1\n"));                   // the count is wrong
    CHECK(nothing("vsdbuilds 1\nend 01\n"));
    CHECK(nothing(good + "sd:/riftwii/x.raw\t1:1\n"));        // something after the last line
    CHECK(nothing("vsdbuilds 1\nsd:/riftwii/pm.raw\nend 1\n"));  // no stamp
    CHECK(nothing("vsdbuilds 1\nsd:/riftwii/pm.raw\t1:1\t\nend 1\n"));  // an empty code file path
    CHECK(nothing("vsdbuilds 1\nsd:/riftwii/pm.raw\t1:1\tcodes/RSBE01.gct\r\nend 1\n"));  // a carriage return
    // A two-build entry cut inside its second build, with and without the
    // rest of the file: nothing of the entry is kept, not even its first.
    CHECK(nothing("vsdbuilds 1\nsd:/riftwii/pm.raw\t1:1\tcodes/RSBE01.gct\tcodes/RMG"));
    CHECK(nothing("vsdbuilds 1\nsd:/riftwii/pm.raw\t1:1\tcodes/RSBE01.gct\tcodes/RMG\nend 1\n"));
}

int main() {
    RoundTrip();
    OnlyAnUnchangedImageMatches();
    UnsafeEntriesLeftOut();
    ByteLimitHonored();
    DamagedFilesGiveNothing();
    if (failures == 0) std::cout << "vsdbuildcache tests passed\n";
    return failures == 0 ? 0 : 1;
}
