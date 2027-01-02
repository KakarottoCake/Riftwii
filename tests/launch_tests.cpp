// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/riifs_sync.hpp"
#include "riftwii/launch.hpp"
#include "riftwii/riiconfig.hpp"

#include <iostream>
#include <string>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) do { if (cond) { std::cerr << "FAILED: false expected for " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

static const char* kModA =
    "<wiidisc version=\"1\"><id game=\"RMCE\"/>"
    "<options><section name=\"Tracks\">"
    "<option name=\"Pack\" default=\"1\"><choice name=\"Alpha\"><patch id=\"a\"/></choice><choice name=\"Beta\"><patch id=\"b\"/></choice></option>"
    "<option name=\"Music\" default=\"0\"><choice name=\"On\"><patch id=\"a\"/></choice></option>"
    "</section></options>"
    "<patch id=\"a\"><file disc=\"/a.bin\" external=\"a.bin\"/></patch>"
    "<patch id=\"b\"><file disc=\"/b.bin\" external=\"b.bin\"/></patch>"
    "</wiidisc>";

static const char* kModOther =
    "<wiidisc version=\"1\"><id game=\"RSBE\"/>"
    "<options><section name=\"S\"><option name=\"O\" default=\"1\"><choice name=\"C\"><patch id=\"p\"/></choice></option></section></options>"
    "<patch id=\"p\"><file disc=\"/x.bin\" external=\"x.bin\"/></patch>"
    "</wiidisc>";

static const char* kModExactDisc =
    "<wiidisc version=\"1\"><id game=\"RMCE\" disc=\"1\" revision=\"2\"/></wiidisc>";

static const char* kModSimple =
    "<wiidisc version=\"1\"><id game=\"RMCE\"/>"
    "<options><section name=\"Solo\"><option name=\"Enable\" default=\"0\">"
    "<choice name=\"Apply\"><patch id=\"p\"/></choice></option></section></options>"
    "<patch id=\"p\"><file disc=\"/a.bin\" external=\"a.bin\"/></patch>"
    "</wiidisc>";

static const char* kModMultiChoice =
    "<wiidisc version=\"1\"><id game=\"RMCE\"/>"
    "<options><section name=\"Choices\"><option name=\"Pick\" default=\"0\">"
    "<choice name=\"One\"><patch id=\"a\"/></choice><choice name=\"Two\"><patch id=\"b\"/></choice>"
    "</option></section></options><patch id=\"a\"/><patch id=\"b\"/></wiidisc>";

static const char* kModMultiOption =
    "<wiidisc version=\"1\"><id game=\"RMCE\"/>"
    "<options><section name=\"Choices\"><option name=\"First\" default=\"0\">"
    "<choice name=\"One\"><patch id=\"a\"/></choice></option><option name=\"Second\" default=\"0\">"
    "<choice name=\"Two\"><patch id=\"b\"/></choice></option></section></options>"
    "<patch id=\"a\"/><patch id=\"b\"/></wiidisc>";

static const char* kModAsksNunchuk =
    "<wiidisc version=\"1\" riftwii-controllers=\"nunchuk\"><id game=\"RMCE\"/>"
    "<options><section name=\"Solo\"><option name=\"Enable\" default=\"0\">"
    "<choice name=\"Apply\"><patch id=\"p\"/></choice></option></section></options>"
    "<patch id=\"p\"><file disc=\"/a.bin\" external=\"a.bin\"/></patch>"
    "</wiidisc>";

static const char* kModAsksSideways =
    "<wiidisc version=\"1\" riftwii-controllers=\"sideways\"><id game=\"RMCE\"/><patch id=\"p\"/></wiidisc>";

static void test_simple_package_activation() {
    riftwii::DiscIdentity disc{"RMCE01", 0, 0};
    riftwii::LaunchModel simple;
    simple.add("simple.xml", "sd:/riivolution/simple.xml", kModSimple, &disc);
    EXPECT_EQ(simple.choice_name(0, 0), std::string("Off"));
    EXPECT_TRUE(simple.set_enabled(0, true));
    EXPECT_EQ(simple.choice_name(0, 0), std::string("Apply"));

    // Disabling only removes the package from the launch set; it does not
    // throw away the user's already selected choice.
    EXPECT_TRUE(simple.set_enabled(0, false));
    EXPECT_EQ(simple.choice_name(0, 0), std::string("Apply"));
    EXPECT_TRUE(simple.set_enabled(0, true));
    EXPECT_EQ(simple.choice_name(0, 0), std::string("Apply"));

    // Turning the only choice off and enabling again supplies the simple
    // package's sole choice, as the home screen promises.
    EXPECT_TRUE(simple.cycle(0, 0, +1));
    EXPECT_EQ(simple.choice_name(0, 0), std::string("Off"));
    EXPECT_TRUE(simple.set_enabled(0, false));
    EXPECT_TRUE(simple.set_enabled(0, true));
    EXPECT_EQ(simple.choice_name(0, 0), std::string("Apply"));

    // A package needs both one option and one choice for this shortcut.
    riftwii::LaunchModel multi_choice;
    multi_choice.add("multi-choice.xml", "sd:/riivolution/multi-choice.xml", kModMultiChoice, &disc);
    EXPECT_TRUE(multi_choice.set_enabled(0, true));
    EXPECT_EQ(multi_choice.choice_name(0, 0), std::string("Off"));
    riftwii::LaunchModel multi_option;
    multi_option.add("multi-option.xml", "sd:/riivolution/multi-option.xml", kModMultiOption, &disc);
    EXPECT_TRUE(multi_option.set_enabled(0, true));
    EXPECT_EQ(multi_option.choice_name(0, 0), std::string("Off"));
    EXPECT_EQ(multi_option.choice_name(0, 1), std::string("Off"));

    // Restore migrates v0.3.4's enabled + empty-choice records to the sole
    // usable choice, in either line order.
    riftwii::LaunchModel restored_before;
    restored_before.add("simple.xml", "sd:/riivolution/simple.xml", kModSimple, &disc);
    restored_before.restore("simple.xml\tSolo/Enable\t\nsimple.xml\ton\n");
    EXPECT_TRUE(restored_before.packages[0].enabled);
    EXPECT_EQ(restored_before.choice_name(0, 0), std::string("Apply"));
    riftwii::LaunchModel restored_after;
    restored_after.add("simple.xml", "sd:/riivolution/simple.xml", kModSimple, &disc);
    restored_after.restore("simple.xml\ton\nsimple.xml\tSolo/Enable\t\n");
    EXPECT_TRUE(restored_after.packages[0].enabled);
    EXPECT_EQ(restored_after.choice_name(0, 0), std::string("Apply"));

    // Package Off preserves its saved choice instead of changing it during
    // restore, including for the simple shape.
    riftwii::LaunchModel restored_off;
    restored_off.add("simple.xml", "sd:/riivolution/simple.xml", kModSimple, &disc);
    restored_off.restore("simple.xml\tSolo/Enable\tApply\nsimple.xml\toff\n");
    EXPECT_FALSE(restored_off.packages[0].enabled);
    EXPECT_EQ(restored_off.choice_name(0, 0), std::string("Apply"));
}

static void test_model() {
    riftwii::DiscIdentity disc{"RMCE01", 0, 0};
    riftwii::LaunchModel model;
    model.add("a.xml", "sd:/riivolution/a.xml", kModA, &disc);
    model.add("other.xml", "sd:/riivolution/other.xml", kModOther, &disc);
    model.add("broken.xml", "sd:/riivolution/broken.xml", "<wiidisc", &disc);
    // A Homebrew Channel meta.xml left in the folder is no pack: not listed.
    model.add("meta.xml", "sd:/riivolution/meta.xml",
              "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<app version=\"1\"><name>x</name></app>\n", &disc);
    EXPECT_TRUE(riftwii::is_foreign_xml("<app version=\"1\"/>"));
    EXPECT_FALSE(riftwii::is_foreign_xml("<wiidisc version=\"1\"/>"));
    EXPECT_FALSE(riftwii::is_foreign_xml("<wiidisc"));  // a pack with a mistake stays listed, as broken
    EXPECT_EQ(model.packages.size(), std::size_t(3));
    EXPECT_TRUE(model.packages[0].valid);
    EXPECT_TRUE(model.packages[0].for_disc);
    EXPECT_EQ(model.packages[0].detail, std::string("2 option(s), 3 choice(s), 2 patch definition(s)"));
    EXPECT_TRUE(model.packages[1].valid);
    EXPECT_FALSE(model.packages[1].for_disc);
    EXPECT_EQ(model.packages[1].detail, std::string("1 option(s), 1 choice(s), 1 patch definition(s); for RSBE"));
    EXPECT_FALSE(model.packages[2].valid);
    EXPECT_FALSE(model.packages[2].detail.empty());

    // Only a valid package for this disc can be enabled.
    EXPECT_TRUE(model.set_enabled(0, true));
    EXPECT_FALSE(model.set_enabled(1, true));
    EXPECT_FALSE(model.set_enabled(2, true));
    EXPECT_FALSE(model.set_enabled(3, true));
    EXPECT_TRUE(model.set_enabled(1, false));

    // Game ID alone is insufficient: XML may require a particular disc
    // number and revision, which the frontend now preserves for all sources.
    const riftwii::DiscIdentity exact_identity{"RMCE01", 2, 1};
    const riftwii::DiscIdentity wrong_revision_identity{"RMCE01", 1, 1};
    const riftwii::DiscIdentity wrong_number_identity{"RMCE01", 2, 0};
    riftwii::LaunchModel exact;
    exact.add("exact.xml", "sd:/riivolution/exact.xml", kModExactDisc, &exact_identity);
    EXPECT_TRUE(exact.packages[0].valid);
    EXPECT_TRUE(exact.packages[0].for_disc);
    riftwii::LaunchModel wrong_revision;
    wrong_revision.add("exact.xml", "sd:/riivolution/exact.xml", kModExactDisc, &wrong_revision_identity);
    EXPECT_FALSE(wrong_revision.packages[0].for_disc);
    riftwii::LaunchModel wrong_number;
    wrong_number.add("exact.xml", "sd:/riivolution/exact.xml", kModExactDisc, &wrong_number_identity);
    EXPECT_FALSE(wrong_number.packages[0].for_disc);
    EXPECT_TRUE(riftwii::same_disc_identity(exact_identity, exact_identity));
    EXPECT_FALSE(riftwii::same_disc_identity(exact_identity, wrong_revision_identity));
    EXPECT_FALSE(riftwii::same_disc_identity(exact_identity, wrong_number_identity));

    // Choices cycle through off; names follow.
    EXPECT_EQ(model.choice_name(0, 0), std::string("Alpha"));
    EXPECT_EQ(model.choice_name(0, 1), std::string("Off"));
    EXPECT_TRUE(model.cycle(0, 0, +1));
    EXPECT_EQ(model.choice_name(0, 0), std::string("Beta"));
    EXPECT_TRUE(model.cycle(0, 0, +1));
    EXPECT_EQ(model.choice_name(0, 0), std::string("Off"));
    EXPECT_TRUE(model.cycle(0, 0, +1));
    EXPECT_EQ(model.choice_name(0, 0), std::string("Alpha"));
    EXPECT_TRUE(model.cycle(0, 0, -1));
    EXPECT_EQ(model.choice_name(0, 0), std::string("Off"));
    EXPECT_TRUE(model.cycle(0, 1, +1));
    EXPECT_EQ(model.choice_name(0, 1), std::string("On"));
    EXPECT_FALSE(model.cycle(0, 2, +1));
    EXPECT_FALSE(model.cycle(2, 0, +1));
    EXPECT_EQ(model.choice_name(2, 0), std::string(""));

    // Selections state every option of every enabled package.
    std::vector<riftwii::PackageChoices> sel = model.selections();
    EXPECT_EQ(sel.size(), std::size_t(1));
    if (sel.size() == 1) {
        EXPECT_EQ(sel[0].xml_sd_path, std::string("sd:/riivolution/a.xml"));
        EXPECT_EQ(sel[0].choices.size(), std::size_t(2));
        if (sel[0].choices.size() == 2) {
            EXPECT_EQ(sel[0].choices[0].first, std::string("Tracks/Pack"));
            EXPECT_EQ(sel[0].choices[0].second, std::string(""));
            EXPECT_EQ(sel[0].choices[1].first, std::string("Tracks/Music"));
            EXPECT_EQ(sel[0].choices[1].second, std::string("On"));
        }
    }
    EXPECT_TRUE(model.set_enabled(0, false));
    EXPECT_TRUE(model.selections().empty());
}

