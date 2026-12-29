// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "riftwii/patch.hpp"

namespace riftwii {

// Where network (RiiFS) packs are copied on the card, a folder per server
// ("sd:/riftwii/riifs/192.168.1.20_1137/riivolution/x.xml"), laid out as on
// the server (wii/online/netpacks.hpp).
constexpr const char* kNetworkPackCache = "sd:/riftwii/riifs";
// A network pack's controls (its layout and gestures), kept apart from its
// patches and saves: <this>/<server folder>/<path on the PC>.
constexpr const char* kNetworkControlsCache = "sd:/riftwii/riifs-controls";

// What a frontend hands the compiler for one package: its path and the
// choices to apply over the package's defaults (option as "Section/Option",
// choice by name, "" for off; see select_choice).
struct PackageChoices {
    std::string xml_sd_path;
    std::vector<std::pair<std::string, std::string>> choices;
    // A network pack's XML the player said yes to (LaunchPackage); empty for
    // a pack on the card or a USB drive.
    std::string accepted_hash = {};
};

// Whether the pack whose XML is at `path` was copied from a PC.
bool is_network_pack(const std::string& path);
// What names one version of a pack's XML: its text's SHA-256, lower-case hex.
std::string pack_xml_hash(const std::string& xml);
// Whether a pack can put code of its own in the game: a <memory> patch, or
// the game's program replaced by name or by a folder's file.
bool pack_can_carry_code(const Package& package);
// Whether the launch may use this pack as `xml` reads now: a network pack
// plays only with the XML the player said yes to. The words for the player
// are the app's (RefuseNetworkPack in wii/online/netpacks.hpp).
enum class NetworkPackAnswer {
    Allowed,     // or not a network pack
    NotAsked,    // the player never said yes to it
    HasChanged,  // since the player's yes
};
NetworkPackAnswer network_pack_answer(const PackageChoices& pack, const std::string& xml);
// The XML of the pack `file` a game's choices file says yes to, "" for none.
std::string accepted_pack_hash(const std::string& choices_text, const std::string& file);

// One package as the frontend shows it.
struct LaunchPackage {
    std::string file;      // "mod.xml"
    std::string path;      // where it was read from ("sd:/riivolution/mod.xml")
    bool valid = false;    // parsed
    std::string detail;    // the parse error, or a summary
    bool for_disc = true;  // its filter matches the disc (true when no disc is known)
    bool enabled = false;  // chosen for launch
    Package package;       // its options carry the current choices
    // A code build instead of an XML pack: a mod made of Gecko codes that
    // load its files while the game runs (a Project+ build, for one). Its
    // code file; `path` is its folder. No options, never compiled.
    std::string gct_path;
    bool code_build() const { return !gct_path.empty(); }
    // A network pack only (empty for the others): its XML as read now, and
    // the one the player said yes to by turning it on or at Start.
    std::string xml_hash;
    std::string accepted_hash;
};

// Visibility on the mods screen: only packs made for the selected game.
// A pack that fails to parse is judged by the game its <id> names in the
// raw text, and shown (with its error) only when that matches or cannot
// be read; packs for a different game are hidden, never merely greyed.
inline bool show_package(const LaunchPackage& p) { return p.for_disc; }

// Full physical/image identity used for package filters and for binding a
// preflight plan to the disc that was actually compiled.
bool same_disc_identity(const DiscIdentity& left, const DiscIdentity& right);

// True when a selected save mode or package needs compilation/resident setup.
// Both GUI and autorun use this so a plain Separate/Fresh boot cannot bypass
// the save redirect through the direct boot path.
bool needs_launch_pipeline(bool has_selected_packages, const std::string& save_mode);

// The save mode a launch uses: a game's own choice, or for "global"
// (the game follows Settings) Settings' choice for every game, which is
// "nand" or "emunand" (#487); anything else there is "nand".
std::string effective_save_mode(const std::string& save_mode, const std::string& every_game);

// The UI's save handling for one game, persisted with its choices:
// "global" (Settings' choice for every game, effective_save_mode),
// "nand" (the Wii saves as usual), "separate" (an SD folder the NAND save
// is cloned into once), "fresh" (a distinct persistent folder, started empty),
// "emunand" (the emulated NAND folder other loaders keep on the SD card or
// the USB drive, riftwii/sharednand.hpp: shared with them, the NAND save
// cloned in once).
struct SaveOverride {
    std::string dir;   // sd:/ or usb:/ folder, empty when nothing is overridden
    bool clone = false;
    // The clone also fills a data folder that exists but holds no save:
    // the shared emulated NAND's other loader makes the game's folder at
    // every launch, before the game has saved anything.
    bool clone_into_empty = false;
    std::string note;  // one log line when dir is set
};

// The name a pack's author gave it: the section all its options sit in
// (Riivolution's menu shows the same), e.g. "RiiPlay Expansion Pack" for
// WiiPlay.xml. Empty when its options sit in more than one section or in
// none, for code builds and for packs that cannot be read: the menu then
// shows the file's name.
std::string pack_title(const LaunchPackage& p);

// Folder the title's saves are served from when the UI asks for separation
// and no <savegame external> patch claimed one (XML wins): an empty dir
// means no override. An empty game_id means no override. `shared_nand` is
// the folder "emunand" uses (shared_nand_folder); empty, no override.
SaveOverride resolve_save_override(const std::string& save_mode, const std::string& xml_dir,
                                   const std::string& game_id, const std::string& shared_nand = std::string());

// Which games have packs, from one pass over the XML files: the game
// grid's MODS tag and its "games with mods" filter. A listed image's
// revision and disc number are unknown until it is opened, so only the
// ID is matched here; the mods screen still applies the full filter. A
// pack that fails to parse counts for the game its <id> names, if any. A
// pack with no game ID (one for every game, like Riivolution's Ocarina
// XML) counts for none: it still shows on each game's Mods page.
class PackIndex {
public:
    void add(const std::string& xml);
    void add_filter(const DiscFilter& filter);
    // A code build's game, or one remembered with mods. False when there
    // is no memory for it (the Wii build has no exceptions to throw).
    bool add_game(const std::string& game_id);
    bool has_packs(const std::string& game_id) const;
    std::size_t size() const { return filters_.size(); }

private:
    std::vector<DiscFilter> filters_;
};

bool is_controller_form(const std::string& choice);

// Loader settings for one game besides its packs. "global" means the
// Settings screen's default.
struct GameSettings {
    bool cheats = false;                // apply the cheats picked below
    std::set<std::string> cheat_names;  // by name, as in the game's cheat file
    std::string cheat_source;
    std::map<std::string, std::set<std::string>> cheat_picks;
    void select_cheat_source(const std::string& path);
    std::string video_width = "global"; // or a riftwii/videopatch.hpp name
    std::string deflicker = "global";
    std::string borders = "global";     // or "keep", "remove", "remove_all"
    std::string video_mode = "global";  // or a VideoMode name
    std::string language = "global";    // or a riftwii/gamelang.hpp name
    std::string cios = "global";        // or "auto", "248" ... "252"
    std::string server = "global";      // or a riftwii/wfcpatch.hpp name
    std::string region_video = "off";   // "on": the Region video fix (gx_region_video_fix)
    std::string aspect = "global";      // Settings' (LoaderSettings::aspect), or "game", "4:3", "16:9" (gx_force_aspect)
    std::string rumble = "on";          // "off": gx_rumble_off
    std::string speaker = "on";         // "off": gx_speaker_off
    std::string crash_logs = "on";      // "off": leave the game's crash handler alone
    // GameCube controllers in a Wii game (#587), the menu's "Controllers act
    // as": "off", its Default, leaves them as they are unless an enabled
    // pack asks for a form (pack_gc_controllers), which it then takes;
    // "classic": each one is a Classic Controller on its
    // own Wii Remote channel (runtime/rtgcwii.h); "nunchuk": each one is a
    // Wii Remote with a Nunchuk there; "sideways": a Wii Remote held
    // sideways; "pointing": a Wii Remote held upright, pointed at the screen;
    // "gamecube": the other way round (#658), each real Classic
    // Controller plays as a GameCube controller (in the first free port,
    // kept for the session).
    std::string gc_controllers = "off";
    std::string region_strings = "off"; // "on": the Region strings fix (gx_country_strings)
    std::string nand_source = "auto";
    // A GameCube game's disc reads: "drive" take a GameCube drive's time
    // (some games count on it), "fast" come at the SD card's speed.
    std::string gc_disc_reads = "fast";
    // A GameCube game's memory card: "own" is the game's own file, "shared"
    // one card for all the games of its encoding (gc_card_path).
    // global (Settings' GameCube memory card), own, shared, real (the real
    // card in slot A), real_b (this game's own card in slot A and the real
    // card in slot B), real_b_as_a (the real card in slot B as the game's
    // slot A, for a game that only looks there), nintendont, dolphin,
    // named (the player's named card gc_card_name, riftwii/gccard.hpp).
    std::string gc_card = "global";
    // The named card's name, when gc_card is "named"; always a clean name
    // (gc_card_name_clean) or "". "named" with "" plays as "global" does
    // (gc_card_effective), and the game's page shows it as Default.
    std::string gc_card_name;
    // A GameCube game's picture and language (gcnative.cpp does each).
    // "global", the default, follows Settings and the Wii's own settings
    // as a Wii game's rows do (GcConsoleSettings, resolved below); "game"
    // is the game's own whatever those say.
    // "480p": progressive scan, for a US or Japanese game on a component cable;
    // "240p": every other line of the game's 480-line picture, progressive, for a CRT;
    std::string gc_progressive = "global";
    // "16:9": the game's 3D drawn for a widescreen TV;
    std::string gc_widescreen = "global";
    // one of kGcLanguages: the language the game is told the console's
    // GameCube settings say, for this game only.
    std::string gc_language = "global";
    // Sharper picture: "on" copies every line as it is, without the
    // game's blur (riftwii/gcvideo.hpp); "off" is the game as made.
    std::string gc_sharp = "off";
    // Picture width: "global" follows Settings' Picture width as a Wii
    // game's row does, or "game", "framebuffer", "704", "720"
    // (riftwii/videopatch.hpp's names), drawn centred.
    std::string gc_width = "global";
    // Game speed, for a European game: "60" tells it the console's TV
    // takes 60 Hz, so a game with a 60 Hz mode of its own plays in it;
    // "50" is the game as made.
    std::string gc_speed = "50";
    // Volume boost, for a quiet game: "3" or "6" makes all its sound
    // that many decibels louder (runtime/gc/gc_volume.h); "off" is the
    // game as made.
    std::string gc_volume = "off";
    // GameCube Broadband Adapter LAN play (docs/GCNET.md, stage 4):
    // "off" (default), "lan" (this network), "host" (host over the internet),
    // "join" (join a host over the internet at gc_lan_host).
    std::string gc_lan = "off";
    std::string gc_lan_host;
    // Host over the internet: "off" keeps the room unlisted (only friends
    // with its code can find it); "on" lists it on riftwii.com/rooms and in
    // Discord (the meeting server fixes this when the room is created, so it
    // is a setting rather than a choice on the room screen).
    std::string gc_lan_public = "off";
};

// The GameCube's languages in the order of their number in its settings
// (the SRAM's language byte, as YAGCD lists it), by GameSettings name.
inline const char* const kGcLanguages[] = {"english", "german", "french", "spanish", "italian", "dutch"};

// The SRAM language number for a GameSettings::gc_language name; -1 for
// "game" or a name that is not one of kGcLanguages.
int gc_sram_language(const std::string& name);

// A GameCube game made for a PAL television (its ID's fourth letter): its
// picture is 50 Hz or 576 lines, never NTSC's 480.
bool gc_pal_game(const std::string& id);

// The memory card a GameCube game uses: its own choice, or for "global"
// Settings' (`settings_card`: own, shared, real or real_b; anything else
// is own). "named" comes only from the game's own choice, with
// game.gc_card_name naming the card (riftwii/gccard.hpp's gc_card_file).
std::string gc_card_effective(const GameSettings& game, const std::string& settings_card);
// The emulated card file a GameCube game's saves go to for its choices
// and Settings' card (riftwii/gccard.hpp's gc_card_file): its own, the
// shared or its named card; for a real card or another loader's, its own
// card, the one RiftWii keeps for it on the SD card.
std::string gc_card_file_of(const GameSettings& game, const std::string& settings_card, const std::string& game_id);

// What a GameCube game's "global" options follow: Settings' choices for
// every game and the Wii's own settings (the menu and the loader read
// them from the console; a test sets them by hand).
struct GcConsoleSettings {
    std::string aspect = "game";            // LoaderSettings::aspect: "game" (the Wii's TV setting), "4:3", "16:9"
    std::string game_language = "console";  // LoaderSettings::game_language (riftwii/gamelang.hpp names)
    bool wii_widescreen = false;            // the Wii's TV is set to 16:9
    bool wii_progressive = false;           // the Wii's 480p setting is on
    bool component_cable = false;           // the video hardware says a component cable is plugged in
    int wii_language = -1;                  // the Wii's language, as libogc's CONF_LANG_* number
    std::string video_width = "game";       // LoaderSettings::video_width (riftwii/videopatch.hpp names)
    std::string video_mode = "game";        // LoaderSettings::video_mode: "240p" there makes Default 240p
    // The Wii's own TV setting, for Video mode's "system": "ntsc", "pal50",
    // "pal60" (a European Wii set to 60 Hz) or "mpal".
    std::string wii_video = "ntsc";
};

// Whether the game's 3D is drawn for 16:9: "16:9" yes, "game" no,
// "global" follows Settings. Games on gxpatches.hpp's gc_widescreen_off
// list always keep their own picture.
bool gc_widescreen_on(const GameSettings& game, const std::string& id, const GcConsoleSettings& console);

// The shape a Wii U shows a game's picture in (wii/core/tvshape.hpp).
// Console: the Wii side's own TV setting, as RiftWii finds it.
enum class TvShape { Console, FourThree, Wide };

// For a GameCube game, which draws for a 4:3 TV: 4:3 on Default, and the
// whole screen where its picture is widened, where the player picked the
// game's own (its picture stretched, for a game with a 16:9 mode of its
// own) or where Settings' aspect is 16:9.
TvShape gc_tv_shape(const GameSettings& game, const std::string& id, const GcConsoleSettings& console);

// For a Wii game or channel, from its Aspect ratio as the launch has it:
// -1 the game's own, 0 4:3, 1 16:9.
TvShape wii_tv_shape(int aspect);

// What Default ("global") of a Wii game's or channel's Aspect ratio comes
// to: Settings' aspect, but 4:3 for a Virtual Console game on a Wii U. Its
// picture is a 4:3 console's and can't be drawn wider, so anything else
// there only stretches it.
std::string default_aspect(const std::string& settings_aspect, bool virtual_console, bool wii_u);

// Held back from this release, to come back in a PR of its own: on a Wii,
// "As on a GameCube" loading still freezes Super Mario Eclipse at its
// welcome scene. While a switch is off, its row is hidden from the game
// page and the launch ignores the choice; a choice already saved in a
// game's settings is kept for then.
constexpr bool kGcDriveTimingReady = false;

// Whether the game gets 480p: "480p" yes, "game" no, "global" when the
// Wii's own 480p setting is on and a component cable is plugged in. Never
// for a PAL game (gc_pal_game).
bool gc_progressive_on(const GameSettings& game, const std::string& id, const GcConsoleSettings& console);

// Whether the game gets 240p: "240p" yes, "480p" and "game" no,
// "global" when Settings > Picture > Video mode is 240p (a CRT player's
// choice for every game). It wins over Default's 480p. Never for a PAL
// game, as 480p: its picture is 576 lines.
bool gc_line240_on(const GameSettings& game, const std::string& id, const GcConsoleSettings& console);

// Whether a European game (gc_pal_game) is told the TV takes 60 Hz.
bool gc_sixty_hz_on(const GameSettings& game, const std::string& id);

// The colour signal the Wii's video encoder sends while a GameCube game
// runs. The game sets up only the VI (lines and timing); the encoder keeps
// what RiftWii sets just before the game starts, so this is the only say
// RiftWii has in it. libogc's EuRGB60 mode writes the VI exactly as NTSC
// does and differs only in the encoder (the PAL colour flag and the
// EuRGB60 filter), so an NTSC game handed over in it goes out as PAL 60
// unchanged. A 50 Hz picture can't be made from a 60 Hz game, or the other
// way round.
enum class GcTvSignal { Ntsc, Pal50, Pal60 };

// Settings > Picture > Video mode (or the game's own, when not "global";
// "system" is the Wii's own TV setting) for a GameCube game:
//  - an NTSC or Japanese game goes out as NTSC, or as PAL 60 for "pal60"
//    and "pal50" (the nearest a 60 Hz game can come to PAL 50). 480p stays
//    NTSC, its own picture. 240p, unless one of those is picked, follows
//    the Wii's TV setting: PAL 60 on a Wii set to PAL, as a Wii game gets.
//  - a European game goes out as PAL 50 when it runs at 50 Hz (its Game
//    speed); at 60 Hz, as PAL 60, or NTSC for "ntsc".
GcTvSignal gc_tv_signal(const GameSettings& game, const std::string& id, const GcConsoleSettings& console);
const char* gc_tv_signal_name(GcTvSignal signal);

// The game's Volume boost in decibels: 0 (off), 3 or 6.
unsigned gc_volume_boost_db(const GameSettings& game);

// The picture width the game gets, as a riftwii/videopatch.hpp name:
// the game's pick, or Settings' for "global" ("game" for anything else).
std::string gc_picture_width(const GameSettings& game, const GcConsoleSettings& console);

// The SRAM language number the game is told (kGcLanguages' order), or -1
// for the console's GameCube setting as it is. "global": Settings' game
// language when it is one of the GameCube's six, the Wii's own language
// when Settings says the console's, else -1.
int gc_language_number(const GameSettings& game, const GcConsoleSettings& console);

// The file a pack at `pack_path` (its XML's path) means by its
// riftwii-layout `named`, as LaunchModel::pack_gc_layout finds it; empty
// where it names no usable file (above the card's root, the root itself,
// or one a network copy can't keep), said in `skipped` if given.
std::string gc_layout_file(const std::string& pack_path, const std::string& named,
                           std::vector<std::string>* skipped = nullptr);

// The frontend's state: the packages found, which are enabled and what
// each option is set to. Pure data so the host tests cover it; the Wii
// side lists the directory, draws and boots.
class LaunchModel {
public:
    std::vector<LaunchPackage> packages;
    // "global" until the game's page picks one (see SaveOverride). Files
    // from before #487 always wrote "nand", picked or not, so that reads
    // as "global"; a picked "On the Wii" is written as "wii".
    std::string save_mode = "global";
    GameSettings game;

