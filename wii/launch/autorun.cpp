// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "autorun.hpp"
#include "launchrun.hpp"
#include "launchsession.hpp"
#include "riftwii/meet.hpp"
#include "riftwii/textlines.hpp"

#include <fat.h>
#include <gccore.h>
#include <ogc/system.h>
#include <ogc/usbstorage.h>
#include <strings.h>
#include <sys/stat.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <optional>

#include "boot.hpp"
#include "di.hpp"
#include "frontend.hpp"
#include "gameextras.hpp"
#include "ios_reload.hpp"
#include "iosimages.hpp"
#include "iosmemory.hpp"
#include "loadersettings.hpp"
#include "log.hpp"
#include "memlimits.hpp"
#include "menuios.hpp"
#include "movedchannels.hpp"
#include "nandchannels.hpp"
#include "modplan.hpp"
#include "netpacks.hpp"
#include "netshares.hpp"
#include "netsock.hpp"
#include "netplayarm.hpp"
#include "netwire.hpp"
#include "piecewrite.hpp"
#include "plugins.hpp"
#include "readtest.hpp"
#include <unistd.h>
#include "reportsend.hpp"
#include "textfile.hpp"
#include "usbprobe.hpp"

namespace riftwii::wii {
namespace {

// After `iosmemory <ios> piece`: the game could run on another IOS unseen.
constexpr char kPieceNotAsked[] =
    "after iosmemory's piece only a Wii game's disc, or with `launch` a Wii game on the SD card or a USB drive, can "
    "start, and mod packs only with a game on one of those two: the other launches do not check for the piece";

// Why `launch` can't start this after `iosmemory <ios> piece`, or empty.
std::string PieceLaunchProblem(const LaunchSource& source, bool room, bool packs, const std::string& save_mode,
                               bool saves) {
    if (!IosPieceStarted()) return "";
    if (source.kind != LaunchSource::Kind::Disc) {
        const std::string problem = IosPieceGameProblem(source);
        if (!problem.empty()) return problem;
        const bool folder = !room && needs_launch_pipeline(false, save_mode);
        PieceSaves asked;
        asked.allowed = saves;
        asked.game_on_usb = source.kind == LaunchSource::Kind::Usb;
        asked.folder = folder;
        // For a game on the card RunLaunch asks again, with all that it knows by then.
        if (asked.game_on_usb) {
            const std::string refused = piece_saves_problem(asked);
            if (!refused.empty()) return refused;
        }
        if (folder && !saves)
            return "RiftWii's piece has the card while the game runs, so its saves can't be kept there: pick the Wii's "
                   "own memory";
        packs = false;  // RunLaunch refuses those that do more than read the card and the drive
    }
    return room || source.game.gamecube || packs ? kPieceNotAsked : "";
}

std::string trim(const std::string& s) { return trim_text(s, " \t\r\n"); }

bool StartRoom(WordReader& words, const FrontendState& state, bool cube, std::string& error) {
    std::string role, address, port, extra;
    words.next(role);
    error = "Use room host [code] [port] or room join IP:port|code [port].";
    rwp_netplay_request request{};
    if (role == "join" || role == "watch") {
        request.joining = 1;
        meet::Code code;
        if (!words.next(address)) return false;
        if (meet::parse_room_code(address, code)) {
            std::snprintf(request.code, sizeof(request.code), "%s", meet::format_room_code(code).c_str());
        } else {
            if (address.find_first_not_of("0123456789.:") != std::string::npos) return false;
            unsigned octets[4], remote;
            char trailing;
            if (std::sscanf(address.c_str(), "%3u.%3u.%3u.%3u:%5u%c", &octets[0], &octets[1],
                            &octets[2], &octets[3], &remote, &trailing) != 5) return false;
            for (unsigned octet : octets) {
                if (octet > 255) return false;
                request.host_ip = (request.host_ip << 8) | octet;
            }
            if (!request.host_ip || !remote || remote > 65535) return false;
            request.host_port = remote;
        }
    } else if (role != "host") return false;
    request.local_port = role == "host" ? 53790 : 53791;
    bool more = words.next(port);
    if (more && role == "host" && port == "code") {
        std::strcpy(request.code, "code");
        more = words.next(port);
    }
    if (more) {
        if (port.size() > 5 || port.find_first_not_of("0123456789") != std::string::npos || words.next(extra)) return false;
        const int number = std::atoi(port.c_str());
        if (number < 1 || number > 65535) return false;
        request.local_port = number;
    }
    error.clear();
    request.size = sizeof(request);
    request.crypto = RoomCrypto();
    request.cube = cube;
    request.revision = state.game_revision;
    request.pause_frame = [] { usleep(10000); };
    // The same mod fingerprint the Netplay page sends, so a console that
    // opened its room from the menu accepts this one (CodeRabbit on #799).
    NetPackList packs;
    std::string unreadable;
    if (!NetplayPackList(state, packs, unreadable)) {
        error = "The pack XML " + unreadable + " can't be read.";
        return false;
    }
    request.mods = net_pack_list_print(packs);
    std::strcpy(request.nickname, role.c_str());
    std::snprintf(request.game, sizeof(request.game), "%s", state.game_id.c_str());
    std::snprintf(request.build, sizeof(request.build), "%s", RIFTWII_BUILD_STAMP);
    // Test cards keep `online = off` so a script in the menu can't send
    // anything. This command asks for the network by name, for itself.
    const bool online = Settings().online;
    Settings().online = true;
    const int result = plugin::Launch("netplay", &request, sizeof(request), error);
    Settings().online = online;
    plugin::ShutdownAll("the autorun room closed");
    if (result != RWP_LAUNCH_DONE || !request.start) {
        if (error.empty()) error = "The room did not start the game.";
        return false;
    }
    ArmNetplay();
    logf("The room handed over its keys. Launching %s.\n", request.game);
    return true;
}

std::string basename_of(const std::string& disc_path) {
    const auto slash = disc_path.find_last_of('/');
    return slash == std::string::npos ? disc_path : disc_path.substr(slash + 1);
}

// The raw boot commands skip the frontend's extras preparation. Still
// respect the game's crash-log switch, including when a previous command
// selected another game. Keep the other diagnostic extras as they were.
void PrepareCrashLogs(const std::string& game_id) {
    LaunchModel model;
    std::string choices;
    const std::string path = std::string(kChoicesDir) + "/" + game_id + ".txt";
    if (ReadReplacedFile(path, choices)) model.restore(choices);
    // Not SetLaunchExtras: its USB refresh must not run after the probe has
    // already reloaded to the image's cIOS.
    SetLaunchCrashLogs(model.game.crash_logs != "off");
}

}  // namespace

bool AutorunPresent() {
    struct stat st;
    return stat(kAutorunPath, &st) == 0 && S_ISREG(st.st_mode);
}

void RunAutorun() {
    LogOpen(kAutorunLogPath);
    logf("RiftWii autorun: %s\n", kAutorunPath);
    ImportNetplayWaits();
    {
        int probe_local = 0;
        logf("loader: stack near %p, arena1 %p-%p, arena2 %p-%p\n", static_cast<void*>(&probe_local),
             SYS_GetArena1Lo(), SYS_GetArena1Hi(), SYS_GetArena2Lo(), SYS_GetArena2Hi());
    }
    mem::LogLimits();
    mem::LogUsage("autorun");
    std::vector<std::string> script_lines;
    {
        // Read whole and closed before any command runs: never retain an
        // SD FILE across a USB IOS reload. Lines end at '\n'; a last line
        // without one counts too.
        std::string script;
        ReadWholeFile(kAutorunPath, script);
        LineReader lines(script);
        std::string loaded;
        while (lines.next(loaded)) script_lines.push_back(std::move(loaded));
    }
    LaunchSource source;
    Session s(source, kAutorunLogPath);
    bool allow_fallback = true;
    bool install_resident = false;
    std::vector<PackageSelection> packages;  // compiled together, later ones on top
    CompiledMod mods;
    // Recompiles every package named so far and logs the combined result.
    const auto recompile = [&](std::string& err) {
        CompiledMod mod;
        if (!s.ensure_layout(err) || !compile_packages(packages, s.probe, s.partition, mod, err)) return false;
        LogCompileNotes(mod);
        logf("  %u package(s): %u table entries, %u relocation(s), %u memory patch(es)%s%s\n",
             static_cast<unsigned>(packages.size()), static_cast<unsigned>(mod.entries.size()),
             static_cast<unsigned>(mod.relocations.size()), static_cast<unsigned>(mod.memory.size()),
             mod.savegame_dir.empty() ? "" : ", savegame in ", mod.savegame_dir.c_str());
        if (!mod.entries.empty() || !mod.mem.empty() || !mod.relocations.empty() || !mod.savegame_dir.empty() ||
            !mod.dlc_dir.empty())
            install_resident = true;
        mods = std::move(mod);
        return true;
    };
    std::string error;
    std::optional<GcAdapterMode> asked_adapter;  // `gcadapter`
    int line_number = 0;
    for (std::string line : script_lines) {
        ++line_number;
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        WordReader words(line);
        std::string cmd;
        words.next(cmd);
        // A share's address can hold its password: never in the log.
        if (cmd == "netshare") logf("> netshare (address not shown)\n");
        else if (cmd == "room") logf("> room (address not shown)\n");
        else logf("> %s\n", line.c_str());
        bool ok = true;
        if (cmd == "usb") {
            std::string wanted; int slot=0; words.next(wanted); words.next(slot);
            ImageCatalog catalog; std::string scan_error;
            if (wanted.empty() || !scan_usb_games(catalog, scan_error)) { ok=false; error=wanted.empty()?"usb needs a path or ID6":scan_error; }
            else {
                ImageGame* found=nullptr; for (ImageGame& g:catalog.games) if (g.path==wanted || g.id==wanted) { found=&g; break; }
                if (!found) { ok=false; error="USB image '"+wanted+"' was not found in the USB catalog"; }
                else if (!check_image_game(*found, error)) ok=false;
                else { source=LaunchSource{}; source.kind=LaunchSource::Kind::Usb; source.game=*found; source.cios_slot=slot; s=Session(source, kAutorunLogPath); }
            }
        } else if (cmd == "sd") {
            std::string wanted; int slot=0; words.next(wanted); words.next(slot);
            ImageCatalog catalog; std::string scan_error;
            if (wanted.empty() || !scan_sd_games(catalog, scan_error)) { ok=false; error=wanted.empty()?"sd needs a path or ID6":scan_error; }
            else {
                ImageGame* found=nullptr; for (ImageGame& g:catalog.games) if (g.path==wanted || g.id==wanted) { found=&g; break; }
                if (!found) { ok=false; error="SD image '"+wanted+"' was not found in the SD catalog"; }
                else if (!check_image_game(*found, error)) ok=false;
                else { source=LaunchSource{}; source.kind=LaunchSource::Kind::Sd; source.game=*found; source.cios_slot=slot; s=Session(source, kAutorunLogPath); }
            }
        } else if (cmd == "netshare") {
            // A Wii RVZ, ISO or WBFS on a network share as the game, as "sd"
            // picks one on the card: the address as shares.txt writes it,
            // the file's path under its folder (its ending names the
            // format), and the cIOS slot (docs/NETSHARES.md).
            std::string address_text, path; int slot=0; words.next(address_text); words.next(path); words.next(slot);
            netshare::Game game;
            if (address_text.empty() || path.empty()) { ok=false; error="netshare needs an address and a path"; }
            else if (!netshare::parse_address(address_text, game.share, error)) ok=false;
            else {
                game.path=path;
                std::string ending=path.size()>=4?path.substr(path.size()-4):"";
                for (char& c : ending) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                game.format=ending==".iso"?netshare::Format::Iso:ending=="wbfs"?netshare::Format::Wbfs:netshare::Format::Rvz;
                ImageGame opened;
                if (!open_share_game(game, opened, error)) ok=false;
                else { source=LaunchSource{}; source.kind=LaunchSource::Kind::Sd; source.game=opened; source.cios_slot=slot; s=Session(source, kAutorunLogPath); }
            }
        } else if (cmd == "rvz") {
            // Dolphin only: boot the RVZ's stub as the disc and read the
            // partitions from the RVZ on the card (d2x does this on a Wii).
            std::string path; words.next(path);
            if (path.empty()) { ok=false; error="rvz needs an sd:/ path"; }
            else if (!serve_disc_from_rvz(path, error)) ok=false;
        } else if (cmd == "disc") {
            source=LaunchSource{}; s=Session(source, kAutorunLogPath);
        } else if (cmd == "channelread" || cmd == "channelboot") {
            std::string title_text;
            words.next(title_text);
            char* end = nullptr;
            const u64 title = std::strtoull(title_text.c_str(), &end, 16);
            if (title_text.size() != 16 || end == nullptr || *end != '\0' || channel_code(title).empty()) {
                ok = false;
                error = "channelread/channelboot needs a 16-digit channel title ID";
            } else if (cmd == "channelboot" && IosPieceStarted()) {
                ok = false;
                error = kPieceNotAsked;
            } else {
                ChannelBootFiles files;
                ok = mem::GuardLaunchMemory(error, [&] {
                    return read_channel_boot(title, "", files, error);
                });
                if (ok && cmd == "channelboot") {
                    PrepareCrashLogs(files.game_id);
                    ok = mem::GuardLaunchMemory(error, [&] {
                        return stage_moved_channel(title, {}, error) && boot_channel(std::move(files), error);
                    });
                    if (reload_terminal_failure()) halt_after_terminal_reload();
                }
            }
        } else if (cmd == "returncopy") {
            // The way back's copy into an emulated NAND (the channel, then its
            // IOS), as a launch from one makes it: returncopy <sd:/folder> <title>.
            std::string folder, title_text;
            words.next(folder);
            words.next(title_text);
            // Exactly 16 hex digits: a typo must not copy some other title.
            char* end = nullptr;
            const u64 title = std::strtoull(title_text.c_str(), &end, 16);
            if (title_text.size() != 16 || end == nullptr || *end != '\0' ||
                title_text.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
                ok = false;
                error = "returncopy needs an sd:/ folder and a 16-digit channel title ID";
            } else {
                ok = copy_return_channel_to_emu_nand(folder, title, error);
                // The copy logs the IOS itself when it copies one.
                if (ok) logf("  the way back is prepared in %s\n", folder.c_str());
            }
        } else if (cmd == "iosimages") {
            ok = LogInstalledIosImages(error);
        } else if (cmd == "iosmemory") {
            // `iosmemory <ios> [piece [look|count]] [mismatch]`: start a copy
            // of the console's own IOS from MEM2 (docs/OWN_IOS.md), unchanged or
            // with RiftWii's piece in it ("look": that also checks the disc
            // drive's program; "count": it puts its detours in there and counts
            // what goes by); the "mismatch" switch changes one
            // word of the copy so the installed IOS must start instead.
            std::string ios_text, mode, extra;
            words.next(ios_text);
            words.next(mode);
            IosPiece piece = IosPiece::None;
            if (mode == "piece") {
                piece = IosPiece::Alone;
                mode.clear();
                words.next(mode);
                if (mode == "look" || mode == "count") {
                    piece = mode == "look" ? IosPiece::Look : IosPiece::Count;
                    mode.clear();
                    words.next(mode);
                }
            }
            char* end = nullptr;
            const long ios = std::strtol(ios_text.c_str(), &end, 10);
            if (ios_text.empty() || end == nullptr || *end != '\0' || ios < 3 || ios > 255) {
                ok = false;
                error = "iosmemory needs an IOS number (3 to 255)";
            } else if (words.next(extra)) {
                ok = false;
                error = "iosmemory takes an IOS number and at most 'piece', 'look' or 'count', and 'mismatch'";
            } else if (!mode.empty() && mode != "mismatch") {
                ok = false;
                error = "iosmemory's only switches are 'piece' (with 'look' or 'count') and 'mismatch'";
            } else {
                ok = StartIosFromMemory(static_cast<int>(ios), piece, mode == "mismatch", error);
            }
        } else if (cmd == "readtest") {
            // Times reads of the picked game's files, through whatever serves it.
            s = Session(source, kAutorunLogPath);  // a new one opens the game for this
            ok = mem::GuardLaunchMemory(error, [&] { return RunReadTest(source, error); });
            if (reload_terminal_failure()) halt_after_terminal_reload();
            LogOpen(kAutorunLogPath, true);
        } else if (cmd == "piecewritetest") {
            // Writes to the card beside a game. Only a card nobody needs: the line has to say so.
            std::string words_after;
            words.rest(words_after);
            ok = trim(words_after) == kPieceWriteConsent;
            if (!ok) {
                error = std::string("piecewritetest writes to the card and needs the words \"") + kPieceWriteConsent +
                        "\" after it";
            } else {
                s = Session(source, kAutorunLogPath);
                ok = mem::GuardLaunchMemory(error, [&] { return RunPieceWriteTest(source, error); });
                if (reload_terminal_failure()) halt_after_terminal_reload();
                LogOpen(kAutorunLogPath, true);
            }
        } else if (cmd == "iospiece") {
            // What RiftWii's piece in the running IOS has seen up to now.
            ok = IosPieceStarted();
            if (ok) ok = LogIosPieceState("now", error);
            else error = "no copy with RiftWii's piece runs";
        } else if (cmd == "ioscard") {
            // `ioscard <path on the card>`: that piece reads the file's sectors
            // from inside IOS, and they are compared with RiftWii's own reads.
            std::string path;
            words.rest(path);
            path = trim(path);
            ok = !path.empty();
            if (ok) ok = CompareIosCard(path, error);
            else error = "ioscard needs a file on the card";
        } else if (cmd == "iosusb") {
            // `iosusb <usb: path>`: the same with a file on the USB drive.
            std::string path;
            words.rest(path);
            path = trim(path);
            ok = !path.empty();
            if (ok) ok = CompareIosUsb(path, error);
            else error = "iosusb needs a file on the USB drive";
        } else if (cmd == "netshares") {
            NetWaitForBackground();
            ok = StartNetShareScan();
            if (ok) {
                std::vector<netshare::Game> games;
                TakeNetShareGames(games, error);
                for (const auto& game : games) {
                    logf("  %s | %s | %llu bytes | %s | %s | %s\n",
                         game.share.label().c_str(), game.path.c_str(),
                         static_cast<unsigned long long>(game.size),
                         game.format == netshare::Format::Iso ? "ISO" :
                         game.format == netshare::Format::Rvz ? "RVZ" : "WBFS",
                         game.id.c_str(), game.title.c_str());
                }
                ok = error.empty();
            } else {
                error = "the network share scan could not start";
            }
        } else if (cmd == "netscan") {
            // The network packs' list, as the menu's scan fetches it.
            const std::string line = RefreshNetworkPacks(nullptr);
            logf("  %s\n", line.empty() ? "no RiiFS server configured" : line.c_str());
        } else if (cmd == "resync") {
            ForceNextSync();
        } else if (cmd == "pastetest") {
            // The problem-report paste sites, with made-up text. The command
            // checks each site, so one that fails fails it.
            ok = TestPasteSites();
            if (!ok) error = "a paste site did not take the test text";
        } else if (cmd == "gcadapter") {
            // Settings > GameCube adapter for the launches after it.
            std::string mode;
            words.next(mode);
            ok = mode == "off" || mode == "auto" || mode == "on";
            if (ok) {
                asked_adapter = mode == "off" ? GcAdapterMode::Off
                                : mode == "on" ? GcAdapterMode::On
                                               : GcAdapterMode::Auto;
                SetLaunchGcAdapter(*asked_adapter);  // `boot` takes what is there
            } else error = "gcadapter off, auto or on";
        } else if (cmd == "usbcheck") {
            // Settings > Check the GameCube adapter > Check each cIOS,
            // straight away (its results in sd:/riftwii/usbcheck.txt).
            logf("  %s\n", RunUsbCheck(true).c_str());
        } else if (IosPieceStarted() && source.kind != LaunchSource::Kind::Disc &&
                   (cmd == "probe" || cmd == "layout" || cmd == "meta" || cmd == "dump" || cmd == "dol" || cmd == "xml")) {
            // These would start a cIOS for the image, in place of the copy.
            ok = false;
            error = "after iosmemory's piece a game on the card or a USB drive is only for `launch` and `readtest`";
        } else if (cmd == "probe") {
            ok = s.ensure_probe(error);
        } else if (cmd == "layout") {
            ok = s.ensure_layout(error);
        } else if (cmd == "meta") {
            std::string dir;
            words.next(dir);
            if (dir.empty()) dir = "sd:/riftwii/dump";
            ok = s.ensure_layout(error) && dump_metadata(s.probe, s.partition, dir, error);
        } else if (cmd == "dump") {
            std::string disc_path, sd_path;
            words.next(disc_path);
            words.next(sd_path);
            if (disc_path.empty()) {
                ok = false;
                error = "dump needs a disc path";
            } else {
                if (sd_path.empty()) sd_path = "sd:/riftwii/dump/" + basename_of(disc_path);
                ok = s.ensure_layout(error) && dump_file(s.partition, disc_path, sd_path, error);
            }
        } else if (cmd == "dol") {
            std::string sd_path;
            words.next(sd_path);
            if (sd_path.empty()) sd_path = "sd:/riftwii/dump/main.dol";
            ok = s.ensure_layout(error) && dump_dol(s.partition, sd_path, error);
        } else if (cmd == "nofallback") {
            allow_fallback = false;
        } else if (cmd == "hook") {
            install_resident = true;  // E2: resident runtime, DI reads reported over the Gecko
        } else if (cmd == "xml") {
            // `xml <sd path>`: a Riivolution-format package with its
            // default choices. All packages named so far are compiled
            // together (later ones on top of earlier ones) so the log
            // shows the combined result each time.
            std::string sd_path;
            words.next(sd_path);
            if (sd_path.empty()) {
                ok = false;
                error = "xml needs an SD path";
            } else {
                PackageSelection selection;
                selection.xml_sd_path = sd_path;
                packages.push_back(selection);
                ok = recompile(error);
                if (!ok) packages.pop_back();
            }
        } else if (cmd == "set") {
            // `set <option>=<choice>`: a choice for the last `xml` package
            // (option as "Option" or "Section/Option"; an empty choice or
            // "disabled" turns the option off), then everything is
            // recompiled.
            std::string rest;
            words.rest(rest);
            rest = trim(rest);
            const std::size_t eq = rest.find('=');
            if (packages.empty() || eq == std::string::npos) {
                ok = false;
                error = packages.empty() ? "set needs a preceding xml" : "set needs <option>=<choice>";
            } else {
                packages.back().choices.emplace_back(trim(rest.substr(0, eq)), trim(rest.substr(eq + 1)));
                ok = recompile(error);
                if (!ok) packages.back().choices.pop_back();
            }
        } else if (cmd == "ctgpnative") {
            // The next "launch" of the CTGP-R pack uses the native launch
            // (when its files are on the card) instead of CTGP-R's own
            // channel app, which is the default.
            ForceCtgprNativeLaunch(true);
            logf("  the CTGP-R pack uses the native launch at the next launch\n");
        } else if (cmd == "launch" || cmd == "room") {
            // The menu's sound leaves the chip at 48 kHz, and this path never
            // starts that sound. Games hung on it in netplay, from the menu
            // only (set_sound_rate_for_netplay).
            AUDIO_SetDSPSampleRate(AI_SAMPLERATE_48KHZ);
            // The GUI's path without the GUI: identify, scan, restore the
            // saved choices, compile and boot.
            FrontendState state;
            if (source.kind != LaunchSource::Kind::Disc) {
                state.use_usb = source.kind == LaunchSource::Kind::Usb;
                state.use_sd = source.kind == LaunchSource::Kind::Sd;
                state.game_id = source.game.id;
                state.disc_title = source.game.title;
                state.game_revision = source.game.revision;
                state.game_disc_number = source.game.disc_number;
                state.disc_status = std::string(source.kind == LaunchSource::Kind::Usb ? "USB: " : "SD: ") + source.game.id + "  " + source.game.title;
                state.choices_path = std::string(kChoicesDir) + "/" + source.game.id + ".txt";
            } else IdentifyDisc(state);
            logf("  %s\n", state.disc_status.c_str());
            // As the headless launch: a scan that ran out of memory keeps only
            // the packs read so far, and launching with those would drop mods.
            bool scan_ran_out = false;
            {
                riftwii::OutOfMemoryScope out_of_memory;
                logf("  %s\n", ScanPackages(state).c_str());
                scan_ran_out = out_of_memory.failed();
            }
            for (std::size_t i = 0; i < state.model.packages.size(); ++i) {
                const auto& p = state.model.packages[i];
                const std::string detail = p.valid ? "" : " (" + p.detail + ")";
                logf("  %s: %s%s\n", p.file.c_str(),
                     p.valid ? (p.for_disc ? (p.enabled ? "on" : "off") : "other disc") : "invalid", detail.c_str());
                for (std::size_t o = 0; p.valid && o < p.package.options.size(); ++o) {
                    logf("    %s/%s = %s\n", p.package.options[o].section.c_str(), p.package.options[o].name.c_str(),
                         state.model.choice_name(i, o).c_str());
                }
            }
            const std::vector<PackageChoices> selections = state.model.selections();
            // With RiftWii's piece in IOS: only these words let it write to the card.
            std::string consent;
            if (cmd == "launch" && IosPieceStarted()) words.rest(consent);
            consent = trim(consent);
            const bool saves = consent == kPieceSaveConsent;  // not enough for a game on USB (PieceLaunchProblem)
            PrepareLaunchExtras(state);  // the game's cheats and video settings
            if (asked_adapter) SetLaunchGcAdapter(*asked_adapter);
            if (state.game_id.empty()) {
                ok = false;
                error = "launch needs a disc";
            } else if (!consent.empty() && (!saves || source.kind == LaunchSource::Kind::Disc)) {
                ok = false;
                error = std::string("after `launch` with RiftWii's piece only the words \"") + kPieceSaveConsent +
                        "\" can stand, for a game on the SD card";
            } else if (const std::string problem = PieceLaunchProblem(source, cmd == "room", !selections.empty(),
                                                                      EffectiveSaveMode(state), saves);
                       !problem.empty()) {
                // A pack can start an app in the game's place.
                ok = false;
                error = problem;
            } else if (source.game.share && !selections.empty()) {
                // As the menu, which offers no packs for a network game.
                ok = false;
                error = "mod packs cannot be used with a network game yet";
            } else if (scan_ran_out) {
                logf("  out of memory reading the packs' folders\n");
                ok = false;
                error = "out of memory reading the packs' folders";
            } else if (cmd == "room" && !StartRoom(words, state, source.game.gamecube, error)) {
                ok = false;
            } else if (!needs_launch_pipeline(!selections.empty(), EffectiveSaveMode(state))) {
                logf("  nothing enabled and NAND saves selected: booting as is\n");
                ok = LaunchWithPieceSaves(saves, error, [&] {
                    return mem::GuardLaunchMemory(error, [&] { return RunBoot(allow_fallback, error, source); });
                });
                if (reload_terminal_failure()) halt_after_terminal_reload();
                LogOpen(kAutorunLogPath, true);
            } else {
                logf(selections.empty() ? "  no packages enabled: applying selected Save Mode\n"
                                        : "launch: handing over to the game\n");
                ok = LaunchWithPieceSaves(saves, error, [&] {
                    return mem::GuardLaunchMemory(error, [&] {
                        return RunLaunch(selections, error, source, EffectiveSaveMode(state), state.game_id);
                    });
                });
                if (reload_terminal_failure()) halt_after_terminal_reload();
                LogOpen(kAutorunLogPath, true);
            }
        } else if (cmd == "boot") {
            BootOptions options;
            options.allow_ios_fallback = allow_fallback;
            options.preserve_current_ios = source.kind != LaunchSource::Kind::Disc || MenuCiosSlot() != 0;
            options.install_resident = install_resident;
            options.resident_gecko = install_resident;
            options.replacements = mods.mem;
            options.table_entries = mods.entries;
            options.relocations = mods.relocations;
            options.memory_patches = mods.memory;
            options.main_dol = mods.main_dol;
            options.banner_names = mods.banner_names;
            options.savegame_dir = mods.savegame_dir;
            options.savegame_clone = mods.savegame_clone;
            options.dlc_dir = mods.dlc_dir;
            options.netplay_packs = mods.netplay_packs;
            options.netplay_files = mods.files_print;
            options.netplay_media = mods.netplay_media;
            // As launch above: a network game takes no pack's files or patches
            // yet, whichever command compiled them.
            // banner_names is a fixed array of one name per language: a pack
            // gave one only where a name isn't empty.
            const bool banner_given = std::any_of(mods.banner_names.begin(), mods.banner_names.end(),
                                                  [](const std::string& name) { return !name.empty(); });
            const bool pack_given = !mods.mem.empty() || !mods.entries.empty() || !mods.relocations.empty() ||
                                    !mods.memory.empty() || !mods.main_dol.empty() || banner_given ||
                                    !mods.savegame_dir.empty() || !mods.dlc_dir.empty();
            if (IosPieceStarted() &&
                (source.kind != LaunchSource::Kind::Disc || source.game.gamecube || pack_given)) {
                ok = false;
                error = kPieceNotAsked;
            } else if (source.game.share && pack_given) {
                ok = false;
                error = "mod packs cannot be used with a network game yet";
            } else if (!s.ensure_probe(error)) {
                ok = false;
            } else {
                PrepareCrashLogs(s.probe.header.game_id);
                logf("boot: handing over to the game\n");
                ok = boot_game(s.probe, std::move(options), error);  // returns only on failure, with the card remounted
                if (reload_terminal_failure()) halt_after_terminal_reload();
                LogOpen(kAutorunLogPath, true);
            }
        } else {
            ok = false;
            error = "unknown command";
        }
        if (!ok) {
            if (reload_terminal_failure()) halt_after_terminal_reload();
            logf("FAILED (line %d): %s\n", line_number, error.c_str());
            break;
        }
        logf("ok\n");
    }
    logf("autorun finished\n");
    // Only the Dolphin power-off below follows. The stop goes out as the
    // menu's power-off sends it, so a run shows the log line.
    if (running_in_dolphin()) di::stop_motor_for_power_off();
    LogClose();
    if (running_in_dolphin()) {
        // Stopping the emulated console makes Dolphin flush the SD image
        // back to its sync folder, which is how the host reads the log.
        fatUnmount("sd:");
        logf("Dolphin detected: powering off so the SD card syncs\n");
        SYS_ResetSystem(SYS_POWEROFF_STANDBY, 0, 0);
    }
}

}  // namespace riftwii::wii
