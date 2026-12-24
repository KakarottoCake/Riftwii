// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/patch.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <map>
#include <chrono>
#include <sstream>
static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) do { if (cond) { std::cerr << "FAILED: false expected for " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)
// File-only planning, as the current runtime supports it.
static bool PlanFiles(const riftwii::Package& pkg, const riftwii::DiscIdentity& disc,
                      std::vector<riftwii::FilePatch>& out, std::string& err) {
    riftwii::Plan plan;
    if (!riftwii::plan_package(pkg, disc, riftwii::PlanOptions{}, plan, err)) return false;
    out = plan.files;
    return true;
}
// Riivolution drops what it cannot read and loads the rest; so does the
// parser now. The package parses, a warning names the dropped element, and
// no patch keeps a file/folder/memory/savegame from it.
static std::size_t ElementCount(const riftwii::Package& pkg) {
    std::size_t n = 0;
    for (const auto& kv : pkg.patches) {
        n += kv.second.files.size() + kv.second.folders.size() + kv.second.memory.size() + kv.second.savegames.size();
    }
    return n;
}
#define EXPECT_DROPPED(xml) do { \
    riftwii::Package dropped_pkg; std::string dropped_err; \
    EXPECT_TRUE(riftwii::parse_package(xml, dropped_pkg, dropped_err)); \
    EXPECT_FALSE(dropped_pkg.warnings.empty()); \
    EXPECT_EQ(ElementCount(dropped_pkg), std::size_t(0)); \
} while (0)
static std::string GoodXml() {
    return std::string("<wiidisc version=\"1\" root=\"/riivolution\">") +
        "<id game=\"RSBE\" developer=\"01\" disc=\"0\" revision=\"0\"><region type=\"E\"/></id>" +
        "<options><section name=\"Mods\">" +
        "<option name=\"Opt1\" id=\"o1\" default=\"1\">" +
        "<choice name=\"A\"><patch id=\"p1\"/><patch id=\"p2\"/></choice>" +
        "<choice name=\"B\"><patch id=\"p2\"/></choice>" +
        "</option>" +
        "<option name=\"Opt2\" default=\"0\"><choice name=\"On\"><patch id=\"p1\"/></choice></option>" +
        "</section></options>" +
        "<patch id=\"p1\" root=\"/p1root\"><file disc=\"/a.bin\" external=\"a.bin\" offset=\"16\" length=\"32\" fileoffset=\"0\" resize=\"true\" create=\"false\"/></patch>" +
        "<patch id=\"p2\"><file disc=\"/b.bin\" external=\"/abs/b.bin\" offset=\"0x10\" length=\"0x20\" fileoffset=\"4\" resize=\"no\" create=\"yes\"/></patch>" +
        "</wiidisc>";
}
static void test_successful() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package(GoodXml(), pkg, err));
    EXPECT_TRUE(err.empty());
    EXPECT_EQ(pkg.root, std::string("/riivolution"));
    EXPECT_EQ(pkg.filter.game, std::string("RSBE"));
    EXPECT_EQ(pkg.filter.developer, std::string("01"));
    EXPECT_EQ(pkg.options.size(), std::size_t(2));
    EXPECT_EQ(pkg.patches.size(), std::size_t(2));
    EXPECT_EQ(pkg.patches.at("p1").files.size(), std::size_t(1));
    EXPECT_EQ(pkg.patches.at("p2").files[0].offset, std::uint64_t(16));
    riftwii::DiscIdentity disc{"RSBE01", 0, 0};
    std::vector<riftwii::FilePatch> out;
    EXPECT_TRUE(PlanFiles(pkg, disc, out, err));
    EXPECT_TRUE(err.empty());
    EXPECT_EQ(out.size(), std::size_t(2));
    if (out.size() == 2) {
        EXPECT_EQ(out[0].disc, std::string("/a.bin"));
        EXPECT_EQ(out[0].external, std::string("/p1root/a.bin"));
        EXPECT_EQ(out[1].disc, std::string("/b.bin"));
        EXPECT_EQ(out[1].external, std::string("/abs/b.bin"));
    }
}
static void test_hex_overflow() {
    riftwii::Package pkg;
    std::string err;
    std::string xml = "<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a.bin\" external=\"a.bin\" offset=\"0x10\" length=\"20\"/></patch></wiidisc>";
    EXPECT_TRUE(riftwii::parse_package(xml, pkg, err));
    std::string bad = "<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a.bin\" external=\"a.bin\" offset=\"18446744073709551616\"/></patch></wiidisc>";
    EXPECT_DROPPED(bad);
    std::string bad2 = "<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a.bin\" external=\"a.bin\" offset=\"0xFFFFFFFFFFFFFFFFFF\"/></patch></wiidisc>";
    EXPECT_DROPPED(bad2);
    std::string bad3 = "<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a.bin\" external=\"a.bin\" offset=\"-1\"/></patch></wiidisc>";
    EXPECT_DROPPED(bad3);
    std::string okBool = "<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a.bin\" external=\"a.bin\" resize=\"1\" create=\"0\"/></patch></wiidisc>";
    EXPECT_TRUE(riftwii::parse_package(okBool, pkg, err));
    // Riivolution reads only yes and true (any case) as yes.
    EXPECT_EQ(pkg.patches.at("p").files[0].resize, false);
    EXPECT_EQ(pkg.patches.at("p").files[0].create, false);
    EXPECT_EQ(pkg.warnings.size(), std::size_t(2));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a.bin\" external=\"a.bin\" resize=\"NO\" create=\"True\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.patches.at("p").files[0].resize, false);
    EXPECT_EQ(pkg.patches.at("p").files[0].create, true);
    EXPECT_TRUE(pkg.warnings.empty());
    std::string badBool = "<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a.bin\" external=\"a.bin\" resize=\"maybe\"/></patch></wiidisc>";
    EXPECT_TRUE(riftwii::parse_package(badBool, pkg, err));
    EXPECT_EQ(pkg.patches.at("p").files.size(), std::size_t(1));
    EXPECT_EQ(pkg.patches.at("p").files[0].resize, false);
    EXPECT_EQ(pkg.warnings.size(), std::size_t(1));
}
static void test_unsupported() {
    riftwii::Package pkg;
    std::string err;
    // Unknown elements and attributes are ignored with a warning, never fatal.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><params/></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.warnings.size(), std::size_t(1));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><macros/></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.warnings.size(), std::size_t(1));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\" foo=\"bar\"><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.warnings.size(), std::size_t(1));
    if (!pkg.warnings.empty()) EXPECT_EQ(pkg.warnings[0], std::string("wiidisc: ignoring unknown attribute 'foo'"));
    // Known elements with malformed content are dropped with a warning.
    EXPECT_DROPPED("<wiidisc version=\"1\"><patch id=\"p\"><memory address=\"0\"/></patch></wiidisc>");
    EXPECT_DROPPED("<wiidisc version=\"1\"><patch id=\"p\"><savegame/></patch></wiidisc>");
    EXPECT_DROPPED("<wiidisc version=\"1\"><patch id=\"p\"><folder disc=\"/y\"/></patch></wiidisc>");
    // Documented patch kinds parse into the model.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"><folder external=\"x\" disc=\"/y\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.patches.at("p").folders.size(), std::size_t(1));
    EXPECT_TRUE(pkg.warnings.empty());
}
// Warnings and errors quote the pack's text: always one printable line.
static void test_quoted_text_is_printable() {
    const auto printable = [](const std::string& text) {
        for (unsigned char c : text) {
            if (c < 0x20 || c == 0x7F) return false;
        }
        return true;
    };
    // Raw 0x1B is no XML character, but the parser takes "&#27;".
    const std::string odd = "a&#27;[3Ab&#10;c&#127;";
    const std::string xml =
        "<wiidisc version=\"1\" shiftfiles=\"" + odd + "\" riftwii-layout=\"" + odd + "\" riftwii-controllers=\"" + odd +
        "\"><id game=\"RSBE01\"><region type=\"" + odd + "\"/></id><network protocol=\"" + odd +
        "\"/><options><section name=\"S\"><option name=\"" + odd + "\" default=\"" + odd +
        "\"><choice name=\"" + odd + "\"><patch id=\"" + odd + "\"/></choice></option></section></options>"
        "<patch id=\"p" + odd + "\" riftwii-layout=\"" + odd + "\"><file disc=\"/x\" external=\"y\" resize=\"" + odd +
        "\"/><memory offset=\"" + odd + "\" value=\"00\"/></patch></wiidisc>";
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package(xml, pkg, err));
    EXPECT_TRUE(pkg.warnings.size() >= 9);
    bool layout = false;
    for (const std::string& warning : pkg.warnings) {
        EXPECT_TRUE(printable(warning));
        layout = layout || warning == "wiidisc: ignoring riftwii-layout 'a?[3Ab c?' (not a path)";
    }
    EXPECT_TRUE(layout);
    EXPECT_FALSE(riftwii::parse_package("<wiidisc version=\"" + odd + "\"/>", pkg, err));
    EXPECT_EQ(err, std::string("unsupported wiidisc version 'a?[3Ab c?'"));
}
static void test_duplicates() {
    riftwii::Package pkg;
    std::string err;
    // A repeated attribute: the first is used, with a warning.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"a\" id=\"b\"><file disc=\"/x\" external=\"y\"/></patch></wiidisc>", pkg, err));
    EXPECT_TRUE(pkg.patches.count("a") == 1);
    EXPECT_FALSE(pkg.warnings.empty());
    // A repeated patch id: a reference selects every definition, in order.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><options><section name=\"s\"><option name=\"o\" default=\"1\"><choice name=\"c\"><patch id=\"dup\"/></choice></option></section></options><patch id=\"dup\"><file disc=\"/a\" external=\"b\"/></patch><patch id=\"dup\"><file disc=\"/c\" external=\"d\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.patches.size(), std::size_t(2));
    EXPECT_FALSE(pkg.warnings.empty());
    std::vector<riftwii::FilePatch> both;
    EXPECT_TRUE(PlanFiles(pkg, riftwii::DiscIdentity{"RSBE01", 0, 0}, both, err));
    EXPECT_EQ(both.size(), std::size_t(2));
    if (both.size() == 2) {
        EXPECT_EQ(both[0].disc, std::string("/a"));
        EXPECT_EQ(both[1].disc, std::string("/c"));
    }
}
static void test_dtd_pi() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package("<?xml version=\"1.0\"?><wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_TRUE(err.empty());
    EXPECT_TRUE(riftwii::parse_package("\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n<!-- c --><wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_TRUE(err.empty());
    EXPECT_FALSE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc><?xml version=\"1.0\"?>", pkg, err));
    EXPECT_FALSE(riftwii::parse_package("<!DOCTYPE wiidisc><wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_FALSE(riftwii::parse_package("<wiidisc version=\"1\"><?foo bar?><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_FALSE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc><extra/>", pkg, err));
}
static void test_empty() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_DROPPED("<wiidisc version=\"1\"><patch id=\"\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>");
    EXPECT_DROPPED("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"\" external=\"b\"/></patch></wiidisc>");
    EXPECT_DROPPED("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a\" external=\"\"/></patch></wiidisc>");
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><options><section name=\"\"><option name=\"o\" default=\"0\"><choice name=\"c\"/></option></section></options></wiidisc>", pkg, err));
    EXPECT_TRUE(pkg.options.empty());  // the nameless section is dropped
    EXPECT_FALSE(pkg.warnings.empty());
    // An empty value means "attribute not given" for the whole format, so an
    // empty optional attribute keeps its default instead of being rejected.
    // Required attributes above still fail, now as "missing".
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a\" external=\"b\" offset=\"\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.patches.at("p").files.at(0).offset, std::uint64_t(0));
}
// Empty optional attributes across the format keep their defaults rather
// than erroring: XMLs written against Riivolution rely on this.
static void test_empty_optional_attributes_are_absent() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\" shiftfiles=\"\"><patch id=\"p\">"
        "<file disc=\"/a\" external=\"b\" resize=\"\" create=\"\" length=\"\" fileoffset=\"\"/>"
        "</patch></wiidisc>",
        pkg, err));
    EXPECT_TRUE(err.empty());
    EXPECT_FALSE(pkg.shift_files);
    const riftwii::FilePatch& f = pkg.patches.at("p").files.at(0);
    EXPECT_EQ(f.length, std::uint64_t(0));
    EXPECT_EQ(f.file_offset, std::uint64_t(0));
    // An empty option default leaves the option at its own default choice.
    riftwii::Package opt;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\"><options><section name=\"s\">"
        "<option name=\"o\" default=\"\"><choice name=\"c\"/></option>"
        "</section></options></wiidisc>",
        opt, err));
    EXPECT_EQ(opt.options.at(0).selected, std::size_t(0));
}
static void test_refs_choices() {
    riftwii::Package pkg;
    std::string err;
    // A reference to an undefined patch is ignored with a warning.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><options><section name=\"s\"><option name=\"o\" default=\"1\"><choice name=\"c\"><patch id=\"missing\"/><patch id=\"p\"/></choice></option></section></options><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.options.at(0).choices.at(0).patches.size(), std::size_t(1));
    EXPECT_EQ(pkg.warnings.size(), std::size_t(1));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><options><section name=\"s\"><option name=\"o\" default=\"5\"><choice name=\"c\"/><choice name=\"d\"/></option></section></options></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.options[0].selected, std::size_t(0));
    EXPECT_EQ(pkg.warnings.size(), std::size_t(1));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><options><section name=\"s\"><option name=\"o\" default=\"yes\"><choice name=\"c\"/></option></section></options></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.options.at(0).selected, std::size_t(0));
    EXPECT_EQ(pkg.warnings.size(), std::size_t(1));
    riftwii::Package ok;
    EXPECT_TRUE(riftwii::parse_package(GoodXml(), ok, err));
    ok.options[0].selected = 99;
    std::vector<riftwii::FilePatch> out;
    EXPECT_FALSE(PlanFiles(ok, riftwii::DiscIdentity{"RSBE01", 0, 0}, out, err));
}
static void test_mismatch() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package(GoodXml(), pkg, err));
    std::vector<riftwii::FilePatch> out;
    EXPECT_TRUE(PlanFiles(pkg, riftwii::DiscIdentity{"XXXX00", 0, 0}, out, err));
    EXPECT_EQ(out.size(), std::size_t(0));
    EXPECT_TRUE(PlanFiles(pkg, riftwii::DiscIdentity{"RSBE01", 9, 0}, out, err));
    EXPECT_EQ(out.size(), std::size_t(0));
}
static void test_paths() {
    std::string o;
    EXPECT_TRUE(riftwii::resolve_path("/a/b", "c/d", o));
    EXPECT_EQ(o, std::string("/a/b/c/d"));
    EXPECT_TRUE(riftwii::resolve_path("/a/b", "/x/y", o));
    EXPECT_EQ(o, std::string("/x/y"));
    EXPECT_TRUE(riftwii::resolve_path("/a/b", "./c", o));
    EXPECT_EQ(o, std::string("/a/b/c"));
    EXPECT_TRUE(riftwii::resolve_path("/a/b", "c/../d", o));
    EXPECT_EQ(o, std::string("/a/b/d"));
    EXPECT_FALSE(riftwii::resolve_path("/a", "../../..", o));
    EXPECT_TRUE(riftwii::resolve_path("/a", "../escape", o));
    EXPECT_EQ(o, std::string("/escape"));
    EXPECT_FALSE(riftwii::resolve_path("/", "..", o));
    EXPECT_FALSE(riftwii::resolve_path("relative", "x", o));
    EXPECT_FALSE(riftwii::resolve_path("/a", "x:y", o));
    EXPECT_FALSE(riftwii::resolve_path("/a", "x\\y", o));
    EXPECT_FALSE(riftwii::resolve_path("/a", "x{y}", o));
    EXPECT_FALSE(riftwii::resolve_path("/a", "x$y", o));
    std::string bad = std::string("x") + char(1) + "y";
    EXPECT_FALSE(riftwii::resolve_path("/a", bad, o));
    EXPECT_FALSE(riftwii::resolve_path("/a", "", o));
}
static void test_empty_roots_inherit_defaults() {
    riftwii::Package pkg;
    riftwii::Plan plan;
    std::string err;
    const std::string xml =
        "<wiidisc version=\"1\" root=\"\">"
        "<options><section name=\"s\"><option name=\"o\" default=\"1\">"
        "<choice name=\"on\"><patch id=\"p\"/></choice>"
        "</option></section></options>"
        "<patch id=\"p\" root=\"\"><file disc=\"/a.bin\" external=\"files/a.bin\"/></patch>"
        "</wiidisc>";
    EXPECT_TRUE(riftwii::parse_package(xml, pkg, err));
    EXPECT_EQ(pkg.root, std::string("/riivolution"));
    EXPECT_EQ(pkg.patches.at("p").root, std::string(""));
    EXPECT_TRUE(riftwii::plan_package(pkg, riftwii::DiscIdentity{"ABCDEF", 0, 0}, riftwii::PlanOptions{}, plan, err));
    EXPECT_EQ(plan.files.size(), std::size_t(1));
    if (!plan.files.empty()) EXPECT_EQ(plan.files[0].external, std::string("/riivolution/files/a.bin"));
}
static void test_atomic() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package(GoodXml(), pkg, err));
    riftwii::Package snap = pkg;
    EXPECT_FALSE(riftwii::parse_package("<wiidisc version=\"2\"><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.patches.size(), snap.patches.size());
    EXPECT_EQ(pkg.options.size(), snap.options.size());
    EXPECT_EQ(pkg.root, snap.root);
    riftwii::DiscIdentity disc{"RSBE01", 0, 0};
    std::vector<riftwii::FilePatch> out;
    EXPECT_TRUE(PlanFiles(snap, disc, out, err));
    std::vector<riftwii::FilePatch> snapOut = out;
    riftwii::Package bad = snap;
    bad.options[0].selected = 50;
    EXPECT_FALSE(PlanFiles(bad, disc, out, err));
    EXPECT_EQ(out.size(), snapOut.size());
    riftwii::Package rel2 = snap;
    rel2.patches["p1"].files[0].disc = "relative.bin";
    EXPECT_FALSE(PlanFiles(rel2, disc, out, err));
    EXPECT_EQ(out.size(), snapOut.size());
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"relative.bin\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_TRUE(pkg.patches.at("p").files[0].is_filename);
    EXPECT_DROPPED("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"dir/relative.bin\" external=\"b\"/></patch></wiidisc>");
}
static void test_ordered() {
    riftwii::Package pkg;
    std::string err;
    std::string xml = std::string("<wiidisc version=\"1\" root=\"/r\">") +
        "<options><section name=\"s\">" +
        "<option name=\"o1\" default=\"2\"><choice name=\"c1\"><patch id=\"p1\"/></choice><choice name=\"c2\"><patch id=\"p2\"/><patch id=\"p1\"/></choice></option>" +
        "</section></options>" +
        "<patch id=\"p1\"><file disc=\"/1a\" external=\"e1a\"/><file disc=\"/1b\" external=\"e1b\"/></patch>" +
        "<patch id=\"p2\"><file disc=\"/2a\" external=\"e2a\"/></patch>" +
        "</wiidisc>";
    EXPECT_TRUE(riftwii::parse_package(xml, pkg, err));
    std::vector<riftwii::FilePatch> out;
    EXPECT_TRUE(PlanFiles(pkg, riftwii::DiscIdentity{"ABCDEF", 0, 0}, out, err));
    EXPECT_EQ(out.size(), std::size_t(3));
    if (out.size() == 3) {
        EXPECT_EQ(out[0].disc, std::string("/2a"));
        EXPECT_EQ(out[0].external, std::string("/r/e2a"));
        EXPECT_EQ(out[1].disc, std::string("/1a"));
        EXPECT_EQ(out[1].external, std::string("/r/e1a"));
        EXPECT_EQ(out[2].disc, std::string("/1b"));
    }
    EXPECT_FALSE(PlanFiles(pkg, riftwii::DiscIdentity{"abc123", 0, 0}, out, err));
    EXPECT_FALSE(PlanFiles(pkg, riftwii::DiscIdentity{"SHORT", 0, 0}, out, err));
    EXPECT_FALSE(PlanFiles(pkg, riftwii::DiscIdentity{"ABCDEF!", 0, 0}, out, err));
}
static void test_limits() {
    riftwii::Package pkg;
    std::string err;
    std::string big(5000, 'A');
    EXPECT_FALSE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"" + big + "\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>", pkg, err));
    std::string over(2 * 1024 * 1024, 'x');
    EXPECT_FALSE(riftwii::parse_package(over, pkg, err));
    std::string withNull = std::string("<wiidisc version=\"1\"><patch id=\"p\">") + char(0) + "</patch></wiidisc>";
    EXPECT_FALSE(riftwii::parse_package(withNull, pkg, err));
}
static void test_large_memory_values() {
    riftwii::Package pkg;
    std::string err;
    // Mods ship multi-KB loader blobs as inline hex (Spectral carries a
    // 30 KB one). Hex payloads have their own budget past the 4096-char
    // name/path cap.
    std::string hex(6000, 'A');
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"><memory offset=\"0x80001800\" value=\"" + hex + "\"/></patch></wiidisc>", pkg, err));
    EXPECT_TRUE(err.empty());
    EXPECT_EQ(pkg.patches.at("p").memory.size(), std::size_t(1));
    if (!pkg.patches.at("p").memory.empty()) EXPECT_EQ(pkg.patches.at("p").memory[0].value.size(), std::size_t(3000));
    // A value over the 1 MiB byte budget needs more than 2 MiB of hex XML,
    // so the preserved 1 MiB document budget necessarily rejects it first.
    // Keep this explicit: a memory-specific over-limit parse cannot be
    // reached without relaxing the package-size contract.
    std::string too_big(2 * (std::size_t(1) << 20) + 2, 'B');
    EXPECT_FALSE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"><memory offset=\"0x80001800\" value=\"" + too_big + "\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(err, std::string("xml too large"));
}
static void test_wiidisc_region() {
    riftwii::Package pkg;
    std::string err;
    // <region> beside <id> (Spectral) filters like <region> inside it.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><id game=\"SB4\"/><region type=\"E\"/><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.filter.regions.size(), std::size_t(1));
    if (!pkg.filter.regions.empty()) EXPECT_EQ(pkg.filter.regions[0], std::string("E"));
    EXPECT_TRUE(pkg.filter.matches(riftwii::DiscIdentity{"SB4E01", 0, 0}));
    EXPECT_FALSE(pkg.filter.matches(riftwii::DiscIdentity{"SB4P01", 0, 0}));
    for (const std::string& w : pkg.warnings) EXPECT_TRUE(w.find("region") == std::string::npos);
    // Both spellings combine; a region that cannot be read is ignored.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><id game=\"SB4\"><region type=\"P\"/></id><region type=\"E\"/><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.filter.regions.size(), std::size_t(2));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><id game=\"SB4\"/><region/><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_TRUE(pkg.filter.regions.empty());
    EXPECT_EQ(pkg.warnings.size(), std::size_t(1));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><id game=\"SB4\"/><region type=\"e\"/><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_TRUE(pkg.filter.regions.empty());
    // A full game id in `game` filters by prefix like a short one.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><id game=\"RMCP01\"/><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_TRUE(pkg.filter.matches(riftwii::DiscIdentity{"RMCP01", 0, 0}));
    EXPECT_FALSE(pkg.filter.matches(riftwii::DiscIdentity{"RMCE01", 0, 0}));
}
static void test_comment_cdata_isolation() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><!-- <?xml x?><!DOCTYPE d><?foo?> --><patch id=\"p\"><file disc=\"/a\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_TRUE(err.empty());
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a\" external=\"b\"/><!-- <memory offset=\"0\"/> --></patch></wiidisc>", pkg, err));
    EXPECT_FALSE(riftwii::parse_package("<wiidisc version=\"1\"><!-- unterminated doctype <!DOCTYPE", pkg, err));
}