static void test_pack_index() {
    riftwii::PackIndex index;
    index.add(kModA);       // RMCE
    index.add(kModOther);
    index.add("<wiidisc version=\"1\"><id game=\"SB4\"/><broken");  // fails to parse, names SB4
    index.add("<not xml at all");                                  // names nothing: ignored
    // Riivolution's Ocarina XML: no <id>, so for every game; not indexed.
    index.add("<wiidisc version=\"1\"><options><section name=\"Ocarina\"><option name=\"Ocarina Codes\">"
              "<choice name=\"Enabled\"><patch id=\"codes\"/></choice></option></section></options>"
              "<patch id=\"codes\"><memory ocarina=\"true\" valuefile=\"/codes/{$__gameid}{$__region}{$__maker}.gct\"/>"
              "</patch></wiidisc>");
    EXPECT_EQ(index.size(), std::size_t(3));
    EXPECT_TRUE(index.has_packs("RMCE01"));
    EXPECT_FALSE(index.has_packs("RMCP01"));  // the pack says RMCE
    EXPECT_TRUE(index.has_packs("RSBE01"));
    EXPECT_TRUE(index.has_packs("SB4E01"));
    EXPECT_FALSE(index.has_packs("RUUE01"));
    EXPECT_FALSE(index.has_packs(""));
}

static void test_persistence() {
    riftwii::DiscIdentity disc{"RMCE01", 0, 0};
    riftwii::LaunchModel model;
    model.add("a.xml", "sd:/riivolution/a.xml", kModA, &disc);
    model.add("other.xml", "sd:/riivolution/other.xml", kModOther, &disc);
    model.set_enabled(0, true);
    model.cycle(0, 0, +1);  // Beta
    model.cycle(0, 1, +1);  // On
    const std::string saved = model.save();
    EXPECT_EQ(saved, std::string("*riftwii*\tsaves\tglobal\n"
                                 "a.xml\ton\na.xml\tTracks/Pack\tBeta\na.xml\tTracks/Music\tOn\n"));

    // A fresh model with the same packages takes the saved state back;
    // lines for things that no longer exist are ignored.
    riftwii::LaunchModel again;
    again.add("a.xml", "sd:/riivolution/a.xml", kModA, &disc);
    again.add("other.xml", "sd:/riivolution/other.xml", kModOther, &disc);
    again.restore(saved + "gone.xml\ton\na.xml\tTracks/Nope\tX\na.xml\tTracks/Pack\tGamma\r\nbroken line\n");
    EXPECT_TRUE(again.packages[0].enabled);
    EXPECT_FALSE(again.packages[1].enabled);
    EXPECT_EQ(again.choice_name(0, 0), std::string("Beta"));
    EXPECT_EQ(again.choice_name(0, 1), std::string("On"));
    // "other" is for another disc: an "on" line cannot enable it.
    again.restore("other.xml\ton\n");
    EXPECT_FALSE(again.packages[1].enabled);
    // An empty choice turns an option off.
    again.restore("a.xml\tTracks/Pack\t\n");
    EXPECT_EQ(again.choice_name(0, 0), std::string("Off"));
    // A pack on with an option picked is not empty; with every option
    // off it is, and off packs are never listed.
    EXPECT_TRUE(again.packs_with_nothing_picked().empty());
    again.restore("a.xml\tTracks/Music\t\n");
    EXPECT_EQ(again.packs_with_nothing_picked().size(), static_cast<std::size_t>(1));
    EXPECT_EQ(again.packs_with_nothing_picked()[0], static_cast<std::size_t>(0));
    again.set_enabled(0, false);
    EXPECT_TRUE(again.packs_with_nothing_picked().empty());
    again.set_enabled(0, true);
    // A pack with no options applies as a whole: switched on, it is never
    // listed (Start must not offer to turn a working mod off).
    riftwii::LaunchModel whole;
    whole.add("whole.xml", "sd:/riivolution/whole.xml",
              "<wiidisc version=\"1\"><id game=\"RMCE\"/>"
              "<patch id=\"all\"><memory offset=\"0x80001800\" value=\"60000000\"/></patch></wiidisc>",
              &disc);
    EXPECT_TRUE(whole.packages[0].valid);
    EXPECT_TRUE(whole.packages[0].package.options.empty());
    EXPECT_TRUE(whole.set_enabled(0, true));
    EXPECT_TRUE(whole.packs_with_nothing_picked().empty());

    // No disc known: everything valid is for the disc.
    riftwii::LaunchModel nodisc;
    nodisc.add("other.xml", "sd:/riivolution/other.xml", kModOther, nullptr);
    EXPECT_TRUE(nodisc.packages[0].for_disc);
    EXPECT_TRUE(nodisc.set_enabled(0, true));
}

// The game page's Online server row: the launch patches no server while a
// pack patches the game, so the row is the pack's then.
static void test_packs_patch_game() {
    riftwii::DiscIdentity disc{"RMCE01", 0, 0};
    riftwii::LaunchModel model;
    model.add("a.xml", "sd:/riivolution/a.xml", kModA, &disc);
    model.add("other.xml", "sd:/riivolution/other.xml", kModOther, &disc);
    model.add_code_build("rex_/RMCE01.GCT", "sd:/rex_", "sd:/rex_/RMCE01.GCT", "RMCE01", &disc);
    // Nothing on: the server is the player's.
    EXPECT_FALSE(model.packs_patch_game());
    // On with every option off: it patches nothing.
    EXPECT_TRUE(model.set_enabled(0, true));
    model.restore("a.xml\tTracks/Pack\t\na.xml\tTracks/Music\t\n");
    EXPECT_FALSE(model.packs_patch_game());
    // A choice picked: the pack's.
    model.cycle(0, 0, +1);
    EXPECT_TRUE(model.packs_patch_game());
    model.set_enabled(0, false);
    EXPECT_FALSE(model.packs_patch_game());
    // A pack for another disc can't be on; a code build is not a pack.
    EXPECT_FALSE(model.set_enabled(1, true));
    EXPECT_TRUE(model.set_enabled(2, true));
    EXPECT_EQ(model.code_builds().size(), static_cast<std::size_t>(1));
    EXPECT_FALSE(model.packs_patch_game());
    // A pack with no options applies as a whole.
    riftwii::LaunchModel whole;
    whole.add("whole.xml", "sd:/riivolution/whole.xml",
              "<wiidisc version=\"1\"><id game=\"RMCE\"/>"
              "<patch id=\"all\"><memory offset=\"0x80001800\" value=\"60000000\"/></patch></wiidisc>",
              &disc);
    EXPECT_FALSE(whole.packs_patch_game());
    EXPECT_TRUE(whole.set_enabled(0, true));
    EXPECT_TRUE(whole.packs_patch_game());
}

// A pack's name: the one section its options sit in, else none (the
// menu then shows the file's name).
static void test_pack_title() {
    riftwii::DiscIdentity disc{"RMCE01", 0, 0};
    riftwii::LaunchModel model;
    model.add("a.xml", "sd:/riivolution/a.xml", kModA, &disc);
    model.add("two.xml", "sd:/riivolution/two.xml",
              "<wiidisc version=\"1\"><id game=\"RMCE\"/><options>"
              "<section name=\"One\"><option name=\"A\"><choice name=\"On\"><patch id=\"p\"/></choice></option></section>"
              "<section name=\"Two\"><option name=\"B\"><choice name=\"On\"><patch id=\"p\"/></choice></option></section>"
              "</options><patch id=\"p\"><file disc=\"/x.bin\" external=\"x.bin\"/></patch></wiidisc>",
              &disc);
    model.add("padded.xml", "sd:/riivolution/padded.xml",
              "<wiidisc version=\"1\"><id game=\"RMCE\"/><options><section name=\" RiiPlay Expansion Pack \">"
              "<option name=\"A\"><choice name=\"On\"><patch id=\"p\"/></choice></option></section></options>"
              "<patch id=\"p\"><file disc=\"/x.bin\" external=\"x.bin\"/></patch></wiidisc>",
              &disc);
    model.add("bare.xml", "sd:/riivolution/bare.xml",
              "<wiidisc version=\"1\"><id game=\"RMCE\"/>"
              "<patch id=\"all\"><memory offset=\"0x80001800\" value=\"60000000\"/></patch></wiidisc>",
              &disc);
    model.add("broken.xml", "sd:/riivolution/broken.xml", "<wiidisc", &disc);
    EXPECT_EQ(riftwii::pack_title(model.packages[0]), std::string("Tracks"));
    EXPECT_EQ(riftwii::pack_title(model.packages[1]), std::string(""));  // two sections
    EXPECT_EQ(riftwii::pack_title(model.packages[2]), std::string("RiiPlay Expansion Pack"));
    EXPECT_EQ(riftwii::pack_title(model.packages[3]), std::string(""));  // no options
    EXPECT_EQ(riftwii::pack_title(model.packages[4]), std::string(""));  // cannot be read
}

