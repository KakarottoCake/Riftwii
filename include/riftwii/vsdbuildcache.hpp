// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <string>
#include <vector>

// The code builds found inside each virtual SD card on the SD card
// (sd:/riftwii/*.raw, wii/hooks/vsdimage.hpp), kept on the card
// (sd:/riftwii/vsdbuilds.txt) so the next start lists them without
// mounting the image again.
//
// Listing code builds mounted every virtual SD card in turn at every start:
// about a quarter of a second on a vWii with four (17 Dec 2026). An image
// changes size or last-written time only when something rewrites the file
// (a computer, or RiftWii making it anew); a game writing its saves inside
// the image changes neither, but adds no code file either. So a list counts
// only while each of the image's files (one, or its numbered parts) has the
// same size and time. Settings > Drives > Look for games again mounts every
// image again, and launching a build still reads its code file from the
// image, so a stale entry can only fail with the usual "Cannot read" line.
//
//     vsdbuilds 1
//     sd:/riftwii/pm.raw <tab> 1073741824:1767225600 <tab> Project+/codes/RSBE01.gct
//     sd:/riftwii/rex.raw <tab> 2147483648:1767225600,1048576:1767225602 <tab> rex_/RSBE01.GCT <tab> codes/RMCE01.gct
//     sd:/riftwii/sd.raw <tab> 536870912:1767225604
//     end 3
//
// The image's place, its files' size and time (the parts in order), then
// the code files inside it, as paths on the image's own card, in the order
// they were found. The last line counts the images: a file cut short is not
// used.
namespace riftwii {

struct VsdBuildCacheEntry {
    std::string location;           // "sd:/riftwii/pm.raw"
    std::string stamp;              // "<size>:<time>" of the image, or "p<size>:<time>" of each part, joined by ","
    std::vector<std::string> gcts;  // "Project+/codes/RSBE01.gct": the image's card, without "vsd:/"
};

// At most as many images as the menu lists, each with at most as many
// builds as it shows in all.
constexpr std::size_t kVsdBuildCacheMaxImages = 32;
constexpr std::size_t kVsdBuildCacheMaxBuilds = 32;
// The whole file, as the menu reads its own text files (wii/core/textfile.hpp):
// images past it are left out, and mounted at every start.
constexpr std::size_t kVsdBuildCacheMaxBytes = 256u << 10;

// "<size>:<time>" of one file, for joining with "," into a stamp; a part
// of a split image (riftwii/vsdparts.hpp) is marked "p", so the image whole
// and its one part of the same size and time never share a stamp.
std::string vsd_build_cache_file_stamp(unsigned long long size, unsigned long long modified, bool part = false);

// The entry for `location` (compared without case, as FAT names are) whose
// stamp is still `stamp`; null for none.
const VsdBuildCacheEntry* find_vsd_build_cache(const std::vector<VsdBuildCacheEntry>& entries,
                                               const std::string& location, const std::string& stamp);

// Entries that are not safe to read back (a place outside sd:/riftwii, a
// code file path that climbs out of the card or is not named after a game,
// too many of either) are left out, and so are the last ones when the
// file would grow past kVsdBuildCacheMaxBytes. Empty when memory for the
// text ran out.
std::string serialize_vsd_build_cache(const std::vector<VsdBuildCacheEntry>& entries);

// The entries of a file serialize_vsd_build_cache wrote. Any line that is
// not an entry, or a missing or wrong last line, gives none (false, `out`
// empty): every image is then mounted, as before the file existed.
bool parse_vsd_build_cache(const std::string& text, std::vector<VsdBuildCacheEntry>& out);

}  // namespace riftwii
