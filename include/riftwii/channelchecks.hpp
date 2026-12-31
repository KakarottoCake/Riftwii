// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/nandchannel.hpp"
#include "riftwii/sha1.hpp"

// What judge_unlisted_channel decided for each channel on the Wii that
// GameTDB's title list does not name, kept for the next start in
// sd:/riftwii/channelchecks.txt. Judging one reads the start of each of
// its contents from the NAND, and a two-stage forwarder's second stage
// whole: about a quarter of a second at every start on a vWii with six
// such channels, most of it Nintendont's forwarder (WWND). A channel's
// contents cannot change without its TMD changing too, since the TMD
// holds each content's size and SHA-1, so the decision is reused while
// the TMD is the same. Look for games again judges every channel afresh.
//
//   channelchecks 1
//   0001000157574e44<TAB><40 hex digits><TAB>4<TAB>a homebrew forwarder (...)
//   0001000148414c45<TAB><40 hex digits><TAB>0
//   end 2
//
// One line per channel: its title ID, the stamp of its TMD
// (channel_check_stamp), the rule that left it out (0: shown) and, for a
// channel left out, the reason the log gives. The last line says how many
// lines came before it, so a file cut short is never read as a shorter
// list.
namespace riftwii {

struct ChannelCheckEntry {
    std::uint64_t title_id = 0;
    Sha1Digest stamp{};      // channel_check_stamp of its TMD
    ChannelVerdict verdict;  // left_out and rule agree; unread_content_id is always 0
};

// At most as many channels as the Wii lists titles (wii/storage/nandchannels.cpp).
constexpr std::size_t kChannelChecksMaxEntries = 1024;
// The whole file: entries past it are left out, and judged at every start.
constexpr std::size_t kChannelChecksMaxBytes = 256u << 10;
// A reason's bytes, at most (no tab, line break or other control byte).
constexpr std::size_t kChannelCheckMaxReason = 512;

// A digest of everything in the TMD judge_unlisted_channel looks at: the
// title ID, its type, IOS, maker, boot index and every content record
// (ID, index, type, size and SHA-1).
Sha1Digest channel_check_stamp(const TmdContents& tmd);

// The entry for `title_id` whose stamp is still `stamp`; null for none.
const ChannelCheckEntry* find_channel_check(const std::vector<ChannelCheckEntry>& entries, std::uint64_t title_id,
                                            const Sha1Digest& stamp);

// Entries that cannot be read back (a rule outside 0 to 4, a reason on a
// shown channel or none on one left out, a reason with a tab or a line
// break, or one over 512 bytes, a content that could not be read) are
// left out, and so are the last ones past kChannelChecksMaxEntries or
// kChannelChecksMaxBytes. Empty when memory for the text ran out.
std::string serialize_channel_checks(const std::vector<ChannelCheckEntry>& entries);

// The entries of a file serialize_channel_checks wrote. Any line that is
// not an entry, or a missing or wrong last line, gives none (false, `out`
// empty): every channel is then judged, as before the file existed.
bool parse_channel_checks(const std::string& text, std::vector<ChannelCheckEntry>& out);

}  // namespace riftwii