static void test_saves() {
    riftwii::DiscIdentity disc{"RMCE01", 0, 0};
    riftwii::LaunchModel model;
    model.add("a.xml", "sd:/riivolution/a.xml", kModA, &disc);
    model.add("other.xml", "sd:/riivolution/other.xml", kModOther, &disc);
    model.add("broken.xml", "sd:/riivolution/broken.xml", "<wiidisc", &disc);
    model.add("broken-other.xml", "sd:/riivolution/broken-other.xml",
              "<wiidisc version=\"1\">\n<id game = 'SB4' />\n<options><bad", &disc);
    model.add("broken-mine.xml", "sd:/riivolution/broken-mine.xml",
              "<wiidisc version=\"1\"><id\n  game=\"RMC\"><region type=\"E\"/></id><options><bad", &disc);

    // Matching packs show; other-disc packs hide, broken or not. A broken
    // pack whose game cannot be read shows so its error can be seen.
    EXPECT_TRUE(riftwii::show_package(model.packages[0]));
    EXPECT_FALSE(riftwii::show_package(model.packages[1]));
    EXPECT_TRUE(riftwii::show_package(model.packages[2]));
    EXPECT_FALSE(model.packages[3].valid);
    EXPECT_FALSE(riftwii::show_package(model.packages[3]));
    EXPECT_FALSE(model.packages[4].valid);
    EXPECT_TRUE(riftwii::show_package(model.packages[4]));

    // Save mode round-trips; garbage never clobbers it.
    EXPECT_EQ(model.save_mode, std::string("global"));
    model.save_mode = "separate";
    riftwii::LaunchModel again;
    again.add("a.xml", "sd:/riivolution/a.xml", kModA, &disc);
    again.restore(model.save());
    EXPECT_EQ(again.save_mode, std::string("separate"));
    again.restore("*riftwii*\tsaves\tbogus\n");
    EXPECT_EQ(again.save_mode, std::string("separate"));
    again.restore("*riftwii*\tsaves\tfresh\n");
    EXPECT_EQ(again.save_mode, std::string("fresh"));
    // Before #487 every file said "nand", picked or not: Settings' choice.
    again.restore("*riftwii*\tsaves\tnand\n");
    EXPECT_EQ(again.save_mode, std::string("global"));
    // "On the Wii" picked on the game's page has its own name.
    again.save_mode = "nand";
    EXPECT_TRUE(again.save().find("*riftwii*\tsaves\twii\n") != std::string::npos);
    riftwii::LaunchModel picked;
    picked.restore(again.save());
    EXPECT_EQ(picked.save_mode, std::string("nand"));
    again.save_mode = "global";
    picked.restore(again.save());
    EXPECT_EQ(picked.save_mode, std::string("global"));
    // What a launch uses.
    EXPECT_EQ(riftwii::effective_save_mode("global", "nand"), std::string("nand"));
    EXPECT_EQ(riftwii::effective_save_mode("global", "emunand"), std::string("emunand"));
    EXPECT_EQ(riftwii::effective_save_mode("global", "bogus"), std::string("nand"));
    EXPECT_EQ(riftwii::effective_save_mode("nand", "emunand"), std::string("nand"));
    EXPECT_EQ(riftwii::effective_save_mode("fresh", "emunand"), std::string("fresh"));
    EXPECT_FALSE(riftwii::needs_launch_pipeline(false, riftwii::effective_save_mode("global", "nand")));
    EXPECT_TRUE(riftwii::needs_launch_pipeline(false, riftwii::effective_save_mode("global", "emunand")));
    // The game page's GX preferences round-trip; defaults write nothing.
    EXPECT_TRUE(model.save().find("aspect") == std::string::npos);
    model.game.aspect = "16:9";
    model.game.rumble = "off";
    model.game.speaker = "off";
    EXPECT_EQ(model.game.crash_logs, std::string("on"));
    EXPECT_TRUE(model.save().find("crash_logs") == std::string::npos);
    model.game.crash_logs = "off";
    EXPECT_TRUE(model.save().find("*riftwii*\tcrash_logs\toff\n") != std::string::npos);
    EXPECT_TRUE(model.save().find("gccontrollers") == std::string::npos);  // off, the default, isn't written
    model.game.gc_controllers = "classic";
    model.game.region_strings = "on";
    EXPECT_TRUE(model.save().find("gcdiscreads") == std::string::npos);
    model.game.gc_disc_reads = "drive";
    EXPECT_TRUE(model.save().find("gccard") == std::string::npos);
    model.game.gc_card = "shared";
    riftwii::LaunchModel prefs;
    prefs.add("a.xml", "sd:/riivolution/a.xml", kModA, &disc);
    prefs.restore(model.save());
    EXPECT_EQ(prefs.game.aspect, std::string("16:9"));
    EXPECT_EQ(prefs.game.rumble, std::string("off"));
    EXPECT_EQ(prefs.game.speaker, std::string("off"));
    EXPECT_EQ(prefs.game.crash_logs, std::string("off"));
    // Old files keep recording; only an explicit off disables it.
    riftwii::LaunchModel old_prefs;
    old_prefs.restore("*riftwii*\trumble\toff\n*riftwii*\tspeaker\toff\n");
    EXPECT_EQ(old_prefs.game.crash_logs, std::string("on"));
    prefs.restore("*riftwii*\tcrash_logs\ton\n");
    EXPECT_EQ(prefs.game.crash_logs, std::string("on"));
    prefs.restore("*riftwii*\tcrash_logs\toff\n");
    prefs.restore("*riftwii*\tcrash_logs\tbogus\n");
    EXPECT_EQ(prefs.game.crash_logs, std::string("on"));
    model.game.crash_logs = "on";
    EXPECT_TRUE(model.save().find("crash_logs") == std::string::npos);
    old_prefs.game.crash_logs = "off";
    old_prefs.forget_game_choices();
    EXPECT_EQ(old_prefs.game.crash_logs, std::string("on"));
    EXPECT_EQ(prefs.game.gc_controllers, std::string("classic"));
    EXPECT_EQ(prefs.game.region_strings, std::string("on"));
    EXPECT_EQ(prefs.game.gc_disc_reads, std::string("drive"));
    EXPECT_EQ(prefs.game.gc_card, std::string("shared"));
    // The Wii Remote + Nunchuk form saves and comes back the same; an
    // unknown form reads as off.
    model.game.gc_controllers = "nunchuk";
    prefs.restore(model.save());
    EXPECT_EQ(prefs.game.gc_controllers, std::string("nunchuk"));
    model.game.gc_controllers = "sideways";
    prefs.restore(model.save());
    EXPECT_EQ(prefs.game.gc_controllers, std::string("sideways"));
    model.game.gc_controllers = "pointing";
    prefs.restore(model.save());
    EXPECT_EQ(prefs.game.gc_controllers, std::string("pointing"));
    // The player's own pointing choice is the one the launch takes.
    EXPECT_EQ(model.effective_gc_controllers(), std::string("pointing"));
    // Classic Controllers as GameCube controllers (#658): saved under its
    // own word, and the launch takes it.
    model.game.gc_controllers = "gamecube";
    const std::string saved_gamecube = model.save();
    EXPECT_TRUE(saved_gamecube.find("*riftwii*\tgccontrollers\tgamecube\n") != std::string::npos);
    prefs.restore(saved_gamecube);
    EXPECT_EQ(prefs.game.gc_controllers, std::string("gamecube"));
    EXPECT_EQ(model.effective_gc_controllers(), std::string("gamecube"));
    prefs.restore("*riftwii*\tgccontrollers\tbogus\n");
    EXPECT_EQ(prefs.game.gc_controllers, std::string("off"));
    prefs.restore("*riftwii*\tgccard\tbogus\n");
    EXPECT_EQ(prefs.game.gc_card, std::string("global"));
    // The real card in slot B, and an explicit "own", survive a save;
    // "global" (the default) is written as nothing.
    for (const char* card : {"real_b", "own", "real", "nintendont", "real_b_as_a"}) {
        model.game.gc_card = card;
        prefs.restore(model.save());
        EXPECT_EQ(prefs.game.gc_card, std::string(card));
    }
    model.game.gc_card = "global";
    EXPECT_TRUE(model.save().find("gccard") == std::string::npos);
    // "global" follows Settings' card; a game's own choice wins; Settings
    // can't name another loader's card.
    riftwii::GameSettings card_game;
    EXPECT_EQ(riftwii::gc_card_effective(card_game, "own"), std::string("own"));
    EXPECT_EQ(riftwii::gc_card_effective(card_game, "real_b"), std::string("real_b"));
    EXPECT_EQ(riftwii::gc_card_effective(card_game, "shared"), std::string("shared"));
    EXPECT_EQ(riftwii::gc_card_effective(card_game, "dolphin"), std::string("own"));
    // The slot B card as slot A is a game's own choice only, never Settings'.
    EXPECT_EQ(riftwii::gc_card_effective(card_game, "real_b_as_a"), std::string("own"));
    card_game.gc_card = "real_b_as_a";
    EXPECT_EQ(riftwii::gc_card_effective(card_game, "shared"), std::string("real_b_as_a"));
    card_game.gc_card = "own";
    EXPECT_EQ(riftwii::gc_card_effective(card_game, "real"), std::string("own"));
    // A named card (#511) keeps its name through a save; a missing or
    // unusable name follows Settings, as an unknown choice does.
    model.game.gc_card = "named";
    model.game.gc_card_name = "Player 2";
    prefs.restore(model.save());
    EXPECT_EQ(prefs.game.gc_card, std::string("named"));
    EXPECT_EQ(prefs.game.gc_card_name, std::string("Player 2"));
    EXPECT_EQ(riftwii::gc_card_effective(prefs.game, "shared"), std::string("named"));
    model.game.gc_card_name = "";
    prefs.restore(model.save());
    EXPECT_EQ(riftwii::gc_card_effective(prefs.game, "shared"), std::string("shared"));
    {
        riftwii::LaunchModel edited;
        edited.restore("*riftwii*\tgccard\tnamed\n*riftwii*\tgccardname\t../../x\n");
        EXPECT_EQ(edited.game.gc_card_name, std::string());
        EXPECT_EQ(riftwii::gc_card_effective(edited.game, "own"), std::string("own"));
    }
    // Where a game's saves go, for tools that write to its card (the
    // Nintendont saves, the copy from a real card).
    {
        riftwii::GameSettings g;
        EXPECT_EQ(riftwii::gc_card_file_of(g, "own", "GALE01"), std::string("sd:/riftwii/gc/cards/GALE01.raw"));
        EXPECT_EQ(riftwii::gc_card_file_of(g, "shared", "GALE01"), std::string("sd:/riftwii/gc/cards/shared.raw"));
        g.gc_card = "named";
        g.gc_card_name = "Trades";
        EXPECT_EQ(riftwii::gc_card_file_of(g, "shared", "GALJ01"), std::string("sd:/riftwii/gc/cards/named-jp/Trades.raw"));
        g.gc_card = "real";
        EXPECT_EQ(riftwii::gc_card_file_of(g, "shared", "GALE01"), std::string("sd:/riftwii/gc/cards/GALE01.raw"));
    }
    model.game.gc_card = "global";
    model.game.gc_card_name.clear();
    EXPECT_TRUE(model.save().find("gccardname") == std::string::npos);
    // Fast is the default; one saved as fast before stays fast.
    {
        riftwii::LaunchModel fresh;
        fresh.add("a.xml", "sd:/riivolution/a.xml", kModA, &disc);
        fresh.restore("");
        EXPECT_EQ(fresh.game.gc_disc_reads, std::string("fast"));
        fresh.restore("*riftwii*\tgcdiscreads\tfast\n");
        EXPECT_EQ(fresh.game.gc_disc_reads, std::string("fast"));
    }
    prefs.restore(model.save());
    // A GameCube game's 480p, 16:9 and language: Settings' and the Wii's
    // (global, the default) write nothing, a pick and the game's own
    // round-trip, and anything unknown is global again.
    {
        riftwii::LaunchModel gc;
        EXPECT_EQ(gc.game.gc_progressive, std::string("global"));
        EXPECT_EQ(gc.game.gc_widescreen, std::string("global"));
        EXPECT_EQ(gc.game.gc_language, std::string("global"));
        EXPECT_TRUE(gc.save().find("gcprogressive") == std::string::npos);
        EXPECT_TRUE(gc.save().find("gcwidescreen") == std::string::npos);
        EXPECT_TRUE(gc.save().find("gclanguage") == std::string::npos);
        gc.game.gc_progressive = "480p";
        gc.game.gc_widescreen = "16:9";
        gc.game.gc_language = "german";
        riftwii::LaunchModel back;
        back.restore(gc.save());
        EXPECT_EQ(back.game.gc_progressive, std::string("480p"));
        EXPECT_EQ(back.game.gc_widescreen, std::string("16:9"));
        EXPECT_EQ(back.game.gc_language, std::string("german"));
        gc.game.gc_progressive = "game";
        gc.game.gc_widescreen = "game";
        gc.game.gc_language = "game";
        back.restore(gc.save());
        EXPECT_EQ(back.game.gc_progressive, std::string("game"));
        EXPECT_EQ(back.game.gc_widescreen, std::string("game"));
        EXPECT_EQ(back.game.gc_language, std::string("game"));
        gc.game.gc_progressive = "240p";
        back.restore(gc.save());
        EXPECT_EQ(back.game.gc_progressive, std::string("240p"));
        back.restore("*riftwii*\tgcprogressive\t1080p\n*riftwii*\tgcwidescreen\t21:9\n*riftwii*\tgclanguage\tklingon\n");
        EXPECT_EQ(back.game.gc_progressive, std::string("global"));
        EXPECT_EQ(back.game.gc_widescreen, std::string("global"));
        EXPECT_EQ(back.game.gc_language, std::string("global"));

        // Sharper picture: off (the game as made) writes nothing, on
        // round-trips, anything else is off.
        EXPECT_FALSE(gc.game.wii_save_states);
        gc.game.wii_save_states = true;
        back.restore(gc.save());
        EXPECT_TRUE(back.game.wii_save_states);
        back.restore("*riftwii*\twiisavestates\tmaybe\n");
        EXPECT_FALSE(back.game.wii_save_states);
        gc.game.wii_save_states = false;
        EXPECT_TRUE(gc.save().find("wiisavestates") == std::string::npos);
        EXPECT_EQ(gc.game.gc_save_states, std::string("off"));
        EXPECT_TRUE(gc.save().find("gcsavestates") == std::string::npos);
        gc.game.gc_save_states = "on";
        back.restore(gc.save());
        EXPECT_EQ(back.game.gc_save_states, std::string("on"));
        back.restore("*riftwii*\tgcsavestates\tmaybe\n");
        EXPECT_EQ(back.game.gc_save_states, std::string("off"));
        gc.game.gc_save_states = "off";
        EXPECT_EQ(gc.game.gc_sharp, std::string("off"));
        EXPECT_TRUE(gc.save().find("gcsharp") == std::string::npos);
        gc.game.gc_sharp = "on";
        back.restore(gc.save());
        EXPECT_EQ(back.game.gc_sharp, std::string("on"));
        back.restore("*riftwii*\tgcsharp\tblurry\n");
        EXPECT_EQ(back.game.gc_sharp, std::string("off"));

        // Picture width: global (Settings') writes nothing, the Wii row's
        // names round-trip, anything else is global; global resolves to
        // Settings' width.
        EXPECT_TRUE(gc.save().find("gcwidth") == std::string::npos);
        gc.game.gc_width = "704";
        back.restore(gc.save());
        EXPECT_EQ(back.game.gc_width, std::string("704"));
        back.restore("*riftwii*\tgcwidth\t1080\n");
        EXPECT_EQ(back.game.gc_width, std::string("global"));

        // Game speed: 50 Hz (as made) writes nothing, 60 round-trips, and
        // only a European game is told the TV takes 60 Hz.
        EXPECT_TRUE(gc.save().find("gcspeed") == std::string::npos);
        gc.game.gc_speed = "60";
        back.restore(gc.save());
        EXPECT_EQ(back.game.gc_speed, std::string("60"));
        EXPECT_TRUE(riftwii::gc_sixty_hz_on(back.game, "GLMP01"));
        EXPECT_FALSE(riftwii::gc_sixty_hz_on(back.game, "GMSE01"));
        EXPECT_FALSE(riftwii::gc_sixty_hz_on(back.game, "GMSJ01"));
        back.restore("*riftwii*\tgcspeed\t100\n");
        EXPECT_EQ(back.game.gc_speed, std::string("50"));
        EXPECT_FALSE(riftwii::gc_sixty_hz_on(back.game, "GLMP01"));

        // Volume boost: off writes nothing, +3 and +6 dB round-trip, and
        // any other value read back is off.
        EXPECT_TRUE(gc.save().find("gcvolume") == std::string::npos);
        EXPECT_EQ(riftwii::gc_volume_boost_db(gc.game), 0u);
        for (const char* boost : {"3", "6"}) {
            gc.game.gc_volume = boost;
            back.restore(gc.save());
            EXPECT_EQ(back.game.gc_volume, std::string(boost));
        }
        EXPECT_EQ(riftwii::gc_volume_boost_db(back.game), 6u);
        back.game.gc_volume = "3";
        EXPECT_EQ(riftwii::gc_volume_boost_db(back.game), 3u);
        back.restore("*riftwii*\tgcvolume\t12\n");
        EXPECT_EQ(back.game.gc_volume, std::string("off"));
        EXPECT_EQ(riftwii::gc_volume_boost_db(back.game), 0u);
        gc.game.gc_volume = "off";

        // GameCube LAN play mode and host address: off writes nothing,
        // modes and validated host address round-trip, invalid values fall back.
        EXPECT_EQ(gc.game.gc_lan, std::string("off"));
        EXPECT_TRUE(gc.game.gc_lan_host.empty());
        EXPECT_TRUE(gc.save().find("\tgclan\t") == std::string::npos);
        for (const char* mode : {"lan", "host", "join"}) {
            gc.game.gc_lan = mode;
            back.restore(gc.save());
            EXPECT_EQ(back.game.gc_lan, std::string(mode));
        }
        gc.game.gc_lan_host = "play.example.net:53781";
        back.restore(gc.save());
        EXPECT_EQ(back.game.gc_lan, std::string("join"));
        EXPECT_EQ(back.game.gc_lan_host, std::string("play.example.net:53781"));
        gc.game.gc_lan = "off";
        riftwii::LaunchModel off_lan;
        off_lan.restore(gc.save());
        EXPECT_EQ(off_lan.game.gc_lan, std::string("off"));
        EXPECT_EQ(off_lan.game.gc_lan_host, std::string("play.example.net:53781"));
        riftwii::LaunchModel bad_lan;
        bad_lan.game.gc_lan = "host";
        bad_lan.game.gc_lan_host = "old.example.net";
        bad_lan.restore("*riftwii*\tgclan\tbadmode\n*riftwii*\tgclanhost\thttp://bad/host\n");
        EXPECT_EQ(bad_lan.game.gc_lan, std::string("off"));
        EXPECT_TRUE(bad_lan.game.gc_lan_host.empty());
        gc.game.gc_lan_host.clear();
        // A host's room is unlisted unless asked: nothing is written for
        // that, "on" round-trips, and anything else reads as unlisted.
        EXPECT_EQ(gc.game.gc_lan_public, std::string("off"));
        EXPECT_TRUE(gc.save().find("gclanpublic") == std::string::npos);
        gc.game.gc_lan_public = "on";
        gc.game.gc_lan = "host";
        back.game.gc_lan_public = "off";
        back.restore(gc.save());
        EXPECT_EQ(back.game.gc_lan_public, std::string("on"));
        back.restore("*riftwii*\tgclanpublic\tmaybe\n");
        EXPECT_EQ(back.game.gc_lan_public, std::string("off"));
        // Public is saved only while hosting: another LAN mode keeps nothing.
        gc.game.gc_lan = "join";
        EXPECT_TRUE(gc.save().find("gclanpublic") == std::string::npos);
        gc.game.gc_lan = "off";
        gc.game.gc_lan_public = "off";
        {
            riftwii::GameSettings w;
            riftwii::GcConsoleSettings settings;
            EXPECT_EQ(riftwii::gc_picture_width(w, settings), std::string("game"));
            settings.video_width = "720";
            EXPECT_EQ(riftwii::gc_picture_width(w, settings), std::string("720"));
            w.gc_width = "game";
            EXPECT_EQ(riftwii::gc_picture_width(w, settings), std::string("game"));
            w.gc_width = "framebuffer";
            EXPECT_EQ(riftwii::gc_picture_width(w, settings), std::string("framebuffer"));
            w.gc_width = "global";
            settings.video_width = "huge";
            EXPECT_EQ(riftwii::gc_picture_width(w, settings), std::string("game"));
        }

        // Global follows Settings' aspect, not the Wii's TV;
        // never for a game on the gc_widescreen_off list (Sunshine); the
        // Wii's 480p setting, never for a PAL game; Settings' language,
        // its "console" the Wii's (CONF_LANG_GERMAN is 2).
        riftwii::GameSettings g;
        riftwii::GcConsoleSettings console;
        EXPECT_FALSE(riftwii::gc_widescreen_on(g, "GLMP01", console));
        console.wii_widescreen = true;
        EXPECT_FALSE(riftwii::gc_widescreen_on(g, "GLMP01", console));
        EXPECT_FALSE(riftwii::gc_widescreen_on(g, "GMSE01", console));
        console.aspect = "16:9";
        EXPECT_FALSE(riftwii::gc_widescreen_on(g, "GMSE01", console));
        console.aspect = "4:3";
        EXPECT_FALSE(riftwii::gc_widescreen_on(g, "GLMP01", console));
        console.aspect = "16:9";
        console.wii_widescreen = false;
        EXPECT_TRUE(riftwii::gc_widescreen_on(g, "GLMP01", console));
        g.gc_widescreen = "game";
        EXPECT_FALSE(riftwii::gc_widescreen_on(g, "GLMP01", console));
        g.gc_widescreen = "16:9";
        console.aspect = "4:3";
        EXPECT_TRUE(riftwii::gc_widescreen_on(g, "GLMP01", console));
        EXPECT_FALSE(riftwii::gc_widescreen_on(g, "GMSE04", console));

        // The shape on a Wii U: 4:3 on Default, the whole screen for a
        // widened game or Settings' 16:9, the console's own setting for
        // "game". A game on the off list goes by Settings alone.
        {
            using riftwii::TvShape;
            riftwii::GameSettings t;
            riftwii::GcConsoleSettings c;
            EXPECT_TRUE(riftwii::gc_tv_shape(t, "GLMP01", c) == TvShape::FourThree);
            EXPECT_TRUE(riftwii::gc_tv_shape(t, "GMSE01", c) == TvShape::FourThree);
            c.aspect = "4:3";
            EXPECT_TRUE(riftwii::gc_tv_shape(t, "GLMP01", c) == TvShape::FourThree);
            c.aspect = "16:9";
            EXPECT_TRUE(riftwii::gc_tv_shape(t, "GLMP01", c) == TvShape::Wide);
            EXPECT_TRUE(riftwii::gc_tv_shape(t, "GMSE01", c) == TvShape::Wide);
            t.gc_widescreen = "game";
            EXPECT_TRUE(riftwii::gc_tv_shape(t, "GLMP01", c) == TvShape::Console);
            EXPECT_TRUE(riftwii::gc_tv_shape(t, "GMSE01", c) == TvShape::Wide);
            c.aspect = "game";
            t.gc_widescreen = "16:9";
            EXPECT_TRUE(riftwii::gc_tv_shape(t, "GLMP01", c) == TvShape::Wide);
            EXPECT_TRUE(riftwii::gc_tv_shape(t, "GMSE01", c) == TvShape::FourThree);
            // A Wii game: its Aspect ratio, and with none, nothing changes.
            EXPECT_TRUE(riftwii::wii_tv_shape(-1) == TvShape::Console);
            EXPECT_TRUE(riftwii::wii_tv_shape(0) == TvShape::FourThree);
            EXPECT_TRUE(riftwii::wii_tv_shape(1) == TvShape::Wide);
            // Default: a Virtual Console game on a Wii U is 4:3 whatever
            // Settings says; on a Wii, and for any other game, Settings'.
            EXPECT_TRUE(riftwii::default_aspect("game", true, true) == "4:3");
            EXPECT_TRUE(riftwii::default_aspect("16:9", true, true) == "4:3");
            EXPECT_TRUE(riftwii::default_aspect("game", true, false) == "game");
            EXPECT_TRUE(riftwii::default_aspect("game", false, true) == "game");
            EXPECT_TRUE(riftwii::default_aspect("16:9", false, true) == "16:9");
        }

        // Default: the Wii's 480p setting and a component cable seen, both;
        // never a PAL game, never "game".
        EXPECT_FALSE(riftwii::gc_progressive_on(g, "GMSE01", console));
        console.wii_progressive = true;
        EXPECT_FALSE(riftwii::gc_progressive_on(g, "GMSE01", console));  // the setting alone
        console.component_cable = true;
        EXPECT_TRUE(riftwii::gc_progressive_on(g, "GMSE01", console));
        EXPECT_FALSE(riftwii::gc_progressive_on(g, "GLMP01", console));
        console.wii_progressive = false;
        EXPECT_FALSE(riftwii::gc_progressive_on(g, "GMSE01", console));  // the cable alone
        console.wii_progressive = true;
        g.gc_progressive = "game";
        EXPECT_FALSE(riftwii::gc_progressive_on(g, "GMSE01", console));
        console.component_cable = false;
        g.gc_progressive = "480p";
        console.wii_progressive = false;
        EXPECT_TRUE(riftwii::gc_progressive_on(g, "GMSJ01", console));
        EXPECT_FALSE(riftwii::gc_progressive_on(g, "GLMP01", console));

        // 240p: picked for the game, or Default with Settings' Video
        // mode on 240p, which wins over the Wii's 480p; never a PAL game,
        // never with 480p or the game's own picked.
        {
            riftwii::GameSettings line;
            riftwii::GcConsoleSettings crt;
            EXPECT_FALSE(riftwii::gc_line240_on(line, "GMSE01", crt));
            crt.video_mode = "240p";
            EXPECT_TRUE(riftwii::gc_line240_on(line, "GMSE01", crt));
            EXPECT_FALSE(riftwii::gc_line240_on(line, "GLMP01", crt));
            crt.wii_progressive = true;
            crt.component_cable = true;
            EXPECT_FALSE(riftwii::gc_progressive_on(line, "GMSE01", crt));
            EXPECT_TRUE(riftwii::gc_line240_on(line, "GMSE01", crt));
            line.gc_progressive = "480p";
            EXPECT_TRUE(riftwii::gc_progressive_on(line, "GMSE01", crt));
            EXPECT_FALSE(riftwii::gc_line240_on(line, "GMSE01", crt));
            line.gc_progressive = "game";
            EXPECT_FALSE(riftwii::gc_line240_on(line, "GMSE01", crt));
            line.gc_progressive = "240p";
            crt.video_mode = "game";
            EXPECT_TRUE(riftwii::gc_line240_on(line, "GMSE01", crt));
            EXPECT_FALSE(riftwii::gc_progressive_on(line, "GMSE01", crt));
            EXPECT_FALSE(riftwii::gc_line240_on(line, "GLMP01", crt));
        }
        {
            // The colour signal: a US game goes out in PAL 60 when Video
            // mode asks for PAL (a tester's PAL TV turned it red as NTSC).
            using riftwii::GcTvSignal;
            riftwii::GameSettings tv;
            riftwii::GcConsoleSettings set;
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Ntsc);
            set.video_mode = "pal60";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Pal60);
            set.video_mode = "pal50";  // a 60 Hz game can't go to 50 Hz: PAL 60, the nearest
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Pal60);
            set.video_mode = "system";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Ntsc);
            set.wii_video = "pal60";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Pal60);
            set.wii_video = "mpal";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Ntsc);
            // The game's own choice wins over Settings'.
            set.video_mode = "pal60";
            tv.video_mode = "ntsc";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Ntsc);
            tv.video_mode = "global";
            // 480p is an NTSC picture; 240p keeps PAL 60's colours (an RGB
            // SCART cable shows NTSC red), and stays NTSC when nothing
            // asks for PAL.
            tv.gc_progressive = "480p";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Ntsc);
            tv.gc_progressive = "240p";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Pal60);
            set.video_mode = "system";
            set.wii_video = "ntsc";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Ntsc);
            // Settings' Video mode 240p follows the Wii's TV setting, as a
            // Wii game's does: PAL 60 on a Wii set to PAL (60 or 50 Hz),
            // NTSC on one set to NTSC.
            tv.gc_progressive = "global";
            set.video_mode = "240p";
            set.wii_video = "pal60";
            EXPECT_TRUE(riftwii::gc_line240_on(tv, "GMSE01", set));
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Pal60);
            set.wii_video = "pal50";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Pal60);
            set.wii_video = "ntsc";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Ntsc);
            // The game's own Picture lines 240p, Video mode left to the
            // game: the Wii's TV setting too.
            tv.gc_progressive = "240p";
            set.video_mode = "game";
            set.wii_video = "pal60";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Pal60);
            // A picked signal still wins over it.
            tv.video_mode = "ntsc";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GMSE01", set) == GcTvSignal::Ntsc);
            tv.video_mode = "global";
            tv.gc_progressive = "global";
            // A European game never gets 240p, so its signal doesn't
            // follow it: at 60 Hz it stays PAL 60 on a Wii set to NTSC.
            set.video_mode = "240p";
            set.wii_video = "ntsc";
            tv.gc_speed = "60";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GLMP01", set) == GcTvSignal::Pal60);
            tv.gc_speed = "50";
            // A European game: PAL 50 at 50 Hz whatever is asked; at 60 Hz,
            // PAL 60, or NTSC when asked.
            set.video_mode = "ntsc";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GLMP01", set) == GcTvSignal::Pal50);
            tv.gc_speed = "60";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GLMP01", set) == GcTvSignal::Ntsc);
            set.video_mode = "game";
            EXPECT_TRUE(riftwii::gc_tv_signal(tv, "GLMP01", set) == GcTvSignal::Pal60);
            EXPECT_EQ(std::string(riftwii::gc_tv_signal_name(GcTvSignal::Pal60)), std::string("PAL 60 Hz"));
        }
        // A European game at Smoother (60 Hz) takes EURGB60 interlaced, which
        // gc_video_pick never makes progressive, so 480p is never asked of it.
        g.gc_speed = "60";
        EXPECT_FALSE(riftwii::gc_progressive_on(g, "GLMP01", console));
        g.gc_speed = "50";

        console.wii_language = 2;
        EXPECT_EQ(riftwii::gc_language_number(g, console), 1);
        console.wii_language = 0;  // Japanese: the console's GameCube setting
        EXPECT_EQ(riftwii::gc_language_number(g, console), -1);
        console.game_language = "fr";
        EXPECT_EQ(riftwii::gc_language_number(g, console), 2);
        console.game_language = "ko";
        EXPECT_EQ(riftwii::gc_language_number(g, console), -1);
        g.gc_language = "dutch";
        EXPECT_EQ(riftwii::gc_language_number(g, console), 5);
        g.gc_language = "game";
        console.game_language = "en";
        EXPECT_EQ(riftwii::gc_language_number(g, console), -1);
        // The SRAM's numbers: English 0 to Dutch 5.
        EXPECT_EQ(riftwii::gc_sram_language("english"), 0);
        EXPECT_EQ(riftwii::gc_sram_language("french"), 2);
        EXPECT_EQ(riftwii::gc_sram_language("dutch"), 5);
        EXPECT_EQ(riftwii::gc_sram_language("game"), -1);
        EXPECT_TRUE(riftwii::gc_pal_game("GLMP01"));
        EXPECT_TRUE(riftwii::gc_pal_game("GZLD01"));
        EXPECT_FALSE(riftwii::gc_pal_game("GMSE01"));
        EXPECT_FALSE(riftwii::gc_pal_game("GMSJ01"));
        EXPECT_FALSE(riftwii::gc_pal_game("GM"));
    }
    prefs.restore("*riftwii*\taspect\t21:9\n");
    EXPECT_EQ(prefs.game.aspect, std::string("global"));  // unknown: Settings' choice
    // "Game's own" picked on the page is kept, over Settings' choice.
    prefs.restore("*riftwii*\taspect\tgame\n");
    EXPECT_EQ(prefs.game.aspect, std::string("game"));
    EXPECT_TRUE(prefs.save().find("*riftwii*\taspect\tgame\n") != std::string::npos);
    // A model reused for another game starts from the defaults: game A's
    // cheats and settings do not join game B's.
    riftwii::LaunchModel reused;
    reused.restore("*riftwii*\tsaves\tfresh\n*riftwii*\tcheats\ton\n*riftwii*\tcheat\tA's cheat\n"
                   "*riftwii*\tserver\twiimmfi\n*riftwii*\tcios\t249\n");
    reused.forget_game_choices();
    reused.restore("*riftwii*\tcheat\tB's cheat\n");
    EXPECT_EQ(reused.save_mode, std::string("global"));
    EXPECT_FALSE(reused.game.cheats);
    EXPECT_EQ(reused.game.cheat_names.size(), static_cast<std::size_t>(1));
    EXPECT_EQ(reused.game.cheat_names.count("B's cheat"), static_cast<std::size_t>(1));
    EXPECT_EQ(reused.game.server, std::string("global"));
    EXPECT_EQ(reused.game.cios, std::string("global"));
    // Old choice files without the settings line follow Settings.
    riftwii::LaunchModel legacy;
    legacy.add("a.xml", "sd:/riivolution/a.xml", kModA, &disc);
    legacy.restore("a.xml\ton\n");
    EXPECT_EQ(legacy.save_mode, std::string("global"));

    // Override resolution: XML wins, then mode, then nothing.
    riftwii::SaveOverride o = riftwii::resolve_save_override("separate", "sd:/riftwii/sg", "RMCE01");
    EXPECT_TRUE(o.dir.empty());
    o = riftwii::resolve_save_override("separate", "", "RMCE01");
    EXPECT_EQ(o.dir, std::string("sd:/riftwii/saves/RMCE01/clone"));
    EXPECT_TRUE(o.clone);
    EXPECT_FALSE(o.note.empty());
    o = riftwii::resolve_save_override("fresh", "", "RMCE01");
    EXPECT_EQ(o.dir, std::string("sd:/riftwii/saves/RMCE01/fresh"));
    EXPECT_FALSE(o.clone);

    // A plain boot still needs the resident path whenever the per-game save
    // mode supplies a directory; the Wii menu routes this case through
    // preflight/RunLaunch rather than the no-op plain-boot path.
    EXPECT_TRUE(riftwii::LaunchModel{}.selections().empty());
    EXPECT_FALSE(riftwii::needs_launch_pipeline(false, "nand"));
    EXPECT_TRUE(riftwii::needs_launch_pipeline(false, "separate"));
    EXPECT_TRUE(riftwii::needs_launch_pipeline(false, "fresh"));
    EXPECT_TRUE(riftwii::needs_launch_pipeline(true, "nand"));
    o = riftwii::resolve_save_override("nand", "", "RMCE01");
    EXPECT_TRUE(o.dir.empty());
    o = riftwii::resolve_save_override("bogus", "", "RMCE01");
    EXPECT_TRUE(o.dir.empty());
    o = riftwii::resolve_save_override("separate", "", "");
    EXPECT_TRUE(o.dir.empty());
}

