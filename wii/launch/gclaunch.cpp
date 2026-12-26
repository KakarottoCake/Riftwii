// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gclaunch.hpp"
#include "riftwii/gclan.hpp"

#include <ogc/conf.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/video.h>
#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <utility>

#include "gcplugin.hpp"
#include "gc_card.h"
#include "externalcard.hpp"
#include "i18n.hpp"
#include "riftwii/gcbackup.hpp"
#include "riftwii/gccard.hpp"
#include <ctime>
#include "gcpatch.hpp"
#include "ios_reload.hpp"
#include "loadersettings.hpp"
#include "log.hpp"
#include "disclight.hpp"
#include "netpacks.hpp"
#include "netplayarm.hpp"
#include "riftwii/apply.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/expand.hpp"
#include "riftwii/fst.hpp"
#include "riftwii/gcexecpacks.hpp"
#include "riftwii/gcoverlay.hpp"
#include "riftwii/gcvideo.hpp"
#include "riftwii/plugin_api.h"
#include "riftwii/gxpatches.hpp"
#include "riftwii/mempatch.hpp"
#include "riftwii/patch.hpp"
#include "riftwii/redirect.hpp"
#include "riftwii/rvz.hpp"
#include "riftwii/imagevolume.hpp"
#include "riftwii/imagecache.hpp"
#include "sdfile.hpp"
#include "textfile.hpp"
#include "umsdev.hpp"

namespace riftwii::wii {
namespace {

std::uint32_t be32(const std::uint8_t* p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
}

bool ends_with(const std::string& s, const char* tail) {
    const std::size_t n = std::strlen(tail);
    if (s.size() < n) return false;
    for (std::size_t i = 0; i < n; ++i)
        if (std::tolower(static_cast<unsigned char>(s[s.size() - n + i])) != tail[i]) return false;
    return true;
}

// A file on the card read with stdio.
class CardFile final : public ByteSource {
public:
    explicit CardFile(const std::string& path) : f_(std::fopen(path.c_str(), "rb")) {
        // The size from the file's directory entry. libfat's seek to the end
        // follows the file's whole cluster chain, one FAT lookup per cluster
        // (some 44,000 for a full GameCube disc on a card of 32 KiB
        // clusters), even though the scan needs only its header.
        struct stat st;
        if (f_ && fstat(fileno(f_), &st) == 0 && st.st_size > 0) size_ = static_cast<std::uint64_t>(st.st_size);
    }
    ~CardFile() override {
        if (f_) std::fclose(f_);
    }
    CardFile(const CardFile&) = delete;
    CardFile& operator=(const CardFile&) = delete;
    bool ok() const { return f_ != nullptr && size_ != 0; }
    std::uint64_t size() const override { return size_; }
    bool read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const override {
        if (offset > size_ || length > size_ - offset) return false;
        if (fseeko(f_, static_cast<off_t>(offset), SEEK_SET) != 0) return false;
        return std::fread(destination, 1, length, f_) == length;
    }

private:
    std::FILE* f_;
    std::uint64_t size_ = 0;
};

// A file on the USB drive, read through the menu's view of it
// (usbcatalog.hpp's read_usb_range).
class UsbFile final : public ByteSource {
public:
    explicit UsbFile(const std::string& path) : path_(path) {
        ok_ = read_usb_range(path_, 0, nullptr, 0, size_);
    }
    bool ok() const { return ok_; }
    std::uint64_t size() const override { return size_; }
    bool read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const override {
        std::uint64_t size = 0;
        return read_usb_range(path_, offset, destination, length, size);
    }

private:
    std::string path_;
    std::uint64_t size_ = 0;
    bool ok_ = false;
};

// The image file at `path`, on the card or the USB drive; null when it
// cannot be opened.
std::shared_ptr<ByteSource> open_image_file(const std::string& path) {
    std::unique_ptr<ByteSource> file;
    if (GcImageOnUsb(path)) {
        std::unique_ptr<UsbFile> usb(new UsbFile(path));
        if (usb->ok()) file = std::move(usb);
    } else {
        std::unique_ptr<CardFile> card(new CardFile(path));
        if (card->ok()) file = std::move(card);
    }
    return std::shared_ptr<ByteSource>(std::move(file));
}

// A file shared with what else reads it (an RVZ's reader), as the disc.
class SharedFile final : public ByteSource {
public:
    explicit SharedFile(std::shared_ptr<ByteSource> file) : file_(std::move(file)) {}
    std::uint64_t size() const override { return file_->size(); }
    bool read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const override {
        return file_->read(offset, destination, length);
    }

private:
    std::shared_ptr<ByteSource> file_;
};

// "SD" or "USB", for the scan's lines.
const char* drive_of(const std::string& path) { return GcImageOnUsb(path) ? "USB" : "SD"; }

// What the scan needs of an image: its first 0x60 bytes (ID, magic,
// title) and, for an RVZ, check_rvz's verdict on it. Only an RVZ's
// headers are read, never its groups.
struct GcHead {
    std::uint8_t bytes[0x60] = {};
    bool rvz = false;
    RvzVerdict verdict;
    std::string describe;
    std::uint64_t disc_bytes = 0;
    std::uint32_t chunk_bytes = 0;
    // The header was read: false when the file could not be opened or its
    // first bytes not read, which the scan says apart from a missing header.
    bool header_read = false;
};

bool read_gc_head(const std::string& path, GcHead& out) {
    out = GcHead{};
    out.rvz = GcImageIsRvz(path);
    const std::shared_ptr<ByteSource> file = open_image_file(path);
    if (!file) return false;
    if (out.rvz) {
        RvzHead head;
        std::string error;
        if (!read_rvz_head(*file, head, error)) {
            logf("%s scan: %s: %s\n", drive_of(path), path.c_str(), error.c_str());
            return false;
        }
        out.header_read = true;
        if (head.disc_type != 1) return false;  // a Wii game's RVZ: not one of these
        std::memcpy(out.bytes, head.disc_header.data(), sizeof(out.bytes));
        out.verdict = check_rvz(head, file->size());
        out.describe = describe_rvz(head);
        out.disc_bytes = head.iso_size;
        out.chunk_bytes = head.chunk_size;
    } else if (!file->read(0, out.bytes, sizeof(out.bytes))) {
        return false;
    }
    out.header_read = true;
    return be32(out.bytes + 0x1C) == 0xC2339F3Du;
}

// The image's format, and for an RVZ whether RiftWii plays it.
void take_rvz_verdict(const GcHead& head, ImageGame& game) {
    game.format = head.rvz ? UsbImageFormat::Rvz : UsbImageFormat::Iso;
    if (!head.rvz) return;
    game.rvz_support = head.verdict.support;
    game.rvz_reasons = head.verdict.reasons;
    game.rvz_disc_bytes = head.disc_bytes;
    game.rvz_chunk_bytes = head.chunk_bytes;
}

// The first 0x20 bytes say what the image is: its ID and the GameCube magic.
bool read_gc_id(const std::string& path, std::string& id) {
    GcHead head;
    if (!read_gc_head(path, head)) return false;
    id.assign(reinterpret_cast<const char*>(head.bytes), 6);
    return valid_gc_image_id(id);
}

// A range of the image's disc: a disc file, for the packs' planning.
class IsoRange final : public ByteSource {
public:
    IsoRange(const ByteSource& iso, std::uint64_t offset, std::uint64_t size) : iso_(iso), offset_(offset), size_(size) {}
    std::uint64_t size() const override { return size_; }
    bool read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const override {
        if (offset > size_ || length > size_ - offset) return false;
        return iso_.read(offset_ + offset, destination, length);
    }
    std::uint64_t disc_offset() const { return offset_; }

private:
    const ByteSource& iso_;
    std::uint64_t offset_, size_;
};

// A pack's file on the USB drive, read through the menu's view of it;
// its pieces are the drive's sectors the game reads during play.
class UsbPackSource final : public ByteSource {
public:
    UsbPackSource(const std::string& path, const VolumeFile& file) : path_(path), file_(file) {}
    std::uint64_t size() const override { return file_.entry.size; }
    bool read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const override {
        std::uint64_t size = 0;
        return read_usb_range(path_, offset, destination, length, size);
    }
    const std::string& path() const { return path_; }
    const VolumeFile& file() const { return file_; }

private:
    std::string path_;
    const VolumeFile& file_;
};

class SdSource final : public ByteSource {
public:
    explicit SdSource(const Fat32File& file) : file_(file) {}
    std::uint64_t size() const override { return file_.entry.size; }
    bool read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const override {
        return read_sd_file(file_, offset, destination, length);
    }
    const Fat32File& file() const { return file_; }

private:
    const Fat32File& file_;
};

// The USB drive's sector and bytes d2x is checked against before the game
// runs on it (activate_gamecube_usb): the first of a USB pack's files.
struct UsbCheck {
    std::string path;
    std::uint64_t sector = 0;
};

// Disc files from the image, the packs' files from the card or the USB
// drive (read raw, so their sectors are known for the overlay).
class GcProvider final : public ContentProvider {
public:
    GcProvider(const ByteSource& iso, const Fst& fst) : iso_(iso), fst_(fst) {}

