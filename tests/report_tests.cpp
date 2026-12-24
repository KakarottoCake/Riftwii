// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Problem reports: the bundle, its size cap, and what is read from the
// boot log, the choices file and paste.rs's answer.
#include "riftwii/problemreport.hpp"
#include "riftwii/reportprivacy.hpp"

#include <iostream>
#include <string>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

static bool has(const std::string& text, const std::string& what) { return text.find(what) != std::string::npos; }

static std::string numbered_lines(int count, const char* tag) {
    std::string text;
    for (int i = 0; i < count; ++i) text += std::string(tag) + " line " + std::to_string(i) + "\n";
    return text;
}

static std::string hidden(const std::string& text, std::uint32_t console_id = 0) {
    std::vector<std::string> names;
    collect_private_hosts(text, names);
    return hide_private_text(text, names, console_id);
}

// What names a person, a console or a network, one kind at a time. All
// values are made up.
static void TestPrivateText() {
    // IPv4 addresses, wherever they stand.
    EXPECT_EQ(hidden("Network: up, this Wii is 192.168.1.20\n"), "Network: up, this Wii is 192.168.x.x\n");
    EXPECT_EQ(hidden("203.0.113.77"), "203.0.x.x");
    EXPECT_EQ(hidden("at 10.0.0.5:1137, 10.0.0.255."), "at 10.0.x.x:1137, 10.0.x.x.");
    EXPECT_EQ(hidden("http://192.168.1.20/x"), "http://192.168.x.x/x");
    EXPECT_EQ(hidden("192.168.1.20.192.168.1.21"), "192.168.x.x.192.168.x.x");
    EXPECT_EQ(hidden("invalid peer address 192.168.1.999"), "invalid peer address 192.168.x.x");
    // Netmasks, no address and this console; versions and other numbers.
    for (const char* same : {"255.255.255.0", "255.255.255.255", "0.0.0.0", "127.0.0.1", "192.168.x.x", "v1.2.3.4", "1.2.3",
                             "1.2.", "1.2.3.4567", "1234.1.2.3", "[   12.345] 4.3", "Network: up, this Wii is unknown", ""})
        EXPECT_EQ(hidden(same), std::string(same));

    // MAC and Bluetooth addresses keep their last byte.
    EXPECT_EQ(hidden("saved for controller aa:bb:cc:dd:ee:5f."), "saved for controller xx:xx:xx:xx:xx:5f.");
    EXPECT_EQ(hidden("(MAC 00:09:BF:AB:CD:EF, IP 192.168.77.55, broadcast 192.168.77.255)"),
              "(MAC xx:xx:xx:xx:xx:EF, IP 192.168.x.x, broadcast 192.168.x.x)");
    EXPECT_EQ(hidden("aa:bb:cc:dd:ee:5f:1234"), "xx:xx:xx:xx:xx:5f:1234");
    EXPECT_EQ(hidden("MAC:00-09-bf-ab-cd-ef"), "MAC:xx-xx-xx-xx-xx-ef");
    EXPECT_EQ(hidden("MAC:00:09:bf:ab:cd:ef"), "MAC:xx:xx:xx:xx:xx:ef");
    for (const char* same : {"aa:bb:cc:dd:ee", "aa:bb:cc:dd:ee:ff:00", "aa:bb:cc:dd:ee:fff", "2026-12-24 18:35:01",
                             "xx:xx:xx:xx:xx:5f", "aa:bb:cc-dd:ee:ff"})
        EXPECT_EQ(hidden(same), std::string(same));

    // A share's user and PC; the share and the path stay.
    EXPECT_EQ(hidden("scanning smb://first.last@192.168.77.9/Games."), "scanning smb://(user)@192.168.x.x/Games.");
    EXPECT_EQ(hidden("smb://first%20last:pw@DESKTOP-SYNTH/Games/a b.iso"), "smb://(user)@(host)/Games/a b.iso");
    EXPECT_EQ(hidden("nfs://synthpc and SMB://nas.lan"), "nfs://(host) and SMB://(host)");
    EXPECT_EQ(hidden("https://me:pw@files.example/x"), "https://(user)@files.example/x");
    EXPECT_EQ(hidden("https://dpaste.com/api/v2/ mail@example.org"), "https://dpaste.com/api/v2/ mail@example.org");
    EXPECT_EQ(hidden("smb://"), "smb://");

    // LAN play's host, in a choices file and in the launch log's lines.
    EXPECT_EQ(hidden("*riftwii*\tgclanhost\t203.0.113.77:5000\r\n"), "*riftwii*\tgclanhost\t203.0.x.x:5000\r\n");
    EXPECT_EQ(hidden("*riftwii*\tgclanhost\tK7QM-42QX\n"), "*riftwii*\tgclanhost\ta room code\n");
    EXPECT_EQ(hidden("*riftwii*\tgclanhost\tsynth.example.net"), "*riftwii*\tgclanhost\ta host name");
    EXPECT_EQ(hidden("GameCube: LAN play set to join over the internet (host synth.example.net:5000)"),
              "GameCube: LAN play set to join over the internet (host a host name)");
    EXPECT_EQ(hidden("GameCube: LAN play set to join over the internet (host a room code)"),
              "GameCube: LAN play set to join over the internet (host a room code)");
    EXPECT_EQ(hidden("GameCube: LAN play set to join over the internet (host 203.0.x.x:5000)"),
              "GameCube: LAN play set to join over the internet (host 203.0.x.x:5000)");
    EXPECT_EQ(hidden("GameCube: LAN play join target (synth!.example) is invalid (x)."),
              "GameCube: LAN play join target (an entry that isn't a room code or an address) is invalid (x).");
    // The same name on a line that doesn't say what it is. One without a
    // dot may be a common word, so only lines about the network lose it.
    EXPECT_EQ(hidden("GameCube: LAN play could not find host \"Synth.example.net\" (no)\nDNS: did not answer about synth.example.net; x"),
              "GameCube: LAN play could not find host \"a host name\" (no)\nDNS: did not answer about (host); x");
    EXPECT_EQ(hidden("smb://games/a\nDNS: asking for games\nsd:/games/x.iso"), "smb://(host)/a\nDNS: asking for (host)\nsd:/games/x.iso");

    // Room codes, and what only looks a little like one.
    EXPECT_EQ(hidden("Test build only, room code: K7QM-42QX."), "Test build only, room code: (room code).");
    EXPECT_EQ(hidden("room code: KRQM-WXQX"), "room code: (room code)");
    for (const char* same : {"GAME-CUBE", "K7QM-42QX-AB23", "K1QM-42QX", "k7qm-42qx", "2222-3333", "K7QM-42Q", "XK7QM-42QX"})
        EXPECT_EQ(hidden(same), std::string(same));

    // Console IDs: this one's anywhere, another's where older logs had it.
    EXPECT_EQ(hidden("asked for /t/04ABCDEF.bin, 04abcdef", 0x04ABCDEFu), "asked for /t/(console ID).bin, (console ID)");
    EXPECT_EQ(hidden("0x04ABCDEF 04ABCDEF0", 0x04ABCDEFu), "0x04ABCDEF 04ABCDEF0");
    EXPECT_EQ(hidden("another Wii (console 1234abcd) moved it to the card"), "another Wii (console (console ID)) moved it to the card");
    EXPECT_EQ(hidden("not the key of the Wii that moved it (1234abcd)"), "not the key of the Wii that moved it ((console ID))");
    EXPECT_EQ(hidden("PC 80001234 00000000"), "PC 80001234 00000000");

    // Cut at every length: never past the text, and twice is the same as once.
    const std::string all = "smb://u:p@PC-1/s aa:bb:cc:dd:ee:ff K7QM-42QX 192.168.1.20 *riftwii*\tgclanhost\tpc.example";
    for (std::size_t n = 0; n <= all.size(); ++n) {
        const std::string once = hidden(all.substr(0, n));
        EXPECT_EQ(hidden(once), once);
    }
}