static void test_disc_path_validation() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_DROPPED("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a/../..\" external=\"b\"/></patch></wiidisc>");
    EXPECT_DROPPED("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/bad:name\" external=\"b\"/></patch></wiidisc>");
    // Doubled and trailing slashes name the same path, as in Riivolution.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a//b\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.patches.at("p").files.at(0).disc, std::string("/a/b"));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a/\" external=\"b\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.patches.at("p").files.at(0).disc, std::string("/a"));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"><folder disc=\"/StageData/\" external=\"s\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.patches.at("p").folders.at(0).disc, std::string("/StageData"));
    EXPECT_DROPPED("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a/./b\" external=\"b\"/></patch></wiidisc>");
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"><file disc=\"/a/b..c/d...bin\" external=\"b\"/></patch></wiidisc>", pkg, err));
    riftwii::Package ok;
    EXPECT_TRUE(riftwii::parse_package(GoodXml(), ok, err));
    ok.patches["p1"].files[0].disc = "/../escape.bin";
    std::vector<riftwii::FilePatch> out;
    EXPECT_FALSE(PlanFiles(ok, riftwii::DiscIdentity{"RSBE01", 0, 0}, out, err));
}

static void test_file_field_preservation() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package(GoodXml(), pkg, err));
    EXPECT_EQ(pkg.patches.at("p1").files[0].resize, true);
    EXPECT_EQ(pkg.patches.at("p1").files[0].create, false);
    EXPECT_EQ(pkg.patches.at("p1").files[0].file_offset, std::uint64_t(0));
    EXPECT_EQ(pkg.patches.at("p2").files[0].resize, false);
    EXPECT_EQ(pkg.patches.at("p2").files[0].create, true);
    EXPECT_EQ(pkg.patches.at("p2").files[0].file_offset, std::uint64_t(4));
    std::vector<riftwii::FilePatch> out;
    EXPECT_TRUE(PlanFiles(pkg, riftwii::DiscIdentity{"RSBE01", 0, 0}, out, err));
    EXPECT_EQ(out.size(), std::size_t(2));
    if (out.size() == 2) {
        EXPECT_EQ(out[0].offset, std::uint64_t(16));
        EXPECT_EQ(out[0].length, std::uint64_t(32));
        EXPECT_EQ(out[1].offset, std::uint64_t(16));
        EXPECT_EQ(out[1].length, std::uint64_t(32));
        EXPECT_EQ(out[1].resize, false);
        EXPECT_EQ(out[1].create, true);
        EXPECT_EQ(out[1].file_offset, std::uint64_t(4));
    }
}