    OpenStatus open_disc(const std::string& disc_path, std::unique_ptr<ByteSource>& out, std::string& error) override {
        std::uint32_t index = fst_.find(disc_path, false);
        if (index == Fst::npos) index = fst_.find(disc_path, true);
        if (index == Fst::npos) {
            error = "no such disc file '" + disc_path + "'";
            return OpenStatus::NotFound;
        }
        const FstEntry& e = fst_.entries()[index];
        if (e.is_directory) {
            error = "'" + disc_path + "' is a directory";
            return OpenStatus::Invalid;
        }
        out = std::make_unique<IsoRange>(iso_, e.offset, e.size);
        return OpenStatus::Ok;
    }

    OpenStatus open_external(const std::string& sd_path, std::unique_ptr<ByteSource>& out, std::string& error) override {
        if (is_usb_path(sd_path)) return open_usb(sd_path, out, error);
        std::string abs = sd_path.compare(0, 3, "sd:") == 0 ? sd_path.substr(3) : sd_path;
        if (abs.empty() || abs[0] != '/') abs = "/" + abs;
        const std::string key = "sd:" + abs;
        auto found = files_.find(key);
        if (found == files_.end()) {
            Fat32File file;
            bool missing = false;
            if (!resolve_sd_file(key, file, missing, error)) {
                const OpenStatus status = missing ? OpenStatus::NotFound : OpenStatus::IoError;
                error = "external file '" + sd_path + "' " + to_string(status) + ": " + error;
                return status;
            }
            if (file.entry.is_directory) {
                error = "'" + key + "' is a directory";
                return OpenStatus::Invalid;
            }
            found = files_.emplace(key, std::move(file)).first;
        }
        out = std::make_unique<SdSource>(found->second);
        return OpenStatus::Ok;
    }

    OpenStatus list_external(const std::string& sd_dir, std::vector<ExternalEntry>& out, std::string& error) override {
        if (is_usb_path(sd_dir)) {
            std::vector<VolumeEntry> listed;
            if (!list_usb_folder(sd_dir, listed)) {
                error = "cannot list " + sd_dir;
                return OpenStatus::NotFound;
            }
            out.clear();
            for (const VolumeEntry& e : listed) {
                ExternalEntry x;
                x.name = e.name;
                x.is_directory = e.is_directory;
                out.push_back(std::move(x));
            }
            return OpenStatus::Ok;
        }
        std::string abs = sd_dir.compare(0, 3, "sd:") == 0 ? sd_dir.substr(3) : sd_dir;
        if (abs.empty() || abs[0] != '/') abs = "/" + abs;
        std::vector<Fat32Entry> entries;
        bool missing = false;
        if (!list_sd_directory("sd:" + abs, entries, missing, error))
            return missing ? OpenStatus::NotFound : OpenStatus::IoError;
        out.clear();
        for (const Fat32Entry& e : entries) {
            ExternalEntry x;
            x.name = e.name;
            x.is_directory = e.is_directory;
            out.push_back(std::move(x));
        }
        return OpenStatus::Ok;
    }

    const UsbCheck& usb_check() const { return usb_check_; }

private:
    OpenStatus open_usb(const std::string& usb_path, std::unique_ptr<ByteSource>& out, std::string& error) {
        std::string abs = image_volume_path(usb_path);
        if (abs.empty() || abs[0] != '/') abs = "/" + abs;
        const std::string key = usb_path_device(usb_path) + abs;
        auto found = usb_files_.find(key);
        if (found == usb_files_.end()) {
            VolumeFile file;
            if (!usb_file_lookup(key, file, error)) {
                const bool missing = error.find("no such ") != std::string::npos;
                const OpenStatus status = missing ? OpenStatus::NotFound : OpenStatus::IoError;
                error = "external file '" + usb_path + "' " + to_string(status) + ": " + error;
                return status;
            }
            if (file.entry.is_directory) {
                error = "'" + key + "' is a directory";
                return OpenStatus::Invalid;
            }
            found = usb_files_.emplace(key, std::move(file)).first;
            if (usb_check_.path.empty() && !found->second.fragments.empty()) {
                usb_check_.path = key;
                usb_check_.sector = found->second.fragments[0].sector;
            }
        }
        out = std::make_unique<UsbPackSource>(key, found->second);
        return OpenStatus::Ok;
    }

