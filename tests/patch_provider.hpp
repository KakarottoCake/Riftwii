// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/apply.hpp"
#include "riftwii/source.hpp"

#include <map>

// In-memory provider: disc/sd contents keyed by the exact planner paths.
// `disc_status` injects a failure classification for a disc path.
class MapProvider : public riftwii::ContentProvider {
public:
    using Files = std::map<std::string, std::vector<std::uint8_t>>;
    Files disc;
    Files ext;
    std::map<std::string, riftwii::OpenStatus> disc_status;

    riftwii::OpenStatus open_disc(const std::string& path, std::unique_ptr<riftwii::ByteSource>& out,
                                  std::string& error) override {
        const auto status = disc_status.find(path);
        if (status != disc_status.end()) {
            error = "injected failure";
            return status->second;
        }
        return open_file(disc, path, out, error, "no such disc file");
    }

    riftwii::OpenStatus open_external(const std::string& path, std::unique_ptr<riftwii::ByteSource>& out,
                                      std::string& error) override {
        return open_file(ext, path, out, error, "no such external file");
    }

private:
    static riftwii::OpenStatus open_file(const Files& files, const std::string& path,
                                         std::unique_ptr<riftwii::ByteSource>& out,
                                         std::string& error, const char* missing) {
        const auto entry = files.find(path);
        if (entry == files.end()) {
            error = missing;
            return riftwii::OpenStatus::NotFound;
        }
        out.reset(new riftwii::MemorySource(entry->second));
        return riftwii::OpenStatus::Ok;
    }
};

inline riftwii::FilePatch MakePatch(const std::string& disc, const std::string& external,
                                    std::uint64_t offset, std::uint64_t length,
                                    std::uint64_t fileoffset, bool resize, bool create) {
    riftwii::FilePatch patch;
    patch.disc = disc;
    patch.external = external;
    patch.offset = offset;
    patch.length = length;
    patch.file_offset = fileoffset;
    patch.resize = resize;
    patch.create = create;
    return patch;
}
