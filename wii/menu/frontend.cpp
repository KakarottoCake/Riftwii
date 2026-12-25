// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "frontend.hpp"

#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

#include <algorithm>
#include <cstdio>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

#include "ctgpr.hpp"
#include "launchrun.hpp"
#include "banners.hpp"
#include "di.hpp"
#include "vsdimage.hpp"
#include "i18n.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/ctgplaunch.hpp"
#include "riftwii/riiconfig.hpp"
#include "riftwii/imagevolume.hpp"
#include "loadersettings.hpp"
#include "log.hpp"
#include "riftwii/sharednand.hpp"
#include "sharednandfind.hpp"
#include "menuios.hpp"
#include "codebuilds.hpp"
#include "netpacks.hpp"
#include "sdfile.hpp"
#include "textfile.hpp"

namespace riftwii::wii {

namespace {
// A folder that is already there is never created again: on a card with a
// damaged FAT, mkdir of an existing folder can fail with EIO, not EEXIST.
bool ensure_directory(const char* path, std::string& error) {
    struct stat info {};
    if (stat(path, &info) == 0 && S_ISDIR(info.st_mode)) return true;
    if (mkdir(path, 0777) == 0) return true;
    const int err = errno;
    if (err == EEXIST && stat(path, &info) == 0 && S_ISDIR(info.st_mode)) return true;
    error = std::string("cannot create directory ") + path + ": " + std::strerror(err);
    return false;
}

bool FileMayExist(const std::string& path) {
    struct stat info {};
    return stat(path.c_str(), &info) == 0 || errno != ENOENT;
}

// `from_backup` says the text came from `path.bak`, so the save keeps that
// copy until its own file is in place (ReplaceKeepingReadableBackup).
bool ReadChoicesForSave(const std::string& path, std::string& existing, bool& from_backup) {
    // Failed to read is not the same as an absent file: do not discard
    // choices when a card error or the read limit hid the old copy.
    from_backup = false;
    const bool mainThere = FileMayExist(path);
    if (mainThere && ReadTextFile(path, existing)) return true;
    // The copy kept by the last replace (ReplaceWholeFile) still holds the
    // choices when the main file can't be read.
    const std::string backup = path + ".bak";
    if (FileMayExist(backup)) {
        // An empty .bak says nothing, so it doesn't justify replacing a main
        // file that may only have failed to read this once.
        if (ReadTextFile(backup, existing) && !(mainThere && existing.empty())) {
            from_backup = true;
            return true;
        }
    } else if (!mainThere) {
        return true;  // the first save: nothing to keep
    }
    // A file over the read limit can never be read, so refusing would block
    // saving this game's choices for good; anything else may be a passing
    // card error, so the old copy is left alone.
    struct stat info {};
    if (stat(path.c_str(), &info) == 0 && static_cast<unsigned long long>(info.st_size) > kTextFileCap) {
        // Kept aside, not overwritten, so whatever it holds isn't lost.
        const std::string rejected = path + ".rejected";
        std::remove(rejected.c_str());
        if (std::rename(path.c_str(), rejected.c_str()) != 0) return false;
        logf("%s is too large to read, so it was kept as %s and the choices made now are saved.\n", path.c_str(),
             rejected.c_str());
        existing.clear();
        return true;
    }
    return false;
}

// Riivolution's record of the game's choices follows RiftWii's, so the
// same mods are on in either loader. Only games with packs get one.
void WriteRiivolutionConfig(const FrontendState& state) {
    bool any = false;
    for (const LaunchPackage& p : state.model.packages) any = any || (p.valid && p.for_disc && !p.package.options.empty());
    if (!any || state.game_id.size() < 4) return;
    std::string error;
    const std::string dir = std::string(kPackageDir) + "/config";
    if (!ensure_directory(kPackageDir, error) || !ensure_directory(dir.c_str(), error)) {
        logf("Riivolution config: %s\n", error.c_str());
        return;
    }
    const std::string path = dir + "/" + riivolution_config_name(state.game_id) + ".xml";
    std::string previous;
    RiivolutionConfig existing;
    bool from_backup = false;
    if (!ReadChoicesForSave(path, previous, from_backup)) {
        logf("Riivolution config: kept %s unchanged because RiftWii could not read its choices.\n", path.c_str());
        return;
    }
    if (!previous.empty() && !parse_riivolution_config(previous, existing)) {
        // An old version 1 file or a damaged one, kept aside as .rejected so
        // its choices aren't lost; then the last save's copy if it is good,
        // else this game's choices alone, rather than never writing again.
        const std::string backup = path + ".bak";
        const std::string rejected = path + ".rejected";
        // A stat that fails for any reason but "not there" counts as there.
        if (from_backup && FileMayExist(path)) {
            // The main file could not be read at all (perhaps a passing card
            // error) and its .bak is no config either: leave both alone.
            logf("Riivolution config: kept %s unchanged because neither it nor its .bak could be used.\n", path.c_str());
            return;
        }
        const std::string source = from_backup ? backup : path;
        std::remove(rejected.c_str());
        if (std::rename(source.c_str(), rejected.c_str()) != 0) {
            logf("Riivolution config: kept %s unchanged because it could not be moved aside.\n", path.c_str());
            return;
        }
        existing = RiivolutionConfig{};
        std::string backup_text;
        const bool backup_good =
            !from_backup && ReadTextFile(backup, backup_text) && parse_riivolution_config(backup_text, existing);
        if (!backup_good) existing = RiivolutionConfig{};
        // The main file is now gone; a good .bak stays until the new file is in.
        from_backup = backup_good;
        logf("Riivolution config: %s was not a config RiftWii can read, so it was kept as %s and %s.\n", path.c_str(),
             rejected.c_str(), backup_good ? "the choices in its .bak were used" : "the current choices were written");
    }
    const std::string text = write_riivolution_config(merge_riivolution_config(state.model, existing));
    if (text.size() > kTextFileCap) {
        logf("Riivolution config: kept %s unchanged because the new choices would make it too large.\n", path.c_str());
        return;
    }
    // Riivolution reads this file too, so it is replaced whole, never left
    // cut short (ReplaceWholeFile).
    if (!ReplaceKeepingReadableBackup(path, text.data(), text.size(), from_backup)) logf("Riivolution config: cannot write %s\n", path.c_str());
}
}

void InitializeFrontend(FrontendState& state) {
    state = FrontendState{};
    state.usb_catalog.device = ImageDevice::Usb;
    state.sd_catalog.device = ImageDevice::Sd;
    state.usb_catalog.status = "USB: select to scan";
    state.sd_catalog.status = "SD: select to scan";
    state.disc_status = "Disc: select to probe";
}

void PollDiscCover() {
    // No background spin-up or initial probe. Once identified, watch for an
    // empty drive even while its page stays open. DI errors forget the cache.
    if (di::disc_cache().action() != DiscCache::Action::Reuse) return;
    bool inserted = false;
    std::string error;
    if (!di::cover_status(inserted, error)) {
        logf("Disc: could not check whether it stayed inserted (%s)\n", error.c_str());
    } else if (!inserted) {
        logf("Disc: removed; its cached identity was discarded\n");
    }
}

void IdentifyDisc(FrontendState& state, void (*progress)(const char*)) {
    std::string error;
    SelectDisc(state, error, progress);
}

bool SelectDisc(FrontendState& state, std::string& error, void (*progress)(const char*)) {
    state.profile_key.clear();
    state.profile_name.clear();
    state.launch_warning.clear();
    state.rvz_note_hideable = false;
    state.warning_shown = false;
    state.has_compiled = false;
    state.compiled = CompiledMod{};
    state.use_usb = false;
    state.use_sd = false;
    state.use_channel = false;
    state.use_share = false;
    state.usb_index = 0;
    state.sd_index = 0;

    bool inserted = false;
    bool ok = di::open(error) && di::cover_status(inserted, error);
    CachedDisc disc;
    if (ok && di::disc_cache().action() == DiscCache::Action::Empty) {
        error = "no disc in the drive";
        ok = false;
    } else if (ok && di::disc_cache().action() == DiscCache::Action::Reuse) {
        disc = di::disc_cache().disc();
        logf("Disc: reusing %s's cached identity; it stayed inserted\n", disc.game_id.c_str());
    } else if (ok) {
        if (progress) progress("Probing disc...");
        logf("Disc: probing the inserted disc for its menu identity\n");
        ok = ProbeInserted(disc.game_id, disc.title, error, &disc.revision, &disc.disc_number);
        if (ok) {
            std::uint32_t mode = 0;
            std::string no_d2x;
            disc.burned = MenuCiosSlot() != 0 && di::probe_d2x(mode, no_d2x) && (mode & 1u) != 0;
            di::disc_cache().probe_succeeded(disc);
        } else {
            di::disc_cache().invalidate();
        }
    }
    if (!ok) {
        state.game_id.clear();
        state.disc_title.clear();
        state.game_revision = 0;
        state.game_disc_number = 0;
        state.choices_path.clear();
        state.disc_status = "No disc in drive";
        return false;
    }

    state.game_id = disc.game_id;
    state.disc_title = disc.title;
    state.game_revision = disc.revision;
    state.game_disc_number = disc.disc_number;
    state.disc_status = "Disc: " + state.game_id + "  " + state.disc_title;
    state.choices_path = std::string(kChoicesDir) + "/" + state.game_id + ".txt";
    // Keep the burned-disc warning when reopening the page without querying
    // d2x again. warning_shown was cleared, so it is still said before Play.
    if (disc.burned) {
        logf("Disc: a burned disc, read through d2x's DVD-ROM mode\n");
        state.launch_warning = tr("Burned disc: it wears the Wii's disc drive more than a pressed disc does. Play at your own risk.");
    }
    error.clear();
    return true;
}

// Don't show again on the plain RVZ note at Start (rift_menu.cpp) keeps
// rvz_note = off in settings.txt.
static bool RvzNoteOff() {
    const auto& other = Settings().other;
    const auto it = other.find("rvz_note");
    return it != other.end() && it->second == "off";
}

// The USB game the games screen hands over: index into the catalog.
bool SelectUsbGame(FrontendState& state, std::size_t index, std::string& error) {
    state.profile_key.clear();
    state.profile_name.clear();
    state.launch_warning.clear();
    state.rvz_note_hideable = false;
    state.warning_shown = false;
    state.has_compiled = false;
    state.compiled = CompiledMod{};
    if (index >= state.usb_catalog.games.size()) {
        error = "no such USB game";
        return false;
    }
    // Listed from its name only: open it now (header, d2x fragments).
    if (!check_image_game(state.usb_catalog.games[index], error)) return false;
    state.use_usb = true;
    state.use_sd = false;
    state.use_channel = false;
    state.use_share = false;
    state.usb_index = index;
    state.sd_index = 0;
    const UsbGame& g = state.usb_catalog.games[index];
    state.game_id = g.id;
    state.disc_title = g.title;
    state.game_revision = g.revision;
    state.game_disc_number = g.disc_number;
    state.disc_status = "USB: " + (g.display.empty() ? g.title : g.display) + "  (" + g.id + ")";
    state.launch_warning = rvz_warning(g, RvzNoteOff());
    // Only the plain note can be turned off: it is gone without it.
    state.rvz_note_hideable = !state.launch_warning.empty() && rvz_warning(g, true).empty();
    // A short note for logs; the menu shows translated setup advice.
    if (state.usb_catalog.cios == CiosReadiness::Missing)
        state.disc_status += "  [no cIOS: install d2x for USB boot]";
    state.choices_path = std::string(kChoicesDir) + "/" + g.id + ".txt";
    error.clear();
    return true;
}

// The note at Start for a GameCube game from an RVZ (wii/launch/gclaunch.hpp),
// as rvz_warning gives a Wii game's: experimental, and at the player's own
// risk when check_rvz says so, with its reasons.
static std::string GcRvzWarning(const ImageGame& game, bool plain_note_off = false) {
    if (game.format != UsbImageFormat::Rvz) return std::string();
    std::string text = tr("RVZ is experimental for GameCube games; if it fails, use an ISO copy.");
    if (game.rvz_support != RvzSupport::AtOwnRisk) return plain_note_off ? std::string() : text;
    text += " ";
    text += tr("Play at your own risk:");
    for (const std::string& r : game.rvz_reasons) text += " " + r;
    return text;
}

bool SelectSdGame(FrontendState& state, std::size_t index, std::string& error) {
    state.profile_key.clear();
    state.profile_name.clear();
    state.has_compiled = false; state.compiled = CompiledMod{};
    if (index >= state.sd_catalog.games.size()) { error = "no such SD game"; return false; }
    if (!check_image_game(state.sd_catalog.games[index], error)) return false;
    state.use_usb = false; state.use_sd = true; state.use_channel = false; state.use_share = false; state.usb_index = 0; state.sd_index = index;
    const ImageGame& g = state.sd_catalog.games[index];
    const bool note_off = RvzNoteOff();
    state.launch_warning = g.gamecube ? GcRvzWarning(g, note_off) : rvz_warning(g, note_off);
    const std::string without_note = g.gamecube ? GcRvzWarning(g, true) : rvz_warning(g, true);
    state.rvz_note_hideable = !state.launch_warning.empty() && without_note.empty();
    state.warning_shown = false;
    state.game_id=g.id; state.disc_title=g.title; state.disc_status="SD: "+(g.display.empty() ? g.title : g.display)+"  ("+g.id+")";
    state.game_revision=g.revision; state.game_disc_number=g.disc_number;
    // For the log (autorun, headless); the game page says it in its facts
    // and the Play tile.
    if (g.gamecube && !g.gc_patch_source.empty())
        state.disc_status += "  [GameCube, made from " + g.gc_patch_source + " on first start]";
    else if (g.gamecube) state.disc_status += "  [GameCube]";
    else if (state.sd_catalog.cios == CiosReadiness::Missing)
        state.disc_status += "  [no cIOS: install d2x for SD boot]";
    state.choices_path=std::string(kChoicesDir)+"/"+g.id+".txt";
    error.clear(); return true;
}

bool SelectChannel(FrontendState& state, std::size_t index, std::string& error) {
    // A mod's own tile may have been open before: its name and choices are
    // not this channel's.
    state.profile_key.clear();
    state.profile_name.clear();
    state.has_compiled = false;
    state.compiled = CompiledMod{};
    if (index >= state.channels.size()) {
        error = "no such channel";
        return false;
    }
    const NandChannel& channel = state.channels[index];
    if (!channel.playable) {
        error = tr("This game's data was removed from the Wii, so it can't start.");
        return false;
    }
    state.use_usb = false;
    state.use_sd = false;
    state.use_channel = true;
    state.use_share = false;
    state.channel_index = index;
    state.launch_warning.clear();
    state.rvz_note_hideable = false;
    state.warning_shown = false;
    state.game_id = channel.game_id;
    state.disc_title = nand_channel_name(channel, BannerLanguageIndex());
    state.disc_status = "Wii: " + state.disc_title + "  (" + channel.game_id + ")";
    state.game_revision = 0;
    state.game_disc_number = 0;
    state.choices_path = std::string(kChoicesDir) + "/" + channel.game_id + ".txt";
    error.clear();
    return true;
}

std::string EffectiveSaveMode(const FrontendState& state) {
    const std::string mode = effective_save_mode(state.model.save_mode, Settings().saves_every_game);
    if (state.model.save_mode != "global" || mode != "emunand") return mode;
    const LaunchSource source = SelectedSource(state);
    if (source.kind != LaunchSource::Kind::Disc) return source.game.gamecube ? "nand" : mode;
    const std::string& folder = Settings().emunand_folder;
    if (folder == "usb") return "nand";
    if (folder == "sd") return mode;
    // USB Loader GX's folder: its settings read once per game, as the page
    // shows it (the launch reads them again).
    static std::string looked_up_for;
    static bool on_usb = false;
    if (looked_up_for != state.game_id) {
        const SharedNandLookup found = look_up_shared_nand(state.game_id);
        on_usb = found.usable && shared_nand_on_usb(found.folder);
        looked_up_for = state.game_id;
    }
    return on_usb ? "nand" : mode;
}

LaunchSource SelectedSource(const FrontendState& state) {
    LaunchSource source;
    if (state.use_usb && state.usb_index < state.usb_catalog.games.size()) { source.kind=LaunchSource::Kind::Usb; source.game=state.usb_catalog.games[state.usb_index]; }
    if (state.use_sd && state.sd_index < state.sd_catalog.games.size()) { source.kind=LaunchSource::Kind::Sd; source.game=state.sd_catalog.games[state.sd_index]; }
    // Its stub and group table go on the card, as for an RVZ there.
    if (state.use_share && state.share_game.share) { source.kind=LaunchSource::Kind::Sd; source.game=state.share_game; }
    // The game's cIOS when one is picked, else the one the menu runs
    // under, so its modules (fakemote) stay with the game.
    const int picked = effective_game_cios(state.model.game, Settings());
    source.cios_slot = picked != 0 ? picked : MenuCiosSlot();
    source.cios_note = cios_choice_note(source.game.id, state.model.game, Settings(), MenuCiosSlot());
    return source;
}

void PrepareGameChoices(FrontendState& state, const std::string& game_id, const std::string& profile_key,
                        void (*step)(const char*)) {
    PreparedGameChoices choices;
    const std::string game_path = std::string(kChoicesDir) + "/" + game_id + ".txt";
    choices.path = profile_key.empty() ? game_path : std::string(kChoicesDir) + "/" + profile_key + ".txt";
    if (!ReadReplacedFile(choices.path, choices.text)) {
        if (!profile_key.empty()) {
            ReadReplacedFile(game_path, choices.text);
        } else if (!game_id.empty()) {
            const std::string config_path = std::string(kPackageDir) + "/config/" +
                                            riivolution_config_name(game_id) + ".xml";
            choices.riivolution = ReadReplacedFile(config_path, choices.text);
        }
    }
    if (step) step("reading saved choices");
    choices.usb_mods = usb_mod_folders(game_id);
    if (step) step("checking USB mod folders");
    state.prepared_choices = std::move(choices);
}

std::string ScanPackages(FrontendState& state, bool reuse_catalog, void (*step)(const char*)) {
    // The card may have changed since the last scan (CTGP-R installed or
    // updated): the menu's notes ask the card again, once.
    riftwii::wii::CtgprNativeForget();
    state.ctgpr_cache.valid = false;
    state.model.packages.clear();
    state.model.forget_game_choices();
    if (!reuse_catalog || !state.package_catalog.ready) {
        state.package_catalog = ReadPackageCatalog();
        // Its copy of the code builds as found is only for a drive scan's
        // USB part; the menu keeps this catalog until the next scan.
        std::vector<CodeBuildFile>().swap(state.package_catalog.found_code_builds);
        state.package_catalog.builds_reusable = false;
    }
    if (step) step("reading the pack snapshot");
    const PackageCatalog& catalog = state.package_catalog;
    const bool limited = catalog.limited || catalog.files.size() > kMaxGamePackages;
    DiscIdentity identity;
    const DiscIdentity* disc = nullptr;
    if (!state.game_id.empty()) {
        identity.id = state.game_id;
        identity.revision = state.game_revision;
        identity.number = state.game_disc_number;
        disc = &identity;
    }
    AddCatalogPackages(catalog, state.model, disc);
    if (step) step("building the pack model");
    // Consume only the exact tile the banner prepared. A direct page, an
    // explicit rescan or a different profile reads its choices afresh.
    if (state.choices_path.empty()) {
        state.prepared_choices = PreparedGameChoices{};
        state.prepared_choices.usb_mods = usb_mod_folders(state.game_id);
    } else if (!reuse_catalog || state.prepared_choices.path != state.choices_path) {
        PrepareGameChoices(state, state.game_id, state.profile_key, step);
    }
    state.usb_mods = std::move(state.prepared_choices.usb_mods);
    if (step) step("checking USB mod folders");
    if (!state.choices_path.empty()) {
        const PreparedGameChoices& choices = state.prepared_choices;
        if (choices.riivolution) {
            RiivolutionConfig config;
            if (parse_riivolution_config(choices.text, config)) {
                const unsigned applied = apply_riivolution_config(state.model, config);
                logf("Riivolution config for %s: %u option(s) taken\n", state.game_id.c_str(), applied);
            } else {
                logf("Riivolution config for %s: not a version 2 config, ignored\n", state.game_id.c_str());
            }
        } else {
            state.model.restore(choices.text);
        }
    }
    state.prepared_choices = PreparedGameChoices{};
    if (step) step("applying saved choices");
    std::size_t shown = 0;
    for (const LaunchPackage& p : state.model.packages) {
        if (!p.valid) logf("Package %s invalid: %s\n", p.file.c_str(), p.detail.c_str());
        if (show_package(p)) ++shown;
    }
    logf("Packages: %u XML file(s), %u shown for %s\n", static_cast<unsigned>(state.model.packages.size()),
         static_cast<unsigned>(shown), state.game_id.empty() ? "no game" : state.game_id.c_str());
    ApplyCtgprPrecedence(state);
    if (limited) return "First 150 packages shown; directory limit reached";
    if (state.model.packages.empty()) return tr("No mod packs found. Choose a pack folder in Settings > Drives.");
    return kScanReady;
}

namespace {

// A text that changes whenever the answers could: the game, how many packs
// the scan found, and every switched-on pack with its choices. Cheap to build
// (no card access), unlike the answers themselves.
std::string CtgprCacheKey(const FrontendState& state, const std::vector<PackageChoices>& selections) {
    std::string key = state.game_id;
    key += '\n';
    key += std::to_string(state.model.packages.size());
    for (const PackageChoices& choice : selections) {
        key += '\n';
        key += choice.xml_sd_path;
        for (const auto& pick : choice.choices) {
            key += '\t';
            key += pick.first;
            key += '=';
            key += pick.second;
        }
    }
    return key;
}

std::size_t FindCtgprPackOn(const FrontendState& state, const std::vector<PackageChoices>& selections) {
    // Each switched-on pack is asked alone: with other packs in the list the
    // whole-list test (the launch's) says no, as they patch other files.
    for (const PackageChoices& choice : selections) {
        std::string app, dropped;
        if (!homebrew_app_stand_in({choice}, state.game_id, app, dropped)) continue;
        // Only CTGP-R's own channel swap on Mario Kart Wii locks the other
        // packs and the cheats off; any other homebrew-app stand-in is an
        // ordinary pack and leaves them alone.
        if (!ctgp_is_native_stand_in(state.game_id, app)) continue;
        for (std::size_t i = 0; i < state.model.packages.size(); ++i)
            if (state.model.packages[i].path == choice.xml_sd_path) return i;
    }
    return SIZE_MAX;
}

// Both answers, worked out once for the state they depend on. ScanPackages
// forgets them (the XML on the card may have changed); a change of choices
// changes the key.
const CtgprPackCache& CtgprPackAnswers(const FrontendState& state) {
    CtgprPackCache& cache = state.ctgpr_cache;
    const std::vector<PackageChoices> selections = state.model.selections();
    const std::string key = CtgprCacheKey(state, selections);
    if (cache.valid && cache.key == key) return cache;
    cache.key = key;
    cache.pack_on = SIZE_MAX;
    cache.app_stand_in = false;
    cache.native_stand_in = false;
    if (!state.game_id.empty()) {
        cache.pack_on = FindCtgprPackOn(state, selections);
        std::string app, dropped;
        cache.app_stand_in = homebrew_app_stand_in(selections, state.game_id, app, dropped);
        cache.native_stand_in = cache.app_stand_in && ctgp_is_native_stand_in(state.game_id, app);
    }
    cache.valid = true;
    return cache;
}

}  // namespace

std::size_t CtgprPackOn(const FrontendState& state) { return CtgprPackAnswers(state).pack_on; }

bool HomebrewAppPackOn(const FrontendState& state) { return CtgprPackAnswers(state).app_stand_in; }

bool CtgprNativeStandIn(const FrontendState& state) { return CtgprPackAnswers(state).native_stand_in; }

bool ApplyCtgprPrecedence(FrontendState& state) {
    const std::size_t ctgp = CtgprPackOn(state);
    if (ctgp == SIZE_MAX) return false;
    const bool changed = state.model.keep_only_package(ctgp);
    if (changed) state.ctgpr_cache.valid = false;
    if (changed) logf("CTGP-R is on for %s: other mods and cheats switched off\n", state.game_id.c_str());
    return changed;
}

std::string ModPlaceProblem(const FrontendState& state, bool brief) {
    if (!state.usb_mods.empty()) {
        std::string where = state.usb_mods.front();
        if (state.usb_mods.size() > 1) where += tr(" (and {1} more)", {std::to_string(state.usb_mods.size() - 1)});
        if (brief) return tr("Code builds on the USB drive won't work. Move {1} to the SD card.", {where});
        return tr("This won't work: code builds like Project+ have to be on the SD card, not the USB drive. Move {1} to the same spot on your SD card and try again. Your games can stay on USB.",
                  {where});
    }
    // A build inside an image reads the image, not the card: the game may
    // be on the card. An image on the USB drive is read during the game
    // only for a game on the USB drive (d2x's device is open then).
    bool on_card = false;
    std::string image;
    for (const LaunchPackage* b : state.model.code_builds()) {
        if (b->gct_path.compare(0, 5, "vsd:/") != 0) on_card = true;
        else if (image.empty()) image = VsdImageOfKey(b->file);
    }
    if (!image.empty() && !state.use_usb && riftwii::is_usb_path(VsdImageLocation(image))) {
        if (brief) return tr("{1} is on the USB drive: the game has to be there too.", {image});
        return tr("This won't work: {1} is on the USB drive, and RiftWii reads the USB drive during a game only when the game is on it too. Put the game on the USB drive, or put {1} in the riftwii folder on your SD card.",
                  {image});
    }
    // Brawl reads SD cards up to 32 GB (SDHC); a build's files on a bigger
    // (SDXC) card never load, whatever the game is on. An image is a small
    // card inside a file, which the game can read.
    std::uint64_t card_bytes = 0;
    std::string card_error;
    if (on_card && sd_volume_end_bytes(card_bytes, card_error) && card_bytes > (32ull << 30)) {
        const std::string gb = std::to_string((card_bytes + (500ull << 20)) / 1000000000ull);
        if (brief) return tr("This SD card ({1} GB) is too big for code builds. Make an SD image.", {gb});
        return tr("This won't work: this SD card is bigger than 32 GB ({1} GB, SDXC), and Brawl only reads SD cards up to 32 GB, so the build's files never load. Pick \"Make an SD image...\" under the build on the Mods page: the game then reads a small card inside a file on this one. Or copy the build to a 32 GB or smaller card.",
                  {gb});
    }
    if (state.use_sd && on_card) {
        if (brief) return tr("Code builds need the game on USB or disc, not the SD card.");
        return tr("This won't work: code builds like Project+ read the SD card while you play, so the game can't be on the SD card too. Put it on a USB drive, use the disc, or pick \"Make an SD image...\" under the build on the Mods page.");
    }
    return "";
}

bool SaveChoicesTo(const LaunchModel& model, const std::string& path, std::string& error) {
    if (!ensure_directory("sd:/riftwii", error) || !ensure_directory(kChoicesDir, error)) return false;
    // Written whole beside it, then put in its place (as settings.txt): a
    // power cut, a full card or a failed rename keeps the old choices
    // readable (ReadReplacedFile). This used to remove the old file before
    // the rename, so a failed rename lost both copies.
    std::string existing;
    bool from_backup = false;
    if (!ReadChoicesForSave(path, existing, from_backup)) {
        error = "cannot read the previous choices in " + path;
        return false;
    }
    const std::string text = model.save(existing);
    if (text.size() > kTextFileCap) {
        error = "cannot save choices: the new file would be too large";
        return false;
    }
    if (!ReplaceKeepingReadableBackup(path, text.data(), text.size(), from_backup)) {
        error = "cannot write " + path;
        return false;
    }
    error.clear();
    return true;
}

bool SaveChoices(FrontendState& state, std::string& error) {
    state.ctgpr_cache.valid = false;
    ApplyCtgprPrecedence(state);
    if (state.choices_path.empty()) {
        error = "cannot save choices: no game is selected";
        return false;
    }
    if (!SaveChoicesTo(state.model, state.choices_path, error)) return false;
    // Riivolution keeps one record a game: it follows the game's own
    // choices, never a profile's.
    if (state.profile_key.empty()) WriteRiivolutionConfig(state);
    error.clear();
    return true;
}

void SelectProfile(FrontendState& state, const Profile& profile) {
    state.profile_key = profile.key();
    state.profile_name = profile.name;
    state.choices_path = std::string(kChoicesDir) + "/" + state.profile_key + ".txt";
    logf("Home: %s opened as its tile \"%s\" (%s)\n", state.game_id.c_str(), profile.name.c_str(),
         state.choices_path.c_str());
}

std::string TileKey(const FrontendState& state) {
    return state.profile_key.empty() ? state.game_id : state.profile_key;
}

}  // namespace riftwii::wii
