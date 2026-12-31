// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// What the scan learned from opening a game image whose name does not carry
// its ID ("sd:/games/Mario Kart.iso"), kept on the card
// (sd:/riftwii/imagecache.txt) so the next start lists the image without
// opening it again.
//
// An image named with its ID ("RMCE01.wbfs") is listed as it is and opened
// only when picked. One without had its disc header read, its partition
// table and TMD read and its whole cluster chain walked at every start,
// which on a drive of large ISOs added seconds before the player could
// play. With this cache such an image is listed like a named one: picking
// it still opens it and reads its header again (check_image_game), so a
// stale entry can never start the wrong game.
//
// An entry counts only while the image's path, size and last-written stamp
// all match (full-size discs share one size, so the size alone cannot tell a
// swapped file); a file replaced by another is opened again.
//
//     imagecache 2
//     4699979776 <tab> 1767225600 <tab> RMCE01 <tab> 0 <tab> 0 <tab> - <tab> MARIO KART WII <tab> usb:/games/Mario Kart.iso
//     1459978240 <tab> 1767225601 <tab> GALE01 <tab> 2 <tab> 0 <tab> g <tab> SUPER SMASH BROS MELEE <tab> sd:/wbfs/Melee/game.iso
//     end 2
//
// The file's size in bytes, when it was last written, the game's ID, revision and disc number, "g"
// for a GameCube image (the Wii scan leaves those to the GameCube scan) or
// "-", the disc header's own name, and the path. The last line counts the
// entries: a file cut short is not used.
namespace riftwii {

struct CachedImage {
    std::uint64_t size = 0;
    std::uint64_t modified = 0;  // VolumeEntry::modified
    std::string id;
    std::uint8_t revision = 0;
    std::uint8_t disc_number = 0;
    bool gamecube = false;
    std::string title;  // the disc header's internal name
    std::string path;   // sd:/..., usb:/... or usb<N>:/...
};

// Two drives' worth of scans (4000 games each), and room for their lines.
constexpr std::size_t kImageCacheMaxEntries = 8000;
constexpr std::size_t kImageCacheMaxBytes = 2u << 20;

// Replace the path's old listing. True only if the file needs rewriting.
bool store_cached_image(std::vector<CachedImage>& entries, CachedImage entry);

// The six header bytes become a folder name for prepared games.
bool valid_gc_image_id(const std::string& id);

// A request can name a prefix, but the header at launch must match the
// entire ID that passed parental controls.
bool gc_image_matches_id(const std::string& current, const std::string& authorized);

// The entry for `path` that still matches the file (null for none), Wii or
// GameCube: the Wii scan leaves a GameCube entry's image to the GameCube
// scan, which lists a plain GameCube ISO from its entry (an RVZ is still
// opened, for its playability verdict).
const CachedImage* find_cached_image(const std::vector<CachedImage>& entries, const std::string& path,
                                     std::uint64_t size, std::uint64_t modified);

// During a scan, discard stale entries even if opening their replacements
// fails. A miss for another path leaves the cache alone.
const CachedImage* scan_cached_image(std::vector<CachedImage>& entries, const std::string& path,
                                    std::uint64_t size, std::uint64_t modified);

// Unsafe paths, invalid IDs (GameCube needs all six characters) and fields
// with control characters are left out; at most kImageCacheMaxEntries, the
// last ones kept, and no more than kImageCacheMaxBytes in all. Empty when
// memory for the text ran out.
std::string serialize_image_cache(const std::vector<CachedImage>& entries);

// The entries of a file serialize_image_cache wrote. Any line that is not
// an entry, or a missing or wrong last line, gives none (false, `out`
// empty): the scan then opens every image, as it did before.
bool parse_image_cache(const std::string& text, std::vector<CachedImage>& out);

}  // namespace riftwii
