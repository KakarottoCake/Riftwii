// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/launch.hpp"
#include "riftwii/cheats.hpp"
#include "riftwii/gclan.hpp"
#include "riftwii/gxpatches.hpp"

#include "riftwii/checkedalloc.hpp"

#include "riftwii/gccard.hpp"
#include "riftwii/riifs_sync.hpp"
#include "riftwii/textlines.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <strings.h>

namespace riftwii {
namespace {

std::string option_key(const Option& o) {
    return o.section + "/" + o.name;
}

// Tabs and newlines cannot appear in a saved field; they are folded to
// spaces so a line stays one fact.
std::string clean(std::string s) {
    for (char& c : s) {
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    }
    return s;
}

bool same_option(const Option& a, const Option& b) {
    return a.id == b.id && a.section == b.section;
}

// A simple pack's only choice follows its switch, unless another pack
// already supplies the selected choice for that shared option.
void select_simple_choice_on_enable(LaunchPackage& package, const std::vector<LaunchPackage>& packages) {
    if (package.package.options.size() != 1) return;
    Option& option = package.package.options.front();
    if (option.choices.size() != 1 || option.selected != 0) return;
    // Switching drives must not recreate a shared pick cleared by cycle().
    if (package.other_copy != UINT16_MAX && !option.id.empty()) {
        for (const LaunchPackage& other : packages) {
            if (!other.enabled || &other == &package) continue;
            for (const Option& pick : other.package.options) {
                if (pick.selected && same_option(pick, option)) return;
            }
        }
    }
    option.selected = 1;
}

// For XML that does not parse: the game its <id> element names, read
// straight from the text, so a broken pack for another game stays hidden
// just like a working one. Empty when no game attribute can be found.
std::string sniff_game(const std::string& xml) {
    for (std::size_t at = xml.find("<id"); at != std::string::npos; at = xml.find("<id", at + 3)) {
        const char after = at + 3 < xml.size() ? xml[at + 3] : '\0';
        if (after != ' ' && after != '\t' && after != '\r' && after != '\n') continue;
        const std::size_t end = xml.find('>', at);
        const std::string tag = xml.substr(at, end == std::string::npos ? std::string::npos : end - at);
        for (std::size_t g = tag.find("game"); g != std::string::npos; g = tag.find("game", g + 4)) {
            const char before = tag[g - 1];
            if (before != ' ' && before != '\t' && before != '\r' && before != '\n') continue;
            std::size_t i = g + 4;
            while (i < tag.size() && (tag[i] == ' ' || tag[i] == '\t')) ++i;
            if (i >= tag.size() || tag[i] != '=') continue;
            ++i;
            while (i < tag.size() && (tag[i] == ' ' || tag[i] == '\t')) ++i;
            if (i >= tag.size() || (tag[i] != '"' && tag[i] != '\'')) continue;
            const std::size_t close = tag.find(tag[i], i + 1);
            if (close == std::string::npos) return "";
            return tag.substr(i + 1, close - i - 1);
        }
        return "";
    }
    return "";
}

}  // namespace

bool same_disc_identity(const DiscIdentity& left, const DiscIdentity& right) {
    return left.id == right.id && left.revision == right.revision && left.number == right.number;
}

std::string pack_title(const LaunchPackage& p) {
    if (!p.valid || p.code_build()) return "";
    std::string title;
    for (const Option& o : p.package.options) {
        const std::size_t from = o.section.find_first_not_of(" \t");
        const std::string section = from == std::string::npos
                                        ? ""
                                        : o.section.substr(from, o.section.find_last_not_of(" \t") - from + 1);
        if (section.empty() || (!title.empty() && section != title)) return "";
        title = section;
    }
    return title;
}

int gc_sram_language(const std::string& name) {
    int number = 0;
    for (const char* language : kGcLanguages) {
        if (name == language) return number;
        ++number;
    }
    return -1;
}

bool gc_pal_game(const std::string& id) {
    if (id.size() < 4) return false;
    // P: Europe, D: Germany, F: France, S: Spain, I: Italy, X and Y:
    // other European releases, U: Australia (all PAL).
    const std::string pal_regions = "PDFSIXYU";
    return pal_regions.find(id[3]) != std::string::npos;
}

bool gc_widescreen_on(const GameSettings& game, const std::string& id, const GcConsoleSettings& console) {
    if (gc_widescreen_off(id) != GcWidescreenOff::no) return false;
    if (game.gc_widescreen == "16:9") return true;
    if (game.gc_widescreen == "game") return false;
    return console.aspect == "16:9";
}

TvShape gc_tv_shape(const GameSettings& game, const std::string& id, const GcConsoleSettings& console) {
    if (gc_widescreen_on(game, id, console)) return TvShape::Wide;
    // A choice saved for a game on the off list counts for nothing, as in
    // gc_widescreen_on: Settings' aspect is what is left for it.
    const bool own_choice = gc_widescreen_off(id) == GcWidescreenOff::no;
    if (own_choice && game.gc_widescreen == "game") return TvShape::Console;
    return console.aspect == "16:9" ? TvShape::Wide : TvShape::FourThree;
}

TvShape wii_tv_shape(int aspect) {
    return aspect == 0 ? TvShape::FourThree : aspect == 1 ? TvShape::Wide : TvShape::Console;
}

std::string default_aspect(const std::string& settings_aspect, bool virtual_console, bool wii_u) {
    return virtual_console && wii_u ? "4:3" : settings_aspect;
}

bool gc_progressive_on(const GameSettings& game, const std::string& id, const GcConsoleSettings& console) {
    if (gc_pal_game(id)) return false;
    if (game.gc_progressive == "480p") return true;
    if (game.gc_progressive == "game" || game.gc_progressive == "240p") return false;
    // Settings' 240p wins over the Wii's 480p setting.
    if (console.video_mode == "240p") return false;
    // Both have to say so: the Wii set to 480p and a component cable seen,
    // as for a Wii game (boot.cpp) and as a GameCube offers 480p only with
    // the cable in. The setting alone was on in a tester's Wii whose
    // picture then stayed black (Super Mario Eclipse, 2610-454): a setting
    // outlives the cable it was made with. The cable alone may go to a TV
    // that takes only 480i (many CRTs with component inputs), and the
    // game is told yes without asking. An adapter that does not report as
    // a component cable takes On (480p).
    return console.wii_progressive && console.component_cable;
}

bool gc_line240_on(const GameSettings& game, const std::string& id, const GcConsoleSettings& console) {
    if (gc_pal_game(id)) return false;
    if (game.gc_progressive == "240p") return true;
    if (game.gc_progressive != "global") return false;
    return console.video_mode == "240p";
}

bool gc_sixty_hz_on(const GameSettings& game, const std::string& id) {
    // US and Japanese games are 60 Hz already.
    return gc_pal_game(id) && game.gc_speed == "60";
}

GcTvSignal gc_tv_signal(const GameSettings& game, const std::string& id, const GcConsoleSettings& console) {
    std::string chosen = game.video_mode == "global" ? console.video_mode : game.video_mode;
    if (chosen == "system") chosen = console.wii_video;
    if (gc_pal_game(id)) {
        if (!gc_sixty_hz_on(game, id)) return GcTvSignal::Pal50;
        return chosen == "ntsc" ? GcTvSignal::Ntsc : GcTvSignal::Pal60;
    }
    // 480p is NTSC's own picture.
    if (gc_progressive_on(game, id, console)) return GcTvSignal::Ntsc;
    // 240p is 60 Hz like 480i, so it can keep PAL 60's colours (an RGB SCART
    // cable shows NTSC red or without colour). Unless a signal is picked
    // (NTSC, PAL 60, PAL 50), it follows the Wii's own TV setting, as a Wii
    // game's 240p does (boot.cpp): a tester's PAL 60 Wii got NTSC from a US
    // game in 240p.
    const bool signal_picked = chosen == "ntsc" || chosen == "pal60" || chosen == "pal50";
    if (gc_line240_on(game, id, console) && !signal_picked) chosen = console.wii_video;
    const bool wants_pal = chosen == "pal60" || chosen == "pal50";
    return wants_pal ? GcTvSignal::Pal60 : GcTvSignal::Ntsc;
}

const char* gc_tv_signal_name(GcTvSignal signal) {
    switch (signal) {
        case GcTvSignal::Pal50: return "PAL 50 Hz";
        case GcTvSignal::Pal60: return "PAL 60 Hz";
        case GcTvSignal::Ntsc: break;
    }
    return "NTSC";
}

unsigned gc_volume_boost_db(const GameSettings& game) {
    if (game.gc_volume == "3") return 3;
    if (game.gc_volume == "6") return 6;
    return 0;
}

std::string gc_picture_width(const GameSettings& game, const GcConsoleSettings& console) {
    const std::string& chosen = game.gc_width == "global" ? console.video_width : game.gc_width;
    for (const char* name : {"framebuffer", "704", "720"})
        if (chosen == name) return chosen;
    return "game";
}

int gc_language_number(const GameSettings& game, const GcConsoleSettings& console) {
    if (game.gc_language == "game") return -1;
    if (game.gc_language != "global") return gc_sram_language(game.gc_language);
    // Settings' names (gamelang.hpp) of the GameCube's six languages, in
    // kGcLanguages' order; Japanese, Chinese and Korean are not among them.
    static const char* const kSettingsNames[] = {"en", "de", "fr", "es", "it", "nl"};
    for (int number = 0; number < 6; ++number)
        if (console.game_language == kSettingsNames[number]) return number;
    if (console.game_language != "console") return -1;
    // libogc's CONF_LANG_ENGLISH (1) to CONF_LANG_DUTCH (6) are the same
    // six in the same order.
    if (console.wii_language >= 1 && console.wii_language <= 6) return console.wii_language - 1;
    return -1;
}

bool needs_launch_pipeline(bool has_selected_packages, const std::string& save_mode) {
    return has_selected_packages || save_mode == "separate" || save_mode == "fresh" || save_mode == "emunand";
}

std::string effective_save_mode(const std::string& save_mode, const std::string& every_game) {
    if (save_mode != "global") return save_mode;
    return every_game == "emunand" ? "emunand" : "nand";
}

void PackIndex::add(const std::string& xml) {
    Package package;
    std::string error;
    DiscFilter filter;
    if (is_foreign_xml(xml)) return;
    if (parse_package(xml, package, error)) {
        filter = package.filter;
        // A pack for every game (Riivolution's Ocarina XML, codes.xml, has
        // no <id>) would tag every game as modded and leave the "games
        // with mods" filter nothing to filter: a tester's showed all.
        if (filter.game.empty()) return;
    } else {
        filter.game = sniff_game(xml);
        if (filter.game.empty()) return;  // no game named: not listed under any
    }
    add_filter(filter);
}

void PackIndex::add_filter(const DiscFilter& filter) {
    if (filter.game.empty()) return;
    DiscFilter badge_filter = filter;
    // Home's badge covers every revision and disc of the title.
    badge_filter.revision = -1;
    badge_filter.number = -1;
    filters_.push_back(std::move(badge_filter));
}

bool PackIndex::add_game(const std::string& game_id) {
    DiscFilter filter;
    filter.game = game_id;
    return try_push_back(filters_, std::move(filter));
}

bool PackIndex::has_packs(const std::string& game_id) const {
    DiscIdentity disc;
    disc.id = game_id;
    for (const DiscFilter& f : filters_) {
        if (f.matches(disc)) return true;
    }
    return false;
}

const char* LaunchPackage::local_mod_path() const {
    if (!valid || code_build()) return nullptr;
    const bool usb = path.compare(0, 5, "usb:/") == 0;
    if (!usb && path.compare(0, 4, "sd:/") != 0) return nullptr;
    const char* local = path.c_str() + (usb ? 4 : 3);
    const char* name = std::strrchr(local, '/') + 1;
    const auto prefix = name - local;
    for (const char* folder : {"/riivolution/", "/apps/riivolution/"}) {
        if (*name && std::strlen(folder) == static_cast<std::size_t>(prefix) &&
            strncasecmp(local, folder, prefix) == 0) return local;
    }
    return nullptr;
}

void LaunchModel::add(const std::string& file, const std::string& path, const std::string& xml,
                      const DiscIdentity* disc) {
    if (is_foreign_xml(xml)) return;  // not a pack: listed nowhere
    LaunchPackage p;
    p.file = file;
    p.path = path;
    std::string error;
    p.valid = parse_package(xml, p.package, error);
    if (!p.valid) {
        p.detail = error;
        const std::string game = sniff_game(xml);
        p.for_disc = disc == nullptr || game.empty() ||
                     (game.size() <= 6 && disc->id.compare(0, game.size(), game) == 0);
        if (!game.empty()) p.detail += " (for " + game + ")";
    } else {
        p.for_disc = disc == nullptr || p.package.filter.matches(*disc);
        std::size_t choices = 0;
        for (const Option& o : p.package.options) choices += o.choices.size();
        p.detail = std::to_string(p.package.options.size()) + " option(s), " + std::to_string(choices) +
                   " choice(s), " + std::to_string(p.package.patches.size()) + " patch definition(s)";
        if (!p.for_disc) p.detail += "; for " + (p.package.filter.game.empty() ? std::string("another disc") : p.package.filter.game);
        if (!p.package.warnings.empty()) {
            p.detail += "; " + std::to_string(p.package.warnings.size()) + " ignored: " + p.package.warnings.front();
        }
    }
    // Match once at scan time. The display name, option IDs and section
    // names can all be shared by distinct mods. Copies keep the XML path.
    const char* local = p.for_disc ? p.local_mod_path() : nullptr;
    if (local && packages.size() < UINT16_MAX) {
        const char* device = path.compare(0, 3, "sd:") == 0 ? "usb:" : "sd:";
        const auto offset = std::strlen(device);
        const auto length = offset + std::strlen(local);
        for (std::size_t i = 0; i < packages.size(); ++i) {
            LaunchPackage& other = packages[i];
            if (other.path.size() != length || other.path.compare(0, offset, device) != 0 ||
                !other.valid || !other.for_disc || other.code_build() || other.other_copy != UINT16_MAX ||
                strcasecmp(local, other.path.c_str() + offset) != 0) continue;
            p.other_copy = static_cast<std::uint16_t>(i);
            other.other_copy = static_cast<std::uint16_t>(packages.size());
            break;
        }
    }
    packages.push_back(std::move(p));
}

void LaunchModel::add_code_build(const std::string& file, const std::string& folder, const std::string& gct,
                                 const std::string& game_id, const DiscIdentity* disc) {
    LaunchPackage p;
    p.file = file;
    p.path = folder;
    p.gct_path = gct;
    p.valid = true;
    p.for_disc = disc == nullptr || disc->id == game_id;
    p.package.filter.game = game_id;
    p.detail = "code build for " + game_id;
    packages.push_back(std::move(p));
}

std::vector<const LaunchPackage*> LaunchModel::code_builds() const {
    std::vector<const LaunchPackage*> out;
    for (const LaunchPackage& p : packages)
        if (p.code_build() && p.enabled && p.valid && p.for_disc) out.push_back(&p);
    return out;
}

bool LaunchModel::set_enabled(std::size_t package, bool enabled) {
    if (package >= packages.size()) return false;
    LaunchPackage& p = packages[package];
    if (enabled && (!p.valid || !p.for_disc)) return false;
    p.enabled = enabled;
    // Most single-choice packages mean "turn this patch on".  Selecting
    // that one choice here removes an otherwise surprising second step in
    // the UI.  Leave richer packages alone: their choices can be mutually
    // exclusive or independently meaningful and must stay explicit.
    if (enabled) {
        if (p.other_copy != UINT16_MAX) packages[p.other_copy].enabled = false;
        select_simple_choice_on_enable(p, packages);
    }
    return true;
}

bool LaunchModel::keep_only_package(std::size_t package) {
    if (package >= packages.size() || !packages[package].enabled || !packages[package].valid) return false;
    bool changed = false;
    for (std::size_t i = 0; i < packages.size(); ++i) {
        if (i != package && packages[i].enabled) {
            set_enabled(i, false);
            changed = true;
        }
    }
    if (game.cheats) {
        game.cheats = false;
        changed = true;
    }
    return changed;
}

std::vector<LaunchModel::OptionRef> LaunchModel::merge_group(std::size_t package, std::size_t option) const {
    std::vector<OptionRef> group;
    if (package >= packages.size() || option >= packages[package].package.options.size()) return group;
    const Option& self = packages[package].package.options[option];
    const LaunchPackage& owner = packages[package];
    // A shared option can still span different packs. Use the enabled
    // copy of each, or the first in scan order when both are off.
    const auto inactive_copy = [&](std::size_t i) {
        const auto other = packages[i].other_copy;
        return other != UINT16_MAX && !packages[i].enabled && (packages[other].enabled || other < i);
    };
    if (self.id.empty() || !owner.valid || !owner.for_disc || inactive_copy(package)) return {{package, option}};
    for (std::size_t i = 0; i < packages.size(); ++i) {
        const LaunchPackage& p = packages[i];
        if (!p.valid || !p.for_disc || inactive_copy(i)) continue;
        for (std::size_t k = 0; k < p.package.options.size(); ++k) {
            const Option& o = p.package.options[k];
            if (i == package && k == option) {
                group.push_back({i, k});
            } else if (i != package && same_option(o, self)) {
                group.push_back({i, k});
                break;  // one copy per pack
            }
        }
    }
    return group;
}

bool LaunchModel::option_shown(std::size_t package, std::size_t option) const {
    for (const OptionRef& r : merge_group(package, option)) {
        if (r.package == package) return true;
        if (packages[r.package].enabled) return false;
    }
    return true;
}

bool LaunchModel::cycle(std::size_t package, std::size_t option, int direction) {
    if (package >= packages.size()) return false;
    LaunchPackage& p = packages[package];
    if (!p.valid || option >= p.package.options.size()) return false;
    const std::vector<OptionRef> group = merge_group(package, option);
    if (group.size() > 1) {
        // One list: off, then each pack's choices in pack order.
        std::vector<std::pair<OptionRef, std::size_t>> states{{group.front(), 0}};
        std::size_t at = 0;
        for (const OptionRef& r : group) {
            const Option& o = packages[r.package].package.options[r.option];
            for (std::size_t c = 1; c <= o.choices.size(); ++c) {
                if (at == 0 && o.selected == c && packages[r.package].enabled) at = states.size();
                states.push_back({r, c});
            }
        }
        const std::size_t n = states.size();
        at = direction >= 0 ? (at + 1) % n : (at + n - 1) % n;
        for (const OptionRef& r : group) {
            LaunchPackage& member = packages[r.package];
            Option& current = member.package.options[r.option];
            current.selected = 0;
            // The other drive is hidden from this list. Its XML may order
            // the options differently, so match the shared key, not the index.
            if (member.other_copy == UINT16_MAX) continue;
            for (Option& copy : packages[member.other_copy].package.options) {
                if (same_option(copy, current)) copy.selected = 0;
            }
        }
        if (at != 0) {
            const OptionRef r = states[at].first;
            packages[r.package].package.options[r.option].selected = states[at].second;
            set_enabled(r.package, true);
        }
        return true;
    }
    Option& o = p.package.options[option];
    const std::size_t states = o.choices.size() + 1;  // off plus each choice
    if (direction >= 0) {
        o.selected = (o.selected + 1) % states;
    } else {
        o.selected = (o.selected + states - 1) % states;
    }
    return true;
}

std::string LaunchModel::pack_save_owner() const {
    for (const LaunchPackage& p : packages) {
        if (!p.valid || !p.for_disc || !p.enabled) continue;
        for (const Option& o : p.package.options) {
            if (o.selected == 0 || o.selected > o.choices.size()) continue;
            for (const std::string& id : o.choices[o.selected - 1].patches) {
                const auto it = p.package.patches.find(id);
                if (it != p.package.patches.end() && !it->second.savegames.empty()) return p.file;
            }
        }
    }
    return "";
}

namespace {
bool enabled_for_disc(const LaunchPackage& pack) {
    return pack.valid && pack.for_disc && pack.enabled && !pack.code_build();
}

// An enabled pack for this disc that applies: something of it chosen, or
// no options at all (it applies as a whole). Code builds don't count.
bool pack_applies(const LaunchPackage& p) {
    if (!enabled_for_disc(p)) return false;
    for (const Option& option : p.package.options)
        if (option.selected != 0 && option.selected <= option.choices.size()) return true;
    return p.package.options.empty();
}
}  // namespace

std::string LaunchModel::pack_gc_controllers() const {
    for (const LaunchPackage& p : packages)
        if (!p.package.gc_controllers.empty() && pack_applies(p)) return p.package.gc_controllers;
    return "";
}

std::string gc_layout_file(const std::string& pack_path, const std::string& named, std::vector<std::string>* skipped) {
    // From the folder the pack's XML was read from, on its device
    // ("sd:/riivolution/truck/mod.xml": sd: and /riivolution/truck). A
    // network pack's device is its server's folder in the controls
    // cache, where its copy puts the layout and its gestures, laid out as
    // on the PC (wii/online/netpacks.cpp).
    const std::size_t colon = pack_path.find(':');
    const std::size_t slash = pack_path.find('/');
    const bool has_device = colon != std::string::npos && (slash == std::string::npos || colon < slash);
    std::string device = has_device ? pack_path.substr(0, colon + 1) : std::string();
    std::string rest = has_device ? pack_path.substr(colon + 1) : pack_path;
    const std::string cache = std::string(kNetworkPackCache) + "/";
    bool network = false;
    if (pack_path.compare(0, cache.size(), cache) == 0) {
        const std::size_t server_end = pack_path.find('/', cache.size());
        if (server_end != std::string::npos && server_end > cache.size()) {
            device = std::string(kNetworkControlsCache) + pack_path.substr(cache.size() - 1, server_end - cache.size() + 1);
            network = true;
            rest = pack_path.substr(server_end);
        }
    }
    const std::size_t last = rest.rfind('/');
    const std::string folder = last == std::string::npos || last == 0 ? "/" : rest.substr(0, last);
    std::string resolved;
    // One that climbs above the card's root from its folder, or is too
    // long a path once joined to it, is no file (the launch gives the next pack
    // that names a layout its turn).
    if (!resolve_path(folder, named, resolved)) {
        if (skipped != nullptr)
            skipped->push_back(pack_path + ": its riftwii-layout \"" + named +
                               "\" isn't a path on the card (it climbs above the card's root, or a network pack's server "
                               "folder, or is too long)");
        return "";
    }
    // One that comes to the card's root itself names a folder, not a
    // file (CodeRabbit CLI).
    if (resolved == "/" || resolved.empty()) {
        if (skipped != nullptr)
            skipped->push_back(pack_path + ": its riftwii-layout \"" + named +
                               "\" names the card's root, not a file");
        return "";
    }
    // A network layout's set has a folder of its own (riifs::copy_controls).
    if (!network) return device + resolved;
    std::string set_folder;
    // One the copy can't keep (a name the card can't take, or too long a
    // path) is skipped like any other, so it can't hide a later pack's
    // (CodeRabbit on GitHub, 17 Dec).
    if (!riifs::controls_set_folder(resolved, set_folder)) {
        if (skipped != nullptr)
            skipped->push_back(pack_path + ": its riftwii-layout \"" + named +
                               "\" can't be copied from the PC (a name the card can't take, or too long a path)");
        return "";
    }
    return device + set_folder + "/" + riifs::kControlsLayoutName;
}

std::string LaunchModel::pack_gc_layout(std::vector<std::string>* skipped) const {
    for (const LaunchPackage& p : packages) {
        if (!pack_applies(p)) continue;
        const std::string named = chosen_gc_layout(p.package);
        if (named.empty()) continue;
        const std::string file = gc_layout_file(p.path, named, skipped);
        if (!file.empty()) return file;
    }
    return "";
}

bool is_controller_form(const std::string& choice) {
    return choice == "classic" || choice == "nunchuk" || choice == "sideways" ||
           choice == "pointing" || choice == "gamecube";
}

std::string LaunchModel::effective_gc_controllers() const {
    if (is_controller_form(game.gc_controllers))
        return game.gc_controllers;
    const std::string from_pack = pack_gc_controllers();
    return from_pack.empty() ? "off" : from_pack;
}

bool LaunchModel::packs_patch_game() const {
    for (const LaunchPackage& p : packages)
        if (pack_applies(p)) return true;
    return false;
}

std::string LaunchModel::choice_name(std::size_t package, std::size_t option) const {
    if (package >= packages.size()) return "";
    const LaunchPackage& p = packages[package];
    if (!p.valid || option >= p.package.options.size()) return "";
    const std::vector<OptionRef> group = merge_group(package, option);
    if (group.size() > 1) {
        for (const OptionRef& r : group) {
            const Option& o = packages[r.package].package.options[r.option];
            if (packages[r.package].enabled && o.selected != 0 && o.selected <= o.choices.size())
                return o.choices[o.selected - 1].name;
        }
        return "Off";
    }
    const Option& o = p.package.options[option];
    if (o.selected == 0 || o.selected > o.choices.size()) return "Off";
    return o.choices[o.selected - 1].name;
}

std::vector<PackageChoices> LaunchModel::selections() const {
    std::vector<PackageChoices> out;
    for (const LaunchPackage& p : packages) {
        if (!p.enabled || !p.valid || !p.for_disc || p.code_build()) continue;
        PackageChoices s;
        s.xml_sd_path = p.path;
        for (const Option& o : p.package.options) {
            const std::string choice = (o.selected == 0 || o.selected > o.choices.size()) ? "" : o.choices[o.selected - 1].name;
            s.choices.emplace_back(option_key(o), choice);
        }
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<std::size_t> LaunchModel::packs_with_nothing_picked() const {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < packages.size(); ++i) {
        const LaunchPackage& p = packages[i];
        if (enabled_for_disc(p) && !pack_applies(p)) out.push_back(i);
    }
    return out;
}

SaveOverride resolve_save_override(const std::string& save_mode, const std::string& xml_dir,
                                   const std::string& game_id, const std::string& shared_nand) {
    SaveOverride none;
    if (!xml_dir.empty() || game_id.empty()) return none;
    if (save_mode == "separate") {
        const std::string dir = "sd:/riftwii/saves/" + game_id + "/clone";
        SaveOverride o;
        o.dir = dir;
        o.clone = true;
        o.note = "saves separate at " + dir + " (NAND progress cloned in once)";
        return o;
    }
    if (save_mode == "fresh") {
        const std::string dir = "sd:/riftwii/saves/" + game_id + "/fresh";
        SaveOverride o;
        o.dir = dir;
        o.clone = false;
        o.note = "saves separate at " + dir + " (fresh start)";
        return o;
    }
    // Shared with the other loaders that use this emulated NAND: the
    // Wii's save is copied in once, only when the folder has none for
    // this game yet (a save already there is the player's and stays). An
    // empty data folder is no save: the other loader makes it up front.
    if (save_mode == "emunand" && !shared_nand.empty()) {
        SaveOverride o;
        o.dir = shared_nand;
        o.clone = true;
        o.clone_into_empty = true;
        o.note = "saves in the shared emulated NAND at " + shared_nand + " (the Wii's save copied in when it has none)";
        return o;
    }
    return none;
}

std::string LaunchModel::save(const std::string& existing) const {
    // "nand" in a file means "global" (see save_mode), so a picked "On the
    // Wii" has a name of its own. An older RiftWii reads either as "nand".
    const std::string saves = save_mode == "nand" ? "wii" : save_mode;
    std::string text = "*riftwii*\tsaves\t" + saves + "\n";
    // Loader settings only where they differ from the defaults.
    if (game.cheats) text += "*riftwii*\tcheats\ton\n";
    text += serialize_cheat_choices(game);
    for (const std::string& name : game.cheat_names) text += "*riftwii*\tcheat\t" + clean(name) + "\n";
    if (game.video_width != "global") text += "*riftwii*\tvideo\t" + clean(game.video_width) + "\n";
    if (game.deflicker != "global") text += "*riftwii*\tdeflicker\t" + clean(game.deflicker) + "\n";
    if (game.borders != "global") text += "*riftwii*\tborders\t" + clean(game.borders) + "\n";
    if (game.video_mode != "global") text += "*riftwii*\tvideomode\t" + clean(game.video_mode) + "\n";
    if (game.language != "global") text += "*riftwii*\tgamelang\t" + clean(game.language) + "\n";
    if (game.cios != "global") text += "*riftwii*\tcios\t" + clean(game.cios) + "\n";
    if (game.server != "global") text += "*riftwii*\tserver\t" + clean(game.server) + "\n";
    if (game.region_video == "on") text += "*riftwii*\tregionvideo\ton\n";
    if (game.aspect != "global") text += "*riftwii*\taspect\t" + clean(game.aspect) + "\n";
    if (game.rumble == "off") text += "*riftwii*\trumble\toff\n";
    if (game.speaker == "off") text += "*riftwii*\tspeaker\toff\n";
    if (game.crash_logs == "off") text += "*riftwii*\tcrash_logs\toff\n";
    if (is_controller_form(game.gc_controllers))
        text += "*riftwii*\tgccontrollers\t" + game.gc_controllers + "\n";
    if (game.region_strings == "on") text += "*riftwii*\tregionstrings\ton\n";
    if (game.nand_source == "real" || game.nand_source == "emu")
        text += "*riftwii*\tnandsource\t" + game.nand_source + "\n";
    // Fast is the default while drive timing can freeze games on a Wii
    // (the ARAM streaming race); a "fast" saved before stays fast.
    if (game.gc_disc_reads == "drive") text += "*riftwii*\tgcdiscreads\tdrive\n";
    // "global", the default, is written as nothing.
    if (game.gc_card != "global") text += "*riftwii*\tgccard\t" + clean(game.gc_card) + "\n";
    if (game.gc_card == "named") text += "*riftwii*\tgccardname\t" + clean(game.gc_card_name) + "\n";
    // "global", the default, is written as nothing.
    if (game.gc_progressive == "480p" || game.gc_progressive == "240p" || game.gc_progressive == "game")
        text += "*riftwii*\tgcprogressive\t" + game.gc_progressive + "\n";
    if (game.gc_widescreen == "16:9" || game.gc_widescreen == "game")
        text += "*riftwii*\tgcwidescreen\t" + game.gc_widescreen + "\n";
    if (game.gc_language == "game" || gc_sram_language(game.gc_language) >= 0)
        text += "*riftwii*\tgclanguage\t" + game.gc_language + "\n";
    if (game.gc_sharp == "on") text += "*riftwii*\tgcsharp\ton\n";
    if (game.gc_width != "global") text += "*riftwii*\tgcwidth\t" + clean(game.gc_width) + "\n";
    if (game.gc_speed == "60") text += "*riftwii*\tgcspeed\t60\n";
    if (game.gc_volume == "3" || game.gc_volume == "6") text += "*riftwii*\tgcvolume\t" + game.gc_volume + "\n";
    if (game.wii_save_states) text += "*riftwii*\twiisavestates\ton\n";
    if (game.gc_save_states == "on") text += "*riftwii*\tgcsavestates\ton\n";
    if (game.gc_lan == "lan" || game.gc_lan == "host" || game.gc_lan == "join")
        text += "*riftwii*\tgclan\t" + game.gc_lan + "\n";
    if (game.gc_lan == "host" && game.gc_lan_public == "on") text += "*riftwii*\tgclanpublic\ton\n";
    if (!game.gc_lan_host.empty()) {
        GcLanTarget target;
        std::string ignored;
        if (parse_gc_lan_host(game.gc_lan_host, target, ignored))
            text += "*riftwii*\tgclanhost\t" + format_gc_lan_host(target) + "\n";
    }
    std::set<std::string> saved_packs;
    for (const LaunchPackage& p : packages) {
        // Only this game's packs: the file is per game ID, and another
        // game's pack could not be turned on here anyway.
        if (!p.valid || !p.for_disc) continue;
        const std::string file = clean(p.file);
        if (!existing.empty()) saved_packs.insert(file);
        text += file + "\t" + (p.enabled ? "on" : "off") + "\n";
        for (const Option& o : p.package.options) {
            const std::string choice = (o.selected == 0 || o.selected > o.choices.size()) ? "" : o.choices[o.selected - 1].name;
            text += file + "\t" + clean(option_key(o)) + "\t" + clean(choice) + "\n";
        }
    }
    // A drive may be unplugged or a pack may have been left out of the
    // scan. Keep its choices without activating it on this launch.
    LineReader lines(existing);
    std::string line;
    while (lines.next(line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t tab = line.find('\t');
        if (tab == std::string::npos || tab == 0) continue;
        const std::string file = line.substr(0, tab);
        if (file == "*riftwii*" || saved_packs.count(file) != 0) continue;
        text += line + '\n';
    }
    return text;
}

void LaunchModel::forget_game_choices() {
    save_mode = "global";
    game = GameSettings{};
}

void LaunchModel::restore(const std::string& text) {
    // Apply choices before package on/off state.  A legacy enabled simple
    // package may have an explicitly saved empty choice from before the
    // one-choice convenience existed; normalize that exact shape after all
    // records are known, regardless of their line ordering.
    std::vector<int> restored_enabled(packages.size(), -1);
    // The line each pack's record starts on: save() writes the packs the
    // last scan found before the kept lines of absent ones, so an earlier
    // record holds the newer pick of an option two packs share.
    std::vector<std::size_t> first_line(packages.size(), SIZE_MAX);
    std::size_t line_number = 0;
    LineReader lines(text);
    std::string line;
    while (lines.next(line)) {
        ++line_number;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        const std::size_t t1 = line.find('\t');
        if (t1 == std::string::npos) continue;
        const std::string file = line.substr(0, t1);
        if (file == "*riftwii*") {
            // Reserved for loader settings (a package file with this exact
            // name would collide, which FAT allows but nobody does).
            // Unknown settings stay untouched.
            const std::size_t t2 = line.find('\t', t1 + 1);
            if (t2 == std::string::npos) continue;
            const std::string key = line.substr(t1 + 1, t2 - t1 - 1);
            const std::string value = line.substr(t2 + 1);
            if (key == "saves") {
                if (value == "nand" || value == "global") save_mode = "global";
                else if (value == "wii") save_mode = "nand";
                else if (value == "separate" || value == "fresh" || value == "emunand") save_mode = value;
            } else if (key == "cheats") {
                game.cheats = value == "on";
            } else if (restore_cheat_choice(game, key, value)) {
                // Cheat files and their picks share the bounded data parser.
            } else if (key == "cheat") {
                if (!value.empty()) game.cheat_names.insert(value);
            } else if (key == "video" && !value.empty()) {
                game.video_width = value;
            } else if (key == "deflicker" && !value.empty()) {
                game.deflicker = value;
            } else if (key == "borders" && !value.empty()) {
                game.borders = value;
            } else if (key == "videomode" && !value.empty()) {
                game.video_mode = value;
            } else if (key == "gamelang" && !value.empty()) {
                game.language = value;
            } else if (key == "cios" && !value.empty()) {
                game.cios = value;
            } else if (key == "server" && !value.empty()) {
                game.server = value;
            } else if (key == "regionvideo") {
                game.region_video = value == "on" ? "on" : "off";
            } else if (key == "aspect") {
                game.aspect = value == "4:3" || value == "16:9" || value == "game" ? value : "global";
            } else if (key == "rumble") {
                game.rumble = value == "off" ? "off" : "on";
            } else if (key == "speaker") {
                game.speaker = value == "off" ? "off" : "on";
            } else if (key == "crash_logs") {
                game.crash_logs = value == "off" ? "off" : "on";
            } else if (key == "gccontrollers") {
                game.gc_controllers = is_controller_form(value) ? value : "off";
            } else if (key == "regionstrings") {
                game.region_strings = value == "on" ? "on" : "off";
            } else if (key == "nandsource") {
                game.nand_source = value == "real" || value == "emu" ? value : "auto";
            } else if (key == "gcdiscreads") {
                game.gc_disc_reads = value == "drive" ? "drive" : "fast";
            } else if (key == "gccard") {
                game.gc_card = value == "own" || value == "shared" || value == "real" || value == "real_b" ||
                                       value == "real_b_as_a" ||
                                       value == "nintendont" || value == "dolphin" || value == "named"
                                   ? value
                                   : "global";
            } else if (key == "gccardname") {
                // Untrusted (a file on the card): only a clean name, else none.
                game.gc_card_name = gc_card_name_clean(value);
            } else if (key == "gcprogressive") {
                game.gc_progressive = value == "480p" || value == "240p" || value == "game" ? value : "global";
            } else if (key == "gcwidescreen") {
                game.gc_widescreen = value == "16:9" || value == "game" ? value : "global";
            } else if (key == "gclanguage") {
                game.gc_language = value == "game" || gc_sram_language(value) >= 0 ? value : "global";
            } else if (key == "gcsharp") {
                game.gc_sharp = value == "on" ? "on" : "off";
            } else if (key == "gcwidth") {
                const bool known = value == "game" || value == "framebuffer" || value == "704" || value == "720";
                game.gc_width = known ? value : "global";
            } else if (key == "gcspeed") {
                game.gc_speed = value == "60" ? "60" : "50";
            } else if (key == "gcvolume") {
                game.gc_volume = value == "3" || value == "6" ? value : "off";
            } else if (key == "wiisavestates") {
                game.wii_save_states = value == "on";
            } else if (key == "gcsavestates") {
                game.gc_save_states = value == "on" ? "on" : "off";
            } else if (key == "gclan") {
                game.gc_lan = (value == "lan" || value == "host" || value == "join") ? value : "off";
            } else if (key == "gclanpublic") {
                game.gc_lan_public = value == "on" ? "on" : "off";
            } else if (key == "gclanhost") {
                GcLanTarget target;
                std::string ignored;
                game.gc_lan_host = parse_gc_lan_host(value, target, ignored) ? format_gc_lan_host(target) : std::string();
            }
            continue;
        }
        std::size_t index = packages.size();
        for (std::size_t i = 0; i < packages.size(); ++i) {
            if (packages[i].file == file) {
                index = i;
                break;
            }
        }
        if (index == packages.size() || !packages[index].valid) continue;
        first_line[index] = std::min(first_line[index], line_number);
        const std::size_t t2 = line.find('\t', t1 + 1);
        if (t2 == std::string::npos) {
            const std::string state = line.substr(t1 + 1);
            if (state == "on") restored_enabled[index] = 1;
            else if (state == "off") restored_enabled[index] = 0;
            continue;
        }
        const std::string option = line.substr(t1 + 1, t2 - t1 - 1);
        const std::string choice = line.substr(t2 + 1);
        std::string error;
        select_choice(packages[index].package, option, choice, error);  // unknown: ignored
    }
    for (std::size_t i = 0; i < packages.size(); ++i) {
        if (restored_enabled[i] < 0) continue;
        if (restored_enabled[i] != 0 && packages[i].for_disc) {
            packages[i].enabled = true;
        } else {
            // Package Off is non-destructive: leave every saved choice as it
            // was, including the one choice of a simple package.
            packages[i].enabled = false;
        }
    }
    // Older menus could save both switches on after cycling into the
    // second copy. Prefer the one with a real pick, then the newer record.
    for (std::size_t i = 0; i < packages.size(); ++i) {
        LaunchPackage& p = packages[i];
        // All switches must be known before checking for a shared pick.
        if (p.enabled && restored_enabled[i] > 0) select_simple_choice_on_enable(p, packages);
        if (!p.enabled || p.other_copy == UINT16_MAX || p.other_copy >= i) continue;
        LaunchPackage& other = packages[p.other_copy];
        if (!other.enabled) continue;
        const bool picked = pack_applies(p);
        const bool other_picked = pack_applies(other);
        const bool keep = picked != other_picked ? picked : first_line[i] < first_line[p.other_copy];
        if (keep) other.enabled = false;
        else p.enabled = false;
    }
    keep_one_pick_per_shared_option(first_line);
}

void LaunchModel::keep_one_pick_per_shared_option(const std::vector<std::size_t>& first_line) {
    // Picking a shared option clears the other packs' copies (cycle), but a
    // pack missing from a scan kept its old pick in the file. Restoring both
    // would play two choices of one option. A pick in a pack that is on
    // wins over one in a pack that is off (which plays nothing); between
    // equals, the earlier, newer record.
    const auto better = [&](const OptionRef& a, const OptionRef& b) {
        const bool a_on = packages[a.package].enabled;
        const bool b_on = packages[b.package].enabled;
        if (a_on != b_on) return a_on;
        return first_line[a.package] < first_line[b.package];
    };
    for (std::size_t i = 0; i < packages.size(); ++i) {
        for (std::size_t k = 0; k < packages[i].package.options.size(); ++k) {
            if (packages[i].package.options[k].selected == 0) continue;
            const std::vector<OptionRef> group = merge_group(i, k);
            if (group.size() < 2) continue;
            std::size_t keep = group.size();
            for (std::size_t g = 0; g < group.size(); ++g) {
                const OptionRef& r = group[g];
                if (packages[r.package].package.options[r.option].selected == 0) continue;
                if (keep == group.size() || better(r, group[keep])) keep = g;
            }
            for (std::size_t g = 0; g < group.size(); ++g) {
                if (g != keep) packages[group[g].package].package.options[group[g].option].selected = 0;
            }
        }
    }
}

std::string gc_card_file_of(const GameSettings& game, const std::string& settings_card, const std::string& game_id) {
    const std::string file = gc_card_file(game_id, gc_card_effective(game, settings_card), game.gc_card_name);
    return file.empty() ? gc_card_path(game_id, false) : file;
}

std::string gc_card_effective(const GameSettings& game, const std::string& settings_card) {
    // A named card with no usable name (a hand-edited file, a missing
    // gccardname line) follows Settings, as an unknown choice does.
    const bool named_without_name = game.gc_card == "named" && game.gc_card_name.empty();
    if (game.gc_card != "global" && !named_without_name) return game.gc_card;
    if (settings_card == "shared" || settings_card == "real" || settings_card == "real_b") return settings_card;
    return "own";
}

}  // namespace riftwii