    // Parses `xml` into a package entry. A package whose filter does not
    // match `disc` (when given) is kept, marked not for this disc, and
    // never enabled. Parse failures leave the entry invalid with the error
    // in `detail`.
    void add(const std::string& file, const std::string& path, const std::string& xml, const DiscIdentity* disc);
    // A code build for `game_id` (its code file is named after the game):
    // `file` names it in the choices file ("rex_/RSBE01.GCT"), `folder` is
    // where it lives, `gct` its code file.
    void add_code_build(const std::string& file, const std::string& folder, const std::string& gct,
                        const std::string& game_id, const DiscIdentity* disc);
    // The code files of the code builds turned on for this disc.
    std::vector<const LaunchPackage*> code_builds() const;

    // Enabling a package that is invalid or for another disc is refused.  A
    // package with exactly one off option and one choice selects that choice
    // on enable; packages with more choices or options remain explicit.
    bool set_enabled(std::size_t package, bool enabled);
    // An exclusive pack becoming active takes precedence over other packs
    // and cheats. Called after both pack switches and option changes.
    bool keep_only_package(std::size_t package);
    // The player says yes to a network pack as it is now. Turning a pack on
    // in the menu does it too; set_enabled alone doesn't, as launch files
    // and scans use it. Nothing for a pack on the card or a USB drive.
    void accept_network_pack(std::size_t package);
    // The network packs that are on without a yes to their XML as it is now:
    // never asked, or changed on the PC since.
    std::vector<std::size_t> network_packs_to_confirm() const;
    // Moves an option to its next (direction > 0) or previous choice,
    // wrapping through "off". Returns false for a bad index.
    //
    // Options that share an id and a section name across packs are one
    // option (as in Riivolution): stepping any of them walks every pack's
    // choices in pack order, and choosing one clears the others. Choosing
    // a choice of a pack that is off turns that pack on.
    bool cycle(std::size_t package, std::size_t option, int direction);
    // The name of an option's current choice ("Off" when disabled); for
    // a merged option, the choice picked in any enabled pack.
    std::string choice_name(std::size_t package, std::size_t option) const;
    // Every pack's copy of a merged option, in pack order (just this one
    // when it is not merged). Only valid packs for this disc take part.
    struct OptionRef {
        std::size_t package;
        std::size_t option;
    };
    std::vector<OptionRef> merge_group(std::size_t package, std::size_t option) const;
    // restore(): at most one pick per shared option, the earliest record's.
    void keep_one_pick_per_shared_option(const std::vector<std::size_t>& first_line);
    // Whether a list shows this option: false for a merged option's copy
    // when an earlier enabled pack already shows it.
    bool option_shown(std::size_t package, std::size_t option) const;
    // The file of the first enabled pack whose current choices turn on a
    // <savegame> patch, empty when none. Such a pack brings its own save
    // folder and it wins over save_mode (resolve_save_override), so the
    // frontend shows the save setting as the pack's instead of offering it.
    std::string pack_save_owner() const;
    // The GameCube controllers' stand-in form an enabled pack for this disc
    // asks for (its `riftwii-controllers`, with something of it chosen),
    // empty for none; the first such pack's when several do.
    std::string pack_gc_controllers() const;
    // The layout file (riftwii-layout, #658 step 5) of the first enabled
    // pack for this disc that names one, with something of it chosen, empty
    // for none, on the device its XML came from ("sd:/riivolution/x/layout.txt").
    // A chosen patch's own layout (on its <patch>) is used over the one on
    // <wiidisc>: the first such patch, options in order.
    // A pack may give a layout without a form: it is read for whatever Wii
    // controller form the launch uses (none with the GameCube controller
    // choice, which has no layout). A pack whose path climbs above its
    // card's root is skipped for the next one, and said in `skipped` (the
    // pack, its path), for the log. A network pack's root is its server's
    // folder in kNetworkControlsCache, where its copy puts the layout in a
    // folder of its own (riifs::controls_set_folder): "/x.txt" from one is
    // "sd:/riftwii/riifs-controls/<server>/x.txt-<code>/layout.txt", and a
    // path climbing out of that folder is skipped.
    std::string pack_gc_layout(std::vector<std::string>* skipped = nullptr) const;
    // The form this launch uses: the game's own choice of a form, or with
    // it at Default ("off"), the one a pack asks for ("off" for none).
    std::string effective_gc_controllers() const;
    // Whether an enabled pack patches the game: one with a choice picked,
    // or one with no options (it applies as a whole). Code builds do not
    // count. The launch then leaves online play to the packs (wii/launch/boot.cpp
    // patches no server), so the frontend shows the server as the pack's.
    bool packs_patch_game() const;

