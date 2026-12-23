// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/expand.hpp"

#include <algorithm>

#include "riftwii/checkedalloc.hpp"
#include "riftwii/imagevolume.hpp"

namespace riftwii {
namespace {

// Directory nesting a folder patch may walk; deeper trees are refused so a
// looping card cannot recurse forever.
constexpr unsigned kMaxFolderDepth = 32;
// Files one launch's folder patches may expand to in all. A RiiFS server
// lists up to 65,536 entries in one folder and a FAT folder holds as many,
// while a track-slot pack (32 slots of a few hundred tracks) needs about
// ten thousand; without a cap a hostile listing asks for gigabytes of
// FilePatches before the bad_alloc ends the launch.
constexpr std::size_t kMaxExpandedFiles = 32768;

char fold(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool same_folded(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (fold(a[i]) != fold(b[i])) return false;
    }
    return true;
}

bool name_less(const ExternalEntry& a, const ExternalEntry& b) {
    const std::size_t n = std::min(a.name.size(), b.name.size());
    for (std::size_t i = 0; i < n; ++i) {
        const char x = fold(a.name[i]);
        const char y = fold(b.name[i]);
        if (x != y) return static_cast<unsigned char>(x) < static_cast<unsigned char>(y);
    }
    if (a.name.size() != b.name.size()) return a.name.size() < b.name.size();
    return a.name < b.name;
}

bool valid_entry_name(const std::string& name) {
    if (name.empty() || name == "." || name == "..") return false;
    for (unsigned char c : name) {
        if (c == '/' || c == '\\' || c < 0x20 || c == 0x7F) return false;
        // The planner refuses these in every disc and SD path it takes from
        // XML (resolve_path, CheckDiscPath): a card file carrying one would
        // make an invalid disc path the host accepts but the Wii's FAT
        // refuses, so the expansion leaves such files out, as it does macOS
        // metadata.
        if (c == ':' || c == '{' || c == '}' || c == '$') return false;
    }
    return true;
}

// "/dir" + "name" -> "/dir/name"; the root ("" or "/") gives "/name".
std::string join(const std::string& dir, const std::string& name) {
    if (dir.empty() || dir == "/") return "/" + name;
    return dir + "/" + name;
}

std::string without_trailing_slash(std::string path) {
    while (path.size() > 1 && path.back() == '/') path.pop_back();
    return path;
}

// Ok, NotFound (the folder is not there) or IoError, with `error`
// naming the folder for the last two.
OpenStatus list_sorted(ContentProvider& provider, const std::string& sd_dir, std::vector<ExternalEntry>& out,
                       std::string& error) {
    out.clear();
    const OpenStatus status = provider.list_external(sd_dir, out, error);
    if (status != OpenStatus::Ok) {
        error = "cannot list '" + sd_dir + "': " + error;
        return status == OpenStatus::NotFound ? OpenStatus::NotFound : OpenStatus::IoError;
    }
    std::vector<ExternalEntry> kept;
    for (ExternalEntry& e : out) {
        if (valid_entry_name(e.name) && !is_mac_metadata(e.name)) kept.push_back(std::move(e));
    }
    std::sort(kept.begin(), kept.end(), name_less);
    out = std::move(kept);
    return OpenStatus::Ok;
}

FilePatch make_file(const FolderPatch& folder, const std::string& disc_path, const std::string& external,
                    bool create) {
    FilePatch f;
    f.disc = disc_path;
    f.external = external;
    f.length = folder.length;
    f.resize = folder.resize;
    f.create = create;
    return f;
}

struct Expansion {
    std::vector<FilePatch> files;
    unsigned replaced = 0;
    unsigned created = 0;
    unsigned skipped = 0;
    bool missing = false;      // the external folder itself is not there
    bool targets_disc = true;  // this disc would take its files (expand_plan's missing_folders)
};

// The child of directory `kids` (the FST indices) called `name`, matched
// case-insensitively; npos when there is none.
std::uint32_t child_named(const Fst& fst, const std::vector<std::uint32_t>& kids, const std::string& name) {
    for (std::uint32_t k : kids) {
        if (same_folded(fst.entries()[k].name, name)) return k;
    }
    return Fst::npos;
}

// Rooted form: `disc_dir` is the disc directory (its own spelling when it
// exists, the patch's when it is being created; `disc_index` is its FST
// entry or npos) matched against `sd_dir`. The directory's children are
// listed once and matched by name.
bool walk_rooted(const FolderPatch& folder, const Fst& fst, ContentProvider& provider, const std::string& sd_dir,
                 const std::string& disc_dir, std::uint32_t disc_index, unsigned depth, Expansion& x,
                 std::string& error) {
    if (depth > kMaxFolderDepth) {
        error = "'" + sd_dir + "' is nested too deeply";
        return false;
    }
    std::vector<ExternalEntry> entries;
    const OpenStatus listed = list_sorted(provider, sd_dir, entries, error);
    if (listed == OpenStatus::NotFound && depth == 0) {
        // Riivolution skips a folder patch whose external folder does not
        // exist; packs rely on it for optional or per-region content. A
        // subfolder vanishing mid-walk (depth > 0) is a card problem.
        x.missing = true;
        error.clear();
        return true;
    }
    if (listed != OpenStatus::Ok) return false;
    std::vector<std::uint32_t> kids;
    if (disc_index != Fst::npos && !fst.children(disc_index, kids)) {
        error = "fst directory '" + disc_dir + "' is corrupt";
        return false;
    }
    for (const ExternalEntry& e : entries) {
        const std::string sd_path = join(sd_dir, e.name);
        const std::uint32_t index = child_named(fst, kids, e.name);
        const bool on_disc = index != Fst::npos;
        const bool disc_is_dir = on_disc && fst.entries()[index].is_directory;
        // What exists keeps the disc's spelling; what is created takes the card's.
        const std::string disc_path = join(disc_dir, on_disc ? fst.entries()[index].name : e.name);
        if (e.is_directory) {
            if (!folder.recursive) continue;
            if (on_disc && !disc_is_dir) {
                ++x.skipped;  // a file on the disc where the card has a folder
                continue;
            }
            if (!on_disc && !folder.create) {
                ++x.skipped;
                continue;
            }
            if (!walk_rooted(folder, fst, provider, sd_path, disc_path, index, depth + 1, x, error)) return false;
            continue;
        }
        if (on_disc) {
            if (disc_is_dir) {
                ++x.skipped;  // a folder on the disc where the card has a file
                continue;
            }
            x.files.push_back(make_file(folder, disc_path, sd_path, false));
            if (x.files.size() > kMaxExpandedFiles) {
                error = "'" + sd_dir + "' expands to too many files";
                return false;
            }
            ++x.replaced;
        } else if (folder.create) {
            x.files.push_back(make_file(folder, disc_path, sd_path, true));
            if (x.files.size() > kMaxExpandedFiles) {
                error = "'" + sd_dir + "' expands to too many files";
                return false;
            }
            ++x.created;
        } else {
            ++x.skipped;
        }
    }
    return true;
}

// Filename search: each external file replaces every disc file of its name;
// with `recursive`, the files in the external folder's subfolders too.
bool search_by_name(const FolderPatch& folder, const Fst& fst, ContentProvider& provider, const std::string& sd_dir,
                    unsigned depth, Expansion& x, std::string& error) {
    if (depth > kMaxFolderDepth) {
        error = "'" + sd_dir + "' is nested too deeply";
        return false;
    }
    std::vector<ExternalEntry> entries;
    const OpenStatus listed = list_sorted(provider, sd_dir, entries, error);
    if (listed == OpenStatus::NotFound && depth == 0) {
        x.missing = true;  // skipped, as for a rooted folder
        error.clear();
        return true;
    }
    if (listed != OpenStatus::Ok) return false;
    for (const ExternalEntry& e : entries) {
        if (e.is_directory) {
            if (folder.recursive &&
                !search_by_name(folder, fst, provider, join(sd_dir, e.name), depth + 1, x, error))
                return false;
            continue;
        }
        if (e.name.size() == 8 && std::equal(e.name.begin(), e.name.end(), "main.dol", [](char a, char b) {
                return (a >= 'A' && a <= 'Z' ? a - 'A' + 'a' : a) == b;
            })) {
            // Not an FST file: the game's executable (Riivolution and
            // Dolphin replace it this way; CT-CODE packs rely on it). The
            // bare name is kept for the compiler to recognise.
            FilePatch dol = make_file(folder, "main.dol", join(sd_dir, e.name), false);
            dol.is_filename = true;
            x.files.push_back(dol);
            if (x.files.size() > kMaxExpandedFiles) {
                error = "'" + sd_dir + "' expands to too many files";
                return false;
            }
            ++x.replaced;
            continue;
        }
        const std::vector<std::uint32_t> matches = fst.find_files_named(e.name, true);
        if (matches.empty()) {
            ++x.skipped;
            continue;
        }
        for (std::uint32_t m : matches) {
            std::string spelled;
            if (!fst.path_of(m, spelled)) {
                error = "cannot name a disc file called '" + e.name + "'";
                return false;
            }
            x.files.push_back(make_file(folder, spelled, join(sd_dir, e.name), false));
            if (x.files.size() > kMaxExpandedFiles) {
                error = "'" + sd_dir + "' expands to too many files";
                return false;
            }
            ++x.replaced;
        }
    }
    return true;
}

// Whether disc directory `index` holds a file a folder patch could replace:
// one directly inside it, or with `recursive` one anywhere below it.
bool disc_folder_has_files(const Fst& fst, std::uint32_t index, bool recursive) {
    const std::vector<FstEntry>& entries = fst.entries();
    const std::uint32_t end = std::min<std::uint32_t>(entries[index].next, entries.size());
    for (std::uint32_t i = index + 1; i < end; ++i) {
        if (!entries[i].is_directory) return true;
        if (!recursive && entries[i].next > i) i = entries[i].next - 1;
    }
    return false;
}

bool expand_folder(const FolderPatch& folder, const Fst& fst, ContentProvider& provider, Expansion& x,
                   std::string& error) {
    const std::string sd_dir = without_trailing_slash(folder.external);
    const std::string disc = without_trailing_slash(folder.disc);
    const bool rooted = !disc.empty() && disc[0] == '/';
    if (!rooted) return search_by_name(folder, fst, provider, sd_dir, 0, x, error);
    std::string disc_dir = disc;
    const std::uint32_t index = fst.find(disc, true);
    // A folder that would only add files has nothing on the disc to
    // replace, so its absence is optional (file_patch_replaces_disc_file):
    // one that would create its disc folder, and a create="true" one whose
    // disc folder holds no files it could replace (Retro Rewind's Mission
    // folder goes to Mario Kart Wii's empty /Race/MissionRun).
    x.targets_disc = index != Fst::npos;
    if (index != Fst::npos) {
        if (!fst.entries()[index].is_directory) {
            error = "folder target '" + folder.disc + "' is a file on the disc";
            return false;
        }
        if (folder.create && !disc_folder_has_files(fst, index, folder.recursive)) x.targets_disc = false;
        if (!fst.path_of(index, disc_dir)) {
            error = "cannot name '" + folder.disc + "'";
            return false;
        }
    }
    // A package can list equivalent directories for several game regions.
    // If this disc has no such directory and creation is disabled, the walk
    // records the external entries as skipped.  Other folder patches in the
    // same package can still apply to the directories for this disc.
    return walk_rooted(folder, fst, provider, sd_dir, disc_dir, index, 0, x, error);
}

// How disc files and folders name their region ("en_US", "card_EU.brtex"),
// in the order of kRegionLetters.
constexpr char kRegionLetters[] = {'E', 'P', 'J', 'K'};
constexpr std::size_t kRegionCount = sizeof(kRegionLetters);
constexpr const char* kRegionTags[][kRegionCount] = {
    {"us", "eu", "jp", "kr"},
    {"usa", "eur", "jpn", "kor"},
};

bool letter_or_digit(char c) {
    const char f = fold(c);
    return (f >= 'a' && f <= 'z') || (f >= '0' && f <= '9');
}

// Where `tag` stands as a word of its own in `name` ("US" in "en_US.bin",
// not in "bonus"), from `from` on; npos when it doesn't.
std::size_t find_tag(const std::string& name, const std::string& tag, std::size_t from) {
    for (std::size_t at = from; at + tag.size() <= name.size(); ++at) {
        if (!same_folded(name.substr(at, tag.size()), tag)) continue;
        const bool starts = at == 0 || !letter_or_digit(name[at - 1]);
        const bool ends = at + tag.size() == name.size() || !letter_or_digit(name[at + tag.size()]);
        if (starts && ends) return at;
    }
    return std::string::npos;
}

// Entries of a pack find_pack_regions looks at, and how often it may read the
// whole file table for a by-name folder: a pack can bring thousands of files.
constexpr unsigned kMaxRegionEntries = 4096;
constexpr unsigned kMaxRegionTableReads = 256;

struct RegionSearch {
    const Fst& fst;
    ContentProvider& provider;
    PackRegions found;
    unsigned entries_left = kMaxRegionEntries;
    unsigned table_reads_left = kMaxRegionTableReads;
    bool complete = true;  // false: files for this disc's region may be among those not looked at
};

void add_region(std::string& regions, char region) {
    if (regions.find(region) == std::string::npos) regions += region;
}

void note_named_regions(RegionSearch& search, const std::string& name) {
    for (const auto& row : kRegionTags) {
        for (std::size_t region = 0; region < kRegionCount; ++region) {
            if (find_tag(name, row[region], 0) != std::string::npos) {
                add_region(search.found.named, kRegionLetters[region]);
            }
        }
    }
}

// `name` is not on the disc. When the disc has it for another region there
// (`on_disc` says so), the pack was made for the region `name` gives.
template <typename OnDisc>
void note_region_with_twin(RegionSearch& search, const std::string& name, const OnDisc& on_disc) {
    struct Tag {
        std::size_t at;
        const char* const* row;  // its row of kRegionTags
    };
    for (std::size_t mine = 0; mine < kRegionCount; ++mine) {
        if (search.found.made_for.find(kRegionLetters[mine]) != std::string::npos) continue;
        std::vector<Tag> places;
        for (const auto& row : kRegionTags) {
            for (std::size_t at = find_tag(name, row[mine], 0); at != std::string::npos;
                 at = find_tag(name, row[mine], at + 1)) {
                places.push_back(Tag{at, row});
            }
        }
        bool found = false;
        for (std::size_t other = 0; other < kRegionCount && !found && !places.empty(); ++other) {
            if (other == mine) continue;
            // One tag at a time, then all of them ("US_card_USA.bin"). Tags of
            // one row are equally long, so the places stay where they are.
            std::string all = name;
            for (const Tag& tag : places) {
                const std::string theirs = tag.row[other];
                std::string one = name;
                one.replace(tag.at, theirs.size(), theirs);
                all.replace(tag.at, theirs.size(), theirs);
                found = found || on_disc(one);
            }
            if (places.size() > 1) found = found || on_disc(all);
        }
        if (found) add_region(search.found.made_for, kRegionLetters[mine]);
    }
}

// Whether directory `kids` has a file or a folder (`directory`) called `name`.
bool has_child(const Fst& fst, const std::vector<std::uint32_t>& kids, const std::string& name, bool directory) {
    const std::uint32_t index = child_named(fst, kids, name);
    return index != Fst::npos && fst.entries()[index].is_directory == directory;
}

// The pack's folder `sd_dir` and what is in it. `disc_index` is the disc
// folder it belongs to, npos when the disc has none or the files go by name.
void search_regions(RegionSearch& search, const FolderPatch& folder, const std::string& sd_dir, bool by_name,
                    std::uint32_t disc_index, unsigned depth) {
    std::vector<ExternalEntry> entries;
    std::string unused;
    const OpenStatus listed = depth > kMaxFolderDepth ? OpenStatus::IoError
                                                      : list_sorted(search.provider, sd_dir, entries, unused);
    if (listed == OpenStatus::NotFound && depth == 0) return;  // skipped, as expand_plan does
    std::vector<std::uint32_t> kids;
    if (listed != OpenStatus::Ok || entries.size() > search.entries_left ||
        (disc_index != Fst::npos && !search.fst.children(disc_index, kids))) {
        search.complete = false;
        return;
    }
    search.entries_left -= static_cast<unsigned>(entries.size());
    for (const ExternalEntry& e : entries) {
        note_named_regions(search, e.name);
        const std::uint32_t index = child_named(search.fst, kids, e.name);
        if (by_name && !e.is_directory) {
            note_region_with_twin(search, e.name, [&search](const std::string& twin) {
                if (search.table_reads_left == 0) return false;
                --search.table_reads_left;
                return !search.fst.find_files_named(twin, true).empty();
            });
        } else if (index == Fst::npos) {
            note_region_with_twin(search, e.name, [&](const std::string& twin) {
                return has_child(search.fst, kids, twin, e.is_directory);
            });
        }
        if (e.is_directory && folder.recursive) {
            const bool on_disc = index != Fst::npos && search.fst.entries()[index].is_directory;
            search_regions(search, folder, join(sd_dir, e.name), by_name, on_disc ? index : Fst::npos, depth + 1);
            if (!search.complete) return;
        }
    }
}

// The disc folder a patch names isn't there: its first part that is missing
// may be another region's ("/locale/en_US" on a disc with "/locale/en_EU").
void search_regions_of_target(RegionSearch& search, const std::string& disc_dir) {
    note_named_regions(search, disc_dir);
    std::uint32_t at = 0;  // the root
    std::size_t from = 1;
    while (from < disc_dir.size()) {
        const std::size_t slash = std::min(disc_dir.find('/', from), disc_dir.size());
        const std::string part = disc_dir.substr(from, slash - from);
        std::vector<std::uint32_t> kids;
        if (!search.fst.children(at, kids)) return;
        if (!has_child(search.fst, kids, part, true)) {
            note_region_with_twin(search, part, [&](const std::string& twin) {
                return has_child(search.fst, kids, twin, true);
            });
            return;
        }
        at = child_named(search.fst, kids, part);
        from = slash + 1;
    }
}

}  // namespace

PackRegions find_pack_regions(const Plan& plan, const Fst& fst, ContentProvider& provider) {
    RegionSearch search{fst, provider, PackRegions()};
    for (const FolderPatch& folder : plan.folders) {
        const std::string sd_dir = without_trailing_slash(folder.external);
        const std::string disc_dir = without_trailing_slash(folder.disc);
        const bool by_name = disc_dir.empty() || disc_dir[0] != '/';
        const std::uint32_t index = by_name ? Fst::npos : fst.find(disc_dir, true);
        note_named_regions(search, sd_dir);
        if (!by_name && index == Fst::npos) search_regions_of_target(search, disc_dir);
        search_regions(search, folder, sd_dir, by_name, index, 0);
        if (!search.complete) return PackRegions();
    }
    return search.found;
}

std::string describe_empty_plan(const std::string& xml_sd_path, const std::string& game_id, const Plan& plan,
                                const std::vector<std::string>& folder_notes) {
    if (plan.files.empty() && plan.folders.empty() && plan.memory.empty() && plan.savegames.empty() &&
        plan.shifts.empty()) {
        return xml_sd_path + ": no patches selected for " + game_id + " (all options are off)";
    }
    std::string error = xml_sd_path + ": no files matched on " + game_id;
    for (const std::string& line : folder_notes) error += "; " + line;
    error += "; check the external folders exist and filenames match the disc (new files need create=\"true\")";
    return error;
}

char region_of_game_id(const std::string& game_id) {
    if (game_id.size() < 4) return 0;
    switch (game_id[3]) {
    case 'E': case 'N':
        return 'E';
    case 'P': case 'D': case 'F': case 'H': case 'I': case 'L': case 'M': case 'R': case 'S': case 'U': case 'V':
    case 'X': case 'Y': case 'Z':
        return 'P';
    case 'J':
        return 'J';
    case 'K': case 'Q': case 'T':
        return 'K';
    case 'W':
        return 'W';
    default:
        return 0;
    }
}

std::string not_on_device(const std::string& external) {
    return is_usb_path(external) ? "not on the USB drive" : "not on the card";
}

bool note_names_missing(const std::string& note) {
    return note.find("not on the card") != std::string::npos ||
           note.find("not on the USB drive") != std::string::npos;
}

bool file_patch_replaces_disc_file(const FilePatch& patch, const Fst& fst) {
    if (patch.is_filename) {
        if (same_folded(patch.disc, "main.dol")) return true;
        return !fst.find_files_named(patch.disc, true).empty();
    }
    const std::uint32_t index = fst.find(patch.disc, true);
    return index != Fst::npos && !fst.entries()[index].is_directory;
}

bool record_missing_mod_input(std::vector<MissingModInput>& out, const std::string& pack,
                              const std::string& external, MissingModInputKind kind) {
    for (const MissingModInput& input : out) {
        if (input.pack == pack && input.external == external && input.kind == kind) return true;
    }
    return try_push_back(out, MissingModInput{pack, external, kind});
}

void drop_lone_missing_folders(std::vector<MissingModInput>& missing) {
    const auto misses_more_than_folders = [&missing](const std::string& pack) {
        for (const MissingModInput& input : missing) {
            if (input.pack == pack && input.kind != MissingModInputKind::Folder) return true;
        }
        return false;
    };
    std::vector<bool> lone(missing.size(), false);
    for (std::size_t i = 0; i < missing.size(); ++i) {
        const bool folder = missing[i].kind == MissingModInputKind::Folder;
        lone[i] = folder && !misses_more_than_folders(missing[i].pack);
    }
    // Erasing only shrinks the list, so it needs no memory.
    std::size_t kept = 0;
    for (std::size_t i = 0; i < missing.size(); ++i) {
        if (lone[i]) continue;
        if (kept != i) missing[kept] = std::move(missing[i]);
        ++kept;
    }
    missing.erase(missing.begin() + static_cast<std::ptrdiff_t>(kept), missing.end());
}

bool expand_plan(const Plan& plan, const Fst& fst, ContentProvider& provider, std::vector<FilePatch>& out,
                 std::vector<std::string>& notes, std::string& error, std::vector<std::string>* missing_folders) {
    std::vector<FilePatch> files;
    std::vector<std::string> lines;
    std::size_t expanded = 0;
    // Plans built in code may leave `order` empty (plan_package always fills
    // it); then the kinds go one after the other, files first.
    std::vector<PatchStep> order = plan.order;
    if (order.empty()) {
        for (std::size_t i = 0; i < plan.files.size(); ++i) order.push_back(PatchStep{PatchKind::File, i});
        for (std::size_t i = 0; i < plan.folders.size(); ++i) order.push_back(PatchStep{PatchKind::Folder, i});
    }
    for (const PatchStep& step : order) {
        switch (step.kind) {
        case PatchKind::File:
            if (step.index >= plan.files.size()) {
                error = "corrupt plan order";
                return false;
            }
            files.push_back(plan.files[step.index]);
            break;
        case PatchKind::Folder: {
            if (step.index >= plan.folders.size()) {
                error = "corrupt plan order";
                return false;
            }
            const FolderPatch& folder = plan.folders[step.index];
            Expansion x;
            if (!expand_folder(folder, fst, provider, x, error)) return false;
            expanded += x.files.size();
            if (expanded > kMaxExpandedFiles) {
                error = "'<folder " + folder.external + ">' expands to too many files";
                return false;
            }
            files.insert(files.end(), x.files.begin(), x.files.end());
            const std::string head =
                "<folder " + folder.external + " -> " + (folder.disc.empty() ? "by name" : folder.disc) + ">: ";
            if (x.missing && x.targets_disc && missing_folders &&
                !try_push_back(*missing_folders, without_trailing_slash(folder.external))) {
                error = "no memory to list the missing folders";
                return false;
            }
            lines.push_back(x.missing ? head + not_on_device(folder.external) + ", skipped"
                                      : head + std::to_string(x.replaced) + " replaced, " +
                                            std::to_string(x.created) + " created, " + std::to_string(x.skipped) +
                                            " skipped");
            break;
        }
        case PatchKind::Memory:
        case PatchKind::Savegame:
        case PatchKind::Dlc:
        case PatchKind::Shift:
            break;
        }
    }
    out = std::move(files);
    notes.insert(notes.end(), lines.begin(), lines.end());
    error.clear();
    return true;
}

}  // namespace riftwii