// A pack with its own <savegame> owns the saves while the choice that
// turns it on is picked; turning the pack or the choice off hands the
// setting back.
static void test_pack_saves() {
    static const char* kModSaves =
        "<wiidisc version=\"1\"><id game=\"RMCE\"/>"
        "<options><section name=\"S\">"
        "<option name=\"Play\" default=\"0\"><choice name=\"On\"><patch id=\"main\"/></choice></option>"
        "<option name=\"Extra\" default=\"0\"><choice name=\"On\"><patch id=\"extra\"/></choice></option>"
        "</section></options>"
        "<patch id=\"main\"><file disc=\"/a.bin\" external=\"a.bin\"/><savegame external=\"SaveGame\" clone=\"false\"/></patch>"
        "<patch id=\"extra\"><file disc=\"/b.bin\" external=\"b.bin\"/></patch>"
        "</wiidisc>";
    riftwii::DiscIdentity disc{"RMCE01", 0, 0};
    riftwii::LaunchModel model;
    model.add("a.xml", "sd:/riivolution/a.xml", kModA, &disc);
    model.add("saves.xml", "sd:/riivolution/saves.xml", kModSaves, &disc);
    EXPECT_EQ(model.pack_save_owner(), std::string(""));
    EXPECT_TRUE(model.set_enabled(0, true));
    EXPECT_EQ(model.pack_save_owner(), std::string(""));  // a pack without <savegame>
    EXPECT_TRUE(model.set_enabled(1, true));
    EXPECT_EQ(model.pack_save_owner(), std::string(""));  // on, but nothing chosen yet
    EXPECT_TRUE(model.cycle(1, 1, +1));
    EXPECT_EQ(model.pack_save_owner(), std::string(""));  // only the choice without one
    EXPECT_TRUE(model.cycle(1, 0, +1));
    EXPECT_EQ(model.pack_save_owner(), std::string("saves.xml"));
    model.save_mode = "fresh";  // kept for when the pack lets go
    EXPECT_TRUE(model.set_enabled(1, false));
    EXPECT_EQ(model.pack_save_owner(), std::string(""));
    EXPECT_EQ(model.save_mode, std::string("fresh"));
}

