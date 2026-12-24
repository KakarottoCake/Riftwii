// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/riifs_plan.hpp"

#include <utility>

namespace riftwii::riifs {
namespace {

struct PlannedPath {
    SyncItem item;
    bool save = false;
};

// The outside paths of a plan. The plan itself, which may hold megabytes of
// memory patches, is gone when this returns.
bool planned_paths(const Package& package, const DiscIdentity& disc, std::vector<PlannedPath>& out,
                   std::string& error) {
    PlanOptions allowed;
    allowed.allow_filename_targets = true;
    allowed.allow_folders = true;
    allowed.allow_memory = true;
    allowed.allow_savegames = true;
    Plan plan;
    if (!plan_package(package, disc, allowed, plan, error)) return false;
    const auto add = [&](const std::string& path, bool folder, bool recursive, bool save) {
        PlannedPath planned;
        planned.item.path = path;
        planned.item.folder = folder;
        planned.item.recursive = recursive;
        planned.save = save;
        out.push_back(std::move(planned));
    };
    for (const FilePatch& f : plan.files) add(f.external, false, true, false);
    for (const FolderPatch& f : plan.folders) add(f.external, true, f.recursive, false);
    for (const MemoryPatch& m : plan.memory) add(m.valuefile, false, true, false);
    for (const SavegamePatch& s : plan.savegames) add(s.external, true, true, true);
    return true;
}

}  // namespace

bool plan_pack_copy(const Package& package, const DiscIdentity& disc, PackCopy& out, std::string& error) {
    std::vector<PlannedPath> planned;
    if (!planned_paths(package, disc, planned, error)) return false;
    // Planned once more for a console without a number: a path that comes
    // out different has the number in it, from its own text or the root's.
    std::vector<PlannedPath> plain;
    if (disc.console_id != 0) {
        DiscIdentity unnumbered = disc;
        unnumbered.console_id = 0;
        if (!planned_paths(package, unnumbered, plain, error)) return false;
        if (plain.size() != planned.size()) {
            error = "RiiFS: the pack's files can't be told apart from this Wii's own";
            return false;
        }
    }
    for (std::size_t i = 0; i < planned.size(); ++i) {
        PlannedPath& path = planned[i];
        if (path.item.path.empty()) continue;
        if (path.save) out.saves.push_back(path.item.path);
        if (!plain.empty() && plain[i].item.path != path.item.path) {
            ++out.with_console_id;
            continue;
        }
        out.items.push_back(std::move(path.item));
    }
    return true;
}

}  // namespace riftwii::riifs
