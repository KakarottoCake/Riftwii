// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// What was decided for each unlisted channel (riftwii/channelchecks.hpp):
// written and read back, matched only while the TMD is the same, and every
// way a damaged file gives no entries at all.
#include "riftwii/channelchecks.hpp"

#include <iostream>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(condition) do { if (!(condition)) { \
    std::cerr << "Failed: " #condition " at line " << __LINE__ << '\n'; \
    ++failures; \
} } while (0)

using riftwii::ChannelCheckEntry;
using riftwii::TmdContents;

static TmdContents Tmd(std::uint64_t title_id) {
    TmdContents tmd;
    tmd.title_id = title_id;
    tmd.boot_index = 1;
    tmd.maker = "01";
    riftwii::TmdContent banner;
    banner.id = 0;
    banner.index = 0;
    banner.type = 1;
    banner.size = 0x40000;
    banner.sha1[0] = 0x11;
    riftwii::TmdContent program = banner;
    program.id = 1;
    program.index = 1;
    program.size = 0x20000;
    program.sha1[0] = 0x22;
    tmd.contents = {banner, program};
    return tmd;
}

static ChannelCheckEntry Entry(std::uint64_t title_id, int rule, const std::string& reason) {
    ChannelCheckEntry entry;
    entry.title_id = title_id;
    entry.stamp = riftwii::channel_check_stamp(Tmd(title_id));
    entry.verdict.rule = rule;
    entry.verdict.left_out = rule != 0;
    entry.verdict.reason = reason;
    return entry;
}

static std::vector<ChannelCheckEntry> Sample() {
    return {Entry(0x0001000157574e44ull, 4,
                  "a homebrew forwarder (its loader starts a program that starts %s:/apps/Nintendont/boot.dol)"),
            Entry(0x0001000148414c45ull, 0, ""), Entry(0x00010001554e454full, 3, "a homebrew loader (its program loads at 0x81330000)")};
}

static bool Same(const ChannelCheckEntry& a, const ChannelCheckEntry& b) {
    return a.title_id == b.title_id && a.stamp == b.stamp && a.verdict.rule == b.verdict.rule &&
           a.verdict.left_out == b.verdict.left_out && a.verdict.reason == b.verdict.reason;
}

static void RoundTrip() {
    const std::vector<ChannelCheckEntry> sample = Sample();
    const std::string text = riftwii::serialize_channel_checks(sample);
    CHECK(text.compare(0, 16, "channelchecks 1\n") == 0);
    CHECK(text.find("0001000157574e44\t") != std::string::npos);
    CHECK(text.find("0001000148414c45\t") != std::string::npos);
    CHECK(text.size() >= 6 && text.compare(text.size() - 6, 6, "end 3\n") == 0);
    std::vector<ChannelCheckEntry> read;
    CHECK(riftwii::parse_channel_checks(text, read));
    CHECK(read.size() == sample.size());
    for (std::size_t i = 0; i < read.size() && i < sample.size(); ++i) CHECK(Same(read[i], sample[i]));
    // Written again, it is the same text, so an unchanged Wii writes nothing.
    CHECK(riftwii::serialize_channel_checks(read) == text);
    // No entries at all is a file too.
    std::vector<ChannelCheckEntry> none;
    CHECK(riftwii::parse_channel_checks(riftwii::serialize_channel_checks(none), read) && read.empty());
}

static void OnlyAnUnchangedTmdMatches() {
    const std::vector<ChannelCheckEntry> sample = Sample();
    const TmdContents wwnd = Tmd(0x0001000157574e44ull);
    CHECK(riftwii::find_channel_check(sample, wwnd.title_id, riftwii::channel_check_stamp(wwnd)) == &sample[0]);
    CHECK(riftwii::find_channel_check(sample, 0x0001000157574e45ull, riftwii::channel_check_stamp(wwnd)) == nullptr);
    // Each thing judge_unlisted_channel looks at changes the stamp.
    const riftwii::Sha1Digest before = riftwii::channel_check_stamp(wwnd);
    TmdContents changed = wwnd;
    changed.contents[1].sha1[19] ^= 1;
    CHECK(riftwii::channel_check_stamp(changed) != before);
    changed = wwnd;
    changed.contents[1].size += 1;
    CHECK(riftwii::channel_check_stamp(changed) != before);
    changed = wwnd;
    changed.contents[1].id = 7;
    CHECK(riftwii::channel_check_stamp(changed) != before);
    changed = wwnd;
    changed.contents[1].type = 0x8001;
    CHECK(riftwii::channel_check_stamp(changed) != before);
    changed = wwnd;
    changed.boot_index = 0;
    CHECK(riftwii::channel_check_stamp(changed) != before);
    changed = wwnd;
    changed.contents.pop_back();
    CHECK(riftwii::channel_check_stamp(changed) != before);
    changed = wwnd;
    changed.required_ios = 58;
    CHECK(riftwii::channel_check_stamp(changed) != before);
    CHECK(riftwii::channel_check_stamp(wwnd) == before);
}