static void expect(bool ok, const char* what) {
    if (!ok) {
        std::cerr << "FAILED: " << what << std::endl;
        g_failures++;
    }
}

// The same mod on both drives must have one active copy and one set of choices.
static void test_mod_drive_copies() {
    const char* xml = R"(<wiidisc version="1"><options><section name="Screen">
        <option name="Picture" id="view"><choice name="A"><patch id="x"/></choice>
        <choice name="B"><patch id="x"/></choice><choice name="C"><patch id="x"/></choice></option>
        </section></options><patch id="x"/></wiidisc>)";
    riftwii::LaunchModel copies;
    copies.add("screen.xml", "sd:/riivolution/screen.xml", xml, nullptr);
    copies.add("screen.xml @ USB", "usb:/Riivolution/Screen.XML", xml, nullptr);
    EXPECT_EQ(copies.packages.size(), 2u);
    for (std::size_t drive : {0u, 1u}) {
        auto model = copies;
        EXPECT_TRUE(model.set_enabled(drive, true));
        EXPECT_EQ(model.merge_group(drive, 0).size(), 1u);
        for (int direction : {1, -1}) {
            for (int step = 0; step < 4; ++step) {
                EXPECT_TRUE(model.cycle(drive, 0, direction));
                EXPECT_TRUE(model.option_shown(drive, 0));
                EXPECT_FALSE(model.packages[1 - drive].enabled);
                EXPECT_EQ(model.selections().size(), 1u);
            }
            EXPECT_EQ(model.choice_name(drive, 0), "Off");
        }
        EXPECT_TRUE(model.cycle(drive, 0, 1));
        EXPECT_TRUE(model.set_enabled(1 - drive, true));
        EXPECT_FALSE(model.packages[drive].enabled);
        EXPECT_TRUE(model.cycle(1 - drive, 0, -1));
        auto reopened = copies;
        reopened.restore(model.save());
        EXPECT_FALSE(reopened.packages[drive].enabled);
        EXPECT_TRUE(reopened.packages[1 - drive].enabled);
        EXPECT_EQ(reopened.choice_name(1 - drive, 0), "C");
        EXPECT_TRUE(reopened.set_enabled(drive, true));
        EXPECT_FALSE(reopened.packages[1 - drive].enabled);
        EXPECT_EQ(reopened.choice_name(drive, 0), "A");
    }

    // The old merged list left both switches on, but only USB held a choice.
    auto restored = copies;
    restored.restore("screen.xml\ton\nscreen.xml\tScreen/Picture\t\n"
                     "screen.xml @ USB\ton\nscreen.xml @ USB\tScreen/Picture\tB\n");
    EXPECT_FALSE(restored.packages[0].enabled);
    EXPECT_TRUE(restored.packages[1].enabled && restored.option_shown(1, 0));
    EXPECT_EQ(restored.choice_name(1, 0), "B");
    restored.restore("screen.xml @ USB\ton\nscreen.xml @ USB\tScreen/Picture\tA\n"
                     "screen.xml\ton\nscreen.xml\tScreen/Picture\tC\n");
    EXPECT_FALSE(restored.packages[0].enabled);
    EXPECT_TRUE(restored.packages[1].enabled);

    // A different pack can deliberately extend the same option. It should
    // offer its choices once, with the selected drive still in control.
    auto shared = copies;
    shared.add("extra.xml", "sd:/riivolution/extra.xml", xml, nullptr);
    EXPECT_TRUE(shared.set_enabled(1, true));
    EXPECT_EQ(shared.merge_group(2, 0).size(), 2u);
    EXPECT_TRUE(shared.cycle(1, 0, -1));
    EXPECT_TRUE(shared.packages[1].enabled && shared.packages[2].enabled);
    EXPECT_FALSE(shared.packages[0].enabled);
    EXPECT_TRUE(shared.cycle(1, 0, 1));
    EXPECT_TRUE(shared.cycle(1, 0, 1));
    EXPECT_EQ(shared.packages[1].package.options[0].selected, 1u);
    EXPECT_EQ(shared.selections().size(), 2u);

    // The copy on the other drive must not bring A back after the player
    // picks B from another pack that extends the same option.
    for (std::size_t drive : {0u, 1u}) {
        auto switched = copies;
        switched.add("extra.xml", "sd:/riivolution/extra.xml", xml, nullptr);
        EXPECT_TRUE(switched.set_enabled(drive, true));
        EXPECT_TRUE(switched.cycle(drive, 0, 1));
        EXPECT_EQ(switched.choice_name(drive, 0), "A");
        EXPECT_TRUE(switched.set_enabled(1 - drive, true));
        EXPECT_TRUE(switched.cycle(1 - drive, 0, -1));  // extra.xml, C
        EXPECT_TRUE(switched.cycle(1 - drive, 0, -1));  // extra.xml, B
        EXPECT_TRUE(switched.set_enabled(drive, true));
        EXPECT_FALSE(switched.packages[1 - drive].enabled);
        EXPECT_EQ(switched.choice_name(drive, 0), "B");
        EXPECT_EQ(switched.packages[drive].package.options[0].selected, 0u);
        EXPECT_EQ(switched.packages[2].package.options[0].selected, 2u);
    }

    // Enabling a single-choice copy normally selects its only choice.
    // That convenience must not select it over another pack's explicit B.
    auto simple = copies;
    for (auto& copy : simple.packages) copy.package.options[0].choices.resize(1);
    simple.add("extra.xml", "sd:/riivolution/extra.xml", xml, nullptr);
    auto reopened = simple;
    EXPECT_TRUE(simple.set_enabled(0, true));
    EXPECT_TRUE(simple.set_enabled(1, true));
    EXPECT_TRUE(simple.cycle(1, 0, 1));
    EXPECT_TRUE(simple.cycle(1, 0, 1));
    EXPECT_TRUE(simple.set_enabled(0, true));
    EXPECT_EQ(simple.choice_name(0, 0), "B");
    EXPECT_EQ(simple.packages[0].package.options[0].selected, 0u);
    reopened.restore(simple.save());
    EXPECT_EQ(reopened.choice_name(0, 0), "B");

    riftwii::LaunchModel paths;
    paths.add("alt @ USB", "usb:/apps/riivolution/screen.xml", xml, nullptr);
    paths.add("different", "sd:/riivolution/screen.xml", xml, nullptr);
    paths.add("remote", "sd:/riftwii/riifs/server/riivolution/screen.xml", xml, nullptr);
    paths.add("alt", "sd:/apps/riivolution/screen.xml", xml, nullptr);
    EXPECT_TRUE(paths.packages[2].local_mod_path() == nullptr);
    for (std::size_t i = 0; i < paths.packages.size(); ++i) EXPECT_TRUE(paths.set_enabled(i, true));
    EXPECT_FALSE(paths.packages[0].enabled);
    EXPECT_TRUE(paths.packages[1].enabled && paths.packages[2].enabled && paths.packages[3].enabled);
}

