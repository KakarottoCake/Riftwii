// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/bnr.hpp"
#include "riftwii/checkedalloc.hpp"

#include <algorithm>
#include <cstring>

#include "riftwii/byteorder.hpp"
#include "riftwii/disc.hpp"
#include "riftwii/fst.hpp"
#include "riftwii/textlines.hpp"
#include "riftwii/textlines.hpp"

namespace riftwii {
namespace {

// "/./arc//x" and "arc/x" both as "/arc/x".
std::string normal_path(const std::string& p) {
    std::string out;
    std::size_t i = 0;
    while (i <= p.size()) {
        const std::size_t j = p.find('/', i);
        const std::string part = p.substr(i, j == std::string::npos ? std::string::npos : j - i);
        if (!part.empty() && part != ".") out += "/" + part;
        if (j == std::string::npos) break;
        i = j + 1;
    }
    return out.empty() ? "/" : out;
}

// Big-endian UTF-16, up to `chars` or a zero.
std::string utf16be(const std::uint8_t* p, std::size_t chars) {
    std::string s;
    for (std::size_t i = 0; i < chars; ++i) {
        std::uint32_t c = (static_cast<std::uint32_t>(p[2 * i]) << 8) | p[2 * i + 1];
        if (c == 0) break;
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < chars) {
            const std::uint32_t lo = (static_cast<std::uint32_t>(p[2 * i + 2]) << 8) | p[2 * i + 3];
            if (lo >= 0xDC00 && lo < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                ++i;
            }
        }
        append_utf8(s, c);
    }
    return s;
}

}  // namespace

bool unpack_nand_lz77(const std::uint8_t* data, std::size_t size, std::size_t at, std::uint8_t type, std::size_t want,
                      std::vector<std::uint8_t>& out, std::string& error) {
    std::vector<std::uint8_t> unpacked;
    // The file says how big it gets: all of it is asked for at once, so too
    // little memory is an error here and nothing below has to grow it.
    if (!try_reserve(unpacked, want)) {
        error = "there is not enough memory to unpack it (" + std::to_string(want) + " bytes)";
        return false;
    }
    const auto available = [&](std::size_t bytes) {
        if (at <= size && bytes <= size - at) return true;
        error = "the compressed data ends early";
        return false;
    };
    while (unpacked.size() < want) {
        if (!available(1)) return false;
        const std::uint8_t flags = data[at++];
        for (int bit = 7; bit >= 0 && unpacked.size() < want; --bit) {
            if ((flags & (1u << bit)) == 0) {
                if (!available(1)) return false;
                unpacked.push_back(data[at++]);
                continue;
            }
            std::size_t length = 0, distance = 0;
            if (type == 0x10) {
                if (!available(2)) return false;
                length = 3 + (data[at] >> 4);
                distance = (((static_cast<std::size_t>(data[at]) & 0x0F) << 8) | data[at + 1]) + 1;
                at += 2;
            } else {
                if (!available(2)) return false;
                const std::uint8_t first = data[at];
                const std::uint8_t second = data[at + 1];
                if (first < 0x20) {
                    if (!available(3)) return false;
                    const std::uint8_t third = data[at + 2];
                    if (first >= 0x10) {
                        if (!available(4)) return false;
                        distance = (((static_cast<std::size_t>(third) & 0x0F) << 8) | data[at + 3]) + 1;
                        length = ((static_cast<std::size_t>(second) << 4) |
                                  ((static_cast<std::size_t>(first) & 0x0F) << 12) |
                                  (static_cast<std::size_t>(third) >> 4)) + 273;
                        at += 4;
                    } else {
                        distance = (((static_cast<std::size_t>(second) & 0x0F) << 8) | third) + 1;
                        length = (((static_cast<std::size_t>(first) & 0x0F) << 4) | (second >> 4)) + 17;
                        at += 3;
                    }
                } else {
                    distance = (((static_cast<std::size_t>(first) & 0x0F) << 8) | second) + 1;
                    length = (first >> 4) + 1;
                    at += 2;
                }
            }
            if (distance > unpacked.size()) {
                error = "a back-reference points before its start";
                return false;
            }
            for (std::size_t i = 0; i < length && unpacked.size() < want; ++i)
                unpacked.push_back(unpacked[unpacked.size() - distance]);
        }
    }
    out.swap(unpacked);
    return true;
}