// A Patch assembled in code (no `order`) still plans every entry.
static void test_plan_without_order() {
    riftwii::Package pkg;
    pkg.filter = riftwii::DiscFilter();
    riftwii::Option opt;
    opt.name = "o";
    opt.selected = 1;
    riftwii::Choice ch;
    ch.name = "c";
    ch.patches.push_back("p");
    opt.choices.push_back(ch);
    pkg.options.push_back(opt);
    riftwii::Patch patch;
    riftwii::FilePatch f;
    f.disc = "/a.bin";
    f.external = "a.bin";
    patch.files.push_back(f);
    riftwii::MemoryPatch m;
    m.has_offset = true;
    m.offset = 0x80001800;
    m.value = {0x00};
    patch.memory.push_back(m);
    pkg.patches["p"] = patch;
    riftwii::Plan plan;
    std::string err;
    EXPECT_FALSE(riftwii::plan_package(pkg, riftwii::DiscIdentity{"ABCDEF", 0, 0}, riftwii::PlanOptions{}, plan, err));
    EXPECT_TRUE(err.find("<memory>") != std::string::npos);
    riftwii::PlanOptions all;
    all.allow_memory = true;
    EXPECT_TRUE(riftwii::plan_package(pkg, riftwii::DiscIdentity{"ABCDEF", 0, 0}, all, plan, err));
    EXPECT_EQ(plan.files.size(), std::size_t(1));
    EXPECT_EQ(plan.memory.size(), std::size_t(1));
    EXPECT_EQ(plan.order.size(), std::size_t(2));
    if (!plan.files.empty()) EXPECT_EQ(plan.files[0].external, std::string("/riivolution/a.bin"));

    // Each selection copies a patch's values again: a 1 MiB value chosen 20
    // times is past the plan's 16 MiB budget and refused (MIN-09), while 15
    // times still plans.
    riftwii::Package big;
    riftwii::Option many;
    many.name = "o";
    many.selected = 1;
    riftwii::Choice repeated;
    repeated.name = "c";
    for (int i = 0; i < 15; ++i) repeated.patches.push_back("big");
    many.choices.push_back(repeated);
    big.options.push_back(many);
    riftwii::Patch heavy;
    riftwii::MemoryPatch large;
    large.has_offset = true;
    large.offset = 0x80001800;
    large.value.assign(std::size_t(1) << 20, 0x60);
    heavy.memory.push_back(large);
    big.patches["big"] = heavy;
    EXPECT_TRUE(riftwii::plan_package(big, riftwii::DiscIdentity{"ABCDEF", 0, 0}, all, plan, err));
    EXPECT_EQ(plan.memory.size(), std::size_t(15));
    for (int i = 15; i < 20; ++i) big.options[0].choices[0].patches.push_back("big");
    EXPECT_FALSE(riftwii::plan_package(big, riftwii::DiscIdentity{"ABCDEF", 0, 0}, all, plan, err));
    EXPECT_TRUE(err.find("16 MiB") != std::string::npos);
}

