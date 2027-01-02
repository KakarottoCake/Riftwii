// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gameextras.hpp"

#include <cstdio>
#include <ctime>
#include <algorithm>
#include <sys/stat.h>
#include <gccore.h>

#include "boot.hpp"
#include "codebuilds.hpp"
#include "hidpads.hpp"
#include "i18n.hpp"
#include "loadersettings.hpp"
#include "log.hpp"
#include "nanduse.hpp"
#include "playtimemark.hpp"
#include "nandpermissions.hpp"
#include "online.hpp"
#include "padcalstore.hpp"
#include "padlayoutstore.hpp"
#include "restart.hpp"
#include "textfile.hpp"
#include "tvshape.hpp"
#include "riftwii/gxpatches.hpp"
#include "riftwii/homeorder.hpp"
#include "riftwii/settingsfile.hpp"
#include "riftwii/imagevolume.hpp"
#include "riftwii/playtime.hpp"
#include "riftwii/profiles.hpp"
#include "riftwii/textlines.hpp"

namespace riftwii::wii {
namespace {

constexpr const char* kHistoryPath = "sd:/riftwii/history.txt";
// What KeepPlayUndo leaves for the next start, until the launch is known to have worked.
constexpr const char* kPlayUndoPath = "sd:/riftwii/play_undo.txt";
// Its last line for a game that had no record (history.txt can hold one of 0 starts).
constexpr const char* kPlayUndoNew = "# no record before\n";
// Added once the launch is known to have failed (MarkPlayFailed): an ordinary
// start then puts the count right too.
constexpr const char* kPlayUndoFailed = "# failed\n";
alignas(32) constexpr char kPlayLogName[] = "/title/00000001/00000002/data/play_rec.dat";
PlayHistory g_history;
PlayTotals g_totals;
bool g_totals_loaded = false;
bool g_totals_blocked = false;  // there, but not read: never written over
bool g_totals_from_backup = false;  // read from the .bak: kept until a new file is in
bool g_history_loaded = false;
bool g_history_from_backup = false;  // as g_totals_from_backup
bool g_history_blocked = false;      // as g_totals_blocked
bool g_play_undo_marked = false;     // the note has its kPlayUndoFailed line

struct SavedOrder {
    const char* path;
    std::vector<std::string> keys;
    bool loaded = false;
    bool unreadable = false;  // there, but not read: never written over
};
SavedOrder g_home_order{"sd:/riftwii/order.txt", {}};
SavedOrder g_app_order{"sd:/riftwii/homebrew-order.txt", {}};

SavedOrder& OrderFor(OrderList list) {
    return list == OrderList::Homebrew ? g_app_order : g_home_order;
}

constexpr const char* kCaseColoursPath = "sd:/riftwii/case_colors.txt";
CaseColourOverrides g_case_colours;
bool g_case_colours_loaded = false;

}  // namespace

// A cheat file's path as the page shows it: an SD card's without "sd:"
// (as before files could be chosen), a USB drive's whole, so its drive
// number isn't cut in half.
static std::string ShownPath(const std::string& path) {
    return path.compare(0, 3, "sd:") == 0 ? path.substr(3) : path;
}

bool LoadGameCheats(const std::string& game_id, int revision, bool download, CheatFile& out,
                     std::string& status, const std::string& source_path) {
    out = CheatFile{};
    if (game_id.empty()) {
        status = tr("No game is selected.");
        return false;
    }
    // Resolve once before loading. If a drive disappears between the
    // choice and the read, fail rather than borrow another file's ticks.
    const std::string path = source_path.empty() ? CheatPath(game_id) : source_path;
    std::string text;
    bool have = ReadGameCheatText(path, text);
    if (!have && download && Settings().online) {
        std::string error;
        if (DownloadCheats(game_id, error)) have = ReadGameCheatText(path, text);
        else {
            logf("Cheats: not downloaded for %s: %s\n", game_id.c_str(), error.c_str());
            status = tr("No cheats found online for this game.");
            return false;
        }
    }
    if (!have) {
        status = Settings().online ? tr("No cheat file yet. Choose Download to get one.")
                                   : tr("No cheat file at {1}", {ShownPath(path)});
        return false;
    }
    std::string error;
    if (!parse_cheat_text(text, out, error, revision)) {
        // Melee's file has sections for 1.0 and 1.1 only: a 1.02 disc gets
        // neither, as their addresses are another release's.
        if (out.other_revision_cheats != 0) {
            logf("Cheats: %s has %u cheat(s), all of them for other releases than this disc's (revision %d)\n",
                 path.c_str(), static_cast<unsigned>(out.other_revision_cheats), revision);
            status = tr("The cheat file only has cheats for other versions of this game.");
        } else {
            status = tr("The cheat file has no cheats in it: {1}", {ShownPath(path)});
        }
        return false;
    }
    return true;
}

std::string BorderNote(const std::string& game_id) {
    std::string text;
    if (game_id.empty() || !ReadTextFile("sd:/riftwii/choices/" + game_id + ".video", text)) return "";
    const bool side = text.find("side_borders = yes") != std::string::npos;
    const bool top = text.find("top_borders = yes") != std::string::npos;
    if (side && top) return tr("Last time, this game left black borders on all sides.");
    if (side) return tr("Last time, this game left black borders at the sides.");
    if (top) return tr("Last time, this game left black borders at the top and bottom.");
    return tr("Last time, this game filled the whole screen.");
}

const PlayHistory& History() {
    if (!g_history_loaded) {
        g_history_loaded = true;
        std::string text;
        const std::string backup_path = std::string(kHistoryPath) + ".bak";
        if (!ReadTextFile(kHistoryPath, text)) {
            g_history_from_backup = ReadTextFile(backup_path, text);
            // There but unreadable is not a first start: writing a new file would erase every record.
            struct stat st;
            if (!g_history_from_backup && (stat(kHistoryPath, &st) == 0 || stat(backup_path.c_str(), &st) == 0)) {
                g_history_blocked = true;
                logf("Play history: %s is there but could not be read, so no play is saved this time\n", kHistoryPath);
            }
        }
        g_history.parse(text);
    }
    return g_history;
}

namespace {
const PlayTotals& Totals() {
    if (!g_totals_loaded) {
        g_totals_loaded = true;
        std::string text;
        const std::string backup_path = std::string(kPlayTotalsPath) + ".bak";
        struct stat main_info;
        if (stat(kPlayTotalsPath, &main_info) == 0 && ReadTextFile(kPlayTotalsPath, text)) {
            g_totals.parse(text);
        } else if (ReadTextFile(backup_path, text)) {
            // The saved totals are in the .bak: the next write keeps it
            // until the new file is in place.
            g_totals_from_backup = true;
            g_totals.parse(text);
        } else {
            // Absent is a first start; there but unreadable is not: writing a new file would erase every total.
            struct stat st;
            if (stat(kPlayTotalsPath, &st) == 0 || stat(backup_path.c_str(), &st) == 0) {
                g_totals_blocked = true;
                logf("Play time: %s is there but could not be read, so no play time is added or saved this time\n",
                     kPlayTotalsPath);
            }
        }
    }
    return g_totals;
}
// Saved whole or not at all (.part, then renamed, with a .bak a cut-off leaves).
bool WriteTotals() {
    mkdir("sd:/riftwii", 0777);
    const std::string text = g_totals.serialize();
    if (!ReplaceKeepingReadableBackup(kPlayTotalsPath, text.data(), text.size(), g_totals_from_backup)) return false;
    g_totals_from_backup = false;
    return true;
}

// The play this run's RecordPlay counted, and the game's record as it was
// before it: a launch that fails afterwards was no play (TakeBackPlay).
// Empty when none was counted.
std::string g_counted_game;
bool g_counted_had_record = false;
PlayRecord g_counted_before;

// Saved whole or not at all, as WriteTotals. False when the card could not be
// written (not mounted after a failed launch, full or locked) or holds a
// history that could not be read.
bool WriteHistory() {
    if (g_history_blocked) return false;
    mkdir("sd:/riftwii", 0777);
    const std::string text = g_history.serialize();
    if (!ReplaceKeepingReadableBackup(kHistoryPath, text.data(), text.size(), g_history_from_backup)) return false;
    g_history_from_backup = false;
    return true;
}
}  // namespace

void RecordPlay(const std::string& game_id, bool gamecube) {
    // Emulator and headless starts need the last tile too, even without counts.
    RememberLaunchedTile(game_id);
    PlayTimeLaunch(game_id, gamecube);  // the note the next start collects the play time by (#642)
    if (Settings().play_history == "off") return;  // Settings > Play history
    History();
    // Kept for TakeBackPlay: the launch counted here may still fail.
    const PlayRecord* before = g_history.find(game_id);
    g_counted_had_record = before != nullptr;
    g_counted_before = before != nullptr ? *before : PlayRecord{};
    g_counted_game = game_id;
    g_history.record(game_id, static_cast<std::int64_t>(std::time(nullptr)));
    // Not on the card: nothing to take back, and an earlier launch's note stays.
    if (!WriteHistory()) g_counted_game.clear();
}

void KeepPlayUndo() {
    if (g_counted_game.empty()) return;
    SetPlayUnsettled(true);
    g_play_undo_marked = false;
    // The game's line as in history.txt, as it was.
    PlayHistory before;
    before.restore(g_counted_game, &g_counted_before);
    std::string text = before.serialize();
    if (!g_counted_had_record) text += kPlayUndoNew;
    // Never half a note. Without one only a launch that restarts RiftWii stays counted.
    if (!WriteWholeFile(kPlayUndoPath, text.data(), text.size())) std::remove(kPlayUndoPath);
}

void MarkPlayFailed() {
    if (!PlayUnsettled() || g_play_undo_marked) return;
    // Added to the note, never written over it: a full card may have room for
    // a line, and one that takes nothing leaves the note as it was.
    if (FILE* f = std::fopen(kPlayUndoPath, "ab")) {
        const bool written = std::fputs(kPlayUndoFailed, f) >= 0;
        g_play_undo_marked = std::fclose(f) == 0 && written;
    }
}

void SettleLastPlay() {
    std::string text;
    if (!ReadTextFile(kPlayUndoPath, text, 512)) return;  // none, or no card yet: the next start looks again
    g_play_undo_marked = text.find(kPlayUndoFailed) != std::string::npos;
    PlayHistory undo;
    if (PlayUnsettled() || g_play_undo_marked) undo.parse(text);
    const std::vector<std::string> games = undo.recent(1);
    const PlayRecord before = games.empty() ? PlayRecord{} : *undo.find(games[0]);
    const PlayRecord* now = games.empty() ? nullptr : History().find(games[0]);
    if (!games.empty() && g_history_blocked) return MarkPlayFailed();  // the next start may read it
    // Only the one start the note was written for.
    if (now == nullptr || now->count != before.count + 1) {
        std::remove(kPlayUndoPath);
        SetPlayUnsettled(false);
        return;
    }
    g_counted_game = games[0];
    g_counted_had_record = text.find(kPlayUndoNew) == std::string::npos;
    g_counted_before = before;
    TakeBackPlay();  // takes the note away once the history is saved
}

void TakeBackPlay() {
    if (g_counted_game.empty()) return;
    g_history.restore(g_counted_game, g_counted_had_record ? &g_counted_before : nullptr);
    if (!WriteHistory()) {
        MarkPlayFailed();  // the count is still on the card: the next start tries again
        logf("Play history: the launch failed, but %s could not be written, so this start of %s may still count as a play\n",
             kHistoryPath, g_counted_game.c_str());
        return;
    }
    logf("Play history: the launch failed, so this start of %s is not counted as a play\n", g_counted_game.c_str());
    g_counted_game.clear();
    std::remove(kPlayUndoPath);
    SetPlayUnsettled(false);
}

void RememberLaunchedTile(const std::string& key) {
    mkdir("sd:/riftwii", 0777);
    if (FILE* f = std::fopen(kLastTilePath, "wb")) {  // riftwii/profiles.hpp
        const std::string line = key + "\n";
        std::fwrite(line.data(), 1, line.size(), f);
        std::fclose(f);
    }
}

namespace {

// The 0x80-byte record from the emulated NAND folder's copy when the game ran
// in one and the file is there, else the Wii's own. 0 bytes read when there
// is none or it cannot be read. `buffer` is 32-byte aligned for ISFS.
std::size_t ReadPlayLog(const std::string& emulated_nand, std::uint8_t* buffer) {
    if (!emulated_nand.empty()) {
        FILE* f = std::fopen((emulated_nand + kPlayLogName).c_str(), "rb");
        if (!f) {
            // The game ran in that NAND: the Wii's own copy can only be an older play's.
            logf("Play time: no play log in the emulated NAND %s\n", emulated_nand.c_str());
            return 0;
        }
        const std::size_t got = std::fread(buffer, 1, kPlayLogBytes, f);
        std::fclose(f);
        return got;
    }
    if (NandOpen() < 0) return 0;
    const auto read_and_close = [&](s32 handle) -> std::size_t {
        const s32 bytes = ISFS_Read(handle, buffer, kPlayLogBytes);
        ISFS_Close(handle);
        return bytes > 0 ? static_cast<std::size_t>(bytes) : 0;
    };
    std::size_t got = 0;
    s32 fd = ISFS_Open(kPlayLogName, ISFS_OPEN_READ);
    // The Wii Menu's own file can be closed to an app until IOS's NAND
    // permission check is opened (as for its write, boot.cpp). That patch
    // runs under a marker on the card, as the Message Board's does: found at
    // the next start, the patch is not tried again.
    if (fd == -102) {
        constexpr const char* kTry = "sd:/riftwii/playtime_try.txt";
        if (FILE* m = std::fopen(kTry, "rb")) {
            std::fclose(m);
            std::remove(kTry);
            logf("Play time: stopped RiftWii last time (%s was left); the permission check is not opened\n", kTry);
        } else {
            FILE* made = std::fopen(kTry, "wb");
            if (!made) {
                // No guard, no patch: a card that cannot be written cannot say it was stopped.
                logf("Play time: %s could not be made, so the permission check is not opened\n", kTry);
            } else {
                std::fclose(made);
                NandPermissionSession permissions("Play time");
                fd = ISFS_Open(kPlayLogName, ISFS_OPEN_READ);
                if (fd < 0) logf("Play time: play_rec.dat refused (%d), permission check %s\n", fd, permissions.IsOpen() ? "open" : "not open");
                if (fd >= 0) got = read_and_close(fd);
            }
            std::remove(kTry);
        }
    } else if (fd >= 0) {
        got = read_and_close(fd);
    }
    NandClose();
    return got;
}

}  // namespace

void CollectPlayTime() {
    // Once per launch: the note is removed first, so whatever happens below
    // (a refusal, a stop) it is not tried again at the next start.
    std::string text;
    if (!ReadTextFile(kPlayMarkerPath, text, 512)) return;
    std::remove(kPlayMarkerPath);
    PlayMarker launch;
    if (Settings().play_history == "off") return;
    if (!parse_play_marker(text, launch)) {
        logf("Play time: %s could not be read, so no play time is added\n", kPlayMarkerPath);
        return;
    }
    const std::string& key = launch.key;
    if (!History().find(key)) return;
    if (launch.emu_nand.compare(0, 4, "usb:") == 0) {
        // USB is mounted later, on its own thread, not at start.
        logf("Play time: %s ran in an emulated NAND on USB, which is not read at start\n", key.c_str());
        return;
    }
    alignas(32) std::uint8_t buffer[kPlayLogBytes] = {};  // on the stack: nothing stays in MEM1
    const std::size_t got = ReadPlayLog(launch.emu_nand, buffer);
    PlayLogSession session;
    if (!parse_play_log(buffer, got, session)) {
        logf("Play time: no play log to read for %s\n", key.c_str());
        return;
    }
    Totals();
    if (g_totals_blocked) return;  // the session's time stays unadded rather than lose the others
    const PlayTotal* now = g_totals.find(key);
    std::uint64_t seconds = 0;
    const SessionVerdict verdict =
        judge_play_session(session, key, now ? now->session_start : 0, launch.launch, seconds);
    if (verdict != SessionVerdict::counted) {
        logf("Play time: %s's log not added (%s)\n", key.c_str(),
             verdict == SessionVerdict::other_game        ? "another game's"
             : verdict == SessionVerdict::before_launch   ? "from before the launch"
             : verdict == SessionVerdict::after_launch    ? "over 24 hours after the launch, a clock jump"
             : verdict == SessionVerdict::counted_already ? "counted before"
             : verdict == SessionVerdict::no_start        ? "no start time"
             : verdict == SessionVerdict::backwards       ? "ends before it starts"
                                                          : "over 24 hours");
        return;
    }
    g_totals.add(key, seconds, session.start);
    if (!WriteTotals()) {
        logf("Play time: %s could not be written, so %llu s for %s is not kept\n", kPlayTotalsPath,
             static_cast<unsigned long long>(seconds), key.c_str());
        g_totals_loaded = false;  // read again from the card next time, not the unsaved sum
        g_totals = PlayTotals{};
        return;
    }
    logf("Play time: %s played %llu s added\n", key.c_str(), static_cast<unsigned long long>(seconds));
}

std::string LastGameKey() {
    const bool history_enabled = Settings().play_history != "off";
    std::string last_tile;
    if (!history_enabled) ReadTextFile(kLastTilePath, last_tile, 128);
    // Do not load old history when it is disabled.
    return last_game_key(history_enabled ? History() : g_history, history_enabled, last_tile);
}

bool ForgetPlays(const std::string& game_id) {
    // The total goes first, whether or not the history lists the game (an
    // unreadable history.txt reads as empty): when it cannot be removed, the
    // history entry stays too, so the two still agree and forgetting can be
    // tried again, instead of the old total on the card coming back under a
    // later session or a new tile of the same name.
    Totals();
    if (g_totals_blocked) {
        // The file is there but unreadable: its total for this game would
        // come back once it reads again, so nothing is forgotten yet. The
        // next try reads the card again rather than this run's verdict.
        logf("Play time: %s could not be read, so %s is not forgotten\n", kPlayTotalsPath, game_id.c_str());
        g_totals_loaded = false;
        g_totals_blocked = false;
        g_totals = PlayTotals{};
        return false;
    }
    if (g_totals.find(game_id)) {
        g_totals.forget(game_id);
        if (!WriteTotals()) {
            logf("Play time: %s could not be written, so %s is not forgotten\n", kPlayTotalsPath, game_id.c_str());
            g_totals_loaded = false;  // read again from the card, not the unsaved removal
            g_totals = PlayTotals{};
            return false;
        }
    }
    if (History().find(game_id)) {
        g_history.forget(game_id);
        WriteHistory();
    }
    return true;
}

namespace {

// Reads at most kHomeOrderMaxBytes of the order file, however large it
// is: a file grown past that still gives its first games, cut back to
// its last whole line. False when it is there but cannot be read.
bool ReadHomeOrderFile(const char* file, std::vector<std::string>& order) {
    struct stat st;
    std::string path = file;
    if (stat(path.c_str(), &st) != 0) {
        // A power cut between the two renames leaves only the backup.
        path += ".bak";
        if (stat(path.c_str(), &st) != 0) return true;
    }
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::string head(kHomeOrderMaxBytes, '\0');
    const std::size_t got = std::fread(&head[0], 1, head.size(), f);
    const bool failed = std::ferror(f) != 0;
    // One byte more than the cap means the file went on past it.
    const bool cut = got == kHomeOrderMaxBytes && std::fgetc(f) != EOF;
    std::fclose(f);
    if (failed) return false;
    head.resize(got);
    if (cut)
        logf("Home order: %s is larger than %u KiB, so only its first %u KiB are read\n", path.c_str(),
             static_cast<unsigned>(kHomeOrderMaxBytes >> 10), static_cast<unsigned>(kHomeOrderMaxBytes >> 10));
    order = parse_home_order(whole_lines(head, cut));
    return true;
}

}  // namespace

const std::vector<std::string>& HomeOrder(OrderList list) {
    SavedOrder& saved = OrderFor(list);
    const char* path = saved.path;
    if (!saved.loaded) {
        saved.loaded = true;
        saved.unreadable = !ReadHomeOrderFile(path, saved.keys);
        if (saved.unreadable)
            logf("Home order: %s is there but could not be read, so moves are not saved over it\n", path);
        else
            logf("Home order: read %u tiles from %s.\n", static_cast<unsigned>(saved.keys.size()), path);
    }
    return saved.keys;
}

const CaseColourOverrides& PlayerCaseColours() {
    if (!g_case_colours_loaded) {
        g_case_colours_loaded = true;
        std::string text;
        if (ReadTextFile(kCaseColoursPath, text)) {
            const int skipped = parse_case_colour_overrides(text, g_case_colours);
            logf("Case colors: %u line(s) in %s\n", static_cast<unsigned>(g_case_colours.size()), kCaseColoursPath);
            if (skipped > 0)
                logf("Case colors: %d line(s) in %s were left out: not an ID and an rrggbb color, or past the "
                     "first %u\n",
                     skipped, kCaseColoursPath, static_cast<unsigned>(kMaxCaseColourOverrides));
        }
    }
    return g_case_colours;
}

void ForgetCardHistoryAndOrder() {
    g_case_colours.clear();
    g_case_colours_loaded = false;
    g_history = PlayHistory{};
    g_history_loaded = false;
    g_history_blocked = false;
    g_history_from_backup = false;
    g_totals = PlayTotals{};
    g_totals_loaded = false;
    g_totals_blocked = false;
    g_home_order = SavedOrder{g_home_order.path, {}};
    g_app_order = SavedOrder{g_app_order.path, {}};
    // A failed launch's note on this card is settled as at a start: what this
    // run knew of one was the other card's (the note's own mark tells).
    g_counted_game.clear();
    SetPlayUnsettled(false);
    SettleLastPlay();
}

bool SaveHomeOrder(const std::vector<std::string>& order, OrderList list) {
    HomeOrder(list);
    SavedOrder& saved = OrderFor(list);
    const char* path = saved.path;
    saved.keys = order;
    // A file that could not be read is kept: writing the moves over it
    // would lose every place it holds.
    if (saved.unreadable) {
        logf("Home order: the move lasts until RiftWii closes; %s is left as it was\n", path);
        return false;
    }
    const std::string text = serialize_home_order(order);
    // Homebrew's list: only what ReadHomeOrderFile reads back counts as
    // saved. A longer file (120 apps with very long folder names) would lose
    // its end at the next start, so the file on the card stays as it was.
    // Home's own list is written as before: its first 64 KiB come back,
    // and a move near the front is kept.
    if (list == OrderList::Homebrew && text.size() > kHomeOrderMaxBytes) {
        logf("Home order: %s would be %u KiB, more than the %u KiB read back, so it is left as it was and the "
             "new order lasts until RiftWii closes\n",
             path, static_cast<unsigned>((text.size() + 1023) >> 10), static_cast<unsigned>(kHomeOrderMaxBytes >> 10));
        return false;
    }
    mkdir("sd:/riftwii", 0777);
    if (!ReplaceWholeFile(path, text.data(), text.size())) {
        logf("Home order: %s could not be written, so the new order lasts until RiftWii closes\n", path);
        return false;
    }
    logf("Home order: wrote %u tiles to %s.\n", static_cast<unsigned>(std::min(order.size(), kHomeOrderMaxGames)),
         path);
    return true;
}

std::string PlayNote(const std::string& game_id, bool compact) {
    if (Settings().play_history == "off") return "";
    const PlayRecord* r = History().find(game_id);
    if (!r || r->count == 0) return "";
    const std::time_t when = static_cast<std::time_t>(r->last);
    struct tm local;
    localtime_r(&when, &local);
    const std::string day = tr("{1}/{2}", {std::to_string(local.tm_mon + 1), std::to_string(local.tm_mday)});
    if (compact) return r->count == 1 ? tr("Played once") : tr("Played {1} times", {std::to_string(r->count)});
    if (r->count == 1) return tr("Played once, on {1}", {day});
    return tr("Played {1} times, last on {2}", {std::to_string(r->count), day});
}

namespace {

// The cheats picked for the game, as a code list (empty when none).
std::vector<std::uint8_t> CheatGct(const FrontendState& state, std::size_t& count, bool log,
                                   CheatWarning* problem = nullptr) {
    count = 0;
    if (!state.model.game.cheats) return {};
    CheatFile file;
    std::string status;
    const std::string source = GameCheatPath(state.game_id, state.model.game.cheat_source);
    if (!LoadGameCheats(state.game_id, state.game_revision, false, file, status, source)) {
        if (log) logf("Cheats: none loaded for %s: %s\n", state.game_id.c_str(), status.c_str());
        return {};
    }
    // Missing sources use only the main file's own remembered picks.
    // Identical names in two files must never borrow each other's ticks.
    const auto& game = state.model.game;
    const std::set<std::string>* names = &game.cheat_names;
    if (!game.cheat_source.empty() && source != game.cheat_source) {
        const auto saved = game.cheat_picks.find(source);
        if (saved == game.cheat_picks.end()) return {};
        names = &saved->second;
    }
    if (names->empty()) return {};
    std::string incomplete;
    std::vector<std::uint8_t> gct = build_gct(file, *names, count, &incomplete);
    if (!incomplete.empty()) {
        if (log) logf("Cheats: %s may run past the end of its code.\n", incomplete.c_str());
        const CheatWarning warning{
            tr("This cheat looks incomplete and may crash the game. Turn it off or replace it: {1}", {incomplete}),
            source};
        if (problem) *problem = warning;
        // The launch itself: the file the player answered for may be gone by
        // now (a drive pulled out after Continue), and this one's cheat is
        // another one (CodeRabbit on #894).
        if (log && state.cheat_warning_asked && state.cheat_warning_accepted != warning.key()) {
            logf("Cheats: all left out: that cheat, from %s, isn't the one you were asked about.\n", source.c_str());
            count = 0;
            return {};
        }
    }
    if (log)
        logf("Cheats: %u of %u picked for %s\n", static_cast<unsigned>(count),
             static_cast<unsigned>(names->size()), state.game_id.c_str());
    if (count == 0) gct.clear();
    return gct;
}

// A pack by the name a launch file gives it: the file's name when it is in
// sd:/riivolution (shorter, and the launch has to fit in one sector), else
// its whole path. A bare name always means sd:/riivolution, as it did
// before a pack folder could be chosen (headless.cpp looks there first), so
// a pack of the same name in the chosen folder is named by its path.
std::string pack_name_for_request(const std::string& path) {
    constexpr const char* kFolder = "sd:/riivolution/";
    const std::size_t folder = std::char_traits<char>::length(kFolder);
    if (path.compare(0, folder, kFolder) == 0 && path.find('/', folder) == std::string::npos) {
        return path.substr(folder);
    }
    return path;
}

// The launch that starts the game again after its own Reset: what the
// menu (or the loader that started RiftWii) launched it with, written as
// the headless launch that makes the same choices. Empty, with the reason
// logged, when there is no such launch to make: a WiiWare or Virtual
// Console game (the channel loader starts those), a code build started
// without RiftWii's extras, or a request that RiftWii itself would refuse.
std::vector<std::string> RestartArguments(const FrontendState& state, const LaunchExtras& extras,
                                          const HeadlessLaunch* headless) {
    if (state.use_channel || state.game_id.empty()) return {};
    if (state.use_share) {
        // A restart request has no way to name a network share without
        // storing its address and password on the card, and "from disc"
        // would look for a disc in the drive instead.
        logf("Reset: the game's own Reset restarts it without RiftWii: a network game cannot be started again from "
             "the card\n");
        return {};
    }
    // Only a game that has a code build: code_build_plain also comes out true
    // for any game when settings.txt has "code_build_extras = off".
    if (extras.code_build_plain && !extras.code_builds.empty()) {
        logf("Reset: the game's own Reset restarts it without its packs: the code build started without RiftWii's "
             "extras\n");
        return {};
    }
    HeadlessLaunch h;
    h.game = state.game_id;
    h.reset = true;
    // Code builds started with RiftWii's extras (the menu's answer, #386)
    // come back with them, whatever settings.txt says.
    h.code_build_extras = !extras.code_builds.empty();
    h.code_build_crash_logs = !extras.code_builds.empty() && extras.code_build_crash_logs;
    const ImageGame* image = nullptr;
    if (state.use_usb && state.usb_index < state.usb_catalog.games.size()) {
        h.from = "usb";
        image = &state.usb_catalog.games[state.usb_index];
    } else if (state.use_sd && state.sd_index < state.sd_catalog.games.size()) {
        h.from = "sd";
        image = &state.sd_catalog.games[state.sd_index];
    } else {
        h.from = "disc";
    }
    if (image != nullptr && (image->path.compare(0, 4, "sd:/") == 0 || riftwii::is_usb_path(image->path))) {
        h.path = image->path;
    }
    const std::string folder = std::string(kChoicesDir) + "/";
    if (state.choices_path.compare(0, folder.size(), folder) == 0) h.choices = state.choices_path.substr(folder.size());
    h.packs_given = true;
    for (const LaunchPackage& p : state.model.packages) {
        if (!p.enabled) continue;
        if (p.code_build()) h.code_builds.push_back(p.path);
        else h.xmls.push_back(pack_name_for_request(p.path));
    }
    // Only the settings a launch file has keys for; the rest come back from
    // the choices file (the model restores the game's own settings from it).
    const GameSettings& game = state.model.game;
    h.settings.video_mode = game.video_mode;
    h.settings.video_width = game.video_width;
    h.settings.deflicker = game.deflicker;
    h.settings.borders = game.borders;
    h.settings.language = game.language;
    h.settings.cios = game.cios;
    h.settings.server = game.server;
    if (extras.server == WfcServer::Custom) h.wfc_domain = extras.wfc_domain;
    if (headless != nullptr) {
        h.gct = headless->gct;
        h.return_to = headless->return_to;
        h.return_to_menu = headless->return_to_menu;
    }
    std::vector<std::string> args = headless_launch_arguments(h);
    // The same check the next start makes of it, so a launch it would refuse
    // is not offered.
    HeadlessLaunch again;
    std::string why;
    if (!parse_headless_launch(args, again, why)) {
        logf("Reset: the game's own Reset restarts it without its packs: the launch it would make is refused (%s)\n",
             why.c_str());
        return {};
    }
    return args;
}

}  // namespace

bool CheckCodeBuilds(const FrontendState& state, std::string& error) {
    if (state.model.code_builds().empty()) return true;
    std::size_t count = 0;
    CodeBuildLaunch launch;
    return PrepareCodeBuilds(state.model, state.game_id, CheatGct(state, count, false), launch, error);
}

CheatWarning IncompleteCheatWarning(const FrontendState& state) {
    std::size_t count = 0;
    CheatWarning warning;
    CheatGct(state, count, false, &warning);
    return warning;
}

bool UsbClassicOnDefault(const FrontendState& state) {
    // A channel on the Wii's own NAND or a WFS drive is handed to the
    // system's loader, with none of RiftWii's pad code: not promised there
    // (CodeRabbit).
    if (ChannelStartsWithoutRiftWii(state)) return false;
    return state.model.pack_gc_controllers().empty() && HidPadsConnected() && state.model.code_builds().empty() &&
           !riftwii::game_clears_mem1_top(state.game_id) && !riftwii::game_needs_most_of_mem2(state.game_id);
}

std::string DefaultAspectFor(const FrontendState& state) {
    const bool virtual_console = state.use_channel && state.channel_index < state.channels.size() &&
                                 state.channels[state.channel_index].kind.kind == ChannelKind::VirtualConsole;
    return default_aspect(Settings().aspect, virtual_console, TvShapeSwitchable());
}

// Settings > Controllers, the same for every game: the GameCube adapter,
// GameCube controllers' rumble and their calibrated sticks.
static void AddGcPadSettings(LaunchExtras& extras) {
    const std::string& adapter = Settings().gc_adapter;
    extras.gc_adapter = adapter == "on"     ? GcAdapterMode::On
                        : adapter == "demo" ? GcAdapterMode::Demo
                        : adapter == "off"  ? GcAdapterMode::Off
                                            : GcAdapterMode::Auto;
    extras.gc_rumble_off = Settings().gc_rumble == "off";
    extras.pad_calibrated = LoadPadCalibrationTable(extras.pad_calibration);
}

void PrepareGcPadSettings() {
    LaunchExtras extras = CurrentLaunchExtras();
    AddGcPadSettings(extras);
    SetLaunchExtras(std::move(extras));
}

void PrepareLaunchExtras(const FrontendState& state, const HeadlessLaunch* headless) {
    LaunchExtras extras;
    extras.game_id = state.game_id;
    extras.gc_card_fallback = state.gc_card_fallback;
    // A tile keeps its choices in a file of its own, and the launch reads
    // the game's: the card the page checked is passed on here, every kind
    // of it (CodeRabbit and DeepSeek on #760).
    extras.gc_card = gc_card_effective(state.model.game, Settings().gc_card);
    extras.gc_card_name = state.model.game.gc_card_name;
    extras.gc_lan = state.model.game.gc_lan;
    extras.gc_lan_host = state.model.game.gc_lan_host;
    extras.gc_save_states = state.model.game.gc_save_states;
    extras.video = effective_video(state.model.game, Settings());
    extras.language = effective_game_language(state.model.game, Settings());
    extras.server = effective_wfc_server(state.model.game, Settings());
    extras.region_video = state.model.game.region_video == "on";
    extras.pack_keeps_saves = !state.model.pack_save_owner().empty();
    // The game's own choice, or its Default.
    const std::string aspect = state.model.game.aspect == "global" ? DefaultAspectFor(state) : state.model.game.aspect;
    extras.aspect = aspect == "4:3" ? 0 : aspect == "16:9" ? 1 : -1;
    // The game's own Rumble, or Settings > Wii Remote rumble for every game.
    extras.rumble_off = state.model.game.rumble == "off" || Settings().wiimote_rumble == "off";
    extras.speaker_off = state.model.game.speaker == "off";
    extras.crash_logs = state.model.game.crash_logs != "off";
    // The game's own setting, or with it Off, the form an enabled pack asks
    // for (riftwii-controllers).
    const std::string gc_controllers = state.model.effective_gc_controllers();
    extras.gc_standin = riftwii::is_controller_form(gc_controllers);
    extras.gc_standin_nunchuk = gc_controllers == "nunchuk";
    extras.gc_standin_sideways = gc_controllers == "sideways";
    extras.gc_standin_pointing = gc_controllers == "pointing";
    extras.gc_standin_gamecube = gc_controllers == "gamecube";
    // Default (no form chosen, none from a pack): USB controllers play as
    // Classic Controllers where a USB pad was seen in the menu, USB input is
    // on and the adapter's driver runs (it serves the USB pads too). The
    // GameCube adapter's controllers, and the Wii's own ports', stay as they
    // are. A code build, or a game that clears MEM1's top, keeps USB pads as
    // GameCube controllers (the launch leaves the stand-in out there).
    // (A launch from autorun or another loader can come before the menu
    // has looked for USB pads: their layouts are loaded first, as the
    // launch's own adapter set-up does.)
    // The device list is refreshed first, so a pad plugged in since the
    // menu's last look counts (SetLaunchExtras refreshes it again, before
    // any IOS reload, as here; CodeRabbit).
    if (!extras.gc_standin) HidPadsPreload(true);
    extras.gc_usb_classic = !extras.gc_standin && UsbClassicOnDefault(state);
    if (extras.gc_usb_classic) extras.gc_standin = true;
    // The game's own layout for that form (#658 step 5): an enabled stand-in
    // pack's layout file, the player's own over it, read while the card is
    // RiftWii's. The GameCube controller choice has none.
    if (extras.gc_standin && !extras.gc_standin_gamecube) {
        std::vector<std::string> skipped;
        extras.gc_layout_pack = state.model.pack_gc_layout(&skipped);
        for (const std::string& s : skipped) logf("GameCube controller layout: %s (skipped)\n", s.c_str());
        extras.gc_layout = LoadPadLayout(extras.game_id, extras.gc_standin_shape(), extras.gc_layout_pack,
                                         extras.gc_layout_swap, extras.gc_layout_contexts, extras.gc_layout_gestures);
    }
    extras.region_strings = state.model.game.region_strings == "on";
    extras.wfc_domain = wfc_domain(extras.server, Settings().wfc_domain);
    AddGcPadSettings(extras);
    extras.screenshots = Settings().screenshots == "on";
    extras.cheat_gct = CheatGct(state, extras.cheat_count, true);
    CodeBuildLaunch builds;
    std::string error;
    if (PrepareCodeBuilds(state.model, state.game_id, extras.cheat_gct, builds, error)) {
        extras.cheat_gct = std::move(builds.gct);
        extras.code_builds = builds.names;
        extras.code_build_in_image = builds.in_image;
        extras.code_build_image = builds.image;
        extras.code_list_start = builds.list_start;
        extras.code_list_end = builds.list_end;
        extras.code_hooktype = builds.hooktype;
        extras.pokes = std::move(builds.pokes);
        // The menu asks at Start (or remembers the answer), and a start from
        // it follows that answer, as does its Reset (extras=with); a launch
        // without the menu (autorun, another loader) goes by settings.txt
        // "code_build_extras = off".
        const auto setting = Settings().other.find("code_build_extras");
        const bool setting_off = setting != Settings().other.end() && setting->second == "off";
        const bool reset_with = headless != nullptr && headless->code_build_extras;
        extras.code_build_plain = state.code_build_asked ? state.code_build_plain : !reset_with && setting_off;
        // Crash logs (#496): the Mods page's switch, a Reset's crashlogs=on,
        // or settings.txt "code_build_crash_logs = on"; off otherwise.
        const auto logs_setting = Settings().other.find("code_build_crash_logs");
        const bool logs_on = logs_setting != Settings().other.end() && logs_setting->second == "on";
        const bool reset_logs = headless != nullptr && headless->code_build_crash_logs;
        extras.code_build_crash_logs = state.code_build_asked ? state.code_build_crash_logs : reset_logs || logs_on;
    } else {
        logf("Code builds are off: %s\n", error.c_str());  // the game page checked before Start
    }
    if (headless) {
        if (!headless->wfc_domain.empty() && extras.server == WfcServer::Custom) extras.wfc_domain = headless->wfc_domain;
        // A code build (Project+) brings its own codes; the other loader's
        // cheats only count without one.
        const bool no_build = extras.code_builds.empty();
        if (no_build && headless->gct == "none") {
            extras.cheat_gct.clear();
            extras.cheat_count = 0;
        } else if (no_build && !headless->gct.empty()) {
            // A missing file reads as empty, which the magic check refuses.
            std::vector<std::uint8_t> gct;
            ReadWholeFile(headless->gct, gct);
            // A GCT starts 00D0C0DE 00D0C0DE and ends F0000000 00000000.
            static const std::uint8_t kMagic[8] = {0x00, 0xD0, 0xC0, 0xDE, 0x00, 0xD0, 0xC0, 0xDE};
            if (gct.size() >= 16 && gct.size() % 8 == 0 && std::equal(kMagic, kMagic + 8, gct.begin())) {
                extras.cheat_count = gct.size() / 8 - 2;
                extras.cheat_gct = std::move(gct);
                logf("Cheats: %s (%u lines)\n", headless->gct.c_str(), static_cast<unsigned>(extras.cheat_count));
            } else {
                logf("Cheats: %s is missing or not a GCT file; no cheats\n", headless->gct.c_str());
                extras.cheat_gct.clear();
                extras.cheat_count = 0;
            }
        }
        extras.return_to = headless->return_to;
        extras.return_to_menu = headless->return_to_menu;
    }
    // Wii games only: a GameCube game's code handler is the plugin's.
    const std::string& debugger = Settings().wiird_debugger;
    extras.wiird_debugger = debugger == "on" || debugger == "pause";
    extras.wiird_pause = debugger == "pause";
    extras.restart_args = RestartArguments(state, extras, headless);
    SetLaunchExtras(std::move(extras));
}

std::string PlayTimeNote(const std::string& game_id, bool gamecube) {
    if (Settings().play_history == "off") return "";
    const PlayRecord* r = History().find(game_id);
    if (!r || r->count == 0) return "";
    // GameCube games, emulator games and anything that is not a Wii game's
    // tile (homebrew is not in the history at all) have no play log.
    if (gamecube || !valid_tile_key(game_id)) return tr("Play time not recorded");
    Totals();
    const PlayTotal* t = g_totals.find(game_id);
    if (!t || t->seconds == 0) return "";
    const std::uint64_t minutes = t->seconds / 60;
    std::string how;
    if (minutes == 0) how = tr("under 1 min");
    else if (minutes < 60) how = tr("{1} min", {std::to_string(minutes)});
    else how = tr("{1} h {2} min", {std::to_string(minutes / 60), std::to_string(minutes % 60)});
    return tr("Play time {1}", {how});
}

}  // namespace riftwii::wii
