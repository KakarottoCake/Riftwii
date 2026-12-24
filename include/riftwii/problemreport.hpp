// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// A problem report: one text holding what it takes to see what went wrong
// on someone's Wii (the logs, the crash, the settings, the game's choices
// and its packs' XMLs, the console and its controllers), sent to dpaste.com
// (mclo.gs, then paste.c-net.org, when that fails) so the player only has to
// pass a link on (wii/online/reportsend.hpp).
namespace riftwii {

// Under 384 KiB, the most paste.rs (the old fallback) kept; paste.c-net.org
// took 300 KB in a test.
constexpr std::size_t kReportLimit = 376u * 1024u;

struct ReportPart {
    std::string name;  // "boot.log", "sd:/riivolution/RetroRewind6.xml"
    std::string text;
    bool found = true;  // false: listed as not there
};

// `summary` first, then a table of the parts and each part under its own
// header line. When it all comes to more than `limit` bytes, the biggest
// parts lose the middle (on line boundaries, the start and more of the
// end kept, since a log's last lines say where it stopped) until it fits.
// The summary and every part, its name too, go through the same steps
// first, whatever file it came from: printable_utf8, hide_settings_secrets,
// hide_url_keys and hide_private_text (riftwii/reportprivacy.hpp), as a
// report is posted where anyone can read it. `console_id` is this console's
// own, so that it can be found and left out; 0 when it is not known.
std::string assemble_report(const std::string& summary, const std::vector<ReportPart>& parts, std::size_t limit,
                            std::uint32_t console_id = 0);

// `text` as valid UTF-8 text: each byte that does not start or continue a
// well-formed sequence (overlong forms, surrogates and code points past
// U+10FFFF included), and each control character but tab, CR and LF,
// becomes '?', one byte for one. The report goes up as UTF-8 text, and it
// carries raw files (logs with disc titles in Shift-JIS or Latin-1, bytes
// from a damaged card); paste.rs answered one such report with a 500.
std::string printable_utf8(const std::string& text);

// The game of the launch boot.log holds: the one its first line names
// ("RiftWii 2.4.3-beta: launch SB4E01 with packages"), else, for a boot
// without packs, the one its disc line names ("Disc: RSBE01  "Super Smash
// Bros. Brawl"  disc 0 version 2"). "" when neither is there.
std::string launched_game_id(const std::string& boot_log);

// A pending CTGP-R update's fixed 32-byte DIA0 header and its on-card size.
// Only metadata is described; no payload, signature or package contents are
// read or authenticated. Short, damaged and non-printable headers are safe.
std::string ctgp_update_header_report(const std::uint8_t* data, std::size_t size,
                                      std::uint64_t file_size);

// `settings` with the value of every "key = value" line that sets a secret
// replaced by "(hidden)": riitag_key, the player's RiiTag key, riitag_id,
// their Discord ID, parental_pin, the parental PIN's hash (which a 4-digit
// PIN cannot keep secret once public), and passwords and API keys. The key
// may be in any case, spelled with other separators or a little off, or
// follow a byte order mark: RiftWii doesn't read such a line, but it keeps
// it in the file, with the secret in it. Any other text is unchanged, so
// this needs no telling which file is settings.txt.
std::string hide_settings_secrets(const std::string& settings);

// Every "key=" value in a URL's query ("?key=..." or "&key=...", any case)
// replaced by "(hidden)": a RiiTag key logged with an address. Reports are
// posted publicly, so assemble_report applies this to everything.
std::string hide_url_keys(const std::string& text);

// The packs a choices file (sd:/riftwii/choices/<ID>.txt) has turned on,
// as it names them ("RetroRewind6.xml", "mod.xml @ 192.168.1.20:1137").
std::vector<std::string> enabled_pack_files(const std::string& choices);

// Whether a file a choices file names may go into a report: its name ends
// in .xml, in any case, and its text has a pack's <wiidisc> element. The
// XML need not be valid otherwise, as a broken pack is what a report may be
// about. A choices file can name any file on the card; the rest stay out.
bool pack_xml_name(const std::string& file);
bool pack_xml_text(const std::string& text);

// The cheats a choices file has picked ("*riftwii*\tcheat\t<name>" lines),
// each as the game's cheat file has it (its name, code lines and notes as
// written), then what RiftWii read of it: its code lines, placeholders
// left to fill in, or that the file has no cheat of that name. Says so
// when cheats are off or none is picked. A report carries these rather
// than the whole file, which can be a downloaded archive of 70 KB.
std::string picked_cheats_report(const std::string& choices, const std::string& cheat_text);

// A paste site's answer to the upload: 200 or 201 and the link as the whole
// body (dpaste.com, paste.c-net.org), or 206 and the link to a paste cut
// short. The link must be https://<site>/<name>, the name letters, digits,
// - or _. False with `error` for anything else: an HTML error page gives
// only its title, a JSON one only its "error" or "message" text. `site` is
// the paste site's host name.
bool paste_link(int status, const std::string& answer, std::string& link, bool& partial, std::string& error,
                const std::string& site = "paste.c-net.org");

// mclo.gs's answer: 200 and {"success":true,"id":...}; the link is
// https://mclo.gs/<id>. False with `error` (its "error" text) otherwise.
bool mclogs_link(int status, const std::string& answer, std::string& link, std::string& error);

}  // namespace riftwii