static void test_select_choice() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package(GoodXml(), pkg, err));
    EXPECT_EQ(pkg.options[0].selected, std::size_t(1));
    EXPECT_EQ(pkg.options[1].selected, std::size_t(0));
    // By name, by section/name, by id, by number, case-folded; off again.
    EXPECT_TRUE(riftwii::select_choice(pkg, "Opt1", "B", err));
    EXPECT_EQ(pkg.options[0].selected, std::size_t(2));
    EXPECT_TRUE(riftwii::select_choice(pkg, "Mods/Opt2", "On", err));
    EXPECT_EQ(pkg.options[1].selected, std::size_t(1));
    EXPECT_TRUE(riftwii::select_choice(pkg, "o1", "1", err));
    EXPECT_EQ(pkg.options[0].selected, std::size_t(1));
    EXPECT_TRUE(riftwii::select_choice(pkg, "mods/OPT1", "b", err));
    EXPECT_EQ(pkg.options[0].selected, std::size_t(2));
    EXPECT_TRUE(riftwii::select_choice(pkg, "Opt1", "disabled", err));
    EXPECT_EQ(pkg.options[0].selected, std::size_t(0));
    EXPECT_TRUE(riftwii::select_choice(pkg, "Opt1", "A", err));
    EXPECT_TRUE(riftwii::select_choice(pkg, "Opt1", "", err));
    EXPECT_EQ(pkg.options[0].selected, std::size_t(0));
    // Unknown option, section, choice, number out of range: untouched.
    EXPECT_FALSE(riftwii::select_choice(pkg, "Opt9", "A", err));
    EXPECT_FALSE(riftwii::select_choice(pkg, "Other/Opt1", "A", err));
    EXPECT_FALSE(riftwii::select_choice(pkg, "Opt1", "C", err));
    EXPECT_FALSE(riftwii::select_choice(pkg, "Opt1", "3", err));
    EXPECT_FALSE(riftwii::select_choice(pkg, "", "A", err));
    EXPECT_EQ(pkg.options[0].selected, std::size_t(0));
    // The selection drives the plan: Opt1=B selects only p2.
    EXPECT_TRUE(riftwii::select_choice(pkg, "Opt1", "B", err));
    EXPECT_TRUE(riftwii::select_choice(pkg, "Opt2", "0", err));
    riftwii::DiscIdentity disc{"RSBE01", 0, 0};
    std::vector<riftwii::FilePatch> out;
    EXPECT_TRUE(PlanFiles(pkg, disc, out, err));
    EXPECT_EQ(out.size(), std::size_t(1));
    if (!out.empty()) EXPECT_EQ(out[0].disc, std::string("/b.bin"));
    // A choice really named "Disabled" is that choice, not the option off.
    {
        riftwii::Package named;
        EXPECT_TRUE(riftwii::parse_package(
            "<wiidisc version=\"1\"><id game=\"RSBE\"/><options><section name=\"Mod\"><option name=\"Music\">"
            "<choice name=\"Enabled\"><patch id=\"e\"/></choice><choice name=\"Disabled\"><patch id=\"d\"/></choice>"
            "</option></section></options><patch id=\"e\"><file disc=\"/e.bin\" external=\"e.bin\"/></patch>"
            "<patch id=\"d\"><file disc=\"/d.bin\" external=\"d.bin\"/></patch></wiidisc>",
            named, err));
        EXPECT_TRUE(riftwii::select_choice(named, "Mod/Music", "Disabled", err));
        EXPECT_EQ(named.options[0].selected, std::size_t(2));
        EXPECT_TRUE(riftwii::select_choice(named, "Music", "disabled", err));
        EXPECT_EQ(named.options[0].selected, std::size_t(2));
        EXPECT_TRUE(riftwii::select_choice(named, "Music", "", err));
        EXPECT_EQ(named.options[0].selected, std::size_t(0));
        EXPECT_TRUE(riftwii::select_choice(named, "Music", "0", err));
        EXPECT_EQ(named.options[0].selected, std::size_t(0));
    }
    // Two options with the same name in different sections need the section.
    riftwii::Option twin = pkg.options[0];
    twin.section = "Other";
    pkg.options.push_back(twin);
    EXPECT_FALSE(riftwii::select_choice(pkg, "Opt1", "A", err));
    EXPECT_TRUE(riftwii::select_choice(pkg, "Other/Opt1", "A", err));
    EXPECT_EQ(pkg.options[2].selected, std::size_t(1));
    // A section name holding a slash, and an option name holding one.
    riftwii::Option slashed = pkg.options[1];
    slashed.section = "Cars/Bikes";
    slashed.name = "Speed";
    pkg.options.push_back(slashed);
    EXPECT_TRUE(riftwii::select_choice(pkg, "Cars/Bikes/Speed", "On", err));
    EXPECT_EQ(pkg.options[3].selected, std::size_t(1));
    slashed.section = "Misc";
    slashed.name = "A/B";
    slashed.selected = 0;
    pkg.options.push_back(slashed);
    EXPECT_TRUE(riftwii::select_choice(pkg, "Misc/A/B", "On", err));
    EXPECT_EQ(pkg.options[4].selected, std::size_t(1));
    EXPECT_TRUE(riftwii::select_choice(pkg, "A/B", "0", err));
    EXPECT_EQ(pkg.options[4].selected, std::size_t(0));
}
static void test_read_package() {
    riftwii::Package pkg;
    std::string err;
    std::istringstream good(GoodXml());
    EXPECT_TRUE(riftwii::read_package(good, pkg, err));
    EXPECT_TRUE(err.empty());
    EXPECT_EQ(pkg.options.size(), std::size_t(2));

    std::istringstream bad("<wiidisc version=\"2\"></wiidisc>");
    riftwii::Package pkg2;
    EXPECT_FALSE(riftwii::read_package(bad, pkg2, err));
    EXPECT_FALSE(err.empty());

    std::istringstream big(std::string(2 * 1024 * 1024, 'x'));
    riftwii::Package pkg3;
    EXPECT_FALSE(riftwii::read_package(big, pkg3, err));
    EXPECT_EQ(err, std::string("xml too large"));

    const std::string xml = GoodXml();
    for (std::size_t size : {std::size_t(4096), std::size_t(20000), std::size_t(1048576)}) {
        std::istringstream padded(xml + std::string(size - xml.size(), ' '));
        EXPECT_TRUE(riftwii::read_package(padded, pkg, err));
        EXPECT_TRUE(err.empty());
    }
    pkg.root = "/preserved";
    std::istringstream overLimit(xml + std::string(1048577 - xml.size(), ' '));
    EXPECT_FALSE(riftwii::read_package(overLimit, pkg, err));
    EXPECT_EQ(pkg.root, std::string("/preserved"));

    // NUL padding after the last '>' is cut off, as Riivolution does.
    std::istringstream nulTail(xml + std::string(64, '\0') + "ignored");
    EXPECT_TRUE(riftwii::read_package(nulTail, pkg, err));
    EXPECT_FALSE(pkg.warnings.empty());
    pkg.root = "/preserved";
    std::string midNull = xml;
    midNull.insert(midNull.size() - 12, 1, '\0');
    std::istringstream embeddedNull(midNull);
    EXPECT_FALSE(riftwii::read_package(embeddedNull, pkg, err));
    EXPECT_EQ(err, std::string("embedded null not allowed"));
    EXPECT_EQ(pkg.root, std::string("/preserved"));

    std::istringstream invalidTail(xml + std::string(20000, ' ') + "<extra/>");
    EXPECT_FALSE(riftwii::read_package(invalidTail, pkg, err));
    EXPECT_EQ(pkg.root, std::string("/preserved"));

    std::istringstream unreadable(xml);
    unreadable.setstate(std::ios::badbit);
    EXPECT_FALSE(riftwii::read_package(unreadable, pkg, err));
    EXPECT_EQ(err, std::string("read error"));
    EXPECT_EQ(pkg.root, std::string("/preserved"));

    std::istringstream failed(xml);
    failed.setstate(std::ios::failbit);
    EXPECT_FALSE(riftwii::read_package(failed, pkg, err));
    EXPECT_EQ(err, std::string("read error"));

    std::istringstream empty;
    EXPECT_FALSE(riftwii::read_package(empty, pkg, err));
    EXPECT_EQ(pkg.root, std::string("/preserved"));
}