// Options with the same id and section in two different packs are one option.
static void test_merged_options() {
    const char* a = R"(<wiidisc version="1"><id game="RMC"/><options>
        <section name="Tracks"><option id="cup" name="Cup"><choice name="Mushroom"><patch id="m"/></choice></option>
        <option name="Other"><choice name="Yes"><patch id="m"/></choice></option></section>
        </options><patch id="m"/></wiidisc>)";
    const char* b = R"(<wiidisc version="1"><id game="RMC"/><options>
        <section name="Tracks"><option id="cup" name="Cup"><choice name="Flower"><patch id="f"/></choice>
        <choice name="Star"><patch id="f"/></choice></option></section>
        </options><patch id="f"/></wiidisc>)";
    const char* c = R"(<wiidisc version="1"><id game="RMC"/><options>
        <section name="Other section"><option id="cup" name="Cup"><choice name="Leaf"><patch id="l"/></choice></option></section>
        </options><patch id="l"/></wiidisc>)";
    riftwii::DiscIdentity disc;
    disc.id = "RMCE01";
    riftwii::LaunchModel model;
    model.add("a.xml", "sd:/riivolution/a.xml", a, &disc);
    model.add("b.xml", "sd:/riivolution/b.xml", b, &disc);
    model.add("c.xml", "sd:/riivolution/c.xml", c, &disc);
    expect(model.packages.size() == 3 && model.packages[0].valid && model.packages[1].valid && model.packages[2].valid,
           "three packs parse");
    expect(model.merge_group(0, 0).size() == 2, "same id and section merge across packs");
    expect(model.merge_group(0, 1).size() == 1, "an option without an id stays alone");
    expect(model.merge_group(2, 0).size() == 1, "a different section does not merge");

    model.set_enabled(0, true);
    expect(model.option_shown(0, 0) && !model.option_shown(1, 0), "the first enabled pack shows the merged option");
    expect(model.cycle(0, 0, +1) && model.choice_name(0, 0) == "Mushroom", "merged: first choice from pack a");
    expect(model.cycle(0, 0, +1) && model.choice_name(0, 0) == "Flower", "merged: then pack b's choices");
    expect(model.packages[1].enabled, "choosing pack b's choice turns pack b on");
    expect(model.packages[0].package.options[0].selected == 0 && model.packages[1].package.options[0].selected == 1,
           "only one pack holds the merged choice");
    expect(model.cycle(0, 0, +1) && model.choice_name(0, 0) == "Star", "merged: pack b's second choice");
    expect(model.cycle(0, 0, +1) && model.choice_name(0, 0) == "Off", "merged: wraps to off");
    expect(model.cycle(0, 0, -1) && model.choice_name(1, 0) == "Star", "merged: steps back from off to the last choice");

    const std::vector<riftwii::PackageChoices> sel = model.selections();
    expect(sel.size() == 2, "both packs compile");
    bool b_star = false, a_cup_off = false;
    for (const riftwii::PackageChoices& s : sel)
        for (const auto& kv : s.choices) {
            if (s.xml_sd_path == "sd:/riivolution/b.xml" && kv.first == "Tracks/Cup" && kv.second == "Star") b_star = true;
            if (s.xml_sd_path == "sd:/riivolution/a.xml" && kv.first == "Tracks/Cup" && kv.second.empty()) a_cup_off = true;
        }
    expect(b_star && a_cup_off, "the choice compiles in its own pack; the other copy is off");

    // Pack b leaves the scan holding the shared pick; pack a's is picked
    // instead. When b comes back, only the newer pick (a's) is kept.
    const std::string with_b = model.save();
    riftwii::LaunchModel a_only;
    a_only.add("a.xml", "sd:/riivolution/a.xml", a, &disc);
    a_only.restore(with_b);
    a_only.set_enabled(0, true);
    expect(a_only.cycle(0, 0, +1) && a_only.choice_name(0, 0) == "Mushroom", "pack a's own pick while b is gone");
    const std::string without_b = a_only.save(with_b);
    riftwii::LaunchModel back;
    back.add("a.xml", "sd:/riivolution/a.xml", a, &disc);
    back.add("b.xml", "sd:/riivolution/b.xml", b, &disc);
    back.restore(without_b);
    expect(back.packages[0].package.options[0].selected == 1 && back.packages[1].package.options[0].selected == 0,
           "a returning pack's old pick of a shared option is dropped for the newer one");

    // The same, but pack a is then turned off: b's pick, in a pack that is
    // on, is kept rather than leaving the option off.
    a_only.set_enabled(0, false);
    const std::string a_off = a_only.save(with_b);
    riftwii::LaunchModel back_on;
    back_on.add("a.xml", "sd:/riivolution/a.xml", a, &disc);
    back_on.add("b.xml", "sd:/riivolution/b.xml", b, &disc);
    back_on.restore(a_off);
    expect(!back_on.packages[0].enabled && back_on.packages[1].enabled, "pack a off, pack b on after the return");
    expect(back_on.packages[0].package.options[0].selected == 0 && back_on.choice_name(1, 0) == "Star",
           "a shared pick in a pack that is on wins over one in a pack that is off");
}