// Each part goes through the same steps, whatever its file is called, and so
// do the parts' names and the summary.
static void TestReportLeavesOut() {
    const std::string settings = "\xEF\xBB\xBFriitag_key = SYNTHKEY\nriitag_id = SYNTHID\nparental_pin = SYNTHPIN\ntheme = default\n";
    const std::vector<ReportPart> parts = {
        {"sd:/riftwii/settings.txt", settings},
        {"sd:/RiftWii//settings.txt", settings},
        {"mod.xml @ 192.168.1.20:1137", "", false},
        {"sd:/riftwii/choices/GKYE01.txt", "*riftwii*\tgclan\tjoin\n*riftwii*\tgclanhost\tsynth.example.net:5000\n"},
        {"sd:/riftwii/boot.log",
         "[ 1.0] DNS: asking the saved DNS server 192.168.1.1 for synth.example.net\n"
         "[ 1.1] Player 1 was saved for controller aa:bb:cc:dd:ee:5f.\n"
         "[ 1.2] Network shares: scanning smb://first.last@SYNTHPC/Games.\n"
         "[ 1.3] PC 80001234\n"},
        {"sd:/riftwii/session-previous.log", "[ 1.0] Could not find \"synth.example.net\". asked for /04abcdef\n"},
    };
    const std::string r = assemble_report("Why: 203.0.113.77 ?key=SYNTHURL", parts, 20000, 0x04ABCDEFu);
    for (const char* gone : {"SYNTHKEY", "SYNTHID", "SYNTHPIN", "SYNTHURL", "SYNTHPC", "synth.example", "first.last", "192.168.1.",
                             "203.0.113", "aa:bb", "04abcdef"})
        EXPECT_FALSE(has(r, gone));
    for (const char* kept : {"theme = default", "mod.xml @ 192.168.x.x:1137 (not there)", "the saved DNS server 192.168.x.x for (host)",
                             "xx:xx:xx:xx:xx:5f", "smb://(user)@(host)/Games.", "PC 80001234", "Why: 203.0.x.x", "gclan\tjoin"})
        EXPECT_TRUE(has(r, kept));
}