static void test_network() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\"><network protocol=\"riifs\" address=\"192.168.1.20\" port=\"1200\" log=\"true\"/>"
        "<network/><network protocol=\"mega\" address=\"1.2.3.4\"/></wiidisc>",
        pkg, err));
    EXPECT_EQ(pkg.networks.size(), 2u);
    EXPECT_EQ(pkg.networks[0].address, std::string("192.168.1.20"));
    EXPECT_EQ(pkg.networks[0].port, 1200u);
    EXPECT_EQ(pkg.networks[1].address, std::string(""));  // find one on the network
    EXPECT_EQ(pkg.networks[1].port, 1137u);
    EXPECT_EQ(pkg.warnings.size(), 1u);  // the mega protocol
    EXPECT_FALSE(riftwii::parse_package("<wiidisc version=\"1\"><network port=\"70000\"/></wiidisc>", pkg, err));
    EXPECT_FALSE(riftwii::parse_package("<wiidisc version=\"1\"><network port=\"x\"/></wiidisc>", pkg, err));
}

// Riivolution's reading rules the parser follows (see docs/COMPAT.md).
static void test_riivolution_rules() {
    riftwii::Package pkg;
    std::string err;
    std::vector<riftwii::FilePatch> files;
    const riftwii::DiscIdentity disc{"RSBE01", 0, 0};
    const std::string body =
        "<options><section name=\"s\"><option name=\"o\" default=\"1\"><param name=\"v\" value=\"opt\"/>"
        "<choice name=\"c\"><param name=\"v\" value=\"choice\"/><patch id=\"p\"/></choice></option></section></options>"
        "<patch id=\"p\"><file disc=\"/a\" external=\"{$v}/a\"/></patch></wiidisc>";
    // No root: the XML's own folder. A relative root starts there too.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\">" + body, pkg, err, "/apps/riivolution"));
    EXPECT_EQ(pkg.root, std::string("/apps/riivolution"));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\" root=\"mod\">" + body, pkg, err, "/apps/riivolution"));
    EXPECT_EQ(pkg.root, std::string("/apps/riivolution/mod"));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\" root=\"../mod\">" + body, pkg, err));
    EXPECT_EQ(pkg.root, std::string("/mod"));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\" root=\"/mod\">" + body, pkg, err, "/apps/riivolution"));
    EXPECT_EQ(pkg.root, std::string("/mod"));
    EXPECT_FALSE(riftwii::parse_package("<wiidisc version=\"1\" root=\"../../x\">" + body, pkg, err));
    // A custom folder has the same root rules on SD and USB: the caller
    // supplies the XML's folder without its drive, then uses that drive
    // for the plan's resolved paths. Absolute roots stay at the drive top.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\">" + body, pkg, err, "/mods/xml"));
    EXPECT_TRUE(PlanFiles(pkg, disc, files, err));
    EXPECT_EQ(files[0].external, std::string("/mods/xml/opt/a"));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\" root=\"../files\">" + body, pkg, err, "/mods/xml"));
    EXPECT_TRUE(PlanFiles(pkg, disc, files, err));
    EXPECT_EQ(files[0].external, std::string("/mods/files/opt/a"));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\" root=\"/mod\">" + body, pkg, err, "/mods/xml"));
    EXPECT_TRUE(PlanFiles(pkg, disc, files, err));
    EXPECT_EQ(files[0].external, std::string("/mod/opt/a"));
    // An option's param wins over its choice's.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\" root=\"mod\">" + body, pkg, err));
    EXPECT_TRUE(PlanFiles(pkg, disc, files, err));
    EXPECT_EQ(files.size(), std::size_t(1));
    if (files.size() == 1) EXPECT_EQ(files[0].external, std::string("/riivolution/mod/opt/a"));
    // Text after the last '>' is cut off with a warning.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\">" + body + "\r\ngarbage", pkg, err));
    EXPECT_EQ(pkg.warnings.size(), std::size_t(1));
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\">" + body + "\r\n", pkg, err));
    EXPECT_TRUE(pkg.warnings.empty());
    // An odd hex digit is left out, with a warning.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"m\"><memory offset=\"0x80001000\" value=\"0x123\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.patches.at("m").memory.size(), std::size_t(1));
    if (pkg.patches.at("m").memory.size() == 1) {
        EXPECT_EQ(pkg.patches.at("m").memory[0].value.size(), std::size_t(1));
        EXPECT_EQ(pkg.patches.at("m").memory[0].value[0], 0x12);
    }
    EXPECT_EQ(pkg.warnings.size(), std::size_t(1));
    EXPECT_DROPPED("<wiidisc version=\"1\"><patch id=\"m\"><memory offset=\"0x80001000\" value=\"1\"/></patch></wiidisc>");
    EXPECT_DROPPED("<wiidisc version=\"1\"><patch id=\"m\"><memory offset=\"0x80001000\" value=\"12g\"/></patch></wiidisc>");
}