bool lz77_decompress(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& out, std::string& error,
                     std::size_t max_out) {
    if (!data || size < 8 || std::memcmp(data, "LZ77", 4) != 0) {
        error = "not LZ77 data";
        return false;
    }
    const std::uint32_t word = le32(data + 4);
    if ((word & 0xFF) != 0x10) {
        error = "LZ77 type " + std::to_string(word & 0xFF) + " is not supported";
        return false;
    }
    const std::size_t want = word >> 8;
    // One flag byte covers eight two-byte references of up to 18 bytes
    // each, so 17 bytes unpack to at most 144: a size past nine times the
    // input is a lie, and would reserve megabytes for a tiny file.
    if (want > max_out || want / 9 > size) {
        error = "LZ77 data unpacks too large";
        return false;
    }
    return unpack_nand_lz77(data, size, 8, 0x10, want, out, error);
}

bool U8Archive::parse(const std::uint8_t* data, std::size_t size, U8Archive& out, std::string& error) {
    if (!data || size < 0x20 || be32(data) != 0x55AA382Du) {
        error = "not a U8 archive";
        return false;
    }
    const std::uint32_t root = be32(data + 4), header = be32(data + 8);
    if (root < 0x20 || root > size || header > size - root || header < 12) {
        error = "U8 header points outside the archive";
        return false;
    }
    const std::uint8_t* nodes = data + root;
    const std::uint32_t count = be32(nodes + 8);
    if (count == 0 || count > header / 12) {
        error = "U8 node count is wrong";
        return false;
    }
    // Every file keeps its whole path, so names and depth are bounded: a
    // crafted archive with 20,000 entries under a 50 KB name used about
    // 1 GB. A real banner has a few dozen short paths.
    constexpr std::size_t kMaxName = 255, kMaxDepth = 16, kMaxPathBytes = 1u << 20;
    const std::uint8_t* strings = nodes + static_cast<std::size_t>(count) * 12;
    const std::size_t strings_size = header - static_cast<std::size_t>(count) * 12;
    // A name past kMaxName is copied only one character past it: enough
    // for the length check below, without a copy as long as the table.
    const auto name_of = [&](std::uint32_t off, std::string& name) {
        if (off >= strings_size) return false;
        const void* end = std::memchr(strings + off, 0, strings_size - off);
        if (!end) return false;
        const std::size_t length = static_cast<const std::uint8_t*>(end) - (strings + off);
        name.assign(reinterpret_cast<const char*>(strings + off), std::min(length, kMaxName + 1));
        return true;
    };
    U8Archive a;
    a.base_ = data;
    std::size_t path_bytes = 0;
    // The open directories: where each ends and its path.
    struct Dir {
        std::uint32_t end;
        std::string path;
    };
    std::vector<Dir> dirs = {{count, ""}};
    for (std::uint32_t n = 1; n < count; ++n) {
        while (dirs.size() > 1 && n >= dirs.back().end) dirs.pop_back();
        const std::uint8_t* e = nodes + static_cast<std::size_t>(n) * 12;
        std::string name;
        if (!name_of(be32(e) & 0x00FFFFFFu, name)) {
            error = "U8 name points outside the string table";
            return false;
        }
        if (name.size() > kMaxName) {
            error = "U8 name is too long";
            return false;
        }
        const std::uint32_t off = be32(e + 4), len = be32(e + 8);
        if (e[0] == 1) {
            if (len <= n || len > count) {
                error = "U8 directory ends in the wrong place";
                return false;
            }
            if (dirs.size() > kMaxDepth) {
                error = "U8 folders are nested too deep";
                return false;
            }
            dirs.push_back({len, dirs.back().path + "/" + name});
        } else {
            if (off > size || len > size - off) {
                error = "U8 file lies outside the archive";
                return false;
            }
            path_bytes += dirs.back().path.size() + 1 + name.size();
            if (path_bytes > kMaxPathBytes) {
                error = "U8 archive names too many files";
                return false;
            }
            if (!try_push_back(a.files_, File{normal_path(dirs.back().path + "/" + name), off, len})) {
                error = "out of memory for the U8 file list";
                return false;
            }
        }
    }
    out = std::move(a);
    return true;
}