    // What to compile: every enabled package with every option stated
    // explicitly, so a package's defaults never leak past the frontend.
    // Code builds are not compiled (code_builds() lists them).
    std::vector<PackageChoices> selections() const;
    // XML packs switched on with every option off: they patch nothing and
    // the compile refuses them ("no patches selected"). A pack with no
    // options at all applies as a whole and is never listed.
    std::vector<std::size_t> packs_with_nothing_picked() const;

    // Save game settings, enabled packs and option choices as tab-separated lines.
    // A network pack's accepted_hash has a line of its own:
    //   <file>\t*accepted*\t<hash>
    // A file without that line asks the player once more; an older RiftWii
    // passes over it as an option it doesn't know.
    // Restoring ignores files, options and choices it no longer finds, and
    // any save mode it does not know.  A saved enabled package with exactly
    // one option and one choice is normalized to that choice, including old
    // files that stored an empty choice before this convenience existed.
    // Keep saved choices for packs not available to this model.
    std::string save(const std::string& existing = {}) const;
    void restore(const std::string& text);
    // Back to what a game with no choices file has: saves on the Wii and
    // every GameSettings default. restore() only sets what the file names,
    // so a model reused for another game must start here, or the last
    // game's cheats, cIOS and server carry over (a tester's game page said
    // "On, 2 picked" for one cheat).
    void forget_game_choices();
};

}  // namespace riftwii