// A package must not grow without bound once its macros are cloned and a
// repeated patch id names all its definitions: a 200 KB XML used 2.4 GB.
static void test_expansion_budget() {
    const auto pack = [](int choices, int macros, int definitions, int attributes) {
        std::string x = "<wiidisc version=\"1\"><id game=\"RFT\"/><options><section name=\"S\"><option name=\"O\" id=\"o\">";
        for (int c = 0; c < choices; ++c) x += "<choice name=\"c" + std::to_string(c) + "\"><patch id=\"p\"/></choice>";
        x += "</option>";
        for (int m = 0; m < macros; ++m) x += "<macro name=\"m" + std::to_string(m) + "\" id=\"o\"/>";
        x += "</section></options>";
        for (int d = 0; d < definitions; ++d) x += "<patch id=\"p\"><file disc=\"/a\" external=\"/b\"/></patch>";
        x += "<patch id=\"q\"";
        for (int a = 0; a < attributes; ++a) x += " a" + std::to_string(a) + "=\"1\"";
        x += "/></wiidisc>";
        return x;
    };
    riftwii::Package pkg;
    std::string err;
    // Track-slot sized: 32 slot macros over 300 tracks.
    EXPECT_TRUE(riftwii::parse_package(pack(300, 32, 1, 1), pkg, err));
    EXPECT_EQ(pkg.options.size(), std::size_t(32));
    // 4000 macros over 2000 choices: 8 million copied choices before.
    EXPECT_FALSE(riftwii::parse_package(pack(2000, 4000, 1, 1), pkg, err));
    EXPECT_TRUE(err.find("too many") != std::string::npos);
    // 100 choices naming an id defined 3000 times: 300,000 references.
    EXPECT_FALSE(riftwii::parse_package(pack(100, 0, 3000, 1), pkg, err));
    EXPECT_TRUE(err.find("too many") != std::string::npos);
    EXPECT_TRUE(riftwii::parse_package(pack(100, 0, 30, 1), pkg, err));
    // 50,000 attributes on one element: compared against the first 64
    // only (5 s and more before, quadratic).
    const auto start = std::chrono::steady_clock::now();
    riftwii::parse_package(pack(1, 0, 1, 50000), pkg, err);
    EXPECT_TRUE(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
}

// The places the parser used to part from Riivolution and Dolphin: params
// inside a <patch id> reference, a value with a valuefile, a search that
// writes a different length, an ocarina pattern from a file, and offsets.
static void test_dolphin_compat() {
    riftwii::Package pkg;
    std::string err;
    const riftwii::DiscIdentity disc{"RSBE01", 0, 0};
    std::vector<riftwii::FilePatch> files;
    // A reference's params fill the patch's {$name}s and win over the
    // option's; the same patch can be used twice with different ones.
    const std::string refs =
        "<wiidisc version=\"1\" root=\"/m\"><options><section name=\"s\"><option name=\"o\" default=\"1\">"
        "<param name=\"v\" value=\"opt\"/><choice name=\"c\">"
        "<patch id=\"p\"><param name=\"v\" value=\"one\"/></patch>"
        "<patch id=\"p\"><param name=\"v\" value=\"two\"/></patch>"
        "<patch id=\"p\"/></choice></option></section></options>"
        "<patch id=\"p\"><file disc=\"/{$v}\" external=\"{$v}.bin\"/></patch></wiidisc>";
    EXPECT_TRUE(riftwii::parse_package(refs, pkg, err));
    EXPECT_TRUE(pkg.warnings.empty());
    EXPECT_TRUE(PlanFiles(pkg, disc, files, err));
    EXPECT_EQ(files.size(), std::size_t(3));
    if (files.size() == 3) {
        EXPECT_EQ(files[0].external, std::string("/m/one.bin"));
        EXPECT_EQ(files[0].disc, std::string("/one"));
        EXPECT_EQ(files[1].external, std::string("/m/two.bin"));
        EXPECT_EQ(files[2].external, std::string("/m/opt.bin"));
    }
    // A repeated patch id: each definition gets the reference's params.
    const std::string twice =
        "<wiidisc version=\"1\" root=\"/m\"><options><section name=\"s\"><option name=\"o\" default=\"1\">"
        "<choice name=\"c\"><patch id=\"p\"><param name=\"v\" value=\"x\"/></patch></choice>"
        "</option></section></options>"
        "<patch id=\"p\"><file disc=\"/a\" external=\"{$v}/a\"/></patch>"
        "<patch id=\"p\"><file disc=\"/b\" external=\"{$v}/b\"/></patch></wiidisc>";
    EXPECT_TRUE(riftwii::parse_package(twice, pkg, err));
    EXPECT_TRUE(PlanFiles(pkg, disc, files, err));
    EXPECT_EQ(files.size(), std::size_t(2));
    if (files.size() == 2) {
        EXPECT_EQ(files[0].external, std::string("/m/x/a"));
        EXPECT_EQ(files[1].external, std::string("/m/x/b"));
    }
    // value and valuefile together: the file wins.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"m\"><memory offset=\"0x80001000\" "
                                       "value=\"1234\" valuefile=\"v.bin\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.patches.at("m").memory.size(), std::size_t(1));
    if (pkg.patches.at("m").memory.size() == 1) {
        EXPECT_TRUE(pkg.patches.at("m").memory[0].value.empty());
        EXPECT_FALSE(pkg.patches.at("m").memory[0].valuefile.empty());
    }
    // A search may write more or fewer bytes than it matches.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"m\"><memory search=\"true\" "
                                       "original=\"11223344\" value=\"55\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.patches.at("m").memory.size(), std::size_t(1));
    // An ocarina pattern from a file.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"m\"><memory ocarina=\"true\" "
                                       "offset=\"0x80001000\" valuefile=\"c.bin\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.patches.at("m").memory.size(), std::size_t(1));
    // An uncached address parses; one above 32 bits is dropped.
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"m\"><memory offset=\"0xC0001000\" "
                                       "value=\"12\"/></patch></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.patches.at("m").memory.size(), std::size_t(1));
    EXPECT_DROPPED("<wiidisc version=\"1\"><patch id=\"m\"><memory offset=\"0x180001000\" value=\"12\"/></patch></wiidisc>");
}

// RiftWii's riftwii-controllers on <wiidisc>: the stand-in form a pack
// asks for; an unknown form is a warning, not a failure, and is dropped.
static void test_gc_controllers_attribute() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\" riftwii-controllers=\"classic\"><patch id=\"p\"/></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.gc_controllers, std::string("classic"));
    EXPECT_TRUE(pkg.warnings.empty());
    riftwii::Package pointing;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\" riftwii-controllers=\"pointing\"><patch id=\"p\"/></wiidisc>", pointing, err));
    EXPECT_EQ(pointing.gc_controllers, std::string("pointing"));
    EXPECT_TRUE(pointing.warnings.empty());
    riftwii::Package unknown;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\" riftwii-controllers=\"bongos\"><patch id=\"p\"/></wiidisc>", unknown, err));
    EXPECT_TRUE(unknown.gc_controllers.empty());
    EXPECT_EQ(unknown.warnings.size(), std::size_t(1));
    riftwii::Package none;
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"/></wiidisc>", none, err));
    EXPECT_TRUE(none.gc_controllers.empty());
}

// A pack whose "DLC" option selects patch 'p'.
static std::string SelectingDlc(const std::string& patch) {
    return std::string("<wiidisc version=\"1\" root=\"/riivolution\">") +
           "<id game=\"RSBE\" developer=\"01\" disc=\"0\" revision=\"0\"><region type=\"E\"/></id>" +
           "<options><section name=\"Mods\"><option name=\"DLC\" default=\"1\">" +
           "<choice name=\"On\"><patch id=\"p\"/></choice></option></section></options>" + patch +
           "</wiidisc>";
}