bool locate_banner_icon(std::vector<std::uint8_t>& buf, const std::function<bool(std::size_t, std::size_t)>& read_at,
                        std::size_t& offset, std::size_t& length) {
    const auto be = [&](std::size_t at) {
        return (std::uint32_t(buf[at]) << 24) | (std::uint32_t(buf[at + 1]) << 16) | (std::uint32_t(buf[at + 2]) << 8) |
               buf[at + 3];
    };
    if (buf.size() < 0x84 || !read_at(0, 0x84)) return false;
    // IMET at 0x40 (a disc's) or 0x80 (a channel's); the archive after its 0x600 bytes.
    std::size_t imet = 0;
    if (std::memcmp(buf.data() + 0x40, "IMET", 4) == 0) imet = 0x40;
    else if (std::memcmp(buf.data() + 0x80, "IMET", 4) == 0) imet = 0x80;
    const std::size_t archive = imet + 0x5C0;
    if (imet == 0 || !read_at(0, archive + 0x20) || be(archive) != 0x55AA382Du) return false;
    const std::size_t root = be(archive + 4), header = be(archive + 8);
    // Each sum is checked against what is left of the file, so nothing
    // wraps round on the Wii's 32-bit sizes.
    if (root < 0x20 || header < 12 || root > buf.size() - archive || header > buf.size() - archive - root ||
        !read_at(archive + root, header)) {
        return false;
    }
    const std::size_t nodes = archive + root, count = be(nodes + 8);
    if (count < 1 || count > header / 12) return false;
    const std::size_t strings = nodes + count * 12, strings_end = nodes + header;
    for (std::size_t n = 1; n < count; ++n) {
        const std::size_t e = nodes + n * 12, name_at = be(e) & 0xFFFFFF;
        if (buf[e] != 0 || name_at > strings_end - strings || strings_end - strings - name_at < 9 ||
            std::memcmp(buf.data() + strings + name_at, "icon.bin", 9) != 0) {
            continue;
        }
        const std::size_t off = be(e + 4), len = be(e + 8);
        if (off > buf.size() - archive || len > buf.size() - archive - off) return false;
        offset = archive + off;
        length = len;
        return true;
    }
    return false;
}

bool U8Archive::find(const std::string& path, const std::uint8_t*& data, std::size_t& size) const {
    const std::string want = normal_path(path);
    for (const File& f : files_) {
        if (!same_no_case(f.path, want)) continue;
        data = base_ + f.offset;
        size = f.size;
        return true;
    }
    return false;
}

std::vector<std::string> U8Archive::files() const {
    std::vector<std::string> out;
    for (const File& f : files_) out.push_back(f.path);
    return out;
}

std::vector<std::string> U8Archive::files_in(const std::string& dir, const std::string& suffix) const {
    std::string prefix = normal_path(dir);
    if (prefix != "/") prefix += "/";
    std::vector<std::string> out;
    for (const File& f : files_) {
        if (f.path.size() < prefix.size() + suffix.size()) continue;
        if (!same_no_case(f.path.substr(0, prefix.size()), prefix)) continue;
        if (!same_no_case(f.path.substr(f.path.size() - suffix.size()), suffix)) continue;
        out.push_back(f.path);
    }
    return out;
}

bool unpack_banner_bin(const std::uint8_t* data, std::size_t size, std::vector<std::uint8_t>& out, std::string& error) {
    if (data && size >= 0x20 && std::memcmp(data, "IMD5", 4) == 0) {
        data += 0x20;
        size -= 0x20;
    }
    if (size >= 4 && std::memcmp(data, "LZ77", 4) == 0) return lz77_decompress(data, size, out, error);
    if (size >= 4 && be32(data) == 0x55AA382Du) {
        if (!try_assign_range(out, data, data + size)) {
            error = "out of memory for the U8 archive";
            return false;
        }
        return true;
    }
    error = "the banner holds no U8 archive";
    return false;
}

namespace {

// On a disc IMET is at 0x40; in a channel's first content at 0x80. 0: none.
std::size_t imet_offset(const std::uint8_t* data, std::size_t size) {
    if (size >= 0x44 && std::memcmp(data + 0x40, "IMET", 4) == 0) return 0x40;
    if (size >= 0x84 && std::memcmp(data + 0x80, "IMET", 4) == 0) return 0x80;
    return 0;
}

void read_names(const std::uint8_t* data, std::size_t imet, std::array<std::string, kBnrLanguages>& out) {
    for (int l = 0; l < kBnrLanguages; ++l) {
        // Two lines of 21 characters each.
        const std::uint8_t* name = data + imet + 0x1C + static_cast<std::size_t>(l) * 84;
        const std::string first = utf16be(name, 21), second = utf16be(name + 42, 21);
        out[l] = second.empty() ? first : first + "\n" + second;
    }
}

}  // namespace

bool parse_banner_names(const std::uint8_t* data, std::size_t size, std::array<std::string, kBnrLanguages>& out) {
    const std::size_t imet = imet_offset(data, size);
    if (imet == 0 || size < imet + 0x1C + kBnrLanguages * 84) return false;
    read_names(data, imet, out);
    return true;
}