static void UnsafeEntriesLeftOut() {
    std::vector<ChannelCheckEntry> entries = Sample();
    ChannelCheckEntry bad = Entry(1, 5, "no such rule");
    entries.push_back(bad);
    bad = Entry(2, 0, "a reason on a shown channel");
    entries.push_back(bad);
    bad = Entry(3, 2, "");  // left out with no reason
    entries.push_back(bad);
    bad = Entry(4, 2, "a reason\twith a tab");
    entries.push_back(bad);
    bad = Entry(5, 2, "a reason\nwith a line break");
    entries.push_back(bad);
    bad = Entry(6, 2, std::string(513, 'x'));
    entries.push_back(bad);
    bad = Entry(7, 2, "its program is not on the Wii (or could not be read), so it cannot start");
    bad.verdict.unread_content_id = 1;  // a read that failed is never remembered
    entries.push_back(bad);
    bad = Entry(8, 2, "left out, but not marked so");
    bad.verdict.left_out = false;
    entries.push_back(bad);
    std::vector<ChannelCheckEntry> read;
    CHECK(riftwii::parse_channel_checks(riftwii::serialize_channel_checks(entries), read));
    CHECK(read.size() == 3);
}

static void LimitsHonored() {
    std::vector<ChannelCheckEntry> many;
    for (std::uint64_t i = 0; i < riftwii::kChannelChecksMaxEntries + 10; ++i)
        many.push_back(Entry(0x0001000100000000ull + i, 4, std::string(500, 'r')));
    const std::string text = riftwii::serialize_channel_checks(many);
    CHECK(!text.empty() && text.size() <= riftwii::kChannelChecksMaxBytes);
    std::vector<ChannelCheckEntry> read;
    CHECK(riftwii::parse_channel_checks(text, read));
    CHECK(!read.empty() && read.size() < many.size() && read.front().title_id == many.front().title_id);

    std::vector<ChannelCheckEntry> short_reasons;
    for (std::uint64_t i = 0; i < riftwii::kChannelChecksMaxEntries + 10; ++i)
        short_reasons.push_back(Entry(0x0001000100000000ull + i, 1, "r"));
    CHECK(riftwii::parse_channel_checks(riftwii::serialize_channel_checks(short_reasons), read));
    CHECK(read.size() == riftwii::kChannelChecksMaxEntries);
}

static void DamagedFilesGiveNothing() {
    const std::string good = riftwii::serialize_channel_checks(Sample());
    std::vector<ChannelCheckEntry> read;
    const auto rejected = [&](const std::string& text) {
        read = Sample();
        return !riftwii::parse_channel_checks(text, read) && read.empty();
    };
    CHECK(rejected(""));
    CHECK(rejected(good.substr(0, good.size() - 1)));          // last line cut short
    CHECK(rejected(good.substr(0, good.rfind("end "))));      // no last line
    CHECK(rejected("channelchecks 2\n" + good.substr(16)));   // another version
    std::string text = good;
    text.replace(text.rfind("end 3"), 5, "end 2");
    CHECK(rejected(text));                                     // wrong count
    text = good;
    text.replace(text.rfind("end 3"), 5, "end 03");
    CHECK(rejected(text));                                     // count with a leading zero
    text = good;
    text.replace(text.rfind("end 3"), 5, "end 4294967299");
    CHECK(rejected(text));                                     // count past any list's size
    CHECK(rejected(good + "0001000157574e44\t"));              // something after the last line
    text = good;
    text[text.find('\t') - 1] = 'G';                           // not hex
    CHECK(rejected(text));
    text = good;
    text[17] = 'A';                                            // hex in upper case
    CHECK(rejected(text));
    text = good;
    text.insert(text.find('\n') + 1, "0001000157574e44\tzz\t1\tshort stamp\n");
    CHECK(rejected(text));
    text = good;
    text.replace(text.find("\t4\t"), 3, "\t9\t");              // no such rule
    CHECK(rejected(text));
    text = good;
    text.replace(text.find("\t0\n"), 3, "\t0\treason\n");      // a shown channel with a reason
    CHECK(rejected(text));
    CHECK(rejected(good.substr(0, 16) + std::string(riftwii::kChannelChecksMaxBytes, 'x')));
}

int main() {
    RoundTrip();
    OnlyAnUnchangedTmdMatches();
    UnsafeEntriesLeftOut();
    LimitsHonored();
    DamagedFilesGiveNothing();
    if (failures == 0) std::cout << "channelchecks tests passed\n";
    return failures == 0 ? 0 : 1;
}