// <dlc external="...">: the external folder the game reads its DLC from,
// kept in document order. Only a caller whose runtime serves that folder
// (the SD and disc launch) sets allow_dlc; for any other (a network pack's
// sync) a pack that selects it is refused instead of started without its
// DLC. With allow_dlc the plan carries the resolved path.
static void test_dlc() {
    riftwii::Package pkg;
    std::string err;
    const std::string xml = SelectingDlc(
        "<patch id=\"p\">"
        "<file disc=\"/a.bin\" external=\"a.bin\"/>"
        "<dlc external=\"/\"/>"
        "<memory offset=\"0x80001800\" value=\"00\"/>"
        "</patch>");
    EXPECT_TRUE(riftwii::parse_package(xml, pkg, err));
    EXPECT_TRUE(pkg.warnings.empty());
    EXPECT_EQ(pkg.patches.at("p").dlc.size(), std::size_t(1));
    if (!pkg.patches.at("p").dlc.empty()) EXPECT_EQ(pkg.patches.at("p").dlc[0].external, std::string("/"));
    // Document order: the file, the DLC, then the memory patch.
    EXPECT_EQ(pkg.patches.at("p").order.size(), std::size_t(3));
    if (pkg.patches.at("p").order.size() == 3) {
        EXPECT_TRUE(pkg.patches.at("p").order[0].kind == riftwii::PatchKind::File);
        EXPECT_TRUE(pkg.patches.at("p").order[1].kind == riftwii::PatchKind::Dlc);
        EXPECT_TRUE(pkg.patches.at("p").order[2].kind == riftwii::PatchKind::Memory);
    }
    // `external=""` names no folder: refused when the pack is read, like a
    // missing element, rather than dropped with a warning and started
    // without the content the pack asked for.
    {
        riftwii::Package unset;
        std::string unset_error;
        EXPECT_FALSE(riftwii::parse_package(
            SelectingDlc("<patch id=\"p\"><dlc external=\"\"/></patch>"), unset, unset_error));
        EXPECT_FALSE(unset_error.empty());
    }
    const riftwii::DiscIdentity disc{"RSBE01", 0, 0};
    riftwii::Plan plan;
    EXPECT_FALSE(riftwii::plan_package(pkg, disc, riftwii::PlanOptions{}, plan, err));
    EXPECT_TRUE(err.find("cannot launch: ") != std::string::npos);
    EXPECT_TRUE(err.find("option 'DLC' choice 'On' patch 'p': <dlc> redirection is not supported yet") !=
                std::string::npos);
    EXPECT_TRUE(plan.files.empty());  // output untouched on failure
    riftwii::PlanOptions all;
    all.allow_memory = true;
    all.allow_dlc = true;
    EXPECT_TRUE(riftwii::plan_package(pkg, disc, all, plan, err));
    EXPECT_TRUE(err.empty());
    EXPECT_EQ(plan.files.size(), std::size_t(1));
    EXPECT_EQ(plan.memory.size(), std::size_t(1));
    EXPECT_EQ(plan.dlc.size(), std::size_t(1));
    EXPECT_EQ(plan.order.size(), std::size_t(3));
    if (plan.order.size() == 3) EXPECT_TRUE(plan.order[1].kind == riftwii::PatchKind::Dlc);
    if (!plan.dlc.empty()) EXPECT_EQ(plan.dlc[0].external, std::string("/"));
    // A pack whose DLC option is off launches as it is: nothing enters the
    // plan, so the refusal is about what the pack selects, not the element.
    riftwii::Package off_pkg;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\" root=\"/riivolution\">"
        "<id game=\"RSBE\" developer=\"01\" disc=\"0\" revision=\"0\"><region type=\"E\"/></id>"
        "<options><section name=\"Mods\"><option name=\"DLC\" default=\"0\">"
        "<choice name=\"Off\"/><choice name=\"On\"><patch id=\"p\"/></choice>"
        "</option></section></options>"
        "<patch id=\"p\"><dlc external=\"/\"/><memory offset=\"0x80001800\" value=\"00\"/></patch></wiidisc>",
        off_pkg, err));
    riftwii::PlanOptions strict;
    riftwii::Plan off_plan;
    EXPECT_TRUE(riftwii::plan_package(off_pkg, disc, strict, off_plan, err));
    EXPECT_TRUE(err.empty());
    EXPECT_TRUE(off_plan.dlc.empty());
    EXPECT_TRUE(off_plan.order.empty());
    // The path is the element's only attribute, read like every other
    // external one: a relative path starts at the wiidisc root, and the
    // plan carries the resolved path.
    riftwii::Package relative;
    EXPECT_TRUE(riftwii::parse_package(
        SelectingDlc("<patch id=\"p\"><dlc external=\"private/wii/data/sZJE\"/></patch>"), relative, err));
    EXPECT_TRUE(relative.warnings.empty());
    riftwii::Plan resolved;
    EXPECT_TRUE(riftwii::plan_package(relative, disc, all, resolved, err));
    EXPECT_EQ(resolved.dlc.size(), std::size_t(1));
    if (!resolved.dlc.empty())
        EXPECT_EQ(resolved.dlc[0].external, std::string("/riivolution/private/wii/data/sZJE"));
    // The path is required: an element without it is refused, as a <dlc>
    // outside a patch is, rather than dropped and the game started without
    // the content the pack asked for.
    riftwii::Package bare;
    EXPECT_FALSE(
        riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"><dlc/></patch></wiidisc>", bare, err));
    EXPECT_TRUE(err.find("dlc missing external") != std::string::npos);
    // Attributes and child elements it does not know are tolerated with a
    // warning, as everywhere else in the parser.
    riftwii::Package warned;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\"><patch id=\"p\"><dlc external=\"/\" source=\"x\"/></patch></wiidisc>",
        warned, err));
    EXPECT_EQ(warned.patches.at("p").dlc.size(), std::size_t(1));
    EXPECT_EQ(warned.warnings.size(), std::size_t(1));
    if (!warned.warnings.empty())
        EXPECT_EQ(warned.warnings[0], std::string("dlc: ignoring unknown attribute 'source'"));
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\"><patch id=\"p\"><dlc external=\"/\"><file disc=\"/x\" external=\"y\"/></dlc></patch></wiidisc>",
        warned, err));
    EXPECT_EQ(warned.patches.at("p").dlc.size(), std::size_t(1));
    EXPECT_EQ(warned.warnings.size(), std::size_t(1));
    if (!warned.warnings.empty())
        EXPECT_EQ(warned.warnings[0], std::string("dlc: ignoring unsupported element 'file'"));
    // Two <dlc> entries keep their document order and both plan.
    riftwii::Package twice;
    EXPECT_TRUE(riftwii::parse_package(
        SelectingDlc("<patch id=\"p\"><dlc external=\"/a\"/><dlc external=\"/b\"/></patch>"), twice, err));
    EXPECT_EQ(twice.patches.at("p").dlc.size(), std::size_t(2));
    EXPECT_EQ(twice.patches.at("p").order.size(), std::size_t(2));
    riftwii::PlanOptions dlc_only;
    dlc_only.allow_dlc = true;
    riftwii::Plan repeated;
    EXPECT_TRUE(riftwii::plan_package(twice, disc, dlc_only, repeated, err));
    EXPECT_EQ(repeated.dlc.size(), std::size_t(2));
    EXPECT_EQ(repeated.order.size(), std::size_t(2));
    if (repeated.dlc.size() == 2) {
        EXPECT_EQ(repeated.dlc[0].external, std::string("/a"));
        EXPECT_EQ(repeated.dlc[1].external, std::string("/b"));
    }
    // A <patch> built in code (no `order`) plans its <dlc> too.
    riftwii::Package built;
    built.filter = riftwii::DiscFilter();
    riftwii::Patch coded;
    coded.dlc.push_back(riftwii::DlcPatch{"/dlc"});
    built.patches["coded"] = coded;
    riftwii::Option pick;
    pick.name = "o";
    pick.selected = 1;
    riftwii::Choice on;
    on.name = "on";
    on.patches.push_back("coded");
    pick.choices.push_back(on);
    built.options.push_back(pick);
    riftwii::Plan fallback;
    EXPECT_TRUE(riftwii::plan_package(built, disc, dlc_only, fallback, err));
    EXPECT_EQ(fallback.dlc.size(), std::size_t(1));
    EXPECT_EQ(fallback.order.size(), std::size_t(1));
    if (!fallback.order.empty()) EXPECT_TRUE(fallback.order[0].kind == riftwii::PatchKind::Dlc);
    if (!fallback.dlc.empty()) EXPECT_EQ(fallback.dlc[0].external, std::string("/dlc"));
    // A <dlc> outside a <patch> cannot be planned, so the pack is refused
    // at parse time rather than launched without its DLC.
    riftwii::Package outside;
    EXPECT_FALSE(riftwii::parse_package("<wiidisc version=\"1\"><dlc/></wiidisc>", outside, err));
    EXPECT_TRUE(err.find("dlc must be inside a patch") != std::string::npos);
    // The same deeper down: in a <choice> it would only be ignored.
    riftwii::Package in_choice;
    err.clear();
    EXPECT_FALSE(riftwii::parse_package(
        "<wiidisc version=\"1\"><options><section name=\"s\"><option name=\"o\"><choice name=\"c\">"
        "<patch id=\"p\"/><dlc external=\"/dlc\"/></choice></option></section></options>"
        "<patch id=\"p\"><dlc external=\"/dlc\"/></patch></wiidisc>",
        in_choice, err));
    EXPECT_TRUE(err.find("dlc must be inside a patch") != std::string::npos);
    // And inside an element RiftWii skips whole: still refused, while the
    // unknown element on its own stays a warning.
    riftwii::Package in_unknown;
    err.clear();
    EXPECT_FALSE(riftwii::parse_package(
        "<wiidisc version=\"1\"><unknown><dlc external=\"/dlc\"/></unknown></wiidisc>", in_unknown, err));
    EXPECT_TRUE(err.find("dlc must be inside a patch") != std::string::npos);
    riftwii::Package unknown_only;
    err.clear();
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><unknown><other/></unknown></wiidisc>",
                                       unknown_only, err));
}

// RiftWii's riftwii-layout on <wiidisc> (#658 step 5): the pack's
// layout file, resolved from the XML's folder; a path that can't be one is a
// warning, not a failure, and is dropped.
static void test_gc_layout_attribute() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\" riftwii-controllers=\"sideways\" riftwii-layout=\"nsmbw/layout.txt\">"
        "<patch id=\"p\"/></wiidisc>",
        pkg, err));
    EXPECT_EQ(pkg.gc_layout, std::string("nsmbw/layout.txt"));  // as written: the launch model resolves it
    EXPECT_TRUE(pkg.warnings.empty());
    riftwii::Package absolute;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\" riftwii-layout=\"/packs/et/layout.txt\"><patch id=\"p\"/></wiidisc>", absolute, err));
    EXPECT_EQ(absolute.gc_layout, std::string("/packs/et/layout.txt"));
    // A climb is judged later, from the XML's own folder (pack_gc_layout).
    riftwii::Package climbs;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\" riftwii-layout=\"../../shared/layout.txt\"><patch id=\"p\"/></wiidisc>", climbs, err));
    EXPECT_EQ(climbs.gc_layout, std::string("../../shared/layout.txt"));
    EXPECT_TRUE(climbs.warnings.empty());
    // Characters no path has: ignored with a warning.
    riftwii::Package bad;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\" riftwii-layout=\"sd:layout.txt\"><patch id=\"p\"/></wiidisc>", bad, err));
    EXPECT_TRUE(bad.gc_layout.empty());
    EXPECT_EQ(bad.warnings.size(), std::size_t(1));
    riftwii::Package none;
    EXPECT_TRUE(riftwii::parse_package("<wiidisc version=\"1\"><patch id=\"p\"/></wiidisc>", none, err));
    EXPECT_TRUE(none.gc_layout.empty());
    EXPECT_FALSE(none.names_gc_layout());
}

// riftwii-layout on a <patch>: a layout file for the choices that pick
// it, kept as written; one that isn't a path is a warning and dropped.
static void test_patch_gc_layout_attribute() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\"><patch id=\"a\" riftwii-layout=\"pack/b-jumps.txt\"/>"
        "<patch id=\"b\" root=\"/pack\"/></wiidisc>",
        pkg, err));
    EXPECT_TRUE(pkg.warnings.empty());
    EXPECT_EQ(pkg.patches["a"].gc_layout, std::string("pack/b-jumps.txt"));
    EXPECT_TRUE(pkg.patches["b"].gc_layout.empty());
    EXPECT_TRUE(pkg.gc_layout.empty());
    EXPECT_TRUE(pkg.names_gc_layout());  // a patch's counts (the mods list's badge)
    riftwii::Package bad;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\"><patch id=\"a\" riftwii-layout=\"sd:b.txt\"/></wiidisc>", bad, err));
    EXPECT_TRUE(bad.patches["a"].gc_layout.empty());
    EXPECT_EQ(bad.warnings.size(), std::size_t(1));
    EXPECT_FALSE(bad.names_gc_layout());
}