// Only a pack's XML goes in by a choices file's word.
static void TestPackFiles() {
    for (const char* name : {"RetroRewind6.xml", "a/B.XML"}) EXPECT_TRUE(pack_xml_name(name));
    for (const char* name : {"RiftWii/settings.txt", "riftwii/steamgriddb.txt", ".xml", "xml", "", "a.xml.txt"})
        EXPECT_FALSE(pack_xml_name(name));
    EXPECT_TRUE(pack_xml_text("\xEF\xBB\xBF<?xml version=\"1.0\"?>\n<!-- x --><wiidisc version=\"1\"><broken"));
    EXPECT_TRUE(pack_xml_text("<<wiidisc>"));
    EXPECT_TRUE(pack_xml_text(std::string("<\0w\0i\0i\0d\0i\0s\0c\0>\0", 18)));
    EXPECT_FALSE(pack_xml_text("<Tag URL=\"http://tag.example/\" Key=\"SYNTHTAGKEY\" />"));
    EXPECT_FALSE(pack_xml_text("<wiidis"));
    EXPECT_FALSE(pack_xml_text(""));
}

int main() {
    // A failed updater leaves update.dif on the card. Describe just its
    // header: a truncated download must not look like a verified update.
    {
        std::uint8_t update[32] = {
            'D', 'I', 'A', '0', 0, 0, 1, 0,
            0, 0, 0, 0, 0, 0, 0, 0,
            'C', 'T', 'G', 'P', 'R', 0, 0, 0,
            1, 3, 0x11, 0x93, 0, 0, 0, 0
        };
        const std::string described = ctgp_update_header_report(update, sizeof(update), 256);
        EXPECT_TRUE(has(described, "Declared size: 256 bytes (matches file)"));
        EXPECT_TRUE(has(described, "Package ID: 4354475052000000; version: 01031193"));
        EXPECT_TRUE(has(described, "payload and signature were not checked"));
        EXPECT_TRUE(has(ctgp_update_header_report(update, sizeof(update), 255), "DOES NOT match file"));
        EXPECT_TRUE(has(ctgp_update_header_report(update, sizeof(update), 0x100000100ull), "DOES NOT match file"));
        for (std::size_t size = 0; size < sizeof(update); ++size)
            EXPECT_TRUE(has(ctgp_update_header_report(update, size, 256), "fewer than 32 bytes"));
        EXPECT_TRUE(has(ctgp_update_header_report(nullptr, 32, 256), "fewer than 32 bytes"));
        update[0] = 0;
        EXPECT_TRUE(has(ctgp_update_header_report(update, sizeof(update), 256), "not DIA0"));
        update[0] = 'D';
        update[16] = '\n';
        update[17] = 0xff;
        EXPECT_TRUE(has(ctgp_update_header_report(update, sizeof(update), 256), "Package ID: 0aff4750"));
    }

    // A RiiTag key is hidden; every other line stays as it was.
    EXPECT_EQ(hide_settings_secrets("language = auto\nriitag_key = abc123\r\nonline = on\n"),
              std::string("language = auto\nriitag_key = (hidden)\r\nonline = on\n"));
    EXPECT_EQ(hide_settings_secrets("riitag_key=x"), std::string("riitag_key= (hidden)"));
    EXPECT_EQ(hide_settings_secrets("riitag_id = 1202176528943681576\n"), std::string("riitag_id = (hidden)\n"));
    // Spelled another way, or after a byte order mark: RiftWii does not
    // read such a line, but the secret is in it all the same.
    for (const char* key : {"\xEF\xBB\xBFriitag_key", "??riitag_key", "RiiTag_Key", "riitag-key", "riitag key", "rii_tag_key",
                            "ritag_key", "riitag_keys", "\triitag_id", "Parental_PIN", "PIN", "password", "api_key"}) {
        EXPECT_EQ(hide_settings_secrets("a = b\n" + std::string(key) + " = SYNTH1\nc = d"),
                  "a = b\n" + std::string(key) + " = (hidden)\nc = d");
    }
    // Saved as UTF-16: a NUL after each letter.
    EXPECT_FALSE(has(hide_settings_secrets(std::string("p\0i\0n\0=\0S\0Y\0N\0T\0H\0", 18)), "S"));
    // Not a secret setting's line: unchanged.
    for (const char* line : {"parental_exits = pin", "RiiTag: https://tag.example/wii?game=X", "[ 1.0] a riitag line, x=1",
                             "<param name=\"riitag\" value=\"1\"/>", "last_game_key = RMCP01", "=", "riitag_key", "", "\r\n\r\n"})
        EXPECT_EQ(hide_settings_secrets(line), std::string(line));
    EXPECT_EQ(hide_settings_secrets("theme = default"), std::string("theme = default"));
    // The parental PIN's hash: four digits are quick to try against it.
    EXPECT_EQ(hide_settings_secrets("parental_pin = pbkdf2-sha256$10000$00ff$abcd\nparental_mode = lock\n"),
              std::string("parental_pin = (hidden)\nparental_mode = lock\n"));
    // A key in a logged address is hidden too, wherever it appears.
    EXPECT_EQ(hide_url_keys("RiiTag: https://riitag.example/wii?game=RMCP01&key=abc123 failed"),
              std::string("RiiTag: https://riitag.example/wii?game=RMCP01&key=(hidden) failed"));
    EXPECT_EQ(hide_url_keys("x?KEY=a&b=c"), std::string("x?KEY=(hidden)&b=c"));
    EXPECT_EQ(hide_url_keys("monkey=1 &keys=2 key=3"), std::string("monkey=1 &keys=2 key=3"));
    EXPECT_EQ(hide_url_keys("end?key="), std::string("end?key=(hidden)"));
    {
        const std::vector<ReportPart> parts = {{"session-previous.log", "Network: up, this Wii is 192.168.1.20\n"}};
        const std::string r = assemble_report("summary", parts, 10000);
        EXPECT_FALSE(has(r, "192.168.1.20"));
        EXPECT_TRUE(has(r, "192.168.x.x"));
    }
    {
        const std::vector<ReportPart> parts = {{"session.log", "GET /wii?game=X&key=topsecret\n"}};
        const std::string r = assemble_report("summary ?key=alsosecret", parts, 10000);
        EXPECT_FALSE(has(r, "topsecret"));
        EXPECT_FALSE(has(r, "alsosecret"));
    }
    // Small enough: every part whole, in order, the missing one named.
    {
        const std::vector<ReportPart> parts = {{"crash.txt", "PC 80001234\n"}, {"boot.log", "a\nb\n"},
                                               {"update.txt", "", false}};
        const std::string r = assemble_report("RiftWii 2.4.3-beta problem report", parts, 10000);
        EXPECT_TRUE(r.compare(0, 33, "RiftWii 2.4.3-beta problem report") == 0);
        EXPECT_TRUE(has(r, "  crash.txt (12 bytes)\n"));
        EXPECT_TRUE(has(r, "  update.txt (not there)\n"));
        EXPECT_TRUE(has(r, "\n===== crash.txt (12 bytes) =====\nPC 80001234\n"));
        EXPECT_TRUE(has(r, "\n===== boot.log (4 bytes) =====\na\nb\n"));
        EXPECT_TRUE(has(r, "\n===== update.txt (not there) =====\n"));
        EXPECT_TRUE(r.find("crash.txt (12") < r.find("===== boot.log"));
        EXPECT_FALSE(has(r, "cut"));
    }
    // Too big: the big log loses its middle, the small crash stays whole,
    // and the whole stays under the limit.
    {
        const std::string log = numbered_lines(20000, "session");
        const std::string crash = numbered_lines(20, "crash");
        const std::vector<ReportPart> parts = {{"crash.txt", crash}, {"session.log", log}};
        const std::string r = assemble_report("summary", parts, 64 * 1024);
        EXPECT_TRUE(r.size() <= 64 * 1024);
        EXPECT_TRUE(r.size() > 60 * 1024);
        EXPECT_TRUE(has(r, crash));
        EXPECT_TRUE(has(r, "session line 0\n"));
        EXPECT_TRUE(has(r, "session line 19999\n"));
        EXPECT_FALSE(has(r, "session line 10000\n"));
        EXPECT_TRUE(has(r, "cut from the middle) =====\n"));
        EXPECT_TRUE(has(r, " bytes cut ...]\nsession line "));
        // Whole lines on both sides of the cut.
        const std::size_t mark = r.find("\n[... ");
        EXPECT_TRUE(mark != std::string::npos && r[mark - 1] == '\n');
        // More of the end than of the start.
        const std::size_t start = r.find("===== session.log");
        const std::size_t end = r.find("===== end");
        EXPECT_TRUE(mark - start < end - mark);
    }
    // Two big parts share the room; neither is dropped.
    {
        const std::vector<ReportPart> parts = {{"a.log", numbered_lines(9000, "a")}, {"b.xml", numbered_lines(9000, "b")}};
        const std::string r = assemble_report("s", parts, 40 * 1024);
        EXPECT_TRUE(r.size() <= 40 * 1024);
        EXPECT_TRUE(has(r, "a line 8999\n"));
        EXPECT_TRUE(has(r, "b line 8999\n"));
        EXPECT_TRUE(has(r, "a line 0\n"));
        EXPECT_TRUE(has(r, "b line 0\n"));
    }
    // The real limit holds with room to spare for paste.rs.
    {
        const std::vector<ReportPart> parts = {{"session.log", std::string(900000, 'x')},
                                               {"boot.log", numbered_lines(30000, "boot")}};
        EXPECT_TRUE(assemble_report("s", parts, kReportLimit).size() <= kReportLimit);
        EXPECT_TRUE(kReportLimit < 384u * 1024u);
    }

    // The launched game.
    EXPECT_EQ(launched_game_id("RiftWii 2.4.3-beta: launch RMCE01 with packages\nDrive: rev\n"), "RMCE01");
    EXPECT_EQ(launched_game_id("[     0.000] RiftWii 2.4.3-beta: launch SB4E01 with packages\n"), "SB4E01");
    EXPECT_EQ(launched_game_id("RiftWii 2.4.3-beta: boot USB\n"), "");
    // A plain boot: the disc line names it.
    EXPECT_EQ(launched_game_id("[    19.217] RiftWii 2.5.0-beta: boot USB\n[    21.440] Drive: rev 0000\n"
                               "[    21.473] Disc: RSBE01  \"Super Smash Bros. Brawl\"  disc 0 version 2\n"
                               "[    30.000] Disc: SB4E01  \"later\"\n"),
              "RSBE01");
    EXPECT_EQ(launched_game_id("RiftWii 2.5.0-beta: boot disc\nDisc: RMCE01  \"Mario Kart Wii\"\n"), "RMCE01");
    EXPECT_EQ(launched_game_id("[ 1.0] RiftWii 2.5.0-beta: boot disc\n[ 2.0] Home: no disc in the drive\n"), "");
    EXPECT_EQ(launched_game_id(""), "");
    EXPECT_EQ(launched_game_id("RiftWii x: launch ../../ with packages\n"), "");

    // The packs a choices file turns on.
    {
        const std::string choices =
            "*riftwii*\tsaves\tsd\n*riftwii*\tcheats\ton\nRetroRewind6.xml\ton\r\n"
            "RetroRewind6.xml\tRetro Rewind/Pack\tEnabled\nOld.xml\toff\nmod.xml @ 192.168.1.20:1137\ton\n"
            "RetroRewind6.xml\ton\n";
        const std::vector<std::string> on = enabled_pack_files(choices);
        EXPECT_EQ(on.size(), 2u);
        if (on.size() == 2) {
            EXPECT_EQ(on[0], "RetroRewind6.xml");
            EXPECT_EQ(on[1], "mod.xml @ 192.168.1.20:1137");
        }
        EXPECT_TRUE(enabled_pack_files("").empty());
    }

    // The cheats a choices file picked, as the cheat file has them.
    {
        const std::string cheat_file =
            "RMCE01\r\nMario Kart Wii\r\n\r\n"
            "Classic Controller Rumble (b_squo)\r\n04123456 00000001\r\n\r\n"
            "Enhanced Classic Controller [Vague Rant]\r\nC2000000 00000002\r\n38000001 60000000\r\n"
            "*A note from its author\r\n\r\n"
            "Set coins [tester]\r\n0412XXXX 0000YYYY\r\n\r\n"
            "Not picked\r\n04000000 00000000\r\n";
        const std::string choices =
            "*riftwii*\tsaves\tnand\n*riftwii*\tcheats\ton\n*riftwii*\tcheat\tClassic Controller Rumble (b_squo)\n"
            "*riftwii*\tcheat\tEnhanced Classic Controller [Vague Rant]\n*riftwii*\tcheat\tSet coins [tester]\n"
            "*riftwii*\tcheat\tGone\nRetroRewind6.xml\toff\n";
        const std::string r = picked_cheats_report(choices, cheat_file);
        EXPECT_TRUE(has(r, "Cheats on, 4 picked.\n"));
        EXPECT_TRUE(has(r, "Enhanced Classic Controller [Vague Rant]\nC2000000 00000002\n38000001 60000000\n"
                           "*A note from its author\n  (RiftWii read 2 code line(s))\n"));
        EXPECT_TRUE(has(r, "Classic Controller Rumble (b_squo)\n04123456 00000001\n  (RiftWii read 1 code line(s))\n"));
        EXPECT_TRUE(has(r, "placeholders are left to fill in"));
        EXPECT_TRUE(has(r, "Gone\n  (the cheat file has no cheat of this name"));
        EXPECT_FALSE(has(r, "Not picked"));
        EXPECT_EQ(picked_cheats_report("*riftwii*\tcheats\toff\n", cheat_file), std::string("Cheats off, none picked.\n"));
        EXPECT_TRUE(has(picked_cheats_report("*riftwii*\tcheat\tGone\n", ""), "the cheat file has no cheat"));
    }

    // The plain-text paste sites' answers (paste.rs's, the old fallback, and paste.c-net.org's).
    {
        std::string link, error;
        bool partial = true;
        EXPECT_TRUE(paste_link(201, "https://paste.rs/AbCd\n", link, partial, error, "paste.rs"));
        EXPECT_EQ(link, "https://paste.rs/AbCd");
        EXPECT_FALSE(partial);
        EXPECT_TRUE(paste_link(206, "https://paste.rs/Xy", link, partial, error, "paste.rs"));
        EXPECT_TRUE(partial);
        EXPECT_FALSE(paste_link(429, "", link, partial, error));
        EXPECT_TRUE(has(error, "busy"));
        EXPECT_FALSE(paste_link(500, "oops", link, partial, error));
        EXPECT_EQ(error, "paste.c-net.org answered 500: oops");
        EXPECT_FALSE(paste_link(201, "<html>x y</html>", link, partial, error));
        // dpaste.com, the fallback: the same shape of answer.
        EXPECT_TRUE(paste_link(201, "https://dpaste.com/CSX5L2N8W\n", link, partial, error, "dpaste.com"));
        EXPECT_EQ(link, "https://dpaste.com/CSX5L2N8W");
        EXPECT_FALSE(paste_link(503, "down", link, partial, error, "dpaste.com"));
        EXPECT_EQ(error, "dpaste.com answered 503: down");
        // An HTML error page gives only its title, never its markup (#677).
        EXPECT_FALSE(paste_link(400, "<!DOCTYPE html>\n<html><head><title>400 Bad Request</title></head><body>x</body></html>",
                                link, partial, error));
        EXPECT_EQ(error, "paste.c-net.org answered 400 (Bad Request)");
        EXPECT_FALSE(paste_link(503, "<html><head><title>Down for maintenance</title></head></html>", link, partial, error,
                                "dpaste.com"));
        EXPECT_EQ(error, "dpaste.com answered 503 (Down for maintenance)");
        EXPECT_FALSE(paste_link(502, "<html><body>no title</body></html>", link, partial, error));
        EXPECT_EQ(error, "paste.c-net.org answered 502");
        // After a byte order mark, and with a control character in the title.
        EXPECT_FALSE(paste_link(400, "\xEF\xBB\xBF<html><title>Bad\x07 Request</title></html>", link, partial, error));
        EXPECT_EQ(error, "paste.c-net.org answered 400 (Bad Request)");
        EXPECT_FALSE(paste_link(400, "\xEF\xBB\xBF\n  <html><title>400 Bad Request</title></html>", link, partial, error));
        EXPECT_EQ(error, "paste.c-net.org answered 400 (Bad Request)");
        // paste.c-net.org answers 200 with the link alone.
        EXPECT_TRUE(paste_link(200, "https://paste.c-net.org/BucksTogether\n", link, partial, error, "paste.c-net.org"));
        EXPECT_EQ(link, "https://paste.c-net.org/BucksTogether");
        EXPECT_FALSE(partial);
        EXPECT_FALSE(paste_link(200, "<html>Welcome</html>", link, partial, error, "paste.c-net.org"));
        // dpaste.com's refusal of a tester's report (2026-12-18): only its reason.
        EXPECT_FALSE(paste_link(413,
                                "{\"errors\": \"{'request': <WSGIRequest: POST '/api/v2/'>, 'error': \\\"Can't post "
                                "this content.\\\"}\"}",
                                link, partial, error, "dpaste.com"));
        EXPECT_EQ(error, "dpaste.com answered 413: Can't post this content.");
        EXPECT_FALSE(paste_link(400, "{\"message\": \"too big\"}", link, partial, error, "dpaste.com"));
        EXPECT_EQ(error, "dpaste.com answered 400: too big");
        // JSON without a reason, an unterminated value, or a control character.
        EXPECT_FALSE(paste_link(500, "{\"state\": \"error\"}", link, partial, error, "dpaste.com"));
        EXPECT_EQ(error, "dpaste.com answered 500");
        EXPECT_FALSE(paste_link(500, "{\"error\": \"cut", link, partial, error, "dpaste.com"));
        EXPECT_EQ(error, "dpaste.com answered 500: cut");
        EXPECT_FALSE(paste_link(500, "{\"error\": \"a\x07" "b\"}", link, partial, error, "dpaste.com"));
        EXPECT_EQ(error, "dpaste.com answered 500: ab");
        // An escaped quote inside a plainly quoted reason stays in it.
        EXPECT_FALSE(paste_link(500, "{\"error\": \"say \\\"hi\\\" now\"}", link, partial, error, "dpaste.com"));
        EXPECT_EQ(error, "dpaste.com answered 500: say \"hi\" now");
        EXPECT_FALSE(paste_link(500, "{\"message\" :  \"spaced\"}", link, partial, error, "dpaste.com"));
        EXPECT_EQ(error, "dpaste.com answered 500: spaced");
        // The link must be a page on the site that took the report.
        link.clear();
        EXPECT_FALSE(paste_link(200, "https://elsewhere.example/x", link, partial, error, "paste.c-net.org"));
        EXPECT_FALSE(paste_link(201, "https://dpaste.com.evil.example/x", link, partial, error, "dpaste.com"));
        EXPECT_FALSE(paste_link(201, "https://dpaste.com/", link, partial, error, "dpaste.com"));
        EXPECT_FALSE(paste_link(201, "https://dpaste.com/a/../b", link, partial, error, "dpaste.com"));
        EXPECT_FALSE(paste_link(201, "https://dpaste.com/" + std::string(65, 'a'), link, partial, error, "dpaste.com"));
        EXPECT_TRUE(link.empty());
        // A long reason is cut to 80 characters.
        EXPECT_FALSE(paste_link(500, "{\"error\": \"" + std::string(200, 'x') + "\"}", link, partial, error, "dpaste.com"));
        EXPECT_EQ(error, "dpaste.com answered 500: " + std::string(80, 'x'));
    }

    // mclo.gs's answers: the link is made from a plain id.
    {
        std::string link, error;
        EXPECT_TRUE(mclogs_link(200,
                                "{\"success\":true,\"id\":\"Bg55HEY\",\"source\":null,\"size\":59999,"
                                "\"url\":\"https://mclo.gs/Bg55HEY\",\"raw\":\"https://api.mclo.gs/1/raw/Bg55HEY\"}",
                                link, error));
        EXPECT_EQ(link, "https://mclo.gs/Bg55HEY");
        // The same answer with spaces around the colons.
        link.clear();
        EXPECT_TRUE(mclogs_link(200, "{ \"success\" : true, \"id\" : \"Bg55HEY\" }", link, error));
        EXPECT_EQ(link, "https://mclo.gs/Bg55HEY");
        // An id with an escape is refused, not half decoded.
        link.clear();
        EXPECT_FALSE(mclogs_link(200, "{\"success\":true,\"id\":\"Bg55\\u0048EY\"}", link, error));
        // Nor is one holding a byte that isn't plain ASCII (an é), which
        // would otherwise be dropped and leave another paste's id.
        EXPECT_FALSE(mclogs_link(200, "{\"success\":true,\"id\":\"Bg55H\xc3\xa9" "EY\"}", link, error));
        EXPECT_TRUE(link.empty());
        // "success" must be true itself, not a word starting with it.
        EXPECT_FALSE(mclogs_link(200, "{\"success\":trueish,\"id\":\"Bg55HEY\"}", link, error));
        EXPECT_TRUE(link.empty());
        EXPECT_FALSE(mclogs_link(200, "{\"success\":false,\"id\":\"Bg55HEY\"}", link, error));
        EXPECT_TRUE(link.empty());
        EXPECT_FALSE(mclogs_link(200, "{\"success\":true,\"id\":\"../evil\"}", link, error));
        EXPECT_TRUE(link.empty());
        EXPECT_FALSE(mclogs_link(200, "{\"success\":true,\"id\":\"\"}", link, error));
        EXPECT_FALSE(mclogs_link(200, "{\"success\":true,\"id\":\"" + std::string(33, 'a') + "\"}", link, error));
        EXPECT_FALSE(mclogs_link(400, "{\"success\":false,\"error\":\"Required POST argument 'content' is empty.\"}",
                                 link, error));
        EXPECT_EQ(error, "mclo.gs answered 400: Required POST argument 'content' is empty.");
        EXPECT_FALSE(mclogs_link(429, "", link, error));
        EXPECT_TRUE(has(error, "busy"));
        EXPECT_FALSE(mclogs_link(502, "<html><title>Bad gateway</title></html>", link, error));
        EXPECT_EQ(error, "mclo.gs answered 502");
    }

    // The text as valid UTF-8: good sequences kept, anything else '?', one
    // byte for one, control characters too (tab and line ends kept).
    {
        EXPECT_EQ(printable_utf8("plain\ttext\r\n"), "plain\ttext\r\n");
        EXPECT_EQ(printable_utf8("Pok\xC3\xA9mon \xE3\x83\x9E \xF0\x9F\x8E\xAE"), "Pok\xC3\xA9mon \xE3\x83\x9E \xF0\x9F\x8E\xAE");
        EXPECT_EQ(printable_utf8("Pok\xE9mon"), "Pok?mon");                 // Latin-1
        EXPECT_EQ(printable_utf8("\x83\x7D\x83\x8A"), "?}??");            // Shift-JIS
        EXPECT_EQ(printable_utf8("a\xC0\xAF" "b"), "a??b");                   // overlong '/'
        EXPECT_EQ(printable_utf8("\xE0\x80\xAF"), "???");                  // overlong, 3 bytes
        EXPECT_EQ(printable_utf8("\xF0\x80\x80\xAF"), "????");             // overlong, 4 bytes
        EXPECT_EQ(printable_utf8("\xED\xA0\x80"), "???");                  // a surrogate
        EXPECT_EQ(printable_utf8("\xF4\x90\x80\x80"), "????");            // past U+10FFFF
        EXPECT_EQ(printable_utf8("cut \xE3\x83"), "cut ??");               // cut short
        EXPECT_EQ(printable_utf8(std::string("nul\0bell\x07" "del\x7F", 13)), "nul?bell?del?");
        const std::string raw = std::string("x\xFF\xFEy", 4);
        EXPECT_EQ(printable_utf8(raw).size(), raw.size());
        const std::vector<ReportPart> parts = {{"boot.log", std::string("Disc: \x83\x7D title\n")}};
        const std::string r = assemble_report("s", parts, 10000);
        EXPECT_TRUE(has(r, "Disc: ?} title"));
        EXPECT_EQ(printable_utf8(r), r);
    }

    TestPrivateText();
    TestReportLeavesOut();
    TestPackFiles();

    if (g_failures == 0) {
        std::cout << "ALL REPORT TESTS PASSED" << std::endl;
        return 0;
    }
    std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
    return 1;
}