static void test_riivolution_config() {
    const riftwii::DiscIdentity disc{"RMCE01", 0, 0};
    riftwii::RiivolutionConfig config;
    EXPECT_FALSE(riftwii::parse_riivolution_config("<riivolution version=\"1\"/>", config));
    EXPECT_FALSE(riftwii::parse_riivolution_config("not xml <", config));
    EXPECT_TRUE(riftwii::parse_riivolution_config(
        "<?xml version=\"1.0\"?><riivolution version=\"2\"><option id=\"TracksPack\" default=\"2\"/>"
        "<option id=\"TracksMusic\" default=\"1\"/><option id=\"Elsewhere\" default=\"3\"/></riivolution>",
        config));
    EXPECT_EQ(config.options.size(), 3u);
    EXPECT_EQ(riftwii::riivolution_config_name("SB4E01"), std::string("SB4E"));

    // Options without an id go by section name + option name.
    riftwii::LaunchModel model;
    model.add("a.xml", "sd:/riivolution/a.xml", kModA, &disc);
    EXPECT_EQ(model.packages[0].package.options[0].config_id, std::string("TracksPack"));
    EXPECT_FALSE(model.packages[0].enabled);
    EXPECT_EQ(riftwii::apply_riivolution_config(model, config), 2u);
    EXPECT_TRUE(model.packages[0].enabled);
    EXPECT_EQ(model.packages[0].package.options[0].selected, 2u);
    EXPECT_EQ(model.packages[0].package.options[1].selected, 1u);

    // Past the last choice: left alone, as Riivolution does.
    riftwii::RiivolutionConfig far;
    far.options = {{"TracksPack", 3}, {"TracksMusic", 0}};
    EXPECT_EQ(riftwii::apply_riivolution_config(model, far), 1u);
    EXPECT_EQ(model.packages[0].package.options[0].selected, 2u);
    EXPECT_EQ(model.packages[0].package.options[1].selected, 0u);
    EXPECT_TRUE(model.packages[0].enabled);
    // Everything off: the pack goes off.
    riftwii::RiivolutionConfig off;
    off.options = {{"TracksPack", 0}};
    riftwii::apply_riivolution_config(model, off);
    EXPECT_FALSE(model.packages[0].enabled);

    // Writing back: known ids replaced in place, others kept, new ones added.
    model.set_enabled(0, true);
    model.packages[0].package.options[0].selected = 1;
    riftwii::RiivolutionConfig existing;
    existing.options = {{"Elsewhere", 3}, {"TracksPack", 2}};
    riftwii::RiivolutionConfig merged = riftwii::merge_riivolution_config(model, existing);
    EXPECT_EQ(merged.options.size(), 3u);
    if (merged.options.size() == 3) {
        EXPECT_EQ(merged.options[0].second, 3u);
        EXPECT_EQ(merged.options[1].first, std::string("TracksPack"));
        EXPECT_EQ(merged.options[1].second, 1u);
        EXPECT_EQ(merged.options[2].first, std::string("TracksMusic"));
        EXPECT_EQ(merged.options[2].second, 0u);
    }
    model.set_enabled(0, false);  // a pack that is off writes its options off
    merged = riftwii::merge_riivolution_config(model, existing);
    EXPECT_EQ(merged.options[1].second, 0u);
    riftwii::RiivolutionConfig again;
    EXPECT_TRUE(riftwii::parse_riivolution_config(riftwii::write_riivolution_config(merged), again));
    EXPECT_TRUE(again.options == merged.options);

    // An option two packs share counts its choices across them.
    riftwii::LaunchModel two;
    two.add("a.xml", "sd:/riivolution/a.xml", kModA, &disc);
    two.add("b.xml", "sd:/riivolution/b.xml", kModA, &disc);
    riftwii::RiivolutionConfig third;
    third.options = {{"TracksPack", 3}, {"TracksMusic", 0}};
    riftwii::apply_riivolution_config(two, third);
    EXPECT_EQ(two.packages[0].package.options[0].selected, 0u);
    EXPECT_EQ(two.packages[1].package.options[0].selected, 1u);
    EXPECT_FALSE(two.packages[0].enabled);
    EXPECT_TRUE(two.packages[1].enabled);
    merged = riftwii::merge_riivolution_config(two, riftwii::RiivolutionConfig{});
    EXPECT_EQ(merged.options.size(), 2u);
    if (!merged.options.empty()) EXPECT_EQ(merged.options[0].second, 3u);

    // Older imports can point two options at opposite copies. Preserve
    // the file's numbering without launching the same mod twice.
    riftwii::LaunchModel duplicates;
    duplicates.add("a.xml", "sd:/riivolution/a.xml", kModA, &disc);
    duplicates.add("a.xml @ USB", "usb:/riivolution/a.xml", kModA, &disc);
    third.options = {{"TracksPack", 3}, {"TracksMusic", 1}};
    EXPECT_EQ(riftwii::apply_riivolution_config(duplicates, third), 2u);
    EXPECT_EQ(duplicates.selections().size(), 1u);
    EXPECT_TRUE(duplicates.packages[1].enabled);
}

static void test_save_keeps_unavailable_packs() {
    const riftwii::DiscIdentity disc{"RMCE01", 0, 0};
    riftwii::LaunchModel before;
    before.add("card.xml", "sd:/riivolution/card.xml", kModSimple, &disc);
    before.add("drive.xml @ USB", "usb:/riivolution/drive.xml", kModSimple, &disc);
    EXPECT_TRUE(before.set_enabled(0, true));
    EXPECT_TRUE(before.set_enabled(1, true));
    before.game.cheats = true;
    const std::string both = before.save();

    riftwii::LaunchModel card_only;
    card_only.add("card.xml", "sd:/riivolution/card.xml", kModSimple, &disc);
    card_only.restore(both);
    EXPECT_TRUE(card_only.set_enabled(0, false));
    card_only.game.cheats = false;
    const std::string saved = card_only.save(both);
    EXPECT_EQ(card_only.save(saved), saved);
    EXPECT_TRUE(card_only.selections().empty());

    riftwii::LaunchModel reconnected;
    reconnected.add("card.xml", "sd:/riivolution/card.xml", kModSimple, &disc);
    reconnected.add("drive.xml @ USB", "usb:/riivolution/drive.xml", kModSimple, &disc);
    reconnected.restore(saved);
    EXPECT_FALSE(reconnected.packages[0].enabled);
    EXPECT_TRUE(reconnected.packages[1].enabled);
    EXPECT_EQ(reconnected.packages[1].package.options[0].selected, before.packages[1].package.options[0].selected);
    EXPECT_FALSE(reconnected.game.cheats);
}

static void test_cheat_sources() {
    riftwii::LaunchModel model;
    model.game.cheat_source = "sd:/codes/GMSE01.txt";
    model.game.cheat_names.insert("Same name");
    model.game.select_cheat_source("usb2:/txtcodes/GMSE01.txt");
    EXPECT_TRUE(model.game.cheat_names.empty());
    model.game.cheat_names.insert("USB only");
    riftwii::LaunchModel restored;
    restored.restore(model.save());
    EXPECT_EQ(restored.game.cheat_source, model.game.cheat_source);
    restored.game.select_cheat_source("sd:/codes/GMSE01.txt");
    EXPECT_TRUE(restored.game.cheat_names.count("Same name"));
    EXPECT_FALSE(restored.game.cheat_names.count("USB only"));
    restored.game.select_cheat_source("usb2:/txtcodes/GMSE01.txt");
    EXPECT_TRUE(restored.game.cheat_names.count("USB only"));
}