bool parse_opening_bnr(const std::uint8_t* data, std::size_t size, OpeningBanner& out, std::string& error,
                       bool want_banner) {
    const std::size_t imet = imet_offset(data, size);
    if (imet == 0) {
        error = "no IMET header";
        return false;
    }
    const std::size_t archive = imet + 0x5C0;  // the header's own 0x600 bytes, counted from the file start
    if (size < archive + 0x20) {
        error = "opening.bnr is too short";
        return false;
    }
    OpeningBanner b;
    read_names(data, imet, b.names);
    U8Archive u8;
    if (!U8Archive::parse(data + archive, size - archive, u8, error)) return false;
    const std::uint8_t* part = nullptr;
    std::size_t part_size = 0;
    if (!u8.find("/meta/icon.bin", part, part_size) || !unpack_banner_bin(part, part_size, b.icon, error)) {
        if (error.empty()) error = "no meta/icon.bin";
        error = "icon.bin: " + error;
        return false;
    }
    if (want_banner && u8.find("/meta/banner.bin", part, part_size) &&
        !unpack_banner_bin(part, part_size, b.banner, error)) {
        error = "banner.bin: " + error;
        return false;
    }
    if (u8.find("/meta/sound.bin", part, part_size) && !try_assign_range(b.sound, part, part + part_size)) {
        error = "sound.bin: out of memory";
        return false;
    }
    out = std::move(b);
    return true;
}

bool find_disc_file(const ByteSource& disc, const std::string& path, std::uint64_t fst_offset, std::uint64_t fst_size,
                    bool offsets_are_words, FstEntry& out, std::string& error) {
    if (fst_size > (8u << 20)) {
        error = "FST too large";
        return false;
    }
    std::vector<std::uint8_t> fst_bytes;
    if (!try_resize(fst_bytes, static_cast<std::size_t>(fst_size))) {
        error = "out of memory for the FST";
        return false;
    }
    if (!disc.read(fst_offset, fst_bytes.data(), fst_bytes.size())) {
        error = "cannot read the FST";
        return false;
    }
    Fst fst;
    if (!Fst::parse(fst_bytes.data(), fst_bytes.size(), offsets_are_words, fst, error)) return false;
    const std::uint32_t index = fst.find(path, true);
    if (index == Fst::npos || fst.entries()[index].is_directory) {
        error = path + " is not on the disc";
        return false;
    }
    out = fst.entries()[index];
    return true;
}

namespace {

// The FST entry of a file in a Wii partition's data.
bool find_partition_file(const ByteSource& data, const std::string& path, FstEntry& out, std::string& error) {
    PartitionDataHeader header;
    return read_partition_data_header(data, header, error) &&
           find_disc_file(data, path, header.fst_offset, header.fst_size, true, out, error);
}

}  // namespace

bool read_partition_file(const ByteSource& data, const std::string& path, const PartitionFileSink& sink,
                         std::uint32_t* size, std::string& error) {
    FstEntry e;
    if (!find_partition_file(data, path, e, error)) return false;
    if (size != nullptr) *size = e.size;
    std::vector<std::uint8_t> piece;
    if (!try_resize(piece, std::min<std::size_t>(e.size, 64 * 1024))) {
        error = "out of memory for " + path;
        return false;
    }
    std::uint64_t done = 0;
    while (done < e.size) {
        const std::size_t take = std::size_t(std::min<std::uint64_t>(piece.size(), e.size - done));
        if (!data.read(e.offset + done, piece.data(), take)) {
            error = "cannot read " + path;
            return false;
        }
        if (!sink(piece.data(), take)) {
            if (error.empty()) error = "could not use " + path;
            return false;
        }
        done += take;
    }
    return true;
}

bool read_partition_file(const ByteSource& data, const std::string& path, std::vector<std::uint8_t>& out,
                         std::string& error, std::size_t max_size) {
    FstEntry e;
    if (!find_partition_file(data, path, e, error)) return false;
    if (e.size > max_size) {
        error = path + " is too large";
        return false;
    }
    std::vector<std::uint8_t> bytes;
    if (!try_resize(bytes, e.size)) {
        error = "out of memory for " + path;
        return false;
    }
    if (e.size && !data.read(e.offset, bytes.data(), bytes.size())) {
        error = "cannot read " + path;
        return false;
    }
    out.swap(bytes);
    return true;
}

}  // namespace riftwii
