// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "riftwii/dol.hpp"
#include "riftwii/sha1.hpp"

// WiiWare and Virtual Console games installed on the Wii: which of the
// Wii's titles they are, and where their files lie in its memory (the
// NAND). Plain data, host-tested; wii/storage/nandchannels.cpp lists the
// titles and reads the files.
//
// Sources (no code taken from any of them): wiibrew's public pages
// "Title database" (title types, and the first letter of a channel's
// four-letter code: W for WiiWare, F, J, N and so on for each Virtual
// Console system), "Title metadata" (the TMD's layout) and "NAND"
// (/title/<upper>/<lower>/content/<content id>.app).
namespace riftwii {

// Titles whose upper half is this are channels installed from the Wii
// Shop or a WAD: WiiWare, Virtual Console, Nintendo's own channels, and
// homebrew channels. Discs' data and the system's channels have others.
constexpr std::uint32_t kDownloadedChannels = 0x00010001;
constexpr std::uint32_t kSystemChannels = 0x00010002;
constexpr std::uint32_t kHiddenChannels = 0x00010008;
// Titles a disc installs: Dragon Quest X's launcher among them
// (riftwii/wfstitle.hpp).
constexpr std::uint32_t kDiscChannels = 0x00010004;

enum class ChannelKind {
    None,           // not a game: a Nintendo channel, a homebrew channel, RiftWii's own
    WiiWare,
    VirtualConsole,
    Other,          // a custom inject or hand-made channel whose code starts with none of the letters above
    Wfs,            // Dragon Quest X: its boot program on the Wii, its game on a WFS USB drive (is_wfs_game)
};

// The first letter of Nintendo's own channels' codes (HAA Photo, HAB Shop,
// HAC Mii, HAD Forecast, HAE, HAF, HAG, HCF, HAY, HCC...). None is a game, so
// leave out every code starting with this letter.
constexpr char kNintendoChannelLetter = 'H';

struct ChannelClass {
    ChannelKind kind = ChannelKind::None;
    // For Virtual Console: the system it comes from, in English ("NES",
    // "Nintendo 64"); empty otherwise.
    std::string system;
};

// The four-letter code of a title's lower half ("WBME"), or empty when
// any of its bytes is not an upper-case letter or a digit.
std::string channel_code(std::uint64_t title_id);

// Whether a title is a game RiftWii lists as a channel, by its upper half
// and the first letter of its code. Known homebrew channels (the Homebrew
// Channel's LULZ and JODI, RiftWii's UFTW) and Nintendo's own channels
// (H...) are left out. A code with any other first letter is ChannelKind::Other,
// which the caller still judges with judge_unlisted_channel.
ChannelClass classify_channel(std::uint64_t title_id);

// Why a title in the downloaded-channels folder (00010001) that
// classify_channel passes over is left out, as a clause for the log
// ("its code starts with H, ..."); empty for a title that is listed or that
// is not in that folder at all (system, disc, DLC and hidden titles are
// never scanned).
std::string channel_left_out_reason(std::uint64_t title_id);

// Whether `code` belongs to a known homebrew channel.
bool is_homebrew_code(const std::string& code);

bool is_nintendo_channel(std::uint64_t title_id);

// Whether a title is a game whose program IOS59 serves from a WFS USB
// drive (Dragon Quest X; riftwii/wfstitle.hpp): one a disc installed
// (00010004) whose TMD has the WFS title type. classify_channel leaves
// those titles out; the listing reads their TMD and asks this.
bool is_wfs_game(std::uint64_t title_id, std::uint32_t title_type);

// A forwarder channel's program is a few tens of KB; an inject's holds an
// emulator and a game, megabytes. Programs above this are never forwarders,
// and the listing reads no more than this much of one.
constexpr std::size_t kForwarderMaxBytes = 256 * 1024;

// The app path a forwarder's program names: the run of printable text
// around the first "/apps/", "boot.dol" or "boot.elf" in `bytes`, cut to a
// bounded length, or empty when there is none.
std::string forwarder_app_path(const std::uint8_t* bytes, std::size_t size);

// Retail games and Nintendo's Virtual Console emulators (which every
// inject uses) load their program from 0x80004000 or close to it and stay
// below about 0x80900000. Homebrew loaders and forwarders often place
// themselves high, to leave room for what they load: Retro Rewind's
// channel loads at 0x81000000. A DOL with any section at or above this is
// taken for homebrew. 0x80003100 (libogc's default start) is below it on
// purpose: nothing here shows retail never uses it, so it counts as a game.
constexpr std::uint32_t kHomebrewLoadAddress = 0x80A00000;

struct ChannelVerdict {
    bool left_out = false;  // not listed on Home
    std::string reason;     // for the log, when left out
    // Which rule of judge_unlisted_channel decided it (1 to 4), 0 when it
    // is shown; the log names it so a report says why a channel was hidden.
    int rule = 0;
    // The content ID of the boot content that could not be read, when that
    // was the reason (rule 2); 0 otherwise.
    std::uint32_t unread_content_id = 0;
};

// One of a TMD's content records.
struct TmdContent {
    std::uint32_t id = 0;     // the file's name on the NAND, %08x.app
    std::uint16_t index = 0;  // 0 is the banner, the boot index the program
    std::uint16_t type = 0;   // 1 normal, 0x4001 optional (downloadable extras), 0x8001 shared
    std::uint64_t size = 0;
    Sha1Digest sha1{};        // of its plain bytes
};

struct TmdContents {
    std::uint64_t title_id = 0;
    std::uint32_t required_ios = 0;  // 0 when the TMD names no IOS
    std::uint16_t boot_index = 0;    // the content the system starts
    std::uint32_t title_type = 0;    // 0x20: a WFS title (riftwii/wfstitle.hpp)
    // The two-letter maker code (the TMD's group ID, "01" for Nintendo),
    // empty when its bytes are not letters or digits.
    std::string maker;
    std::vector<TmdContent> contents;
};

// The content records of a TMD as the Wii stores it (with its signature
// in front, as ES_GetStoredTMD returns it). False when it is too small
// for its own content count.
bool parse_tmd_contents(const std::uint8_t* tmd, std::size_t size, TmdContents& out, std::string& error);

// The contents a channel opens through ES while it runs and can't do
// without: all but the optional ones (downloadable extras, which may never
// have been bought). Their indexes, in TMD order.
std::vector<std::uint16_t> required_content_indexes(const TmdContents& contents);

// What the Wii's file system answers when a file is not there. One it only
// refuses to show gives another error (-102).
constexpr int kNandFileMissing = -106;

// Whether a channel was deleted: it has contents of its own (not shared
// with other titles), and every one is missing.
// The Wii Menu's delete takes the contents and leaves the TMD, the ticket
// and the save, so the Wii still lists the title. `open_content` gives the
// result of opening a content's file: below zero is an error. Any other
// error than a missing file, or one content still there, says no.
bool channel_contents_deleted(const TmdContents& tmd,
                              const std::function<int(const TmdContent&)>& open_content);

// The six-character ID RiftWii keys a channel by, as a disc game's is its
// four-letter code and its maker ("WBME01"): favourites, play history,
// the stored banner and covers. The code alone gets "01" without a maker.
std::string channel_game_id(const std::string& code, const std::string& maker);

// The GeckoCodes archive keys WiiWare and Virtual Console games by their
// four-letter code alone ("NAAE" for Super Mario 64, "WGOE" for World of
// Goo; "NAAE01" is not there): that code for a channel game's
// six-character ID, empty for any other ID.
std::string channel_cheat_code(const std::string& game_id);

// The record with `index`, or nullptr.
const TmdContent* tmd_content_by_index(const TmdContents& tmd, std::uint16_t index);

// The NAND path of a title's content: "/title/00010001/57424d45/content/00000000.app".
// A shared content (type bit 0x8000) lives in /shared1 under a name that
// only /shared1/content.map knows, so this is only for the title's own ones.
std::string nand_content_path(std::uint64_t title_id, std::uint32_t content_id);

// Where Priiloader keeps the Wii Menu's own program: its installer copies
// the boot content to a file whose content ID has 1 for its first hex digit
// (0000009d.app -> 1000009d.app) and takes the original's place, so the
// copy is there exactly when Priiloader is. Empty when the Wii Menu's TMD
// names no boot content.
std::string priiloader_copy_path(const TmdContents& wii_menu);

// The first bytes of one of a title's own contents (at least the DOL
// header's 0x100 when the file is that long), for choose_channel_program.
struct ContentStart {
    std::uint16_t index = 0;
    std::uint64_t size = 0;  // the whole file's
    std::vector<std::uint8_t> head;
};

// The program RiftWii loads itself in place of the system: the content
// whose DOL starts the game, and its header.
struct ChannelProgram {
    std::uint16_t index = 0;
    DolHeader dol;
    // True when it is not the boot index's content: the boot content was a
    // smaller DOL, a loader that starts this one.
    bool past_loader = false;
    std::string format;  // parse_channel_program's: "DOL", "ELF", ...
};

// Whether a ChannelProgram::format says the DOL was read only leniently
// (see parse_channel_program), as opposed to as the SDK links a game.
bool dol_read_leniently(const std::string& format);

// Why the cheats stay off for `program` when RiftWii's loader starts it,
// or empty when they may go on. A DOL read only leniently (its entry
// outside every text section, or overlapping sections) is not laid out
// as the SDK links a game: it may be a loader that unpacks or reads the
// real game and jumps to it. The code handler's hook would then sit in
// that loader's own retrace handler, which stops running once the game
// starts, while its frames patch code the loader is still filling in. A
// tester's Fluidity (WFLE01) looked like that: its hook was found at
// 0x81342c38, far above the code its cheat patches (0x801b37a4), and the
// screen stayed black.
std::string channel_codes_refusal(const ChannelProgram& program);

// Which content to load: the biggest of the title's own contents (not the
// banner, not a shared one) that is a whole, valid DOL. Many WiiWare games
// boot a small loader that reads the real program from another content;
// loading the biggest DOL skips the loader and starts the game itself, so
// RiftWii's patches go into the code that runs. Virtual Console games boot
// their emulator, and their other contents are archives, not DOLs. False
// when no content has a valid plain or compressed DOL header, with `error`
// saying so: the system then starts the title as the Wii Menu does.
bool choose_channel_program(const TmdContents& tmd, const std::vector<ContentStart>& starts, ChannelProgram& out,
                            std::string& error);

// Header signature only; choose_channel_program also trial-decodes a DOL header.
bool channel_program_compressed(const std::uint8_t* data, std::size_t size,
                                 std::size_t max_out = 24u << 20);

bool unpack_channel_program(std::vector<std::uint8_t>& data, std::string& error,
                            std::size_t max_out = 24u << 20);

// Whether a channel GameTDB does not list stays off Home, judged from the
// title itself. `starts` are the first bytes of its own contents (the
// banner and shared ones need none); the boot content's are up to
// kForwarderMaxBytes, so a small forwarder's text is in them. In order:
//   1. a known homebrew code: left out;
//   2. no readable boot content (missing, shared, or the read failed): left
//      out, as it cannot be started or judged;
//   3. the program RiftWii's loader would take (choose_channel_program) is
//      a DOL with a section at or above kHomebrewLoadAddress: a homebrew
//      loader, left out;
//   4. the boot content is at most kForwarderMaxBytes and names an app to
//      start, or it is a loader whose program (forwarder_second_stage, read
//      whole) names one under /apps/: a forwarder, left out;
//   5. anything else is a game: a custom Virtual Console inject takes a
//      made-up code.
// An ELF or a program that is no DOL is judged by rule 4 only.
ChannelVerdict judge_unlisted_channel(const std::string& code, const TmdContents& tmd,
                                      const std::vector<ContentStart>& starts);

// A forwarder can come in two stages: Nintendont's own channel (WWND, on a
// player's vWii) boots a 4,800-byte loader that starts a 553,600-byte
// program, and only that program names the app ("%s:/apps/Nintendont/
// boot.dol", 477 KB in). A second stage up to this size is read whole and
// searched; an inject's program, emulator and game, is megabytes.
constexpr std::size_t kForwarderProgramMaxBytes = 1024 * 1024;

// The content to read whole for rule 4 before judging: the program
// choose_channel_program takes from `starts`, when the boot content is a
// small loader (at most kForwarderMaxBytes) that starts another content of
// at most kForwarderProgramMaxBytes. -1 when there is none.
int forwarder_second_stage(const TmdContents& tmd, const std::vector<ContentStart>& starts);

// The lowest MEM1 address RiftWii's extras (screenshots, the crash
// recorder, the GameCube adapter, the Wii Remote log) may take in a channel
// game RiftWii's loader starts. A channel has no FST: the extras' blobs
// are carved from below its BI2 at the top of MEM1 down to
// this floor. It is above RiftWii's own memory (`loader_end`), which is in
// use until the game starts, and above every part of the program (sections
// and BSS) that loads past it, rounded up to 32 bytes. Parts below
// `loader_end` (the usual case, from 0x80003400 up) do not move it.
std::uint32_t channel_extras_floor(const DolHeader& program, std::uint32_t loader_end);

// A zero-filled BI2 replaces the NAND boot program's when its main program
// is loaded directly. Reserve it above the arena and extras, without
// touching the program, its BSS or the still-running loader. Zero means
// there is no room; the caller must not clear memory in that case.
constexpr std::uint32_t kChannelBi2Bytes = 0x2000;
std::uint32_t channel_bi2_address(const DolHeader& program, std::uint32_t loader_end);

constexpr std::uint32_t kChannelTitleTypes[] = {kDownloadedChannels, kSystemChannels, kHiddenChannels};

std::vector<std::uint8_t> make_fake_ticket();

// One signed ticket, as ES_Identify takes it.
constexpr std::size_t kSignedTicketBytes = 0x2A4;

// The ticket RiftWii offers ES_Identify when the installed one is refused or
// missing: the installed ticket's first one (the generic ticket without),
// with `title_id` as its title, no console of its own, and fakesigned for
// IOSes with the signing bug (d2x). Exactly one ticket, as ES takes it.
std::vector<std::uint8_t> make_identify_ticket(const std::vector<std::uint8_t>& installed, std::uint64_t title_id);

}  // namespace riftwii
