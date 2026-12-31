// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

#include "riftwii/netplaypacks.hpp"

using namespace riftwii;

namespace {

NetPackList newer(const std::string& difficulty, std::uint32_t xml = 0x1234) {
    PackageChoices pack;
    pack.xml_sd_path = "sd:/riivolution/NewerSMBW.xml";
    pack.choices = {{"Newer/Difficulty", difficulty}, {"Newer/Music", ""}};
    NetPackList list;
    net_pack_add(list, pack, xml);
    return list;
}

NetPackList packs_of(const std::vector<PackageChoices>& packages, const std::vector<std::uint32_t>& prints) {
    NetPackList list;
    for (std::size_t index = 0; index < packages.size(); ++index) net_pack_add(list, packages[index], prints[index]);
    return list;
}

// The list's entries, read back; they point into `list`.
std::vector<NetPackEntry> entries(const NetPackList& list) {
    std::vector<NetPackEntry> out;
    const auto* at = reinterpret_cast<const std::uint8_t*>(list.entries.data());
    const auto* end = at + list.entries.size();
    NetPackEntry entry;
    while (net_pack_read(at, end, entry)) out.push_back(entry);
    assert(at == end);
    return out;
}

std::string compare(const NetPackList& mine, const NetPackList& theirs, const char* who) {
    return net_pack_differences(mine, net_pack_list_print(mine), theirs, net_pack_list_print(theirs), who);
}

// Goes through the wire format, as the other console would see it.
NetPackList sent(const NetPackList& list, std::uint32_t& print) {
    const std::string bytes = encode_net_packs(list);
    assert(bytes.size() <= kNetPackBytes);
    assert(is_net_packs(bytes.data(), bytes.size()));
    NetPackList out;
    assert(decode_net_packs(bytes.data(), bytes.size(), out, print));
    return out;
}

// A pack whose own option names hold line breaks still gets its list across.
void test_unprintable_choices() {
    PackageChoices pack;
    pack.xml_sd_path = "sd:/riivolution/Example.xml";
    pack.choices = {{"Main/Two\nlines", "On\x1b"}};
    NetPackList list;
    net_pack_add(list, pack, 1);
    std::uint32_t print = 0;
    const NetPackList back = sent(list, print);
    assert(compare(list, back, "The host").empty());
    NetPackEntry entry = entries(back)[0];
    assert(net_pack_choice(entry, "Main/Two lines") == "On?");
}

void test_names() {
    assert(net_pack_name("sd:/riivolution/NewerSMBW.xml") == "NewerSMBW");
    assert(net_pack_name("usb:/riivolution/Project+.XML") == "Project+");
    assert(net_pack_name("sd:/riivolution/notes.txt") == "notes.txt");
    assert(net_pack_name("pack.xml") == "pack");
}

void test_same_lists_match() {
    const NetPackList a = newer("Hard"), b = newer("Hard");
    assert(net_pack_list_print(a) == net_pack_list_print(b));
    assert(compare(a, b, "The host").empty());
    // Options that are off are left out of the entry.
    const auto read = entries(a);
    assert(read.size() == 1 && read[0].kind == NetPackKind::Pack && read[0].name == "NewerSMBW");
    assert(read[0].choices == 1);
    assert(net_pack_choice(read[0], "Newer/Difficulty") == "Hard");
    assert(net_pack_choice(read[0], "Newer/Music").empty());
    // No packs on either side.
    assert(compare(NetPackList{}, NetPackList{}, "The host").empty());
}

void test_wire_round_trip() {
    NetPackList list = newer("Hard");
    net_pack_add(list, NetPackKind::CodeBuild, "Project+", 0);
    net_pack_add(list, NetPackKind::Codes, "", 0xabcdef01u);
    net_pack_add(list, NetPackKind::Files, "", 0x55u);
    std::uint32_t print = 0;
    const NetPackList back = sent(list, print);
    assert(print == net_pack_list_print(list));
    assert(!back.cut && back.entries == list.entries);
    const auto read = entries(back);
    assert(read.size() == 4);
    assert(read[0].name == "NewerSMBW" && read[0].print == 0x1234);
    assert(read[0].choices == 1 && net_pack_choice(read[0], "Newer/Difficulty") == "Hard");
    assert(read[1].kind == NetPackKind::CodeBuild && read[1].name == "Project+");
    assert(read[2].kind == NetPackKind::Codes && read[2].print == 0xabcdef01u);
    assert(read[3].kind == NetPackKind::Files && read[3].print == 0x55u);
    assert(compare(list, back, "The host").empty());
    assert(net_pack_differences(list, net_pack_list_print(list), back, print, "The host").empty());

    // Damaged or foreign datagrams are refused.
    const std::string bytes = encode_net_packs(list);
    NetPackList out;
    std::uint32_t got = 0;
    assert(!decode_net_packs(bytes.data(), bytes.size() - 1, out, got));
    assert(!decode_net_packs((bytes + '\0').data(), bytes.size() + 1, out, got));
    std::string version = bytes;
    version[4] = 9;
    assert(!decode_net_packs(version.data(), version.size(), out, got));
    std::string kind = bytes;
    kind[16] = 7;
    assert(!decode_net_packs(kind.data(), kind.size(), out, got));
    std::string count = bytes;
    count[5] = 5;
    assert(!decode_net_packs(count.data(), count.size(), out, got));
    std::string name = bytes;
    name[17] = 60;  // longer than any name may be
    assert(!decode_net_packs(name.data(), name.size(), out, got));
    std::string language = bytes;
    language[14] = 10;  // no such language code
    assert(!decode_net_packs(language.data(), language.size(), out, got));
    std::string shape = bytes;
    shape[15] = 2;  // neither 4:3 nor 16:9
    assert(!decode_net_packs(shape.data(), shape.size(), out, got));
    // Names and choices are printable text, in any alphabet.
    const std::size_t name_at = bytes.find("Newer");
    const std::size_t choice_at = bytes.find("Hard");
    assert(name_at != std::string::npos && choice_at != std::string::npos);
    for (const std::size_t at : {name_at, choice_at}) {
        for (const char control : {'\0', '\n', '\r', '\t', '\x1b', '\x7f'}) {
            std::string text = bytes;
            text[at + 1] = control;
            assert(!decode_net_packs(text.data(), text.size(), out, got));
        }
        std::string accent = bytes;
        accent[at] = '\xC3';
        accent[at + 1] = '\xA9';
        assert(decode_net_packs(accent.data(), accent.size(), out, got));
    }
    const std::uint8_t other[] = {'R', 'W', 'B', 'A', 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    assert(!is_net_packs(other, sizeof other));
    assert(!decode_net_packs(other, sizeof other, out, got));
}

void test_one_side_only() {
    const NetPackList none;
    const NetPackList host = newer("Hard");
    auto lines = compare(none, host, "The host");
    assert(lines == "The host has the NewerSMBW pack on; you don't.");
    lines = compare(host, none, "The guest at 192.168.1.21");
    assert(lines == "The guest at 192.168.1.21 doesn't have the NewerSMBW pack on; you do.");

    NetPackList build;
    net_pack_add(build, NetPackKind::CodeBuild, "Project+", 0);
    lines = compare(none, build, "The host");
    assert(lines == "The host has the Project+ code build on; you don't.");
}

void test_choices_and_versions() {
    auto lines = compare(newer("Normal"), newer("Hard"), "The host");
    assert(lines == "The host has \"Difficulty\" set to \"Hard\" in the NewerSMBW pack; you have \"Normal\".");
    lines = compare(newer(""), newer("Hard"), "The host");
    assert(lines.find("you have \"Off\"") != std::string::npos);
    lines = compare(newer("Hard"), newer(""), "The host");
    assert(lines.find("set to \"Off\"") != std::string::npos);
    // A different XML is a different version; its choices are not compared.
    lines = compare(newer("Hard", 1), newer("Normal", 2), "The host");
    assert(lines == "The host has a different version of the NewerSMBW pack.");
}

void test_codes_and_files() {
    NetPackList a = newer("Hard"), b = newer("Hard");
    net_pack_add(a, NetPackKind::Codes, "", 1);
    auto lines = compare(a, b, "The host");
    assert(lines == "The host has different cheats or codes on.");
    lines = compare(b, a, "The host");
    assert(lines == "The host has different cheats or codes on.");
    net_pack_add(b, NetPackKind::Codes, "", 2);
    lines = compare(a, b, "The host");
    assert(lines == "The host has different cheats or codes on.");

    // Same packs and choices, but a file of a different size.
    NetPackList c = newer("Hard"), d = newer("Hard");
    net_pack_add(c, NetPackKind::Files, "", 10);
    net_pack_add(d, NetPackKind::Files, "", 11);
    lines = compare(c, d, "The host");
    assert(lines == "The host has different pack files.");
    // Named differences come first; the files are then not mentioned.
    lines = compare(newer("Normal"), d, "The host");
    assert(lines.find("Difficulty") != std::string::npos && lines.find("files") == std::string::npos);
}

void test_order_and_limits() {
    PackageChoices one, two;
    one.xml_sd_path = "sd:/riivolution/A.xml";
    two.xml_sd_path = "sd:/riivolution/B.xml";
    const NetPackList ab = packs_of({one, two}, {1, 2}), ba = packs_of({two, one}, {2, 1});
    auto lines = compare(ab, ba, "The host");
    assert(lines == "The host has different pack files.");

    NetPackList many, none;
    for (int index = 0; index < 6; ++index) {
        PackageChoices pack;
        pack.xml_sd_path = "sd:/riivolution/P" + std::to_string(index) + ".xml";
        net_pack_add(many, pack, 1);
    }
    lines = compare(none, many, "The host");
    assert(lines == "The host has the P0 pack on; you don't. The host has the P1 pack on; you don't. The host has "
                    "the P2 pack on; you don't. And 3 more differences.");
    lines = net_pack_differences(none, 1, many, 2, "The host", 5);
    assert(lines.find("P4 pack on; you don't. And 1 more difference.") != std::string::npos);
    assert(lines.find("P5") == std::string::npos);
}

void test_cut_lists() {
    // More than fits one datagram: the entries that fit travel, and the
    // fingerprint still tells a difference beyond them.
    NetPackList big;
    for (int index = 0; index < 40; ++index) {
        PackageChoices pack;
        pack.xml_sd_path = "sd:/riivolution/" + std::to_string(index) + std::string(60, 'x') + ".xml";
        pack.choices = {{"Section/" + std::string(60, 'o'), std::string(60, 'c')}};
        net_pack_add(big, pack, static_cast<std::uint32_t>(index));
    }
    std::uint32_t print = 0;
    const NetPackList back = sent(big, print);
    const auto read = entries(back);
    assert(back.cut && read.size() < entries(big).size());
    assert(print == net_pack_list_print(big));
    assert(read[0].name.size() == 48);
    // Same list: no difference, although only part of it arrived.
    assert(net_pack_differences(big, net_pack_list_print(big), back, print, "The host").empty());
    // A change past the cut: named in general terms.
    NetPackList changed = big;
    changed.entries[changed.entries.size() - 2 - 48 - 1 - 48 - 1 - 2] ^= 1;  // the last entry's print
    std::uint32_t changed_print = 0;
    const NetPackList changed_back = sent(changed, changed_print);
    assert(changed_print != print && changed_back.entries == back.entries);
    const auto lines = net_pack_differences(big, net_pack_list_print(big), changed_back, changed_print, "The host");
    assert(lines == "The host has different pack files.");
    // Codes past the cut: not known to be off either.
    NetPackList coded = big;
    net_pack_add(coded, NetPackKind::Codes, "", 7);
    assert(net_pack_differences(coded, net_pack_list_print(coded), back, print, "The host") ==
           "The host has different pack files.");

    // The game is last on both lists, beyond the part the peer can send.
    net_pack_add(big, NetPackKind::Game, "SMNE01", 2);
    net_pack_add(changed, NetPackKind::Game, "SMNE01", 2);
    const NetPackCheck local(big), peer(changed);
    std::string refusal;
    assert(local.check(peer.datagram.data(), peer.datagram.size(), "The host", refusal) ==
           NetPackCheck::Result::Differs);
    assert(refusal.find("disc revision") == std::string::npos);
    assert(refusal.find("cut short") != std::string::npos);

    // A long UTF-8 name is never cut inside a character.
    std::string name(47, 'a');
    name += "\xc3\xa9";  // é straddles byte 48
    NetPackList utf;
    net_pack_add(utf, NetPackKind::CodeBuild, name, 0);
    assert(entries(utf)[0].name == std::string(47, 'a'));
    const NetPackList utf_back = sent(utf, print);
    assert(entries(utf_back)[0].name == std::string(47, 'a'));
}

void test_game_identity() {
    NetPackList a, b;
    net_pack_add(a, NetPackKind::Game, "SMNE01", 0);
    net_pack_add(b, NetPackKind::Game, "SMNE01", 1);
    assert(compare(a, a, "The host").empty());
    assert(compare(a, b, "The host") == "The host has a different game or disc revision.");
    NetPackList c;
    net_pack_add(c, NetPackKind::Game, "RMCX01", 0);
    assert(compare(a, c, "The guest at 192.168.1.21") ==
           "The guest at 192.168.1.21 has a different game or disc revision.");
    assert(compare(NetPackList{}, a, "The host") == "The host has a different game or disc revision.");
    std::uint32_t print = 0;
    const NetPackList back = sent(a, print);
    assert(print == net_pack_list_print(a));
    assert(compare(a, back, "The host").empty());
}

void test_check() {
    const NetPackCheck host(newer("Hard")), same(newer("Hard")), other(newer("Normal"));
    std::string refusal;
    assert(same.check(host.datagram.data(), host.datagram.size(), "The host", refusal) == NetPackCheck::Result::Match);
    assert(refusal.empty());
    assert(other.check(host.datagram.data(), host.datagram.size(), "The host", refusal) ==
           NetPackCheck::Result::Differs);
    assert(refusal.find("The host has \"Difficulty\" set to \"Hard\" in the NewerSMBW pack; you have \"Normal\".") == 0);
    assert(refusal.find("\". Every console needs the same game, packs, options and codes.") != std::string::npos);
    // Other setup packets pass through.
    const std::uint8_t setup[] = {'R', 'W', 'B', 'A', 3, 1, 0, 32};
    assert(same.check(setup, sizeof setup, "The host", refusal) == NetPackCheck::Result::Other);
    assert(same.check(host.datagram.data(), 3, "The host", refusal) == NetPackCheck::Result::Other);
    const NetPackCheck ported(newer("Hard"), 53791);
    assert(net_packs_port(ported.datagram.data(), ported.datagram.size()) == 53791);
    assert(net_packs_port(host.datagram.data(), host.datagram.size()) == 0);
    assert(same.check(ported.datagram.data(), ported.datagram.size(), "The host", refusal) ==
           NetPackCheck::Result::Match);
}

}  // namespace

// The host's language and TV shape ride along and are read back, but a
// guest whose own differ still matches: they're taken, not compared.
void test_host_settings() {
    NetPackList host = newer("Hard");
    NetPackList guest = newer("Hard");
    NetPackList back;
    std::uint32_t print = 0;
    std::string bytes = encode_net_packs(host);
    assert(decode_net_packs(bytes.data(), bytes.size(), back, print));
    assert(!back.settings.any());
    host.settings.language = 1;  // English
    host.settings.aspect = 1;    // 16:9
    bytes = encode_net_packs(host, 53800);
    assert(decode_net_packs(bytes.data(), bytes.size(), back, print));
    assert(back.settings.language == 1 && back.settings.aspect == 1);
    assert(print == net_pack_list_print(guest));
    assert(net_packs_port(bytes.data(), bytes.size()) == 53800);
    const NetPackCheck check(guest);
    std::string refusal = "old";
    NetGameSettings sent;
    assert(check.check(bytes.data(), bytes.size(), "The host", refusal, "", &sent) == NetPackCheck::Result::Match);
    assert(refusal.empty() && sent.language == 1 && sent.aspect == 1);
    host.settings.language = 9;  // Korean
    host.settings.aspect = 0;    // 4:3
    bytes = encode_net_packs(host);
    assert(decode_net_packs(bytes.data(), bytes.size(), back, print));
    assert(back.settings.language == 9 && back.settings.aspect == 0);
}

int main() {
    test_names();
    test_unprintable_choices();
    test_host_settings();
    test_same_lists_match();
    test_wire_round_trip();
    test_one_side_only();
    test_choices_and_versions();
    test_codes_and_files();
    test_order_and_limits();
    test_cut_lists();
    test_game_identity();
    test_check();
    std::puts("netplaypacks tests passed");
    return 0;
}
