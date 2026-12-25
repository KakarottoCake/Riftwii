// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "packcatalog.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

#include "log.hpp"
#include "usbcatalog.hpp"

namespace riftwii::wii {
namespace {

// Do this during Home's scan: lowercasing every XML again on each game
// page costs time even when none of the packs belongs to that game.
void ExcludePackCodeBuilds(const std::string& text, std::vector<CodeBuildFile>& builds) {
    const bool has_candidates = std::any_of(builds.begin(), builds.end(), [](const CodeBuildFile& build) {
        return !build.picked && build.gct.compare(0, 4, "sd:/") == 0 && !build.name.empty();
    });
    if (!has_candidates) return;
    const auto mentions = [&](const std::string& folder) {
        return std::search(text.begin(), text.end(), folder.begin(), folder.end(), [](char left, char right) {
            return std::tolower(static_cast<unsigned char>(left)) == static_cast<unsigned char>(right);
        }) != text.end();
    };
    builds.erase(std::remove_if(builds.begin(), builds.end(), [&](const CodeBuildFile& build) {
        if (build.picked || build.gct.compare(0, 4, "sd:/") != 0 || build.name.empty()) return false;
        std::string folder = build.name;
        for (char& c : folder) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const bool owns = mentions("\"/" + folder + "/") || mentions("\"/" + folder + "\"") ||
                          mentions("\"" + folder + "/");
        if (owns) {
            logf("Code builds: %s is in a pack's folder (an XML reads sd:/%s), not listed\n",
                 build.gct.c_str(), build.name.c_str());
        }
        return owns;
    }), builds.end());
}

// The summary `earlier` made of this very pack: the same name, path and
// text, so a parse now would give the same. Null when it has none (a pack
// of the USB drive, a changed file, a text it did not keep).
const CatalogPackage* ParsedBefore(const PackageCatalog& earlier, const PackFile& pack, const std::string& text) {
    for (std::size_t i = 0; i < earlier.files.size() && i < earlier.packages.size(); ++i) {
        const PackFile& before = earlier.files[i];
        if (before.text_cached && before.path == pack.path && before.file == pack.file && before.text == text)
            return &earlier.packages[i];
    }
    return nullptr;
}

// What a pack adds to Home's index: its game filter, or for one that does
// not parse, the game its <id> names.
void AddToIndex(PackIndex& index, const CatalogPackage& entry, const std::string& text) {
    if (entry.summary.valid) index.add_filter(entry.summary.package.filter);
    else if (!text.empty()) index.add(text);
}

}  // namespace

PackageCatalog ReadPackageCatalog(PackIndex* index, const PackageCatalog* earlier) {
    PackageCatalog catalog;
    if (index) *index = PackIndex{};
    // Home's index admits 256 files; the game's option browser uses the
    // first 150. Preserve that difference when handing the snapshot over.
    catalog.files =
        ListPackFiles(256, catalog.limited, true, earlier ? &earlier->files : nullptr, &catalog.network_xmls);
    // Code builds are on the SD card and in virtual SD cards, which can be on
    // the card or a USB drive. Listing them walks the card's top folders and
    // mounts each virtual SD card in turn: about 0.33 s on a vWii with four
    // (13 Dec 2026). With no USB drive mounted for this catalog or the
    // earlier one, a new list would be the earlier one again: the pages that
    // pick a build or make a virtual SD card wait for the scan to end. (A
    // card swapped mid-scan leaves this whole look out of date, the reused
    // packs too; the menu scans again once it sees the card come back.)
    const bool usb_mounted = usb_volume_ready();
    const bool same_builds = earlier && earlier->ready && earlier->builds_reusable && !usb_mounted;
    if (same_builds) {
        catalog.code_builds = earlier->found_code_builds;
        logf("Code builds: the list read for the SD card's part (%u build(s)) was used again: no USB drive is mounted\n",
             static_cast<unsigned>(catalog.code_builds.size()));
    } else {
        bool listed_all = false;
        catalog.code_builds = ListCodeBuilds(&listed_all);
        if (!earlier) {
            catalog.found_code_builds = catalog.code_builds;
            // A virtual SD card that would not mount this time may later:
            // the USB drive's part then looks again.
            catalog.builds_reusable = !usb_mounted && listed_all;
        }
    }
    std::size_t cached_bytes = 0;
    for (const PackFile& pack : catalog.files) cached_bytes += pack.text.size();
    for (PackFile& pack : catalog.files) {
        std::string uncached_text;
        if (!pack.text_cached) uncached_text = ReadPackText(pack.path);
        const std::string& text = pack.text_cached ? pack.text : uncached_text;
        CatalogPackage entry;
        const CatalogPackage* parsed_before = earlier ? ParsedBefore(*earlier, pack, text) : nullptr;
        if (parsed_before) {
            // Parsed a moment ago for the SD card's part: a big pack's XML
            // takes the Wii a while, and its summary has not changed.
            entry = *parsed_before;
            if (index && entry.listed) AddToIndex(*index, entry, text);
        } else {
            LaunchModel parsed;
            parsed.add(pack.file, pack.path, text, nullptr);
            if (!parsed.packages.empty()) {
                entry.listed = true;
                entry.summary = std::move(parsed.packages.front());
                // A second full model would exhaust the Wii's heap. Only
                // metadata for rejecting unrelated packs survives the scan.
                Package summary;
                summary.filter = std::move(entry.summary.package.filter);
                entry.summary.package = std::move(summary);
                if (index) AddToIndex(*index, entry, text);
            }
        }
        if (catalog.packages.size() < kMaxGamePackages) ExcludePackCodeBuilds(text, catalog.code_builds);
        catalog.packages.push_back(std::move(entry));
        if (!pack.text_cached && text.size() <= kPackTextCacheBytes - cached_bytes) {
            cached_bytes += text.size();
            pack.text.swap(uncached_text);
            pack.text_cached = true;
        }
    }
    if (index) {
        // Only now: the packs above decide which code builds are left. A
        // cheat file in sd:/codes that codes.xml reads is none, and marking
        // its game earlier showed a game without mods in the Mods view.
        for (const CodeBuildFile& build : catalog.code_builds) index->add_game(build.game_id);
    }
    catalog.ready = true;
    return catalog;
}

void AddCatalogPackages(const PackageCatalog& catalog, LaunchModel& model, const DiscIdentity* disc) {
    const std::size_t count = std::min(kMaxGamePackages, catalog.files.size());
    for (std::size_t i = 0; i < count; ++i) {
        const PackFile& pack = catalog.files[i];
        const CatalogPackage& entry = catalog.packages[i];
        if (!entry.listed) continue;
        if (disc && entry.summary.valid && !entry.summary.package.filter.matches(*disc)) {
            LaunchPackage unrelated = entry.summary;
            unrelated.for_disc = false;
            const std::string& game = unrelated.package.filter.game;
            unrelated.detail += "; for " + (game.empty() ? std::string("another disc") : game);
            model.packages.push_back(std::move(unrelated));
            continue;
        }
        const std::string uncached_text = pack.text_cached ? std::string() : ReadPackText(pack.path);
        model.add(pack.file, pack.path, pack.text_cached ? pack.text : uncached_text, disc);
    }
    for (const CodeBuildFile& build : catalog.code_builds) {
        model.add_code_build(build.key, build.folder, build.gct, build.game_id, disc);
    }
}

}  // namespace riftwii::wii
