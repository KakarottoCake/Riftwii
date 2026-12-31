// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <vector>

#include "codebuilds.hpp"
#include "netpacks.hpp"

namespace riftwii::wii {

// Home has already read these files for its mod badges. Keep that snapshot
// until the next drive scan, including card replacement and network refresh.
// Keep small summaries as well as at most 2 MiB of XML text. Unrelated
// packs need no file read or full parse when a game's page opens.
constexpr std::size_t kMaxGamePackages = 150;

struct CatalogPackage {
    bool listed = false;  // foreign XMLs are omitted by LaunchModel::add
    LaunchPackage summary;  // filter and detail only, without options or patches
};

struct PackageCatalog {
    std::vector<PackFile> files;
    std::vector<CatalogPackage> packages;  // one summary per file, in the same order
    std::vector<CodeBuildFile> code_builds;
    // Kept only by a look's first catalog (the SD card's part), for the USB
    // drive's part: the code builds as ListCodeBuilds gave them, before packs
    // left any out. `builds_reusable`: they are kept, every virtual SD card
    // could be looked in and no USB drive was mounted then, so the USB
    // drive's part may take them over.
    std::vector<CodeBuildFile> found_code_builds;
    bool builds_reusable = false;
    // The pack folders read whole and their XMLs that name a server, for
    // RefreshNetworkPacks in the same look (ListPackFiles).
    std::vector<NetworkXmlFolder> network_xmls;
    bool limited = false;
    bool ready = false;
};

// Home also builds its badges during this read, so a file too large to
// retain need not be opened again just to learn which game it belongs to.
// `earlier`: the catalog the same look at the drives made a moment ago (the
// SD card's part; the USB drive's part lists every pack again, the card's
// among them). A pack it holds with the same name, path and text is
// neither read nor parsed a second time: its summary is taken from there.
// Its code builds are taken over too when no USB drive was mounted for
// either catalog: during a scan only a drive could add one.
PackageCatalog ReadPackageCatalog(PackIndex* index = nullptr, const PackageCatalog* earlier = nullptr);

// Matching packs still get their complete options and patches. Others keep
// their summary in the model, just as a full scan would have listed them.
void AddCatalogPackages(const PackageCatalog& catalog, LaunchModel& model, const DiscIdentity* disc);

}  // namespace riftwii::wii