    const ByteSource& iso_;
    const Fst& fst_;
    std::map<std::string, Fat32File> files_;       // outlives every SdSource
    std::map<std::string, VolumeFile> usb_files_;  // and every UsbPackSource
    UsbCheck usb_check_;
};

// One composed file as overlay pieces: untouched bytes from the image,
// the packs' bytes from their card sectors, zeros.
bool to_pieces(const AppliedFile& file, std::vector<GcPiece>& out, std::string& error) {
    out.clear();
    for (const FlatExtent& x : file.flatten()) {
        if (x.length == 0) continue;
        if (x.kind == FlatExtent::Kind::Zero) {
            GcPiece p;
            p.kind = GcPiece::Kind::Zero;
            p.length = x.length;
            out.push_back(p);
        } else if (x.kind == FlatExtent::Kind::Original) {
            const auto* range = dynamic_cast<const IsoRange*>(x.source);
            if (!range) {
                error = "an untouched piece is not from the image";
                return false;
            }
            GcPiece p;
            p.kind = GcPiece::Kind::Image;
            p.source = range->disc_offset() + x.source_offset;
            p.length = x.length;
            out.push_back(p);
        } else if (const auto* usb = dynamic_cast<const UsbPackSource*>(x.source)) {
            // A file NTFS keeps inside its file table has no sectors of its
            // own for the game to read during play.
            if (usb->file().fragments.empty()) {
                error = usb->path() + " is kept inside the NTFS drive's file table (a file of a few hundred "
                        "bytes), where a GameCube game cannot read it: put the pack on the SD card, or on a "
                        "FAT32 drive";
                return false;
            }
            std::vector<PlacedRun> runs;
            if (!place_on_fragments(usb->file().fragments, x.source_offset, x.length, runs, error)) return false;
            for (const PlacedRun& r : runs) {
                GcPiece p;
                p.kind = GcPiece::Kind::UsbDevice;
                p.source = r.source;
                p.skip = r.skip;
                p.length = r.length;
                out.push_back(p);
            }
        } else {
            const auto* sd = dynamic_cast<const SdSource*>(x.source);
            if (!sd) {
                error = "a pack's piece is not on the SD card or the USB drive";
                return false;
            }
            std::vector<PlacedRun> runs;
            if (!place_on_fragments(sd->file().fragments, x.source_offset, x.length, runs, error)) return false;
            for (const PlacedRun& r : runs) {
                GcPiece p;
                p.kind = GcPiece::Kind::Device;
                p.source = r.source;
                p.skip = r.skip;
                p.length = r.length;
                out.push_back(p);
            }
        }
    }
    return true;
}

bool read_text(const std::string& path, std::string& text) { return ReadWholeFile(path, text); }

// A pack's <memory> patches for a GameCube game, each valuefile read now
// while the card is mounted, into `memory` after those of the packs
// before it. Unlike a Wii launch, a valuefile the card lacks stops the
// launch: never a partly applied mod. `memory_bytes` counts every value
// and original across the launch's packs, within kMaxPlanMemoryBytes.
bool read_gc_memory_patches(const std::string& xml, const std::vector<MemoryPatch>& planned, GcProvider& provider,
                            std::vector<MemoryPatch>& memory, std::size_t& memory_bytes, std::string& error) {
    for (MemoryPatch patch : planned) {
        if (!patch.valuefile.empty()) {
            std::unique_ptr<ByteSource> source;
            std::string open_error;
            if (provider.open_external(patch.valuefile, source, open_error) != OpenStatus::Ok || !source) {
                error = xml + ": the memory patch's file " + patch.valuefile + " cannot be read (" + open_error + ")";
                return false;
            }
            const std::uint64_t size = source->size();
            if (size == 0 || size > kMaxMemoryValueBytes) {
                error = xml + ": the memory patch's file " + patch.valuefile + " is empty or larger than " +
                        std::to_string(kMaxMemoryValueBytes) + " bytes";
                return false;
            }
            if (!try_resize(patch.value, static_cast<std::size_t>(size)) ||
                !source->read(0, patch.value.data(), patch.value.size())) {
                error = xml + ": cannot read the memory patch's file " + patch.valuefile;
                return false;
            }
        }
        const std::size_t patch_bytes = patch.value.size() + patch.original.size();
        if (patch_bytes > kMaxPlanMemoryBytes - memory_bytes) {
            error = xml + ": the selected memory patches carry more than " +
                    std::to_string(kMaxPlanMemoryBytes >> 20) + " MiB of values in all";
            return false;
        }
        memory_bytes += patch_bytes;
        memory.push_back(std::move(patch));
    }
    return true;
}

// The packs' files as overlay files, in the order the Wii path applies
// them, and their memory patches in `memory`.
bool plan_packs(const std::vector<PackageChoices>& packages, const std::uint8_t* boot, const Fst& fst,
                GcProvider& provider, std::vector<GcFile>& out, std::vector<MemoryPatch>& memory,
                NetPackList& netplay_packs, std::string& error) {
    netplay_packs = NetPackList{};
    std::size_t memory_bytes = 0;
    // <shift> patches, applied after every pack's files are laid out.
    std::vector<ShiftPatch> shifts;
    DiscIdentity disc;
    disc.id.assign(reinterpret_cast<const char*>(boot), 6);
    disc.number = boot[6];
    disc.revision = boot[7];
    std::vector<FilePatch> files;
    for (const PackageChoices& pack : packages) {
        const std::string& xml = pack.xml_sd_path;
        const bool pack_on_usb = riftwii::is_usb_path(xml);
        std::string text;
        if (pack_on_usb ? !read_usb_text(xml, text) : !read_text(xml, text)) {
            error = "cannot open " + xml;
            return false;
        }
        if (RefuseNetworkPack(pack, text, error)) return false;
        net_pack_add(netplay_packs, pack, net_pack_hash(text));
        Package package;
        if (!parse_package(text, package, error, PackFolderOf(xml))) {
            error = xml + ": " + error;
            return false;
        }
        for (const auto& c : pack.choices) {
            if (!select_choice(package, c.first, c.second, error)) {
                error = xml + ": " + error;
                return false;
            }
        }
        PlanOptions allowed;
        allowed.allow_filename_targets = true;
        allowed.allow_memory = true;
        allowed.allow_folders = true;
        Plan plan;
        if (!plan_package(package, disc, allowed, plan, error)) {
            error = xml + ": " + error;
            return false;
        }
        if (pack_on_usb) {
            // Its files are on the drive too (as for a Wii game's pack).
            const auto to_usb = [&](std::string& path) {
                if (!path.empty()) path = usb_path_device(xml) + (path[0] == '/' ? "" : "/") + path;
            };
            for (FilePatch& f : plan.files) to_usb(f.external);
            for (FolderPatch& f : plan.folders) to_usb(f.external);
            for (MemoryPatch& m : plan.memory) to_usb(m.valuefile);
        }
        // Never a partly applied mod: what GameCube games cannot take yet
        // stops the launch.
        if (!plan.savegames.empty()) {
            error = xml + ": savegame patches are not supported for GameCube games yet";
            return false;
        }
        shifts.insert(shifts.end(), plan.shifts.begin(), plan.shifts.end());
        if (!read_gc_memory_patches(xml, plan.memory, provider, memory, memory_bytes, error)) return false;
        if (!plan.memory.empty())
            logf("GameCube: %s: %u memory patch(es)\n", xml.c_str(), static_cast<unsigned>(plan.memory.size()));
        std::vector<std::string> notes;
        std::vector<FilePatch> expanded;
        if (!expand_plan(plan, fst, provider, expanded, notes, error)) {
            error = xml + ": " + error;
            return false;
        }
        for (const std::string& n : notes) logf("GameCube: %s\n", n.c_str());
        logf("GameCube: %s: %u file patch(es)\n", xml.c_str(), static_cast<unsigned>(expanded.size()));
        files.insert(files.end(), expanded.begin(), expanded.end());
    }

    // Patches on the same file apply in order, one on top of the other.
    std::vector<std::string> order;
    std::map<std::string, std::vector<FilePatch>> groups;
    for (const FilePatch& patch : files) {
        std::vector<std::string> targets;
        if (patch.is_filename) {
            std::vector<std::uint32_t> named = fst.find_files_named(patch.disc, true);
            for (std::uint32_t i : named) {
                std::string path;
                if (fst.path_of(i, path)) targets.push_back(path);
            }
        } else {
            targets.push_back(patch.disc);
        }
        for (const std::string& t : targets) {
            FilePatch one = patch;
            one.disc = t;
            one.is_filename = false;
            if (!groups.count(t)) order.push_back(t);
            groups[t].push_back(one);
        }
    }
    out.clear();
    for (const std::string& disc_path : order) {
        std::unique_ptr<AppliedFile> applied;
        if (!apply_patches(groups[disc_path], provider, applied, error)) return false;
        GcFile f;
        f.disc_path = disc_path;
        f.create = fst.find(disc_path, true) == Fst::npos;
        if (!to_pieces(*applied, f.pieces, error)) {
            error = disc_path + ": " + error;
            return false;
        }
        logf("GameCube: %s%s, %llu bytes in %u piece(s)\n", f.create ? "created " : "", disc_path.c_str(),
             static_cast<unsigned long long>(applied->size()), static_cast<unsigned>(f.pieces.size()));
        out.push_back(std::move(f));
    }
    std::vector<std::string> shift_notes;
    apply_gc_shifts(shifts, fst, out, shift_notes);
    for (const std::string& note : shift_notes) logf("GameCube: %s\n", note.c_str());
    return true;
}

}  // namespace

bool GcImageIsRvz(const std::string& path) { return ends_with(path, ".rvz"); }

bool GcImageOnUsb(const std::string& path) { return riftwii::is_usb_path(path); }

bool OpenGcDisc(const std::string& path, std::unique_ptr<ByteSource>& out, std::string& error) {
    const std::shared_ptr<ByteSource> file = open_image_file(path);
    if (!file) {
        error = "cannot open " + path;
        return false;
    }
    if (!GcImageIsRvz(path)) {
        out.reset(new SharedFile(file));
        return true;
    }
    std::unique_ptr<RvzDiscSource> disc;
    if (!RvzDiscSource::open(file, disc, error)) {
        error = path + ": " + error;
        return false;
    }
    out = std::move(disc);
    return true;
}

bool FindGcImage(const std::string& game, const std::string& path, GcImage& out) {
    if (!path.empty()) {
        std::string id;
        if (!read_gc_id(path, id) || id.compare(0, game.size(), game) != 0) return false;
        out.path = path;
        out.id = id;
        return true;
    }
    // Use the menu's folder and duplicate rules for headless launches too.
    std::vector<ImageGame> all;
    ScanGcImages(all);
    ScanUsbGcImages(all);
    flush_image_cache();
    // A cached ID was not read from the file at this scan: read it now, so
    // parental authorization and the launch name the same game.
    auto matches = [&](const ImageGame& g, bool patched) {
        if (g.gc_patch_source.empty() == patched) return false;
        if (g.id.compare(0, game.size(), game) != 0) return false;
        std::string id = g.id;
        if (g.cached_gamecube && !read_gc_id(g.path, id)) {
            forget_cached_gamecube(g.path);
            return false;
        }
        if (id != g.id) forget_cached_gamecube(g.path);
        if (id.compare(0, game.size(), game) != 0) return false;
        out.path = g.path;
        out.id = id;
        out.patch_source = g.gc_patch_source;
        return true;
    };
    for (const ImageGame& g : all) if (matches(g, false)) return true;
    for (const ImageGame& g : all) if (matches(g, true)) return true;
    return false;
}

namespace {

// A file in a GameCube game's folder that the scan passes over, said in
// the log so a game that goes missing says why (a tester's .gcz or NKit
// image left no line at all). The first kSkipLines a scan; the rest are
// counted and said in one line at its end.
struct SkippedGcFiles {
    static constexpr unsigned kSkipLines = 10;
    unsigned said = 0;
    unsigned more = 0;
    void note(const std::string& path, const std::string& why) {
        if (said < kSkipLines) {
            logf("%s scan: %s is not listed: %s\n", drive_of(path), path.c_str(), why.c_str());
            ++said;
        } else {
            ++more;
        }
    }
    void finish(const char* drive) const {
        if (more != 0) logf("%s scan: %u more file(s) in GameCube game folders not listed\n", drive, more);
    }
};

// The GameCube image at `full` (on the card or the USB drive) as the list
// shows it, when it is one. A file that is not one is said in `skipped`,
// unless it is a Wii disc, which the Wii games' scan lists. `listing` is its
// directory entry, for the image cache.
void add_gc_image(const std::string& full, const VolumeEntry& listing, std::vector<ImageGame>& out,
                  SkippedGcFiles& skipped, CisoFinds* ciso) {
    GcHead found;
    if (!read_gc_head(full, found)) {
        // Not read at all: the drive's file system says why when it can (a
        // FAT whose chain ends before the file's size, issue #129), which a
        // tester's Simpsons: Hit & Run never showed. An RVZ's own reading
        // error is in the log already (read_gc_head).
        if (!found.header_read) {
            if (found.rvz) return;
            std::string why = "its first bytes cannot be read";
            if (GcImageOnUsb(full)) {
                VolumeFile file;
                std::string lookup;
                if (!usb_file_lookup(full, file, lookup)) why = "it cannot be opened: " + lookup;
            } else if (!CardFile(full).ok()) {
                why = "it cannot be opened on the SD card";
            }
            skipped.note(full, why);
            return;
        }
        const bool wii_disc = be32(found.bytes + 0x18) == 0x5D1C9EA3u;
        if (wii_disc || found.rvz) return;
        // A container renamed to .iso: name what it is by its first bytes.
        const GcContainer container = gc_container_by_magic(found.bytes, sizeof(found.bytes));
        if (container == GcContainer::None) {
            skipped.note(full, "it has no GameCube disc header (damaged, cut short, or not a GameCube image; "
                               "NKit and other trimmed images are not played)");
            return;
        }
        skipped.note(full, gc_container_skip_reason(container));
        // A CISO found by what is in it gets the same popup as a .ciso name.
        if (container == GcContainer::Ciso && ciso) ciso->note(full);
        return;
    }
    const std::uint8_t* head = found.bytes;
    ImageGame g;
    g.device = GcImageOnUsb(full) ? ImageDevice::Usb : ImageDevice::Sd;
    g.path = full;
    take_rvz_verdict(found, g);
    g.id.assign(reinterpret_cast<const char*>(head), 6);
    if (!valid_gc_image_id(g.id)) {
        skipped.note(full, "its game ID cannot safely name a folder, so it is not listed");
        return;
    }
    g.disc_number = head[6];
    g.revision = head[7];
    g.title.assign(reinterpret_cast<const char*>(head + 0x20), strnlen(reinterpret_cast<const char*>(head + 0x20), 0x40));
    g.checked = true;
    g.gamecube = true;
    logf("%s scan: GameCube %s \"%s\" at %s\n", drive_of(full), g.id.c_str(), g.title.c_str(), full.c_str());
    if (found.rvz) {
        logf("  %s\n", found.describe.c_str());
        for (const std::string& r : g.rvz_reasons) logf("  %s\n", r.c_str());
    }
    remember_gamecube_image(g, listing.size, listing.modified);
    if (!try_push_back(out, std::move(g))) skipped.note(full, "there is not enough memory to list the game");
}

// What the GameCube scan of one drive did, for its closing log line.
struct GcScanCounts {
    unsigned opened = 0;
    unsigned from_cache = 0;  // listed from sd:/riftwii/imagecache.txt without opening them
};

// Raw directory walkers bound corrupt chains and directory sizes, so a
// damaged SD directory cannot trap libfat's readdir here. `card`: the SD
// scan's own view of the card (ScanGcImages), which lists its folders
// instead.
bool list_gc_directory(const std::string& path, std::vector<VolumeEntry>& out, std::string& error,
                       const ImageVolume* card = nullptr) {
    if (GcImageOnUsb(path)) return list_usb_folder(path, out, &error);
    if (card && path.compare(0, 4, "sd:/") == 0) return card->list(path.substr(3), out, error);
    std::vector<Fat32Entry> entries;
    bool missing = false;
    if (!list_sd_directory(path, entries, missing, error)) return false;
    out.clear();
    if (!try_reserve(out, entries.size())) {
        error = "there is not enough memory to list the folder";
        return false;
    }
    for (const Fat32Entry& entry : entries) out.push_back(volume_entry_from_fat(entry));
    return true;
}

constexpr std::size_t kMaxGcImages = 4000;

void scan_gc_directory(const std::string& directory, bool nested, bool report_other_files,
                       const std::vector<ImageGame>& listed, std::vector<ImageGame>& found,
                       SkippedGcFiles& skipped, CisoFinds* ciso, GcScanCounts& counts, bool (*stop)(),
                       const ImageVolume* card) {
    if (stop && stop()) return;
    std::vector<VolumeEntry> entries;
    std::string error;
    if (!list_gc_directory(directory, entries, error, card)) {
        if (!error.empty() && error.find("no such ") == std::string::npos)
            skipped.note(directory, "the folder cannot be read: " + error);
        return;
    }
    std::sort(entries.begin(), entries.end(),
              [](const VolumeEntry& a, const VolumeEntry& b) { return a.name < b.name; });
    for (const VolumeEntry& entry : entries) {
        if ((stop && stop()) || found.size() >= kMaxGcImages) return;
        std::string path;
        if (!join_game_path(directory, entry.name, path)) continue;
        if (entry.is_directory) {
            if (nested)
                scan_gc_directory(path, false, report_other_files, listed, found, skipped, ciso, counts, stop, card);
            continue;
        }
        if (is_gc_image_name(entry.name)) {
            const std::string folded = path_fold_case(path);
            const bool known_wii = std::any_of(listed.begin(), listed.end(), [&](const ImageGame& game) {
                return (game.checked || game.cached_wii) && !game.gamecube && path_fold_case(game.path) == folded;
            });
            if (!gc_scan_should_open(path, known_wii)) continue;
            // A plain image opened at an earlier start and unchanged since.
            // An RVZ is opened each time for its verdict (check_rvz), which
            // the cache does not keep.
            ImageGame cached;
            if (!GcImageIsRvz(path) && cached_gamecube_image(path, entry.size, entry.modified, cached)) {
                if (try_push_back(found, std::move(cached))) ++counts.from_cache;
                else skipped.note(path, "there is not enough memory to list the game");
                continue;
            }
            ++counts.opened;
            add_gc_image(path, entry, found, skipped, ciso);
        } else if (report_other_files && !nested) {
            // The Wii scan already reports CISO in the roots and wbfs
            // subfolders. Only games subfolders need that work here.
            if (ciso && is_ciso_image_name(entry.name)) ciso->note(path);
            const std::string why = gc_folder_skip_reason(entry.name);
            if (!why.empty()) skipped.note(path, why);
        }
    }
}

// `folder_roots`: the folders besides games and wbfs whose subfolders are
// game folders (gc_catalog_hidden_by).
void append_gc_images(std::vector<ImageGame>& found, std::vector<ImageGame>& out,
                      const std::vector<std::string>& folder_roots, GcScanCounts& counts) {
    std::vector<GcCatalogImage> images;
    if (!try_reserve(images, found.size())) {
        logf("GameCube scan: there is not enough memory to choose which images to list\n");
        return;
    }
    std::vector<int> hidden_by;
    // A corrected ID can reveal another duplicate. Each pass that changes
    // the grouping verifies at least one more file and never reopens it.
    for (;;) {
        images.clear();
        for (const ImageGame& game : found) images.push_back({game.path, game.id, game.disc_number});
        hidden_by = gc_catalog_hidden_by(images, folder_roots);
        if (hidden_by.size() != found.size()) break;
        bool regroup = false;
        for (std::size_t index = 0; index < found.size(); ++index) {
            if (hidden_by[index] < 0) continue;
            for (const std::size_t member : {index, static_cast<std::size_t>(hidden_by[index])}) {
                ImageGame& game = found[member];
                if (!game.cached_gamecube) continue;
                --counts.from_cache;
                ++counts.opened;
                if (!refresh_cached_gamecube(game)) {
                    // An unreadable preferred copy must not hide a good one.
                    game.cached_gamecube = false;
                    game.path.clear();
                    regroup = true;
                } else if (game.id != images[member].id || game.disc_number != images[member].disc_number) {
                    regroup = true;
                }
            }
        }
        if (!regroup) break;
        found.erase(std::remove_if(found.begin(), found.end(), [](const ImageGame& game) {
            return game.path.empty();
        }), found.end());
    }
    if (hidden_by.size() != found.size()) {
        logf("GameCube scan: there is not enough memory to choose which images to list\n");
        return;
    }

    // A Wii-style ID in an ISO/RVZ filename was listed without opening it.
    // Replace that placeholder even for disc 2 or a duplicate hidden below.
    out.erase(std::remove_if(out.begin(), out.end(), [&](const ImageGame& listed) {
        return std::any_of(found.begin(), found.end(), [&](const ImageGame& game) {
            return listed.path == game.path;
        });
    }), out.end());
    for (std::size_t i = 0; i < found.size(); ++i) {
        if (hidden_by[i] < 0) continue;
        const ImageGame& preferred = found[static_cast<std::size_t>(hidden_by[i])];
        const bool second_disc = found[i].disc_number == 1 && preferred.disc_number == 0;
        if (second_disc) {
            logf("%s scan: %s is disc 2 of %s (%s), so Home lists the game once; start it from disc 1, "
                 "and RiftWii changes to disc 2 when the game asks for it\n",
                 drive_of(found[i].path), found[i].path.c_str(), preferred.id.c_str(), preferred.path.c_str());
        } else {
            logf("%s scan: %s is another copy of %s; Home uses the copy in %s\n",
                 drive_of(found[i].path), found[i].path.c_str(), preferred.id.c_str(), preferred.path.c_str());
        }
    }
    for (std::size_t i = 0; i < found.size() && out.size() < kMaxGcImages; ++i) {
        if (hidden_by[i] >= 0) continue;
        if (!try_push_back(out, std::move(found[i]))) {
            logf("GameCube scan: there is not enough memory to list the remaining games\n");
            return;
        }
    }
}

// Whether `directory` is one of `walked`, in any case (FAT names are).
bool gc_folder_walked(const std::vector<std::string>& walked, const std::string& directory) {
    return std::any_of(walked.begin(), walked.end(), [&](const std::string& w) {
        return w.size() == directory.size() &&
               std::equal(w.begin(), w.end(), directory.begin(), [](char a, char b) {
                   return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
               });
    });
}

// Folders at the top of the drive, other than games, wbfs and the
// game_folders already walked, whose first few subfolders hold a GameCube
// image named as Nintendont names them (game.iso): a player's games
// copied to "game1" were missing from Home with no line in the log.
std::vector<std::string> gc_top_folders_with_games(const std::string& device,
                                                   const std::vector<std::string>& walked, bool (*stop)(),
                                                   const ImageVolume* card) {
    constexpr std::size_t kSubfoldersProbed = 4;
    std::vector<std::string> out;
    std::vector<VolumeEntry> top;
    std::string error;
    if (!list_gc_directory(device + ":/", top, error, card)) return out;
    for (const VolumeEntry& folder : top) {
        if (stop && stop()) return out;
        if (!folder.is_directory || !gc_scan_probes_top_folder(folder.name)) continue;
        std::string directory;
        if (!join_game_path(device + ":", folder.name, directory)) continue;
        if (gc_folder_walked(walked, directory)) continue;
        std::vector<VolumeEntry> games;
        if (!list_gc_directory(directory, games, error, card)) continue;
        std::size_t probed = 0;
        bool holds_games = false;
        for (const VolumeEntry& game : games) {
            if (holds_games || probed == kSubfoldersProbed) break;
            std::string path;
            if (!game.is_directory || !join_game_path(directory, game.name, path)) continue;
            ++probed;
            std::vector<VolumeEntry> files;
            if (!list_gc_directory(path, files, error, card)) continue;
            holds_games = std::any_of(files.begin(), files.end(), [](const VolumeEntry& file) {
                return !file.is_directory && is_gc_game_folder_image_name(file.name);
            });
        }
        if (holds_games) out.push_back(directory);
    }
    return out;
}

void scan_gc_images(const std::string& device, std::vector<ImageGame>& out, CisoFinds* ciso,
                    GcScanCounts& counts, bool (*stop)() = nullptr, const ImageVolume* card = nullptr) {
    SkippedGcFiles skipped;
    std::vector<ImageGame> found;
    std::vector<std::string> walked = {device + ":/games", device + ":/wbfs"};
    scan_gc_directory(device + ":/games", true, true, out, found, skipped, ciso, counts, stop, card);
    scan_gc_directory(device + ":/wbfs", true, false, out, found, skipped, ciso, counts, stop, card);
    for (const std::string& folder : game_folders_on(Settings(), device)) {
        if (stop && stop()) return;
        const std::string directory = device + ":" + folder;
        if (gc_folder_walked(walked, directory)) continue;
        walked.push_back(directory);
        scan_gc_directory(directory, true, false, out, found, skipped, ciso, counts, stop, card);
    }
    if (stop && stop()) return;
    for (const std::string& directory : gc_top_folders_with_games(device, walked, stop, card)) {
        if (stop && stop()) return;
        logf("%s scan: %s holds GameCube game folders (<game>/game.iso), so it is looked in as games is\n",
             device == "sd" ? "SD" : "USB", directory.c_str());
        walked.push_back(directory);
        scan_gc_directory(directory, true, true, out, found, skipped, ciso, counts, stop, card);
    }
    if (stop && stop()) return;
    skipped.finish(device == "sd" ? "SD" : "USB");
    append_gc_images(found, out, walked, counts);
}

void finish_gc_scan(ImageDevice device, std::vector<ImageGame>& games, GcScanCounts counts, u64 started,
                    bool (*stop)() = nullptr) {
    // Headless scans can share one list across drives. Count only this
    // drive's entries that the patch check opened or discarded.
    const auto cached_count = [&] {
        return std::count_if(games.begin(), games.end(), [&](const ImageGame& game) {
            return game.device == device && game.cached_gamecube;
        });
    };
    const auto before = cached_count();
    ScanGcPatches(games, stop);
    const unsigned refreshed = static_cast<unsigned>(before - cached_count());
    counts.opened += refreshed;
    counts.from_cache -= refreshed;
    const unsigned elapsed_ms = static_cast<unsigned>(ticks_to_millisecs(gettime() - started));
    logf("%s scan: the GameCube scan opened %u image(s) and listed %u unchanged one(s) from the image cache "
         "in %u ms\n",
         device == ImageDevice::Sd ? "SD" : "USB", counts.opened, counts.from_cache, elapsed_ms);
}

}  // namespace

bool ReadGcImageHeader(const std::string& path, ImageGame& game) {
    GcHead head;
    if (!read_gc_head(path, head)) return false;
    std::string id(reinterpret_cast<const char*>(head.bytes), 6);
    if (!valid_gc_image_id(id)) return false;
    game.id = id;
    game.disc_number = head.bytes[6];
    game.revision = head.bytes[7];
    game.title.assign(reinterpret_cast<const char*>(head.bytes + 0x20),
                      strnlen(reinterpret_cast<const char*>(head.bytes + 0x20), 0x40));
    take_rvz_verdict(head, game);
    return true;
}

void ScanGcImages(std::vector<ImageGame>& out, CisoFinds* ciso, const ImageVolume* card) {
    forget_sd_layout();
    const u64 started = gettime();
    // The folders through the SD scan's view of the card when it is the
    // FAT32 volume the images are read from here (a card with several
    // partitions could differ): its Wii scan has just listed them, wbfs's
    // game folders above all, which then come from its listings instead of
    // a second read of each (some 3.5 ms a folder on a Wii's SD card).
    std::uint64_t card_start = 0, own_start = 0;
    std::string error;
    if (card && !card->fat32_start(card_start)) {
        logf("SD scan: the card is %s, so the GameCube scan lists its folders again\n", card->kind());
        card = nullptr;
    } else if (card && !sd_volume_start(own_start, error)) {
        logf("SD scan: the GameCube scan lists the card's folders again: %s\n", error.c_str());
        card = nullptr;
    } else if (card && card_start != own_start) {
        logf("SD scan: the games' partition (block %llu) is not the one GameCube images are read from (block %llu), "
             "so the GameCube scan lists its folders again\n",
             static_cast<unsigned long long>(card_start), static_cast<unsigned long long>(own_start));
        card = nullptr;
    }
    GcScanCounts counts;
    scan_gc_images("sd", out, ciso, counts, nullptr, card);
    finish_gc_scan(ImageDevice::Sd, out, counts, started);
}

void ScanUsbGcImages(std::vector<ImageGame>& out, CisoFinds* ciso, bool (*stop)()) {
    const u64 started = gettime();
    GcScanCounts counts;
    for (const std::string& root : usb_volume_roots()) {
        if (stop && stop()) return;
        scan_gc_images(root.substr(0, root.size() - 2), out, ciso, counts, stop);
    }
    if (!stop || !stop()) finish_gc_scan(ImageDevice::Usb, out, counts, started, stop);
}

namespace {

// The packs a switch to another program on the disc keeps
// (riftwii/gcexecpacks.hpp): written for a launch with packs, removed for
// one without, so a restart never picks up an earlier launch's packs.
void remember_exec_packs(const GcImage& image, const std::vector<PackageChoices>& packages) {
    std::remove(kGcExecPacksFile);
    if (packages.empty()) return;
    std::string text;
    if (!gc_exec_packs_text(image.id, image.path, packages, text)) {
        logf("GameCube: a pack's name can't be kept for a switch to another program; that program starts without "
             "the packs\n");
        return;
    }
    if (!WriteWholeFile(kGcExecPacksFile, text.data(), text.size())) {
        std::remove(kGcExecPacksFile);
        logf("GameCube: %s could not be written; a switch to another program starts it without the packs\n",
             kGcExecPacksFile);
    }
}

// The packs as a plan over the image (riftwii/gcoverlay.hpp): their files
// read from the image and the card, laid out past the image's end.
bool plan_gc_packs(GcImage& image, const std::vector<PackageChoices>& packages, bool netplay, GcOverlayPlan& plan,
                   UsbCheck& usb_check, std::string& error) {
    std::unique_ptr<ByteSource> disc;
    if (!OpenGcDisc(image.path, disc, error)) return false;
    const ByteSource& iso = *disc;
    const std::uint64_t iso_size = iso.size();
    std::vector<std::uint8_t> boot(0x440);
    if (!iso.read(0, boot.data(), boot.size())) {
        error = "cannot read " + image.path;
        return false;
    }
    const std::uint32_t fst_size = be32(&boot[0x428]);
    // The game keeps the entire FST in MEM1; reject a corrupt size before
    // letting the disc header choose an allocation in the loader's heap.
    if (fst_size == 0 || fst_size > 0x01800000u) {
        error = "the game's FST is empty or larger than MEM1";
        logf("GameCube: %s\n", error.c_str());
        return false;
    }
    std::vector<std::uint8_t> fst_bytes;
    if (!try_resize(fst_bytes, fst_size)) {
        error = "not enough memory for the game's FST";
        return false;
    }
    if (!iso.read(be32(&boot[0x424]), fst_bytes.data(), fst_bytes.size())) {
        error = "cannot read the game's FST";
        return false;
    }
    Fst fst;
    if (!Fst::parse(fst_bytes.data(), fst_bytes.size(), false, fst, error)) {
        error = "the game's FST: " + error;
        return false;
    }
    GcProvider provider(iso, fst);
    std::vector<GcFile> files;
    if (!plan_packs(packages, boot.data(), fst, provider, files, image.pack_memory, image.netplay_packs, error))
        return false;
    // Each patched file's path and size, not where the new FST puts it:
    // the window starts past the image, and a trimmed copy of the same
    // game is shorter.
    image.netplay_files = 2166136261u;
    for (const GcFile& file : files) {
        std::uint64_t size = 0;
        for (const GcPiece& piece : file.pieces) size += piece.length;
        image.netplay_files = net_pack_hash_word(static_cast<std::uint32_t>(size) | (file.create ? 0x80000000u : 0u),
                                                 net_pack_hash(file.disc_path, image.netplay_files));
    }
    const std::uint64_t window = netplay ? std::max<std::uint64_t>(iso_size, kGcDiscBytes) : iso_size;
    if (!plan_gc_overlay(boot, fst_bytes, window, files, plan, error)) return false;
    // An image with more than a disc's worth of padding still moves the
    // files; the check before the start then tells the consoles apart.
    if (netplay && !plan.entries.empty())
        image.netplay_files = net_pack_hash_word(static_cast<std::uint32_t>(plan.entries.front().vstart), image.netplay_files);
    usb_check = provider.usb_check();
    logf("GameCube: the packs change %u file(s); the new FST is %u bytes at 0x%llx\n",
         static_cast<unsigned>(files.size()), static_cast<unsigned>(plan.fst.size()),
         static_cast<unsigned long long>(plan.fst_offset));
    return true;
}

// A two-disc game's second disc beside the image the game starts from
// (riftwii/usbgame.hpp's gc_disc_change_partner): the folder's GameCube
// images by their headers, disc 2 the one with the same game ID and disc
// number 1. A second disc of another game is said and left alone. The
// plugin checks the header again (gcdiscs.hpp) before it changes discs.
void find_second_disc(GcImage& image) {
    const std::size_t slash = image.path.rfind('/');
    if (slash == std::string::npos) return;
    const std::string dir = image.path.substr(0, slash);
    std::vector<VolumeEntry> files;
    std::string error;
    if (!list_gc_directory(dir, files, error)) return;
    // The image started first, then the folder's other GameCube images.
    std::vector<std::string> paths{image.path};
    std::vector<GcFolderImage> discs;
    GcHead head;
    if (!read_gc_head(image.path, head)) return;
    discs.push_back({std::string(reinterpret_cast<const char*>(head.bytes), 6), head.bytes[6]});
    for (const VolumeEntry& file : files) {
        if (paths.size() >= kMaxGcImages) break;
        if (file.is_directory || !is_gc_image_name(file.name)) continue;
        std::string full;
        if (!join_game_path(dir, file.name, full) || full == image.path) continue;
        if (!read_gc_head(full, head)) continue;
        paths.push_back(full);
        discs.push_back({std::string(reinterpret_cast<const char*>(head.bytes), 6), head.bytes[6]});
    }
    std::vector<std::size_t> other_id;
    const int partner = gc_disc_change_partner(discs, 0, &other_id);
    for (std::size_t i : other_id)
        logf("GameCube: %s is a second disc of %s, not of %s: RiftWii does not change to it\n", paths[i].c_str(),
             discs[i].id.c_str(), discs[0].id.c_str());
    if (partner < 0) return;
    image.disc2_path = paths[static_cast<std::size_t>(partner)];
    logf("GameCube: disc 2 of %s is %s: RiftWii changes to it when the game asks for it\n", image.id.c_str(),
         image.disc2_path.c_str());
}

// A game or a pack on the USB drive: the image's pieces through the
// menu's view of the drive (libogc's USB driver, IOS 58 only), then the
// reload into a d2x cIOS whose USB device the game's loader reads the
// drive through, tried in the order a Wii game on the drive would be (the
// slot picked for the game, else image_cios_order's). d2x is checked
// against the first sector of the image, or of the first USB pack file
// (`pack_check`) when the image is on the SD card. The memory cards and
// the trace stay on the SD card, so the slot must reach it too (uses_sd).
bool ready_usb(GcImage& image, const UsbCheck& pack_check, std::string& error) {
    std::string check_path = pack_check.path;
    std::uint64_t check_sector = pack_check.sector;
    if (GcImageOnUsb(image.path)) {
        if (!usb_file_pieces(image.path, image.usb_bytes, image.usb_fragments, error)) {
            error = image.path + ": " + error;
            return false;
        }
        logf("GameCube: %s is on the USB drive, in %u piece(s) from sector %llu\n", image.path.c_str(),
             static_cast<unsigned>(image.usb_fragments.size()),
             static_cast<unsigned long long>(image.usb_fragments[0].sector));
        check_path = image.path;
        check_sector = image.usb_fragments[0].sector;
        // A second disc beside it: its pieces too, while the menu still
        // reads the drive. Without them the game starts on disc 1 alone.
        std::string disc2_error;
        if (!image.disc2_path.empty() &&
            !usb_file_pieces(image.disc2_path, image.disc2_usb_bytes, image.disc2_usb_fragments, disc2_error)) {
            logf("GameCube: %s is not used as disc 2: %s\n", image.disc2_path.c_str(), disc2_error.c_str());
            image.disc2_path.clear();
            image.disc2_usb_fragments.clear();
            image.disc2_usb_bytes = 0;
        }
    } else {
        logf("GameCube: packs on the USB drive (%s first); the game is on the SD card\n", check_path.c_str());
    }
    std::uint8_t first[32];
    std::uint64_t size = 0;
    if (check_path.empty() || !read_usb_range(check_path, 0, first, sizeof(first), size)) {
        error = "cannot read " + (check_path.empty() ? std::string("the USB drive") : check_path);
        return false;
    }
    ImageGame game;  // what image_cios_order goes by
    game.device = ImageDevice::Usb;
    game.path = image.path;
    game.id = image.id;
    // A drive d2x cannot read is said at the end, each reason once with the
    // slots that gave it (another d2x base may reach the port), as for a
    // Wii game.
    std::string first_error;
    std::vector<D2xSlotFailure> usb_failures;
    if (!image.cios_note.empty()) logf("cIOS: %s\n", image.cios_note.c_str());
    const std::vector<int> cios_order = image_cios_order(game, image.cios_slot, true);
    std::string slots;
    for (int slot : cios_order) slots += (slots.empty() ? "IOS" : ", IOS") + std::to_string(slot);
    logf("GameCube: %s will try cIOS slots for the USB drive in this order: %s\n", game.id.c_str(), slots.c_str());
    for (int slot : cios_order) {
        if (activate_gamecube_usb(first, check_sector, slot, nullptr, error)) {
            image.usb_in_use = true;
            return true;
        }
        if (reload_terminal_failure()) return false;
        if (d2x_usb_drive_failed()) {
            usb_failures.push_back({slot, error});
        } else if (first_error.empty()) {
            first_error = error;
        }
        // A call d2x never answered can't be cancelled, and another IOS
        // reload with it outstanding may hang: no further slot.
        if (ums::Stuck()) break;
    }
    if (!usb_failures.empty()) error = d2x_usb_slots_summary(usb_failures, first_error);
    else if (!first_error.empty()) error = first_error;
    return false;
}

}  // namespace

GcConsoleSettings GcConsoleNow() {
    GcConsoleSettings console;
    console.aspect = Settings().aspect;
    console.game_language = Settings().game_language;
    console.wii_widescreen = CONF_GetAspectRatio() == CONF_ASPECT_16_9;
    console.wii_progressive = CONF_GetProgressiveScan() > 0;
    console.component_cable = VIDEO_HaveComponentCable() != 0;
    console.wii_language = CONF_GetLanguage();
    console.video_width = Settings().video_width;
    console.video_mode = Settings().video_mode;
    // The Wii's TV setting, for Video mode's "system".
    const s32 video = CONF_GetVideo();
    if (video == CONF_VIDEO_PAL) console.wii_video = CONF_GetEuRGB60() > 0 ? "pal60" : "pal50";
    else if (video == CONF_VIDEO_MPAL) console.wii_video = "mpal";
    else console.wii_video = "ntsc";
    return console;
}

bool LaunchGcGame(const GcImage& wanted,const std::vector<PackageChoices>& packages, std::string& error) {
    DiscLightActivity discLight;
    GcImage image = wanted;
    if (!image.patch_source.empty() && !PrepareGcPatch(image, error)) return false;
    // Parental controls approved a specific game, not whatever now lives
    // at this path. Check the prepared output too, before loading choices.
    GcHead head;
    if (!read_gc_head(image.path, head) ||
        !gc_image_matches_id(std::string(reinterpret_cast<const char*>(head.bytes), 6), image.id)) {
        logf("GameCube: %s can no longer be read as %s, so the game was not started.\n",
             image.path.c_str(), image.id.c_str());
        forget_cached_gamecube(image.path);
        error = GameCubeRescanMessage();
        return false;
    }
    image.disc_rev = head.bytes[7];
    if (head.rvz) {
        logf("GameCube: %s is an RVZ: %s\n", image.path.c_str(), head.describe.c_str());
        for (const std::string& r : head.verdict.reasons) logf("GameCube: %s\n", r.c_str());
        if (head.verdict.support == RvzSupport::Unsupported) {
            error = "This RVZ cannot be played. " +
                    (head.verdict.reasons.empty() ? std::string() : head.verdict.reasons.front());
            return false;
        }
    }
    // The game's own options, from the file the menu keeps them in (the
    // choices file, riftwii/launch.hpp's restore).
    {
        // No file: the defaults, from an empty text.
        std::string text;
        // As the game page reads it: the backup when a save was cut short.
        ReadReplacedFile("sd:/riftwii/choices/" + image.id + ".txt", text);
        LaunchModel choices;
        choices.restore(text);
        image.drive_timing = kGcDriveTimingReady && choices.game.gc_disc_reads != "fast";
        const LaunchExtras& extras = CurrentLaunchExtras();
        // The page's card when it sent one for this game (a Home tile's
        // choices are in a file this does not read); otherwise the game's
        // own, where "global" follows Settings' GameCube memory card.
        const bool fromPage = extras.game_id == image.id && !extras.gc_card.empty();
        const std::string card = fromPage ? extras.gc_card : gc_card_effective(choices.game, Settings().gc_card);
        const std::string& cardName = fromPage ? extras.gc_card_name : choices.game.gc_card_name;
        image.shared_card = card == "shared";
        image.card_path = gc_card_file(image.id, card, cardName);
        if (card == "named") logf("GameCube: the game's memory card is the named card %s\n", image.card_path.c_str());
        image.real_card = card == "real";
        image.real_card_b = card == "real_b";
        image.real_card_b_as_a = card == "real_b_as_a";
        if (card == "nintendont" || card == "dolphin") {
            image.external_card_path = ExternalCardPath(image.id, card);
            if (image.external_card_path.empty()) {
                error = tr("The selected memory card is missing. Choose another card on the game's page.");
                return false;
            }
        }
        if (extras.game_id == image.id && extras.gc_card_fallback) {
            image.real_card = false;
            image.real_card_b = false;
            image.real_card_b_as_a = false;
            image.shared_card = false;
            image.card_path = gc_card_path(image.id, false);
        }
        // "global" follows Settings and the Wii's own settings, as a Wii
        // game's rows do.
        const GcConsoleSettings console = GcConsoleNow();
        const GameSettings& game = choices.game;
        image.progressive = gc_progressive_on(game, image.id, console);
        image.line240 = gc_line240_on(game, image.id, console);
        image.widescreen = kGcWidescreenReady && gc_widescreen_on(game, image.id, console);
        image.language = gc_language_number(game, console);
        image.sharp = game.gc_sharp == "on";
        image.sixty_hz = gc_sixty_hz_on(game, image.id);
        const GcTvSignal signal = gc_tv_signal(game, image.id, console);
        image.tv_signal = signal == GcTvSignal::Pal60 ? RWP_TV_EURGB60
                        : signal == GcTvSignal::Pal50 ? RWP_TV_PAL
                                                      : RWP_TV_NTSC;
        logf("GameCube: TV signal %s (Video mode %s, the Wii's TV %s)\n", gc_tv_signal_name(signal),
             (game.video_mode == "global" ? console.video_mode : game.video_mode).c_str(), console.wii_video.c_str());
        image.vi_width = gc_vi_width(gc_picture_width(game, console));
        image.volume_boost_db = gc_volume_boost_db(game);
        // The page's choice when it sent one (a profile's), else the game's.
        const bool lanFromPage = extras.game_id == image.id && !extras.gc_lan.empty();
        image.lan_mode = lanFromPage ? extras.gc_lan : game.gc_lan;
        image.lan_host = lanFromPage ? extras.gc_lan_host : game.gc_lan_host;
        if (image.lan_mode != "off") {
            if (image.lan_mode == "join") {
                logf("GameCube: LAN play set to join over the internet (host %s)\n",
                     riftwii::gc_lan_target_for_log(image.lan_host).c_str());
            } else {
                logf("GameCube: LAN play set to %s\n", image.lan_mode.c_str());
            }
        }
        // The Wii's screen position (Wii Settings > Screen > Screen
        // Position), as a Wii game gets it. A GameCube game reads its own
        // from the SRAM, which nothing on a Wii sets.
        s8 screen_offset = 0;
        if (CONF_GetDisplayOffsetH(&screen_offset) >= 0) {
            image.screen_offset_set = true;
            image.screen_offset = std::clamp(static_cast<int>(screen_offset), -32, 32);
            logf("GameCube: the Wii's screen position is %d; the game is told %d as its own\n",
                 static_cast<int>(screen_offset), image.screen_offset);
        } else {
            logf("GameCube: the Wii's screen position could not be read, so the game keeps the SRAM's\n");
        }
        logf("GameCube: Picture width %s (Settings' %s): %s\n", game.gc_width.c_str(), console.video_width.c_str(),
             gc_picture_width(game, console).c_str());
        logf("GameCube: Progressive scan %s (the Wii's 480p setting %s, a component cable %s%s), Widescreen %s (Settings' aspect %s, "
             "the Wii's TV %s), Game language %s (Settings' %s, the Wii's language %d)\n",
             game.gc_progressive.c_str(), console.wii_progressive ? "on" : "off",
             console.component_cable ? "plugged in" : "not seen", gc_pal_game(image.id) ? ", a PAL game never gets 480p" : "",
             !kGcWidescreenReady ? "held back from this release"
             : gc_widescreen_off(image.id) != GcWidescreenOff::no
                 ? "off for this game (its screen effects copy the picture over the scene, gxpatches.cpp)"
                 : game.gc_widescreen.c_str(),
             console.aspect.c_str(), console.wii_widescreen ? "16:9" : "4:3", game.gc_language.c_str(),
             console.game_language.c_str(), console.wii_language);
    }
    logf("GameCube: %s (%s), disc reads %s\n", image.id.c_str(), image.path.c_str(),
         image.drive_timing ? "at a GameCube drive's speed" : "at the SD card's speed");
    logf("GameCube: picture %s, %s, %s, %s; language %s\n",
         image.progressive ? "480p" : image.line240 ? "240p (Settings' Video mode or the game's choice)" : "the game's own",
         image.widescreen ? "16:9" : "the game's own aspect", image.sharp ? "sharper" : "the game's own blur",
         image.sixty_hz ? "60 Hz where the game has it" : "the game's own speed",
         image.language >= 0 ? kGcLanguages[image.language] : "the console's");
    // A pack that cannot be applied whole stops the launch (plan_packs).
    // Planned before a USB game's reload, while the menu still reads the drive.
    GcOverlayPlan plan;
    const bool has_packs = !packages.empty();
    UsbCheck usb_check;
    if (has_packs && !plan_gc_packs(image, packages, NetplayArmed(), plan, usb_check, error)) return false;
    const bool packs_on_usb = has_packs && gc_plan_uses_usb(plan);
    find_second_disc(image);
    if (!image.external_card_path.empty()) {
        std::unique_ptr<ByteSource> file;
        if (!OpenGcDisc(image.external_card_path, file, error)) return false;
        const std::uint64_t bytes = file->size();
        GcCardInfo info;
        if (bytes < (512u << 10) || bytes > GC_CARD_MAX_BYTES ||
            !try_resize(image.external_card, static_cast<std::size_t>(bytes)) ||
            !file->read(0, image.external_card.data(), image.external_card.size()) ||
            !gc_card_read(image.external_card, info, error) || info.shift_jis != gc_card_shift_jis(image.id)) {
            error = tr("RiftWii cannot read {1}: it is damaged or is not a GameCube memory card.", {image.external_card_path});
            return false;
        }
        file.reset();
        std::uint64_t mapped_bytes = 0;
        const bool card_usb = GcImageOnUsb(image.external_card_path);
        if (card_usb && !usb_file_writable(image.external_card_path)) {
            error = tr("This memory card needs a FAT32 drive so the game can save to it.");
            return false;
        }
        const bool mapped = card_usb
            ? usb_file_pieces(image.external_card_path, mapped_bytes, image.card_fragments, error)
            : sd_file_pieces(image.external_card_path, mapped_bytes, image.card_fragments, error);
        if (image.card_fragments.size() > GC_CARD_MAX_RUNS) {
            logf("GameCube: external memory card %s is in too many pieces (%u; maximum %u).\n",
                 image.external_card_path.c_str(), static_cast<unsigned>(image.card_fragments.size()), GC_CARD_MAX_RUNS);
        }
        if (!mapped || mapped_bytes != bytes || image.card_fragments.empty() ||
            image.card_fragments.size() > GC_CARD_MAX_RUNS) {
            error = tr("The memory card file could not be read. Nothing was changed.");
            return false;
        }
        // A separate backup history for this source; never rename or replace
        // another loader's card file. A failed backup stops the launch.
        const std::string folder = gc_backup_folder(image.id, false) + "/external";
        const time_t now = time(nullptr);
        struct tm local;
        localtime_r(&now, &local);
        const GcBackupResult backup = gc_backup_image(image.external_card, folder, gc_backup_stamp(local));
        if (backup.what != GcBackupResult::What::Made && backup.what != GcBackupResult::What::Same) {
            error = tr("The memory card could not be backed up. The game was not started.");
            return false;
        }
        forget_sd_layout();
        logf("GameCube: external memory card %s backed up in %s before any writes.\n",
             image.external_card_path.c_str(), folder.c_str());
        if (card_usb && usb_check.path.empty()) {
            usb_check.path = image.external_card_path;
            usb_check.sector = image.card_fragments.front().sector;
        }
    }
    const bool card_on_usb = GcImageOnUsb(image.external_card_path);
    if ((GcImageOnUsb(image.path) || packs_on_usb || card_on_usb) && !ready_usb(image, usb_check, error)) return false;
    remember_exec_packs(image, packages);
    return LaunchGcNative(image, has_packs ? &plan : nullptr, error);
}

}  // namespace riftwii::wii
