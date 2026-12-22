// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/usbgame.hpp"

#include "riftwii/disc.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/langfile.hpp"
#include "riftwii/titles.hpp"
#include "riftwii/byteorder.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <limits>

namespace riftwii {
namespace {

bool add(std::uint64_t a, std::uint64_t b, std::uint64_t& out) {
    if (b > std::numeric_limits<std::uint64_t>::max() - a) return false;
    out = a + b;
    return true;
}

bool validate_fragments(const std::vector<D2xFragment>& input, std::uint64_t logical_size,
                        std::vector<D2xFragment>& out, std::string& error) {
    if (logical_size == 0 || logical_size > std::numeric_limits<std::uint32_t>::max()) {
        error = "logical Wii disc sector range does not fit d2x's 32-bit ABI";
        return false;
    }
    std::vector<D2xFragment> sorted = input;
    std::sort(sorted.begin(), sorted.end(), [](const D2xFragment& a, const D2xFragment& b) {
        return a.offset < b.offset;
    });
    std::vector<D2xFragment> result;
    for (const D2xFragment& f : sorted) {
        if (f.count == 0) { error = "zero-length USB fragment"; return false; }
        const std::uint64_t logical_end = std::uint64_t(f.offset) + f.count;
        const std::uint64_t physical_end = std::uint64_t(f.sector) + f.count;
        if (logical_end > (std::uint64_t(1) << 32) || physical_end > (std::uint64_t(1) << 32)) {
            error = "USB fragment exceeds d2x's 32-bit sector range";
            return false;
        }
        if (logical_end > logical_size) { error = "USB fragment lies beyond the logical disc range"; return false; }
        if (!result.empty()) {
            D2xFragment& last = result.back();
            const std::uint64_t last_end = std::uint64_t(last.offset) + last.count;
            if (f.offset < last_end) { error = "overlapping logical USB fragments"; return false; }
            if (f.offset == last_end && std::uint64_t(last.sector) + last.count == f.sector) {
                if (std::uint64_t(last.count) + f.count > std::numeric_limits<std::uint32_t>::max()) {
                    error = "coalesced USB fragment count overflows";
                    return false;
                }
                last.count += f.count;
                continue;
            }
        }
        result.push_back(f);
        if (result.size() > kD2xFragmentLimit) { error = "USB image needs more than 20000 d2x fragments"; return false; }
    }
    if (result.empty()) { error = "USB image has no mapped Wii sectors"; return false; }
    out = std::move(result);
    return true;
}

using FragmentEnds = std::vector<std::vector<std::uint64_t>>;

bool index_container_fragments(const UsbImage& image, FragmentEnds& ends, std::string& error) {
    if (!try_resize(ends, image.pieces.size())) {
        error = "not enough memory to index the WBFS file pieces";
        return false;
    }
    for (std::size_t piece_index = 0; piece_index < image.pieces.size(); ++piece_index) {
        const auto& fragments = image.pieces[piece_index].file.fragments;
        if (fragments.size() <= 1) continue;
        auto& piece_ends = ends[piece_index];
        if (!try_resize(piece_ends, fragments.size())) {
            error = "not enough memory to index the WBFS file fragments";
            return false;
        }
        std::uint64_t file_end = 0;
        for (std::size_t index = 0; index < fragments.size(); ++index) {
            if (!add(file_end, fragments[index].sector_count, file_end)) {
                error = "WBFS file fragments exceed the supported file size";
                return false;
            }
            piece_ends[index] = file_end;
        }
    }
    return true;
}

bool append_mapped_fragment(std::vector<D2xFragment>& out, const D2xFragment& fragment, std::string& error) {
    if (!out.empty()) {
        D2xFragment& last = out.back();
        if (std::uint64_t(last.offset) + last.count == fragment.offset &&
            std::uint64_t(last.sector) + last.count == fragment.sector &&
            std::uint64_t(last.count) + fragment.count <= std::numeric_limits<std::uint32_t>::max()) {
            last.count += fragment.count;
            return true;
        }
    }
    if (out.size() == kD2xFragmentLimit) {
        error = "USB image needs more than 20000 d2x fragments";
        return false;
    }
    if (!try_push_back(out, fragment)) {
        error = "not enough memory for the USB image's d2x fragments";
        return false;
    }
    return true;
}

bool map_container_range(const UsbImage& image, std::uint64_t container_sector, std::uint64_t count,
                         std::uint64_t logical_sector, std::vector<D2xFragment>& out, std::string& error,
                         const FragmentEnds* ends = nullptr) {
    std::uint64_t at_bytes = container_sector * kUsbSectorBytes;
    std::uint64_t remaining = count;
    std::uint64_t logical = logical_sector;
    for (std::size_t piece_index = 0; piece_index < image.pieces.size(); ++piece_index) {
        const UsbImagePiece& piece = image.pieces[piece_index];
        const std::uint64_t piece_bytes = piece.file.entry.size;
        if (at_bytes >= piece_bytes) { at_bytes -= piece_bytes; continue; }
        if ((at_bytes & (kUsbSectorBytes - 1)) != 0) { error = "container mapping is not sector aligned"; return false; }
        const std::uint64_t available = (piece_bytes - at_bytes) / kUsbSectorBytes;
        const std::uint64_t take = std::min(remaining, available);
        // Only the piece's last partial sector left: what follows is not
        // where this mapping would put it (the next piece starts mid-sector).
        if (take == 0) { error = "container mapping is not sector aligned"; return false; }
        std::uint64_t file_sector = at_bytes / kUsbSectorBytes;
        std::uint64_t need = take;
        std::size_t index = 0;
        if (ends != nullptr && !(*ends)[piece_index].empty()) {
            // WBFS blocks can be stored out of order. Find the first extent of
            // this block without walking every earlier extent again.
            const auto& piece_ends = (*ends)[piece_index];
            const auto first = std::upper_bound(piece_ends.begin(), piece_ends.end(), file_sector);
            index = static_cast<std::size_t>(first - piece_ends.begin());
            if (index > 0) file_sector -= piece_ends[index - 1];
        }
        for (; index < piece.file.fragments.size(); ++index) {
            const Fragment& f = piece.file.fragments[index];
            if (file_sector >= f.sector_count) { file_sector -= f.sector_count; continue; }
            const std::uint64_t n = std::min(need, f.sector_count - file_sector);
            if (f.sector > std::numeric_limits<std::uint32_t>::max() || f.sector + file_sector > std::numeric_limits<std::uint32_t>::max() ||
                n > std::numeric_limits<std::uint32_t>::max() || logical > std::numeric_limits<std::uint32_t>::max()) {
                error = "USB physical extent exceeds d2x's 32-bit sector ABI";
                return false;
            }
            const D2xFragment fragment{static_cast<std::uint32_t>(logical),
                                       static_cast<std::uint32_t>(f.sector + file_sector),
                                       static_cast<std::uint32_t>(n)};
            if (!append_mapped_fragment(out, fragment, error)) return false;
            logical += n; need -= n; file_sector = 0;
            if (!need) break;
        }
        if (need) { error = "file system fragments do not cover USB file size"; return false; }
        remaining -= take;
        if (!remaining) return true;
        at_bytes = 0;
    }
    error = "split USB image is missing a required piece or is truncated";
    return false;
}

bool read_exact(const ByteSource& s, std::uint64_t at, std::uint8_t* out, std::size_t n, const char* what, std::string& error) {
    if (at > s.size() || n > s.size() - at || !s.read(at, out, n)) { error = std::string("cannot read ") + what; return false; }
    return true;
}

bool build_raw(const UsbImage& image, std::vector<D2xFragment>& map, std::uint64_t& sectors, std::string& error) {
    UsbContainerSource c(image.pieces);
    if (c.size() == 0 || (c.size() % kUsbSectorBytes) != 0) { error = "ISO size is empty or not a multiple of 512 bytes"; return false; }
    sectors = c.size() / kUsbSectorBytes;
    return map_container_range(image, 0, sectors, 0, map, error);
}

constexpr std::uint64_t kWiiDiscSectors = 143432ull * 2;
constexpr std::uint64_t kWiiDiscBytes = kWiiDiscSectors * 0x8000ull;
constexpr std::uint64_t kSingleLayerBytes = 143432ull * 0x8000ull;  // d2x DVD5_LENGTH, in bytes

bool read_wbfs_layout(const UsbContainerSource& c, std::uint32_t slot, std::uint32_t& hd_count,
                      std::uint64_t& block_sectors, std::uint64_t& disc_blocks, std::vector<std::uint8_t>& table,
                      std::string& error) {
    // The header's first block ends in the slot table, one byte per slot;
    // a .wbfs file holds one disc, in slot 0.
    std::uint8_t h[512] = {};
    const std::uint64_t header_bytes = std::min<std::uint64_t>(sizeof(h), c.size());
    if (slot >= sizeof(h) - 12 || header_bytes < 13 + slot ||
        !read_exact(c, 0, h, static_cast<std::size_t>(header_bytes), "WBFS header", error)) {
        if (error.empty()) error = "cannot read WBFS header";
        return false;
    }
    if (std::memcmp(h, "WBFS", 4) != 0) { error = "WBFS magic is missing"; return false; }
    hd_count = be32(h + 4);
    const std::uint8_t hd_shift = h[8], wbfs_shift = h[9];
    // The block-size shift as parse_wbfs_header bounds it (MIN-05): 31 was
    // taken here and refused there.
    if (hd_count == 0 || hd_shift != 9 || wbfs_shift < 15 || wbfs_shift > 30) {
        error = "WBFS has unsupported or invalid sector-size shifts (requires 512-byte hard sectors)"; return false;
    }
    if (h[0x0C + slot] == 0) {
        error = slot == 0 ? "WBFS has no active first disc-info record" : "WBFS slot " + std::to_string(slot) + " holds no disc";
        return false;
    }
    block_sectors = std::uint64_t(1) << (wbfs_shift - 9);
    disc_blocks = kWiiDiscSectors >> (wbfs_shift - 15);
    const std::uint64_t table_bytes = disc_blocks * 2;
    // Each slot's disc info (the disc header's first 0x100 bytes, then the
    // block table) fills whole 512-byte sectors, from the second one on.
    const std::uint64_t info_bytes = (0x100 + table_bytes + 511) / 512 * 512;
    const std::uint64_t info_at = 512 + std::uint64_t(slot) * info_bytes, wlba_at = info_at + 0x100;
    if (wlba_at > c.size() || table_bytes > c.size() - wlba_at) { error = "WBFS disc-info/WLBA table is truncated"; return false; }
    std::uint8_t disc_header[0x100] = {};
    if (!read_exact(c, info_at, disc_header, sizeof(disc_header), "WBFS disc header", error)) return false;
    if (be32(disc_header + 0x18) != 0x5D1C9EA3u) { error = "WBFS active disc header has no Wii magic"; return false; }
    table.assign(static_cast<std::size_t>(table_bytes), 0);
    return read_exact(c, wlba_at, table.data(), table.size(), "WBFS WLBA table", error);
}

bool build_wbfs(const UsbImage& image, std::vector<D2xFragment>& map, std::uint64_t& sectors, std::string& error) {
    UsbContainerSource c(image.pieces); std::uint32_t hd_count = 0; std::uint64_t block_sectors = 0, disc_blocks = 0;
    std::vector<std::uint8_t> table;
    if (!read_wbfs_layout(c, image.wbfs_slot, hd_count, block_sectors, disc_blocks, table, error)) return false;
    FragmentEnds ends;
    if (!index_container_fragments(image, ends, error)) return false;
    // The list's size is the disc's size to d2x: it zero-fills holes below
    // it and fails reads past it, and it calls a disc dual-layer when a read
    // at 4.76 GB succeeds. Games check that a read just past the
    // single-layer end fails, as on a real drive ("Error #001 Unauthorized
    // device" in Super Mario Galaxy 2 otherwise), so a disc with no block
    // past that end is single-layer sized and its last block clipped to it.
    const std::uint64_t block_bytes = block_sectors * kUsbSectorBytes;
    bool dual_layer = false;
    for (std::uint64_t i = 0; i < disc_blocks; ++i) {
        if (be16(table.data() + i * 2) != 0 && i * block_bytes >= kSingleLayerBytes) dual_layer = true;
    }
    sectors = (dual_layer ? kWiiDiscBytes : kSingleLayerBytes) / kUsbSectorBytes;
    for (std::uint64_t i = 0; i < disc_blocks; ++i) {
        const std::uint16_t wlba = be16(table.data() + i * 2);
        if (wlba == 0) continue;  // sparse logical block: d2x reads it as zeros
        if (i * block_sectors >= sectors) continue;
        const std::uint64_t logical_count = std::min(block_sectors, sectors - i * block_sectors);
        const std::uint64_t container_sector = std::uint64_t(wlba) * block_sectors;
        if (container_sector >= hd_count || block_sectors > std::uint64_t(hd_count) - container_sector) {
            error = "WBFS WLBA exceeds the header's device-sector count";
            return false;
        }
        if (container_sector > c.size() / kUsbSectorBytes || block_sectors > c.size() / kUsbSectorBytes - container_sector) {
            // The numbers tell a missing .wbf1/.wbf2 piece (the block lies
            // just past the file) from a damaged table (far beyond it).
            error = "WBFS WLBA points outside the split container (disc block " + std::to_string(i) + " -> WBFS block " +
                    std::to_string(wlba) + ", needs " + std::to_string((container_sector + block_sectors) * kUsbSectorBytes) +
                    " bytes; " + std::to_string(image.pieces.size()) + " piece(s) hold " + std::to_string(c.size()) +
                    "; a split image needs every .wbf1, .wbf2 ... beside the .wbfs)";
            return false;
        }
        if (!map_container_range(image, container_sector, logical_count, i * block_sectors, map, error, &ends)) {
            return false;
        }
    }
    return true;
}

bool build_map(const UsbImage& image, std::vector<D2xFragment>& map, std::uint64_t& sectors, std::string& error) {
    if (image.pieces.empty()) { error = "USB image has no file pieces"; return false; }
    for (const auto& p : image.pieces) {
        if (!p.source) { error = "USB image piece has no byte source"; return false; }
        if (p.file.entry.size == 0) { error = "USB image has an empty file piece"; return false; }
        if (p.source->size() != p.file.entry.size) { error = "USB image piece size differs from its directory entry"; return false; }
    }
    return image.format == UsbImageFormat::Iso ? build_raw(image, map, sectors, error) : build_wbfs(image, map, sectors, error);
}

bool build_reader_map(const UsbImage& image, std::vector<D2xFragment>& map, std::uint64_t& sectors, std::string& error) {
    UsbContainerSource c(image.pieces);
    if (image.format == UsbImageFormat::Iso) {
        if (c.size() == 0 || c.size() % kUsbSectorBytes) { error = "ISO size is empty or not a multiple of 512 bytes"; return false; }
        sectors = c.size() / kUsbSectorBytes;
        if (sectors > std::numeric_limits<std::uint32_t>::max()) {
            error = "logical Wii disc sector range does not fit d2x's 32-bit ABI";
            return false;
        }
        map.push_back({0, 0, static_cast<std::uint32_t>(sectors)});
        return true;
    }
    std::uint32_t hd_count = 0; std::uint64_t block = 0, blocks = 0; std::vector<std::uint8_t> table;
    if (!read_wbfs_layout(c, image.wbfs_slot, hd_count, block, blocks, table, error)) return false;
    sectors = kWiiDiscBytes / kUsbSectorBytes;
    for (std::uint64_t i = 0; i < blocks; ++i) {
        const std::uint16_t w = be16(table.data() + 2 * i); if (!w) continue;
        const std::uint64_t cs = std::uint64_t(w) * block;
        if (cs >= hd_count || block > std::uint64_t(hd_count) - cs) { error = "WBFS WLBA exceeds the header's device-sector count"; return false; }
        if (cs > c.size() / kUsbSectorBytes || block > c.size() / kUsbSectorBytes - cs) { error = "WBFS WLBA points outside the split container"; return false; }
        map.push_back({static_cast<std::uint32_t>(i * block), static_cast<std::uint32_t>(cs), static_cast<std::uint32_t>(block)});
    }
    return true;
}

}  // namespace

bool D2xFragmentList::encode(std::vector<std::uint8_t>& out, std::string& error) const {
    if (num != entries.size() || maxnum != kD2xFragmentLimit || entries.size() > kD2xFragmentLimit) {
        error = "invalid d2x fragment-list header"; return false;
    }
    std::vector<D2xFragment> checked;
    if (!validate_fragments(entries, size, checked, error) || checked.size() != entries.size() ||
        !std::equal(checked.begin(), checked.end(), entries.begin(), [](const D2xFragment& a, const D2xFragment& b) {
            return a.offset == b.offset && a.sector == b.sector && a.count == b.count;
        })) {
        if (error.empty()) error = "d2x fragments are not sorted and coalesced";
        return false;
    }
    const std::size_t bytes = 12 + entries.size() * 12;
    out.assign(bytes, 0);
    std::memcpy(out.data(), &size, 4); std::memcpy(out.data() + 4, &num, 4); std::memcpy(out.data() + 8, &maxnum, 4);
    if (!entries.empty()) std::memcpy(out.data() + 12, entries.data(), entries.size() * sizeof(D2xFragment));
    return true;
}

UsbContainerSource::UsbContainerSource(std::vector<UsbImagePiece> pieces) : pieces_(std::move(pieces)) {
    for (const auto& p : pieces_) { starts_.push_back(size_); if (!add(size_, p.file.entry.size, size_)) { size_ = 0; break; } }
}
std::uint64_t UsbContainerSource::size() const { return size_; }
bool UsbContainerSource::read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const {
    if (offset > size_ || length > size_ - offset) return false;
    while (length) {
        std::size_t i = 0; while (i + 1 < starts_.size() && starts_[i + 1] <= offset) ++i;
        if (i >= pieces_.size() || !pieces_[i].source) return false;
        const std::uint64_t local = offset - starts_[i];
        const std::size_t take = static_cast<std::size_t>(std::min<std::uint64_t>(length, pieces_[i].file.entry.size - local));
        if (!pieces_[i].source->read(local, destination, take)) return false;
        offset += take; destination += take; length -= take;
    }
    return true;
}

namespace {
unsigned char lower_ascii(unsigned char c) { return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c + 32) : c; }
bool same_name(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (lower_ascii(static_cast<unsigned char>(a[i])) != lower_ascii(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
}
}  // namespace

bool collect_split_pieces(const std::string& dir, const std::string& primary_leaf,
                          const std::vector<std::string>& siblings, UsbImageFormat format,
                          std::vector<std::string>& out_paths, std::string& error) {
    out_paths.clear();
    if (dir.empty() || dir.size() > 240 || primary_leaf.empty() || primary_leaf.size() > 240) {
        error = "USB split piece path is too long";
        return false;
    }
    out_paths.push_back(dir + "/" + primary_leaf);
    if (format != UsbImageFormat::Wbfs) return true;
    const std::size_t dot = primary_leaf.find_last_of('.');
    if (dot == std::string::npos) return true;
    const std::string stem = primary_leaf.substr(0, dot);
    for (unsigned n = 1; n < 1000; ++n) {
        const std::string want = stem + ".wbf" + std::to_string(n);
        bool present = false;
        for (const std::string& s : siblings) {
            if (same_name(s, want)) { present = true; break; }
        }
        if (!present) {
            for (unsigned later = n + 1; later < 1000; ++later) {
                const std::string later_want = stem + ".wbf" + std::to_string(later);
                for (const std::string& s : siblings) {
                    if (same_name(s, later_want)) {
                        error = "WBFS split image is missing " + want;
                        return false;
                    }
                }
            }
            return true;
        }
        if (dir.size() + 1 + want.size() > 240) {
            error = "WBFS split piece path is too long";
            return false;
        }
        out_paths.push_back(dir + "/" + want);
    }
    return true;
}

CiosReadiness cios_readiness(const CiosSlotState* slots, std::size_t count) {
    if (!slots || count == 0) return CiosReadiness::Unknown;
    for (std::size_t i = 0; i < count; ++i) {
        if (slots[i].installed) return CiosReadiness::Present;
    }
    return CiosReadiness::Missing;
}

bool is_ciso_image_name(const std::string& name) {
    static const char kExtension[] = ".ciso";
    const std::size_t extension_length = sizeof(kExtension) - 1;
    if (name.empty() || name[0] == '.' || name.size() <= extension_length) return false;
    const std::size_t start = name.size() - extension_length;
    for (std::size_t i = 0; i < extension_length; ++i) {
        const char lower = static_cast<char>(std::tolower(static_cast<unsigned char>(name[start + i])));
        if (lower != kExtension[i]) return false;
    }
    return true;
}

std::string path_fold_case(const std::string& path) {
    std::string folded = path;
    for (char& c : folded)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return folded;
}

bool scan_reaches_path(const std::string& folder, const std::string& path, bool nested) {
    std::string inside = path_fold_case(folder);
    while (!inside.empty() && inside.back() == '/') inside.pop_back();
    inside += '/';
    const std::string folded = path_fold_case(path);
    if (folded.compare(0, inside.size(), inside) != 0) return false;
    // What is left is "name" or, one level down, "folder/name".
    const std::string rest = folded.substr(inside.size());
    if (rest.empty()) return false;
    const std::size_t slashes = static_cast<std::size_t>(std::count(rest.begin(), rest.end(), '/'));
    return slashes == 0 || (nested && slashes == 1 && rest.front() != '/' && rest.back() != '/');
}

void CisoFinds::note(const std::string& path) {
    const std::string folded = path_fold_case(path);
    if (seen.count(folded) != 0) return;
    if (seen.size() < kSeenKept) seen.insert(folded);
    if (paths.size() < kPathsKept) paths.push_back(path);
    ++total;
}

void CisoFinds::merge(const CisoFinds& other) {
    // A path both hold counts once, here as in note().
    for (const std::string& path : other.paths) {
        if (seen.count(path_fold_case(path)) != 0) continue;
        if (paths.size() >= kPathsKept) break;
        paths.push_back(path);
    }
    for (const std::string& path : other.seen) {
        if (seen.count(path) != 0) continue;
        if (seen.size() < kSeenKept) seen.insert(path);
        ++total;
    }
    // Finds past the other's kSeenKept: counted, without names to compare.
    if (other.total > other.seen.size()) total += other.total - other.seen.size();
}

namespace {

// `name` ends in `extension` (lower case, with its dot), in any case.
bool has_extension(const std::string& name, const char* extension) {
    const std::size_t length = std::strlen(extension);
    if (name.size() <= length) return false;
    for (std::size_t i = 0; i < length; ++i) {
        const char lower = static_cast<char>(std::tolower(static_cast<unsigned char>(name[name.size() - length + i])));
        if (lower != extension[i]) return false;
    }
    return true;
}

}  // namespace

bool catalog_image_format(const std::string& name, UsbImageFormat folder, UsbImageFormat& out) {
    if (name.empty() || name[0] == '.' || name.find_first_of("/\\:") != std::string::npos) return false;
    if (has_extension(name, ".rvz")) {
        out = UsbImageFormat::Rvz;
        return true;
    }
    if (has_extension(name, ".iso")) {
        out = UsbImageFormat::Iso;
        return true;
    }
    if (folder != UsbImageFormat::Iso && has_extension(name, ".wbfs")) {
        out = UsbImageFormat::Wbfs;
        return true;
    }
    return false;
}

bool is_gc_image_name(const std::string& name) {
    if (name.empty() || name[0] == '.' || name.find_first_of("/\\:") != std::string::npos) return false;
    return has_extension(name, ".iso") || has_extension(name, ".gcm") || has_extension(name, ".rvz");
}

bool is_gc_game_folder_image_name(const std::string& name) {
    if (!is_gc_image_name(name)) return false;
    const std::size_t dot = name.rfind('.');
    std::string stem = name.substr(0, dot);
    for (char& c : stem) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return stem == "game" || stem == "disc2";
}

bool gc_scan_probes_top_folder(const std::string& name) {
    if (name.empty() || name[0] == '.' || name.find_first_of("/\\:") != std::string::npos) return false;
    std::string lower = name;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    static const char* const kNotProbed[] = {
        "games", "wbfs", "apps", "private", "riftwii", "riivolution", "wiiflow", "usb-loader", "usbloader_gx",
        "config", "codes", "txtcodes", "saves", "nands", "sneek", "title", "shared1", "shared2", "sys",
        "ticket", "import", "meta", "tmp", "wad", "wads", "themes", "music", "controllers", "nintendont",
        "system volume information",
    };
    for (const char* skip : kNotProbed)
        if (lower == skip) return false;
    return true;
}

bool gc_scan_should_open(const std::string& path, bool known_wii) {
    if (known_wii) return false;
    const std::string id = id_from_image_path(path);
    return id.empty() || (id[0] != 'R' && id[0] != 'S');
}

bool join_game_path(const std::string& directory, const std::string& name, std::string& out) {
    constexpr std::size_t kMaxPath = 240;
    if (name.empty() || name[0] == '.' || name.find_first_of("/\\:") != std::string::npos ||
        name.find('\0') != std::string::npos) return false;
    if (directory.size() >= kMaxPath || name.size() > kMaxPath - directory.size() - 1) return false;
    out = directory + "/" + name;
    return true;
}

// In a game's folder: below games/, wbfs/ or one of folder_roots.
bool in_game_folder_of(const std::string& device, const std::string& d, const std::vector<std::string>& folder_roots) {
    if (d.compare(0, device.size() + 6, device + "games/") == 0 || d.compare(0, device.size() + 5, device + "wbfs/") == 0)
        return true;
    return std::any_of(folder_roots.begin(), folder_roots.end(), [&](const std::string& root) {
        return root.compare(0, device.size(), device) == 0 && d.size() > root.size() + 1 &&
               d.compare(0, root.size(), root) == 0 && d[root.size()] == '/';
    });
}

std::vector<int> gc_catalog_hidden_by(const std::vector<GcCatalogImage>& images,
                                      const std::vector<std::string>& folder_roots) {
    std::vector<int> hidden_by;
    if (!try_assign(hidden_by, images.size(), -1)) return hidden_by;
    std::vector<std::uint8_t> has_second_disc;
    if (!try_assign(has_second_disc, images.size(), std::uint8_t(0))) return {};
    for (std::size_t i = 0; i < images.size(); ++i) {
        if (images[i].disc_number != 0) continue;
        const std::size_t slash = images[i].path.rfind('/');
        if (slash == std::string::npos) continue;
        const std::string directory = images[i].path.substr(0, slash);
        for (const GcCatalogImage& candidate : images) {
            if (candidate.disc_number != 1 || candidate.id != images[i].id) continue;
            const std::size_t candidate_slash = candidate.path.rfind('/');
            if (candidate_slash != std::string::npos && candidate.path.substr(0, candidate_slash) == directory) {
                has_second_disc[i] = 1;
                break;
            }
        }
    }
    for (std::size_t i = 0; i < images.size(); ++i) {
        const GcCatalogImage& image = images[i];
        const std::size_t slash = image.path.rfind('/');
        if (slash == std::string::npos) continue;
        const std::string directory = image.path.substr(0, slash);
        const std::size_t device_end = image.path.find('/');
        const std::string device = image.path.substr(0, device_end + 1);
        const auto in_game_folder = [&](const std::string& d) { return in_game_folder_of(device, d, folder_roots); };
        const bool loose = directory == device + "games" || directory == device + "wbfs";
        for (std::size_t j = 0; j < images.size(); ++j) {
            if (i == j || image.id != images[j].id) continue;
            // Overlapping custom roots can encounter the same file twice,
            // spelled in another case ("wbfs" scanned, "WBFS" on the card).
            if (j < i && path_fold_case(image.path) == path_fold_case(images[j].path)) {
                hidden_by[i] = static_cast<int>(j);
                break;
            }
            const std::size_t other_slash = images[j].path.rfind('/');
            if (other_slash == std::string::npos) continue;
            const std::string other_directory = images[j].path.substr(0, other_slash);
            if (image.disc_number == 1 && images[j].disc_number == 0 && directory == other_directory) {
                hidden_by[i] = static_cast<int>(j);
                break;
            }
            // Prefer a game folder unless that would strand the loose
            // copy's disc 2. Never merge devices or distinct mod folders.
            const bool other_nested = in_game_folder(other_directory);
            if (loose && other_nested && image.disc_number == images[j].disc_number) {
                if (has_second_disc[i] && !has_second_disc[j]) continue;
                hidden_by[i] = static_cast<int>(j);
                break;
            }
        }
    }
    // An incomplete folder copy yields to a loose pair only while that pair
    // stays visible; if the pair is itself hidden by another folder copy,
    // the two folder copies remain separate.
    for (std::size_t i = 0; i < images.size(); ++i) {
        const GcCatalogImage& image = images[i];
        if (hidden_by[i] >= 0 || image.disc_number != 0 || has_second_disc[i]) continue;
        const std::size_t slash = image.path.rfind('/');
        if (slash == std::string::npos) continue;
        const std::string device = image.path.substr(0, image.path.find('/') + 1);
        for (std::size_t j = 0; j < images.size(); ++j) {
            if (i == j || hidden_by[j] >= 0 || image.id != images[j].id || images[j].disc_number != 0 ||
                !has_second_disc[j])
                continue;
            const std::size_t other_slash = images[j].path.rfind('/');
            if (other_slash == std::string::npos) continue;
            const std::string other_directory = images[j].path.substr(0, other_slash);
            if (other_directory != device + "games" && other_directory != device + "wbfs") continue;
            if (!in_game_folder_of(device, image.path.substr(0, slash), folder_roots)) continue;
            hidden_by[i] = static_cast<int>(j);
            break;
        }
    }
    return hidden_by;
}

std::vector<int> gc_second_disc_of(const std::vector<GcFolderImage>& images) {
    std::vector<int> first_disc(images.size(), -1);
    for (std::size_t i = 0; i < images.size(); ++i) {
        if (images[i].disc_number != 1) continue;
        for (std::size_t j = 0; j < images.size(); ++j) {
            if (images[j].disc_number == 0 && images[j].id == images[i].id) {
                first_disc[i] = static_cast<int>(j);
                break;
            }
        }
    }
    return first_disc;
}

int gc_disc_change_partner(const std::vector<GcFolderImage>& images, std::size_t started,
                           std::vector<std::size_t>* other_id) {
    if (started >= images.size() || images[started].disc_number != 0) return -1;
    int partner = -1;
    for (std::size_t i = 0; i < images.size(); ++i) {
        if (i == started || images[i].disc_number != 1) continue;
        if (images[i].id != images[started].id) {
            if (other_id) other_id->push_back(i);
            continue;
        }
        if (partner < 0) partner = static_cast<int>(i);
    }
    return partner;
}

std::string gc_folder_skip_reason(const std::string& name) {
    if (name.empty() || name[0] == '.') return std::string();
    static const char* const kPlayed[] = {".iso", ".gcm", ".rvz"};
    for (const char* extension : kPlayed)
        if (has_extension(name, extension)) return std::string();
    if (is_ciso_image_name(name)) return std::string();
    static const char* const kBeside[] = {".txt", ".png", ".jpg", ".jpeg", ".nfo", ".md5", ".sfv", ".sha1"};
    for (const char* extension : kBeside)
        if (has_extension(name, extension)) return std::string();

    const std::string convert = "convert it to ISO or RVZ with Dolphin (right-click the game, Convert File)";
    if (has_extension(name, ".nkit.gcz")) return "an NKit image, which RiftWii does not play: " + convert;
    if (has_extension(name, ".gcz")) return "a Dolphin .gcz image, which RiftWii does not play: " + convert;
    if (has_extension(name, ".wia")) return "a .wia image, which RiftWii does not play: " + convert;
    if (has_extension(name, ".tgc")) return "a .tgc demo file, which RiftWii does not play";
    if (has_extension(name, ".zip") || has_extension(name, ".7z") || has_extension(name, ".rar"))
        return "an archive: unpack the image inside it into this folder";
    return "not an image RiftWii plays (it plays .iso, .gcm and .rvz)";
}

GcContainer gc_container_by_magic(const std::uint8_t* head, std::size_t size) {
    if (head == nullptr || size < 4) return GcContainer::None;
    const std::uint32_t magic = (std::uint32_t(head[0]) << 24) | (std::uint32_t(head[1]) << 16) |
                                (std::uint32_t(head[2]) << 8) | head[3];
    // Dolphin's GCZ stores its magic 0xB10BC001 little-endian, so the file
    // starts 01 C0 0B B1.
    const std::uint32_t gcz_magic_as_read = 0x01C00BB1u;
    if (magic == 0x4349534Fu) return GcContainer::Ciso;  // "CISO"
    if (magic == gcz_magic_as_read) return GcContainer::Gcz;
    if (magic == 0x57494101u) return GcContainer::Wia;   // "WIA" 01
    if (magic == 0x52565A01u) return GcContainer::Rvz;   // "RVZ" 01
    return GcContainer::None;
}

std::string gc_container_skip_reason(GcContainer container) {
    const std::string convert = "convert it in Dolphin (right-click the game, Convert File)";
    switch (container) {
        case GcContainer::Ciso:
            return "it is a CISO image named like an ISO: RiftWii does not play CISO, " + convert + " to ISO or RVZ";
        case GcContainer::Gcz:
            return "it is a GCZ image named like an ISO: RiftWii plays ISO, GCM and RVZ; " + convert;
        case GcContainer::Wia:
            return "it is a WIA image named like an ISO: RiftWii plays ISO, GCM and RVZ; " + convert;
        case GcContainer::Rvz:
            return "it is an RVZ image named like an ISO: rename it to end in .rvz and RiftWii plays it";
        case GcContainer::None: break;
    }
    return std::string();
}

std::string ciso_popup_body(const CisoFinds& finds, const std::string& help, const std::string& and_more) {
    if (finds.paths.empty()) return std::string();
    std::string body = help + "\n\n" + finds.paths.front();
    const std::size_t more = finds.total - 1;
    if (more > 0) body += " " + fill_placeholders(and_more, {std::to_string(more)});
    return body;
}

std::string ciso_log_line(const CisoFinds& finds) {
    if (finds.paths.empty()) return std::string();
    std::string line = "Home: CISO DETECTED: " + finds.paths.front();
    const std::size_t more = finds.total - 1;
    if (more > 0) line += " and " + std::to_string(more) + " more";
    line += " (RiftWii plays .iso, .gcm and .rvz; convert it with Dolphin)";
    return line;
}

bool second_game_partition(std::array<std::uint8_t, 512>& sector, std::uint64_t disc_bytes,
                           bool& changed, std::string& error) {
    changed = false;
    const std::uint32_t count = be32(sector.data());
    const std::uint64_t table = std::uint64_t(be32(sector.data() + 4)) * 4;
    if (count == 0 || count > 60 || table < 0x40020 || table > 0x40200 ||
        std::uint64_t(std::max(count, 2u)) * 8 > 0x40200 - table) {
        error = "the disc's partition table does not fit its standard table sector";
        return false;
    }
    for (unsigned group = 1; group < 4; ++group) {
        if (be32(sector.data() + group * 8) != 0) {
            error = "the disc has additional partition groups";
            return false;
        }
    }
    const std::size_t start = static_cast<std::size_t>(table - 0x40000);
    std::uint32_t game = count;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint8_t* entry = sector.data() + start + i * 8;
        if (be32(entry + 4) != 0) continue;
        const std::uint64_t offset = std::uint64_t(be32(entry)) * 4;
        if (offset < 0x50000 || offset > disc_bytes || disc_bytes - offset < 0x2c0) {
            error = "the game partition lies outside the disc";
            return false;
        }
        if (i == 1) { error.clear(); return true; }
        if (game == count) game = i;
    }
    if (game == count) {
        error = "the disc has no game partition";
        return false;
    }
    std::uint8_t* second = sector.data() + start + 8;
    if (count == 1) {
        // A game-only WBFS has no second entry to exchange. Give the same
        // partition a second name without inventing a missing update partition.
        // The slot after the only entry is past the table's count, so nothing
        // reads it. Some game-only images still hold a leftover entry there
        // (seen in a tester's report); it is overwritten, only in this copy of
        // the sector, never in the image.
        std::memcpy(second, sector.data() + start, 8);
        sector[3] = 2;
    } else {
        std::uint8_t* original = sector.data() + start + game * 8;
        for (unsigned i = 0; i < 8; ++i) std::swap(original[i], second[i]);
    }
    changed = true;
    error.clear();
    return true;
}

bool replace_d2x_sector(D2xFragmentList& list, std::uint32_t logical, std::uint32_t physical,
                        std::string& error) {
    if (logical >= list.size || list.num != list.entries.size() ||
        list.entries.size() > kD2xFragmentLimit) {
        error = "the replacement sector is outside a valid d2x list";
        return false;
    }
    {
        std::vector<std::uint8_t> encoded;
        if (!list.encode(encoded, error)) return false;
    }
    std::vector<D2xFragment> raw;
    if (!try_reserve(raw, list.entries.size() + 3)) {
        error = "there is not enough memory for the disc's replacement sector";
        return false;
    }
    for (const D2xFragment& entry : list.entries) {
        const std::uint64_t end = std::uint64_t(entry.offset) + entry.count;
        if (logical < entry.offset || logical >= end) {
            raw.push_back(entry);
            continue;
        }
        const std::uint32_t before = logical - entry.offset;
        if (before) raw.push_back({entry.offset, entry.sector, before});
        if (std::uint64_t(logical) + 1 < end) {
            const std::uint64_t after_sector = std::uint64_t(entry.sector) + before + 1;
            if (after_sector > 0xffffffffu) {
                error = "the replacement splits an invalid physical fragment";
                return false;
            }
            raw.push_back({logical + 1, static_cast<std::uint32_t>(after_sector),
                           static_cast<std::uint32_t>(end - logical - 1)});
        }
    }
    raw.push_back({logical, physical, 1});
    std::vector<D2xFragment> checked;
    if (!validate_fragments(raw, list.size, checked, error)) return false;
    list.entries = std::move(checked);
    list.num = static_cast<std::uint32_t>(list.entries.size());
    return true;
}

bool build_usb_fragments(const UsbImage& image, D2xFragmentList& out, std::string& error) {
    std::vector<D2xFragment> raw, checked; std::uint64_t sectors = 0;
    if (!build_map(image, raw, sectors, error) || !validate_fragments(raw, sectors, checked, error)) return false;
    out.size = static_cast<std::uint32_t>(sectors); out.num = static_cast<std::uint32_t>(checked.size());
    out.maxnum = kD2xFragmentLimit; out.entries = std::move(checked); error.clear(); return true;
}

bool build_raw_disc_fragments(std::uint64_t disc_end, std::uint32_t sector_bytes, D2xFragmentList& out,
                              std::string& error) {
    if (sector_bytes < kUsbSectorBytes || sector_bytes > 0x8000 || (sector_bytes & (sector_bytes - 1)) != 0) {
        error = "the drive's " + std::to_string(sector_bytes) + "-byte sectors are not supported";
        return false;
    }
    if (disc_end == 0 || disc_end > kWiiDiscBytes) {
        error = "the disc's data does not end inside a Wii disc";
        return false;
    }
    const std::uint64_t size = (disc_end > kSingleLayerBytes ? kWiiDiscBytes : kSingleLayerBytes) / sector_bytes;
    const std::uint64_t count = std::min<std::uint64_t>((disc_end + sector_bytes - 1) / sector_bytes, size);
    std::vector<D2xFragment> raw{D2xFragment{0, 0, static_cast<std::uint32_t>(count)}}, checked;
    if (!validate_fragments(raw, size, checked, error)) return false;
    out.size = static_cast<std::uint32_t>(size);
    out.num = static_cast<std::uint32_t>(checked.size());
    out.maxnum = kD2xFragmentLimit;
    out.entries = std::move(checked);
    error.clear();
    return true;
}

bool disc_data_end(const ByteSource& disc, std::uint64_t& end, std::string& error) {
    std::vector<PartitionEntry> table;
    if (!read_partition_table(disc, table, error)) return false;
    end = 0;
    for (const PartitionEntry& e : table) {
        PartitionHeader header;
        if (!read_partition_header(disc, e.offset, header, error)) return false;
        end = std::max(end, header.data_offset + header.data_size);
    }
    error.clear();
    return true;
}

bool build_sparse_fragments(const UsbImage& file, const std::vector<DiscRange>& ranges, std::uint64_t disc_bytes,
                            D2xFragmentList& out, std::string& error) {
    if (file.pieces.size() != 1) { error = "a sparse disc is made from exactly one file"; return false; }
    const std::uint64_t sectors = (disc_bytes > kSingleLayerBytes ? kWiiDiscBytes : kSingleLayerBytes) / kUsbSectorBytes;
    if (disc_bytes > kWiiDiscBytes) { error = "the disc is larger than a dual-layer Wii disc"; return false; }
    std::vector<DiscRange> ordered;
    if (!try_assign_range(ordered, ranges.begin(), ranges.end())) {
        error = "not enough memory to sort the sparse disc ranges";
        return false;
    }
    // Map in disc order so adjacent ranges merge before the fragment limit
    // is checked, even when the caller supplied them out of order.
    std::sort(ordered.begin(), ordered.end(), [](const DiscRange& a, const DiscRange& b) {
        return a.disc_offset < b.disc_offset;
    });
    std::vector<D2xFragment> raw, checked;
    for (const DiscRange& r : ordered) {
        if ((r.disc_offset | r.file_offset | r.length) % kUsbSectorBytes != 0 || r.length == 0) {
            error = "sparse disc ranges must be nonempty and 512-byte aligned";
            return false;
        }
        if (r.file_offset > file.pieces[0].file.entry.size || r.length > file.pieces[0].file.entry.size - r.file_offset) {
            error = "a sparse disc range lies past the end of its file";
            return false;
        }
        if (!map_container_range(file, r.file_offset / kUsbSectorBytes, r.length / kUsbSectorBytes,
                                 r.disc_offset / kUsbSectorBytes, raw, error)) {
            return false;
        }
    }
    if (!validate_fragments(raw, sectors, checked, error)) return false;
    out.size = static_cast<std::uint32_t>(sectors); out.num = static_cast<std::uint32_t>(checked.size());
    out.maxnum = kD2xFragmentLimit; out.entries = std::move(checked); error.clear(); return true;
}

bool UsbDiscSource::open(const UsbImage& image, std::unique_ptr<UsbDiscSource>& out, std::string& error) {
    std::vector<D2xFragment> map; std::uint64_t sectors = 0;
    if (!build_reader_map(image, map, sectors, error)) return false;
    out.reset(new UsbDiscSource(UsbContainerSource(image.pieces), std::move(map), sectors * kUsbSectorBytes)); error.clear(); return true;
}
std::uint64_t UsbDiscSource::size() const { return bytes_; }
bool UsbDiscSource::read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const {
    if (offset > bytes_ || length > bytes_ - offset) return false;
    while (length) {
        const std::uint64_t sector = offset / kUsbSectorBytes, skip = offset % kUsbSectorBytes;
        const auto it = std::upper_bound(map_.begin(), map_.end(), sector, [](std::uint64_t v, const D2xFragment& f) { return v < f.offset; });
        // A hole (a WBFS block the image never stored, as for the unused
        // parts of a disc) reads as zeros up to the next stored piece.
        if (it == map_.begin() || sector >= std::uint64_t(std::prev(it)->offset) + std::prev(it)->count) {
            const std::uint64_t hole_end = it == map_.end() ? bytes_ : std::uint64_t(it->offset) * kUsbSectorBytes;
            const std::size_t zeros = static_cast<std::size_t>(std::min<std::uint64_t>(length, hole_end - offset));
            if (zeros == 0) return false;
            std::memset(destination, 0, zeros);
            offset += zeros; destination += zeros; length -= zeros;
            continue;
        }
        const D2xFragment& f = *std::prev(it);
        const std::uint64_t available = (std::uint64_t(f.offset) + f.count - sector) * kUsbSectorBytes - skip;
        const std::size_t take = static_cast<std::size_t>(std::min<std::uint64_t>(length, available));
        const std::uint64_t container_sector = std::uint64_t(f.sector) + (sector - f.offset);
        if (!container_.read(container_sector * kUsbSectorBytes + skip, destination, take)) return false;
        offset += take; destination += take; length -= take;
    }
    return true;
}

bool UsbDiscSource::file_offset(std::uint64_t disc_offset, std::uint64_t length, std::uint64_t& out) const {
    if (length == 0 || disc_offset % kUsbSectorBytes != 0 || disc_offset > bytes_ || length > bytes_ - disc_offset) {
        return false;
    }
    const std::uint64_t sector = disc_offset / kUsbSectorBytes;
    const std::uint64_t sectors = (length + kUsbSectorBytes - 1) / kUsbSectorBytes;
    // The map is in disc order (one entry for an ISO, one per stored block
    // for a WBFS), so the piece holding the first sector is found by search.
    const auto it = std::upper_bound(map_.begin(), map_.end(), sector,
                                     [](std::uint64_t v, const D2xFragment& f) { return v < f.offset; });
    if (it == map_.begin()) return false;
    const D2xFragment& f = *std::prev(it);
    const std::uint64_t piece_end = std::uint64_t(f.offset) + f.count;
    if (sector >= piece_end || sectors > piece_end - sector) return false;
    out = (std::uint64_t(f.sector) + (sector - f.offset)) * kUsbSectorBytes;
    return true;
}

bool d2x_usb_capacity_available(std::int32_t sectors, std::uint32_t sector_bytes) {
    if (sector_bytes == 0) return false;  // no size written: not an answer yet
    if (sectors == -1) {
        // Only the sizes whose sector 0 the caller can check: a hard drive's
        // 512 and a DVD drive's 2048. A 4K drive reaches -1 only past 16 TiB.
        return sector_bytes == 512 || sector_bytes == 2048;
    }
    // Counts past 2^31 sectors are negative too; IOS errors stay near zero.
    return sectors > 0 || sectors < -0x100000;
}

std::string d2x_usb_start_problem(std::int32_t init, std::int32_t sectors, std::uint32_t sector_bytes,
                                  bool other_port_starting) {
    // A request that could not even be queued also leaves the size at zero.
    // Keep its error rather than claiming d2x found an empty port.
    const bool starting = init >= 0 && sectors > 0 && sector_bytes == 0;
    // What d2x answers for a port without a drive (or one it hasn't listed yet).
    constexpr std::int32_t kEmptyPort = -100;
    if (starting || (other_port_starting && init == kEmptyPort)) return d2x_sector_size_problem(0, nullptr);
    return "the USB drive did not start through d2x (" + std::to_string(init) + ", " + std::to_string(sectors) + ")";
}

std::string d2x_sector_size_problem(std::uint32_t sector_bytes, const char* needs) {
    if (sector_bytes == 0) return "d2x sees no USB drive in this port";
    std::string text = "the USB drive has " + std::to_string(sector_bytes) + "-byte sectors";
    if (needs != nullptr && needs[0] != '\0') text += "; " + std::string(needs) + " need 512";
    return text;
}

bool d2x_first_sector_is_game(const std::uint8_t* sector, std::uint32_t sector_bytes,
                              std::uint32_t fragment_offset, const std::string& game_id) {
    // Only the disc's own first sector starts with the ID, and only a
    // 512-byte drive is read in the units the fragment list counts.
    const bool judged = fragment_offset == 0 && sector_bytes == kUsbSectorBytes && game_id.size() == 6;
    if (!judged) return true;
    return std::memcmp(sector, game_id.data(), 6) == 0;
}

std::string d2x_usb_unreadable_error(const std::string& reason) {
    std::string text = "d2x can't read the USB drive in this port";
    if (!reason.empty()) text += " (" + reason + ")";
    text += ". Try the Wii's other USB port (on a Wii U, the one d2x was set up for), or leave only this drive "
            "plugged in";
    return text;
}

std::string d2x_usb_other_drive_error() {
    return "d2x reads another USB drive than the one the game was listed from: plug the game's drive into the "
           "Wii's other USB port, or leave only that drive plugged in";
}

std::string d2x_usb_stuck_log_line(const char* call, int seconds) {
    return "d2x did not answer the drive's " + std::string(call) + " in " + std::to_string(seconds) +
           " s; the drive is stuck in d2x";
}

std::string d2x_usb_slots_summary(const std::vector<D2xSlotFailure>& usb_failures, const std::string& other_error) {
    // Reasons in the order first seen, each with the slots that gave it.
    std::vector<std::string> reasons;
    std::vector<std::string> slots_of_reason;
    for (const D2xSlotFailure& failure : usb_failures) {
        const auto found = std::find(reasons.begin(), reasons.end(), failure.reason);
        const std::size_t index = static_cast<std::size_t>(found - reasons.begin());
        if (found == reasons.end()) {
            reasons.push_back(failure.reason);
            slots_of_reason.emplace_back();
        }
        std::string& slots = slots_of_reason[index];
        slots += slots.empty() ? "IOS" : ", IOS";
        slots += std::to_string(failure.slot);
    }
    std::string text;
    for (std::size_t i = 0; i < reasons.size(); ++i) {
        if (!text.empty()) text += "; ";
        text += reasons[i] + " (tried with " + slots_of_reason[i] + ")";
    }
    if (!other_error.empty()) text += (text.empty() ? "" : "; also: ") + other_error;
    return text;
}

}  // namespace riftwii