// The names packs used before riftwii-controllers and riftwii-layout,
// riftwii-gc-controllers and riftwii-gc-layout, still work, on <wiidisc> and
// on a <patch>; with both, the new name's value is used.
static void test_older_attribute_names() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\" riftwii-gc-controllers=\"sideways\" riftwii-gc-layout=\"n/layout.txt\">"
        "<patch id=\"p\" riftwii-gc-layout=\"n/b.txt\"/></wiidisc>",
        pkg, err));
    EXPECT_TRUE(pkg.warnings.empty());
    EXPECT_EQ(pkg.gc_controllers, std::string("sideways"));
    EXPECT_EQ(pkg.gc_layout, std::string("n/layout.txt"));
    EXPECT_EQ(pkg.patches["p"].gc_layout, std::string("n/b.txt"));
    riftwii::Package both;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\" riftwii-controllers=\"classic\" riftwii-gc-controllers=\"nunchuk\" "
        "riftwii-layout=\"new.txt\" riftwii-gc-layout=\"old.txt\">"
        "<patch id=\"p\" riftwii-layout=\"pn.txt\" riftwii-gc-layout=\"po.txt\"/></wiidisc>",
        both, err));
    EXPECT_TRUE(both.warnings.empty());
    EXPECT_EQ(both.gc_controllers, std::string("classic"));
    EXPECT_EQ(both.gc_layout, std::string("new.txt"));
    EXPECT_EQ(both.patches["p"].gc_layout, std::string("pn.txt"));
    // A warning names the attribute as the pack wrote it.
    riftwii::Package old_bad;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\" riftwii-gc-controllers=\"bongos\"><patch id=\"p\"/></wiidisc>", old_bad, err));
    EXPECT_EQ(old_bad.warnings.size(), std::size_t(1));
    EXPECT_TRUE(old_bad.warnings.size() == 1 && old_bad.warnings[0].find("riftwii-gc-controllers") != std::string::npos);
}

// The layout of what is chosen: a chosen patch's over the pack's; a layout on
// a choice not picked counts for nothing (CodeRabbit CLI on 98cfea211: the
// controls-only launch check).
static void test_chosen_gc_layout() {
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\"><options><section name=\"S\"><option name=\"O\">"
        "<choice name=\"Plain\"><patch id=\"plain\"/></choice>"
        "<choice name=\"B\"><patch id=\"b\"/></choice></option></section></options>"
        "<patch id=\"plain\"/><patch id=\"b\" riftwii-layout=\"p/b.txt\"/></wiidisc>",
        pkg, err));
    EXPECT_TRUE(pkg.names_gc_layout());
    EXPECT_EQ(riftwii::chosen_gc_layout(pkg), std::string(""));  // nothing chosen
    pkg.options[0].selected = 1;
    EXPECT_EQ(riftwii::chosen_gc_layout(pkg), std::string(""));  // the plain choice: none
    pkg.options[0].selected = 2;
    EXPECT_EQ(riftwii::chosen_gc_layout(pkg), std::string("p/b.txt"));
    pkg.gc_layout = "p/a.txt";
    pkg.options[0].selected = 1;
    EXPECT_EQ(riftwii::chosen_gc_layout(pkg), std::string("p/a.txt"));  // the pack's
}

// What a network pack's copy brings for its layout: the chosen layout from
// the pack's folder and the gestures folder beside it; nothing when no layout
// is chosen or it climbs above the root (CodeRabbit on GitHub, 14 Dec: a
// controls-only network pack's layout was never copied).
static void test_chosen_gc_layout_files() {
    riftwii::Package pkg;
    std::string err, layout, gestures;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=\"1\"><options><section name=\"S\"><option name=\"O\">"
        "<choice name=\"Plain\"><patch id=\"plain\"/></choice>"
        "<choice name=\"B\"><patch id=\"b\"/></choice></option></section></options>"
        "<patch id=\"plain\"/><patch id=\"b\" riftwii-layout=\"pad/b.txt\"/></wiidisc>",
        pkg, err));
    layout = gestures = "stale";
    EXPECT_FALSE(riftwii::chosen_gc_layout_files(pkg, "/riivolution", layout, gestures));  // nothing chosen
    EXPECT_EQ(layout, std::string(""));
    EXPECT_EQ(gestures, std::string(""));
    pkg.options[0].selected = 2;
    EXPECT_TRUE(riftwii::chosen_gc_layout_files(pkg, "/riivolution", layout, gestures));
    EXPECT_EQ(layout, std::string("/riivolution/pad/b.txt"));
    EXPECT_EQ(gestures, std::string("/riivolution/pad/gestures"));
    pkg.gc_layout = "/layouts/a.txt";  // from the root, as Riivolution's paths may be
    pkg.options[0].selected = 1;
    EXPECT_TRUE(riftwii::chosen_gc_layout_files(pkg, "/riivolution", layout, gestures));
    EXPECT_EQ(layout, std::string("/layouts/a.txt"));
    EXPECT_EQ(gestures, std::string("/layouts/gestures"));
    pkg.gc_layout = "../../up.txt";  // above the root: no file
    EXPECT_FALSE(riftwii::chosen_gc_layout_files(pkg, "/riivolution", layout, gestures));
    EXPECT_EQ(layout, std::string(""));
    pkg.gc_layout = "..";  // the root itself: a folder, not a file
    EXPECT_FALSE(riftwii::chosen_gc_layout_files(pkg, "/riivolution", layout, gestures));
}

// A RiiFS.xml typed by hand: no quotation marks, curly ones, or no space
// between two attributes. Riivolution reads these.
static void test_attributes_typed_by_hand() {
    const char* const files[] = {
        "<?xml version=1.0?><wiidisc version=1 root=/mods><network protocol=riifs address=192.168.1.20 port=1200/></wiidisc>",
        "<wiidisc version=\"1\"root=\"/mods\"><network protocol=\"riifs\"address=\"192.168.1.20\"port='1200'/></wiidisc>",
        "<wiidisc version=\xE2\x80\x9C" "1\xE2\x80\x9D root=\"/mods\xE2\x80\x9D><!-- port=1 \"a -->\n"
        "<network protocol=\xE2\x80\x98riifs\xE2\x80\x99" "address= \xE2\x80\x9E" "192.168.1.20\" port=1200 /></wiidisc>",
    };
    for (const char* const file : files) {
        riftwii::Package pkg;
        std::string err;
        EXPECT_TRUE(riftwii::parse_package(file, pkg, err));
        EXPECT_EQ(pkg.root, std::string("/mods"));
        EXPECT_EQ(pkg.networks.size(), std::size_t(1));
        if (pkg.networks.size() != 1) continue;
        EXPECT_EQ(pkg.networks[0].address, std::string("192.168.1.20"));
        EXPECT_EQ(pkg.networks[0].port, std::uint16_t(1200));
    }
    // A proper value keeps its curly quotes, also in a file that needs mending.
    riftwii::Package pkg;
    std::string err;
    EXPECT_TRUE(riftwii::parse_package(
        "<wiidisc version=1><options><section name=\"Bob\xE2\x80\x99s = Pack\"><option name=\"Say \xE2\x80\x9Chi\xE2\x80\x9D\">"
        "<choice name=\"On\"><patch id=\"p\"/></choice></option></section></options><patch id=\"p\"/></wiidisc>", pkg, err));
    EXPECT_EQ(pkg.options.size(), std::size_t(1));
    if (pkg.options.size() == 1) {
        EXPECT_EQ(pkg.options[0].section, std::string("Bob\xE2\x80\x99s = Pack"));
        EXPECT_EQ(pkg.options[0].name, std::string("Say \xE2\x80\x9Chi\xE2\x80\x9D"));
    }
    // What could mean more than one thing is still refused, with the line.
    for (const char* const bad : {"<option name=My Mod/>", "<network address=\"192.168.1.20/>", "<network address=/>",
                                  "<network address= port=\"1\"/>", "<network address=192.168.1.20\"/>",
                                  "<network riifs address=\"192.168.1.20\"/>"}) {
        EXPECT_FALSE(riftwii::parse_package("<wiidisc version=\"1\">\n" + std::string(bad) + "\n</wiidisc>", pkg, err));
        EXPECT_TRUE(err.find("xml parse error on line ") == 0);
    }
}

int main() {
    test_attributes_typed_by_hand();
    test_successful();
    test_patch_gc_layout_attribute();
    test_chosen_gc_layout();
    test_chosen_gc_layout_files();
    test_older_attribute_names();
    test_gc_controllers_attribute();
    test_gc_layout_attribute();
    test_dolphin_compat();
    test_network();
    test_hex_overflow();
    test_unsupported();
    test_quoted_text_is_printable();
    test_duplicates();
    test_dtd_pi();
    test_empty();
    test_empty_optional_attributes_are_absent();
    test_refs_choices();
    test_mismatch();
    test_paths();
    test_empty_roots_inherit_defaults();
    test_atomic();
    test_ordered();
    test_limits();
    test_large_memory_values();
    test_wiidisc_region();
    test_comment_cdata_isolation();
    test_disc_path_validation();
    test_file_field_preservation();
    test_plan_without_order();
    test_dlc();
    test_select_choice();
    test_read_package();
    test_riivolution_rules();
    test_expansion_budget();
    if (g_failures == 0) {
        std::cout << "ALL PATCH TESTS PASSED" << std::endl;
        return 0;
    } else {
        std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
        return 1;
    }
}