static void test_exclusive_pack_reenabled() {
    const riftwii::DiscIdentity disc{"RMCE01", 0, 0};
    riftwii::LaunchModel model;
    model.add("ctgp.xml", "sd:/riivolution/ctgp.xml", kModSimple, &disc);
    model.add("other.xml", "sd:/riivolution/other.xml", kModA, &disc);
    EXPECT_TRUE(model.set_enabled(0, true));
    EXPECT_TRUE(model.cycle(0, 0, 1));  // CTGP option off
    EXPECT_EQ(model.packages[0].package.options[0].selected, std::size_t(0));
    EXPECT_TRUE(model.set_enabled(1, true));
    model.game.cheats = true;
    EXPECT_TRUE(model.cycle(0, 0, 1));  // CTGP option on again
    EXPECT_TRUE(model.keep_only_package(0));
    EXPECT_TRUE(model.packages[0].enabled);
    EXPECT_FALSE(model.packages[1].enabled);
    EXPECT_FALSE(model.game.cheats);
    EXPECT_FALSE(model.keep_only_package(0));  // no further changes
    EXPECT_TRUE(model.set_enabled(0, false));
    EXPECT_TRUE(model.set_enabled(1, true));
    EXPECT_FALSE(model.keep_only_package(0));
    EXPECT_TRUE(model.packages[1].enabled);
}

// The form packs ask for (riftwii-controllers) against the game's own
// setting: the setting wins when it's on; with it Off, the first enabled
// pack that asks, with something of it chosen (CodeRabbit, fork #25).
static void test_pack_gc_controllers() {
    riftwii::DiscIdentity disc{"RMCE01", 0, 0};
    riftwii::LaunchModel model;
    model.add("n.xml", "sd:/riivolution/n.xml", kModAsksNunchuk, &disc);
    model.add("s.xml", "sd:/riivolution/s.xml", kModAsksSideways, &disc);
    EXPECT_EQ(model.pack_gc_controllers(), std::string(""));
    EXPECT_EQ(model.effective_gc_controllers(), std::string("off"));
    EXPECT_TRUE(model.set_enabled(1, true));
    EXPECT_EQ(model.effective_gc_controllers(), std::string("sideways"));
    EXPECT_TRUE(model.set_enabled(0, true));
    EXPECT_EQ(model.effective_gc_controllers(), std::string("nunchuk"));  // the first that asks
    model.packages[0].package.options[0].selected = 0;  // all its options Off: it asks nothing
    EXPECT_EQ(model.effective_gc_controllers(), std::string("sideways"));
    model.game.gc_controllers = "classic";
    EXPECT_EQ(model.effective_gc_controllers(), std::string("classic"));  // the game's setting wins
    model.game.gc_controllers = "off";
    EXPECT_TRUE(model.set_enabled(1, false));
    EXPECT_EQ(model.effective_gc_controllers(), std::string("off"));
}

// The layout file an enabled pack names (riftwii-layout, #658 step 5),
// on the device its XML came from; with or without a form of its own.
static void test_pack_gc_layout() {
    riftwii::DiscIdentity disc{"RMCE01", 0, 0};
    riftwii::LaunchModel model;
    model.add("s.xml", "sd:/riivolution/s.xml", kModAsksSideways, &disc);
    model.add("l.xml", "usb:/riivolution/l.xml",
              "<wiidisc version=\"1\" riftwii-layout=\"mk/layout.txt\"><id game=\"RMCE\"/><patch id=\"p\"/></wiidisc>",
              &disc);
    EXPECT_EQ(model.pack_gc_layout(), std::string(""));
    EXPECT_TRUE(model.set_enabled(0, true));
    EXPECT_EQ(model.pack_gc_layout(), std::string(""));  // a form, no layout
    EXPECT_TRUE(model.set_enabled(1, true));
    EXPECT_EQ(model.pack_gc_layout(), std::string("usb:/riivolution/mk/layout.txt"));
    EXPECT_EQ(model.effective_gc_controllers(), std::string("sideways"));  // the other pack's form
    EXPECT_TRUE(model.set_enabled(1, false));
    EXPECT_EQ(model.pack_gc_layout(), std::string(""));
    // An XML in a folder of its own: its layout is found beside it (CodeRabbit CLI).
    model.add("t.xml", "sd:/riivolution/truck/t.xml",
              "<wiidisc version=\"1\" riftwii-layout=\"layout.txt\"><id game=\"RMCE\"/><patch id=\"p\"/></wiidisc>",
              &disc);
    EXPECT_TRUE(model.set_enabled(2, true));
    EXPECT_EQ(model.pack_gc_layout(), std::string("sd:/riivolution/truck/layout.txt"));
    model.packages[2].package.gc_layout = "/packs/t/layout.txt";  // from the card's root
    EXPECT_EQ(model.pack_gc_layout(), std::string("sd:/packs/t/layout.txt"));
    // A network pack's root is its server's folder in the controls cache,
    // where its copy puts the layout (CodeRabbit on GitHub, 16-17 Dec): from
    // the root, beside the XML, and never climbing out of that folder.
    const auto controls_set = [](const std::string& layout) {
        std::string folder;
        riftwii::riifs::controls_set_folder(layout, folder);
        return "sd:/riftwii/riifs-controls/pc_1137" + folder + "/layout.txt";
    };
    model.packages[2].path = "sd:/riftwii/riifs/pc_1137/riivolution/t.xml";
    EXPECT_EQ(model.pack_gc_layout(), controls_set("/packs/t/layout.txt"));
    model.packages[2].package.gc_layout = "pad/layout.txt";
    EXPECT_EQ(model.pack_gc_layout(), controls_set("/riivolution/pad/layout.txt"));
    model.packages[2].package.gc_layout = "../../other_1137/layout.txt";
    EXPECT_EQ(model.pack_gc_layout(), std::string(""));
    // One the network copy can't keep (a name the card can't take) is
    // skipped, not returned (CodeRabbit on GitHub, 17 Dec).
    model.packages[2].package.gc_layout = "pad/lay:out.txt";
    std::vector<std::string> skipped_net;
    EXPECT_EQ(model.pack_gc_layout(&skipped_net), std::string(""));
    EXPECT_EQ(skipped_net.size(), 1u);
    model.packages[2].path = "sd:/riivolution/truck/t.xml";
    // Climbing up from a deeper folder: two levels up from truck/ is the card root's shared/ (review, 2 Dec).
    model.packages[2].package.gc_layout = "../../shared/layout.txt";
    EXPECT_EQ(model.pack_gc_layout(), std::string("sd:/shared/layout.txt"));
    // The same check on its own, as the mod plan's controls-only exception
    // asks it: a pack naming the card's root has no usable layout (GitHub
    // CodeRabbit on #837).
    EXPECT_EQ(riftwii::gc_layout_file("sd:/riivolution/truck/t.xml", "/"), std::string(""));
    EXPECT_EQ(riftwii::gc_layout_file("sd:/riivolution/truck/t.xml", "../../.."), std::string(""));
    EXPECT_EQ(riftwii::gc_layout_file("sd:/riivolution/truck/t.xml", "pad.txt"),
              std::string("sd:/riivolution/truck/pad.txt"));
    // One that climbs above the root is no file, and the next pack's layout is used.
    model.add("u.xml", "sd:/riivolution/u.xml",
              "<wiidisc version=\"1\" riftwii-layout=\"u/layout.txt\"><id game=\"RMCE\"/><patch id=\"p\"/></wiidisc>",
              &disc);
    EXPECT_TRUE(model.set_enabled(3, true));
    model.packages[2].package.gc_layout = "../../../../x.txt";
    EXPECT_EQ(model.pack_gc_layout(), std::string("sd:/riivolution/u/layout.txt"));
    // Nor is one that comes to the card's root itself (CodeRabbit CLI).
    model.packages[2].package.gc_layout = "../..";
    EXPECT_EQ(model.pack_gc_layout(), std::string("sd:/riivolution/u/layout.txt"));
}

// A layout per choice: a chosen patch's own riftwii-layout is used over
// the pack's, the first such patch, options in order; a choice whose patches
// name none falls back to the pack's.
static void test_choice_gc_layout() {
    riftwii::DiscIdentity disc{"SMNE01", 0, 0};
    riftwii::LaunchModel model;
    model.add("n.xml", "sd:/riivolution/n.xml",
              "<wiidisc version=\"1\" riftwii-controllers=\"sideways\" riftwii-layout=\"n/a-jumps.txt\">"
              "<id game=\"SMN\"/><options><section name=\"GameCube controls\">"
              "<option name=\"Play on\">"
              "<choice name=\"GameCube\"><patch id=\"gc\"/></choice>"
              "<choice name=\"DualSense\"><patch id=\"pics\"/><patch id=\"ds\"/></choice>"
              "</option>"
              "<option name=\"Extra\"><choice name=\"On\"><patch id=\"extra\"/></choice></option>"
              "</section></options>"
              "<patch id=\"gc\"/><patch id=\"pics\"/><patch id=\"ds\" riftwii-layout=\"n/b-jumps.txt\"/>"
              "<patch id=\"extra\" riftwii-layout=\"n/extra.txt\"/></wiidisc>",
              &disc);
    EXPECT_TRUE(model.set_enabled(0, true));
    std::vector<riftwii::Option>& options = model.packages[0].package.options;
    options[0].selected = 1;
    EXPECT_EQ(model.pack_gc_layout(), std::string("sd:/riivolution/n/a-jumps.txt"));  // the pack's
    options[0].selected = 2;
    EXPECT_EQ(model.pack_gc_layout(), std::string("sd:/riivolution/n/b-jumps.txt"));  // its second patch's
    options[1].selected = 1;
    EXPECT_EQ(model.pack_gc_layout(), std::string("sd:/riivolution/n/b-jumps.txt"));  // the first option's wins
    options[0].selected = 0;
    EXPECT_EQ(model.pack_gc_layout(), std::string("sd:/riivolution/n/extra.txt"));
    options[1].selected = 0;
    EXPECT_EQ(model.pack_gc_layout(), std::string(""));  // nothing chosen: the pack doesn't apply
    // A patch id defined twice is both definitions: the second's layout counts.
    model.add("d.xml", "sd:/riivolution/d.xml",
              "<wiidisc version=\"1\"><id game=\"SMN\"/><options><section name=\"S\">"
              "<option name=\"O\"><choice name=\"On\"><patch id=\"p\"/></choice></option></section></options>"
              "<patch id=\"p\"/><patch id=\"p\" riftwii-layout=\"d/layout.txt\"/></wiidisc>",
              &disc);
    EXPECT_TRUE(model.set_enabled(1, true));
    EXPECT_EQ(model.pack_gc_layout(), std::string("sd:/riivolution/d/layout.txt"));
}

int main() {
    test_save_keeps_unavailable_packs();
    test_cheat_sources();
    test_pack_gc_layout();
    test_choice_gc_layout();
    test_exclusive_pack_reenabled();
    test_riivolution_config();
    test_model();
    test_simple_package_activation();
    test_persistence();
    test_pack_index();
    test_merged_options();
    test_mod_drive_copies();
    test_saves();
    test_pack_title();
    test_pack_saves();
    test_packs_patch_game();
    test_pack_gc_controllers();
    if (g_failures == 0) {
        std::cout << "ALL LAUNCH TESTS PASSED" << std::endl;
        return 0;
    }
    std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
    return 1;
}
