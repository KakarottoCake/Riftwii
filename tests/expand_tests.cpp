// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "patch_files.hpp"
#include "riftwii/expand.hpp"
#include "patch_provider.hpp"
#include "riftwii/byteorder.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) do { if (cond) { std::cerr << "FAILED: false expected for " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

// A provider that only lists: the expansion never opens anything.
class ListingProvider final : public riftwii::ContentProvider {
public:
    std::map<std::string, std::vector<riftwii::ExternalEntry>> dirs;
    riftwii::OpenStatus open_disc(const std::string&, std::unique_ptr<riftwii::ByteSource>&, std::string& error) override {
        error = "not expected";
        return riftwii::OpenStatus::IoError;
    }
    riftwii::OpenStatus open_external(const std::string&, std::unique_ptr<riftwii::ByteSource>&, std::string& error) override {
        error = "not expected";
        return riftwii::OpenStatus::IoError;
    }
    riftwii::OpenStatus list_external(const std::string& sd_dir, std::vector<riftwii::ExternalEntry>& out,
                                      std::string& error) override {
        auto it = dirs.find(sd_dir);
        if (it == dirs.end()) {
            error = "no such directory";
            return riftwii::OpenStatus::NotFound;
        }
        out = it->second;
        return riftwii::OpenStatus::Ok;
    }
    void add(const std::string& dir, const std::string& name, bool is_directory) {
        riftwii::ExternalEntry e;
        e.name = name;
        e.is_directory = is_directory;
        dirs[dir].push_back(e);
    }
};

static void AddEntries(riftwii::Fst& fst, std::vector<riftwii::FstNewFile> files,
                       const std::vector<std::string>& empty_dirs = {}) {
    std::string error;
    std::vector<std::uint32_t> indices;
    // Reserve a leaf for each empty folder, then give it a directory record on disc.
    for (const auto& path : empty_dirs) files.push_back({path, 0, 0});
    if (!fst.create_files(files, indices, error)) std::abort();
    if (empty_dirs.empty()) return;
    std::vector<std::uint8_t> image;
    if (!fst.serialize(image, error)) std::abort();
    for (const auto& path : empty_dirs) {
        const auto index = fst.find(path);
        if (index == riftwii::Fst::npos) std::abort();
        auto* entry = image.data() + 12 * index;
        entry[0] = 1;
        riftwii::put_be32(entry + 4, fst.entries()[index].parent);
        riftwii::put_be32(entry + 8, index + 1);
    }
    if (!riftwii::Fst::parse(image.data(), image.size(), true, fst, error)) std::abort();
}

// /Stage/a.arc /Stage/b.arc /Stage/sub/c.bin /sys.bin /Boot/x.bin /Boot/a.arc
static riftwii::Fst Disc() {
    std::vector<std::uint8_t> root(12, 0);
    root[0] = 1;
    root[11] = 1;  // one entry: the root
    riftwii::Fst fst;
    std::string err;
    if (!riftwii::Fst::parse(root.data(), root.size(), true, fst, err)) std::abort();
    AddEntries(fst, {{"/Stage/a.arc", 0x1000, 0x40}, {"/Stage/b.arc", 0x2000, 0x40},
                     {"/Stage/sub/c.bin", 0x3000, 0x40}, {"/sys.bin", 0x4000, 0x40},
                     {"/Boot/x.bin", 0x5000, 0x40}, {"/Boot/a.arc", 0x6000, 0x40}});
    return fst;
}

static ListingProvider Card() {
    ListingProvider p;
    // Deliberately unsorted and oddly cased.
    p.add("/mod/Stage", "sub", true);
    p.add("/mod/Stage", "new.arc", false);
    p.add("/mod/Stage", "B.ARC", false);
    p.add("/mod/Stage", "a.arc", false);
    // macOS leftovers, never patched in.
    p.add("/mod/Stage", "._a.arc", false);
    p.add("/mod/Stage", ".DS_Store", false);
    p.add("/mod/loose", "._SYS.BIN", false);
    p.add("/mod/Stage", "extra", true);
    p.add("/mod/Stage/sub", "d.bin", false);
    p.add("/mod/Stage/sub", "C.BIN", false);
    p.add("/mod/Stage/extra", "e.bin", false);
    p.add("/mod/loose", "SYS.BIN", false);
    p.add("/mod/loose", "a.arc", false);
    p.add("/mod/loose", "other.txt", false);
    p.add("/mod/loose", "nested", true);
    p.add("/mod/loose/nested", "x.bin", false);
    return p;
}

static riftwii::FolderPatch Folder(const std::string& disc, const std::string& external, bool recursive, bool create) {
    riftwii::FolderPatch f;
    f.disc = disc;
    f.external = external;
    f.recursive = recursive;
    f.create = create;
    return f;
}

static std::string Describe(const riftwii::FilePatch& f) {
    return f.disc + "<-" + f.external + (f.create ? " create" : "");
}

static void test_rooted() {
    riftwii::Fst fst = Disc();
    ListingProvider card = Card();
    riftwii::Plan plan;
    plan.folders.push_back(Folder("/stage", "/mod/Stage", true, false));
    plan.order.push_back({riftwii::PatchKind::Folder, 0});
    std::vector<riftwii::FilePatch> out;
    std::vector<std::string> notes;
    std::string err;
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    EXPECT_EQ(out.size(), std::size_t(3));
    if (out.size() == 3) {
        // Name order with case folded; the disc's spelling; "new.arc" and
        // "extra/" (not on the disc) skipped; sub/ walked.
        EXPECT_EQ(Describe(out[0]), std::string("/Stage/a.arc<-/mod/Stage/a.arc"));
        EXPECT_EQ(Describe(out[1]), std::string("/Stage/b.arc<-/mod/Stage/B.ARC"));
        EXPECT_EQ(Describe(out[2]), std::string("/Stage/sub/c.bin<-/mod/Stage/sub/C.BIN"));
        EXPECT_TRUE(out[0].resize);
        EXPECT_EQ(out[0].length, std::uint64_t(0));
        EXPECT_FALSE(out[0].is_filename);
    }
    EXPECT_EQ(notes.size(), std::size_t(1));
    if (!notes.empty()) EXPECT_EQ(notes[0], std::string("<folder /mod/Stage -> /stage>: 3 replaced, 0 created, 3 skipped"));

    // Not recursive: the subfolders are not entered.
    plan.folders[0].recursive = false;
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    EXPECT_EQ(out.size(), std::size_t(2));

    // create: the missing file and the missing folder's file are created,
    // with the patch's spelling for what does not exist yet.
    plan.folders[0].recursive = true;
    plan.folders[0].create = true;
    plan.folders[0].resize = false;
    plan.folders[0].length = 0x20;
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    EXPECT_EQ(out.size(), std::size_t(6));
    if (out.size() == 6) {
        EXPECT_EQ(Describe(out[0]), std::string("/Stage/a.arc<-/mod/Stage/a.arc"));
        EXPECT_EQ(Describe(out[1]), std::string("/Stage/b.arc<-/mod/Stage/B.ARC"));
        EXPECT_EQ(Describe(out[2]), std::string("/Stage/extra/e.bin<-/mod/Stage/extra/e.bin create"));
        EXPECT_EQ(Describe(out[3]), std::string("/Stage/new.arc<-/mod/Stage/new.arc create"));
        EXPECT_EQ(Describe(out[4]), std::string("/Stage/sub/c.bin<-/mod/Stage/sub/C.BIN"));
        EXPECT_EQ(Describe(out[5]), std::string("/Stage/sub/d.bin<-/mod/Stage/sub/d.bin create"));
        EXPECT_FALSE(out[5].resize);
        EXPECT_EQ(out[5].length, std::uint64_t(0x20));
    }

    // A rooted folder that is not on this disc is skipped without create.
    // Multi-region packages rely on this for their other regions' folders.
    // With create, the complete tree is created.
    plan.folders[0] = Folder("/Missing", "/mod/Stage", true, false);
    notes.clear();
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    EXPECT_TRUE(out.empty());
    EXPECT_EQ(notes.size(), std::size_t(1));
    if (!notes.empty()) {
        EXPECT_EQ(notes[0], std::string("<folder /mod/Stage -> /Missing>: 0 replaced, 0 created, 5 skipped"));
    }
    plan.folders[0].create = true;
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    EXPECT_EQ(out.size(), std::size_t(6));
    if (out.size() == 6) EXPECT_EQ(Describe(out[0]), std::string("/Missing/a.arc<-/mod/Stage/a.arc create"));

    // A rooted target that is a file is an error; a card folder that does
    // not exist is skipped with a note, as Riivolution skips it.
    plan.folders[0] = Folder("/sys.bin", "/mod/Stage", true, false);
    EXPECT_FALSE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    plan.folders[0] = Folder("/Stage", "/mod/nowhere", true, false);
    notes.clear();
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    EXPECT_TRUE(out.empty());
    EXPECT_EQ(notes.size(), std::size_t(1));
    if (!notes.empty()) EXPECT_TRUE(notes[0].find("not on the card, skipped") != std::string::npos);
    plan.folders[0] = Folder("", "/mod/nowhere", false, false);  // by-name search, same rule
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    EXPECT_TRUE(out.empty());

    // The root itself.
    plan.folders[0] = Folder("/", "/mod/loose", false, false);
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    EXPECT_EQ(out.size(), std::size_t(1));
    if (out.size() == 1) EXPECT_EQ(Describe(out[0]), std::string("/sys.bin<-/mod/loose/SYS.BIN"));

    // Trailing slashes (the parser rejects them on disc paths, but a plan
    // built in code may carry them) and the card's root as the external
    // folder never produce "//".
    plan.folders[0] = Folder("/Stage/", "/mod/Stage/", false, false);
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    EXPECT_EQ(out.size(), std::size_t(2));
    if (out.size() == 2) EXPECT_EQ(Describe(out[1]), std::string("/Stage/b.arc<-/mod/Stage/B.ARC"));
    card.add("/", "sys.bin", false);
    plan.folders[0] = Folder("/", "/", false, false);
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    EXPECT_EQ(out.size(), std::size_t(1));
    if (out.size() == 1) EXPECT_EQ(Describe(out[0]), std::string("/sys.bin<-/sys.bin"));

    // A card tree deeper than the walk allows is refused, not recursed.
    ListingProvider deep;
    std::string dir = "/deep";
    for (int level = 0; level < 40; ++level) {
        deep.add(dir, "d", true);
        dir += "/d";
    }
    deep.add(dir, "leaf.bin", false);
    plan.folders[0] = Folder("/Extra", "/deep", true, true);
    EXPECT_FALSE(riftwii::expand_plan(plan, fst, deep, out, notes, err));
}

static void test_by_name() {
    riftwii::Fst fst = Disc();
    AddEntries(fst, {{"/Stage/sub/X.BIN", 0x7000, 0x40}});
    ListingProvider card = Card();
    riftwii::Plan plan;
    plan.folders.push_back(Folder("", "/mod/loose", true, true));
    plan.order.push_back({riftwii::PatchKind::Folder, 0});
    std::vector<riftwii::FilePatch> out;
    std::vector<std::string> notes;
    std::string err;
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    // Stage precedes Boot even when its match is deeper and differs in case.
    // A search skips other.txt even with create set.
    EXPECT_EQ(out.size(), std::size_t(3));
    if (out.size() == 3) {
        EXPECT_EQ(Describe(out[0]), std::string("/Stage/a.arc<-/mod/loose/a.arc"));
        EXPECT_EQ(Describe(out[1]), std::string("/Stage/sub/X.BIN<-/mod/loose/nested/x.bin"));
        EXPECT_EQ(Describe(out[2]), std::string("/sys.bin<-/mod/loose/SYS.BIN"));
    }
    EXPECT_EQ(notes.size(), std::size_t(3));
    if (notes.size() == 3) {
        EXPECT_EQ(notes[0], std::string("<folder /mod/loose -> by name>: 3 replaced, 0 created, 1 skipped"));
        EXPECT_EQ(notes[1], std::string("several disc files are called 'a.arc', using the first: /Stage/a.arc"));
        EXPECT_EQ(notes[2], std::string("several disc files are called 'x.bin', using the first: /Stage/sub/X.BIN"));
        // The boot log keeps these where it leaves out the routine ones.
        EXPECT_TRUE(!riftwii::is_multiple_matches_note(notes[0]));
        EXPECT_TRUE(riftwii::is_multiple_matches_note(notes[1]) && riftwii::is_multiple_matches_note(notes[2]));
        EXPECT_TRUE(!riftwii::is_multiple_matches_note("no disc file is called 'a.arc', skipped"));
    }

    // Not recursive: nested/ is left alone.
    plan.folders[0].recursive = false;
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    EXPECT_EQ(out.size(), std::size_t(2));
    if (out.size() == 2) EXPECT_EQ(out[1].disc, std::string("/sys.bin"));
    plan.folders[0].recursive = true;

    // A bare name is a search too.
    plan.folders[0].disc = "loose";
    plan.folders[0].is_name = true;
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    EXPECT_EQ(out.size(), std::size_t(3));
    if (out.size() == 3) {
        EXPECT_EQ(out[0].disc, std::string("/Stage/a.arc"));
        EXPECT_EQ(out[1].disc, std::string("/Stage/sub/X.BIN"));
    }

    // main.dol is the executable, not an FST name: it stays a bare-name
    // patch for the compiler (CT-CODE packs ship it in such a folder).
    ListingProvider with_dol = Card();
    with_dol.add("/mod/loose", "MAIN.DOL", false);
    plan.folders[0] = Folder("", "/mod/loose", true, true);
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, with_dol, out, notes, err));
    EXPECT_EQ(out.size(), std::size_t(4));  // the three above and main.dol
    bool dol = false;
    for (const riftwii::FilePatch& f : out) {
        if (f.disc == "main.dol") dol = f.is_filename && f.external == "/mod/loose/MAIN.DOL";
    }
    EXPECT_TRUE(dol);
}

static void test_order_and_files() {
    riftwii::Fst fst = Disc();
    ListingProvider card = Card();
    riftwii::Plan plan;
    riftwii::FilePatch first;
    first.disc = "/Boot/x.bin";
    first.external = "/mod/x.bin";
    riftwii::FilePatch last;
    last.disc = "sys.bin";
    last.is_filename = true;
    last.external = "/mod/s.bin";
    plan.files.push_back(first);
    plan.files.push_back(last);
    plan.folders.push_back(Folder("/Stage/sub", "/mod/Stage/sub", true, false));
    riftwii::MemoryPatch mem;
    plan.memory.push_back(mem);
    plan.order = {riftwii::PatchStep{riftwii::PatchKind::File, 0}, riftwii::PatchStep{riftwii::PatchKind::Memory, 0},
                  riftwii::PatchStep{riftwii::PatchKind::Folder, 0}, riftwii::PatchStep{riftwii::PatchKind::File, 1}};
    std::vector<riftwii::FilePatch> out;
    std::vector<std::string> notes;
    std::string err;
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    EXPECT_EQ(out.size(), std::size_t(3));
    if (out.size() == 3) {
        EXPECT_EQ(Describe(out[0]), std::string("/Boot/x.bin<-/mod/x.bin"));
        EXPECT_EQ(Describe(out[1]), std::string("/Stage/sub/c.bin<-/mod/Stage/sub/C.BIN"));
        EXPECT_EQ(Describe(out[2]), std::string("sys.bin<-/mod/s.bin"));
        EXPECT_TRUE(out[2].is_filename);
    }

    // A provider that cannot list.
    class NoList final : public riftwii::ContentProvider {
        riftwii::OpenStatus open_disc(const std::string&, std::unique_ptr<riftwii::ByteSource>&, std::string&) override {
            return riftwii::OpenStatus::IoError;
        }
        riftwii::OpenStatus open_external(const std::string&, std::unique_ptr<riftwii::ByteSource>&, std::string&) override {
            return riftwii::OpenStatus::IoError;
        }
    } nolist;
    EXPECT_FALSE(riftwii::expand_plan(plan, fst, nolist, out, notes, err));
}

static void test_mac_metadata() {
    EXPECT_TRUE(riftwii::is_mac_metadata("._SB4E01.wbfs"));
    EXPECT_TRUE(riftwii::is_mac_metadata("._nmg.xml"));
    EXPECT_TRUE(riftwii::is_mac_metadata(".DS_Store"));
    EXPECT_TRUE(riftwii::is_mac_metadata(".Trashes"));
    EXPECT_FALSE(riftwii::is_mac_metadata("._"));
    EXPECT_FALSE(riftwii::is_mac_metadata("a._b"));
    EXPECT_FALSE(riftwii::is_mac_metadata(".hidden"));
    EXPECT_FALSE(riftwii::is_mac_metadata("SB4E01.wbfs"));
}

static void test_invalid_names() {
    riftwii::Fst fst = Disc();
    ListingProvider card;
    card.add("/mod/Stage", "a.arc", false);
    card.add("/mod/Stage", "b:colon.bin", false);
    card.add("/mod/Stage", "c{$d}.bin", false);
    card.add("/mod/Stage", "e$f.bin", false);
    card.add("/mod/Stage", "f{left.bin", false);
    card.add("/mod/Stage", "g}right.bin", false);
    card.add("/mod/Stage", std::string("h") + '\x7f' + "del.bin", false);
    riftwii::Plan plan;
    plan.folders.push_back(Folder("/Stage", "/mod/Stage", false, true));
    plan.order.push_back({riftwii::PatchKind::Folder, 0});
    std::vector<riftwii::FilePatch> out;
    std::vector<std::string> notes;
    std::string err;
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    for (const riftwii::FilePatch& f : out) {
        EXPECT_TRUE(f.disc.find(':') == std::string::npos);
        EXPECT_TRUE(f.disc.find('{') == std::string::npos);
        EXPECT_TRUE(f.external.find(':') == std::string::npos);
    }
    EXPECT_EQ(out.size(), std::size_t(1));
    if (out.size() == 1) EXPECT_EQ(out[0].disc, std::string("/Stage/a.arc"));
}

// The native listing through DirectoryProvider, on a directory made here.
static void test_native_listing() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "riftwii_expand_test";
    fs::remove_all(root);
    fs::create_directories(root / "sd" / "mod" / "Stage" / "sub");
    std::ofstream(root / "sd" / "mod" / "Stage" / "a.arc") << "a";
    std::ofstream(root / "sd" / "mod" / "Stage" / "sub" / "c.bin") << "c";
    riftwii::DirectoryProvider provider((root / "disc").string(), (root / "sd").string());
    std::vector<riftwii::ExternalEntry> entries;
    std::string err;
    EXPECT_TRUE(provider.list_external("/mod/Stage", entries, err) == riftwii::OpenStatus::Ok);
    EXPECT_EQ(entries.size(), std::size_t(2));
    bool saw_file = false, saw_dir = false;
    for (const auto& e : entries) {
        if (e.name == "a.arc" && !e.is_directory) saw_file = true;
        if (e.name == "sub" && e.is_directory) saw_dir = true;
    }
    EXPECT_TRUE(saw_file);
    EXPECT_TRUE(saw_dir);
    EXPECT_TRUE(provider.list_external("/mod/nowhere", entries, err) == riftwii::OpenStatus::NotFound);

    riftwii::Fst fst = Disc();
    riftwii::Plan plan;
    plan.folders.push_back(Folder("/Stage", "/mod/Stage", true, false));
    plan.order.push_back({riftwii::PatchKind::Folder, 0});
    std::vector<riftwii::FilePatch> out;
    std::vector<std::string> notes;
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, provider, out, notes, err));
    EXPECT_EQ(out.size(), std::size_t(2));
    if (out.size() == 2) {
        EXPECT_EQ(Describe(out[0]), std::string("/Stage/a.arc<-/mod/Stage/a.arc"));
        EXPECT_EQ(Describe(out[1]), std::string("/Stage/sub/c.bin<-/mod/Stage/sub/c.bin"));
    }
    fs::remove_all(root);
}

static void test_empty_plan_message() {
    riftwii::Fst fst = Disc();
    ListingProvider card = Card();
    // A folder whose files are all skipped (unknown names, create off, and
    // subfolders with recursive off) expands cleanly to nothing.
    riftwii::Plan plan;
    plan.folders.push_back(Folder("/Stage", "/mod/Stage", false, false));
    plan.order.push_back({riftwii::PatchKind::Folder, 0});
    card.dirs["/mod/Stage"].clear();
    card.add("/mod/Stage", "unknown.bin", false);
    card.add("/mod/Stage", "sub", true);
    std::vector<riftwii::FilePatch> out;
    std::vector<std::string> notes;
    std::string err;
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err));
    EXPECT_TRUE(out.empty());
    EXPECT_EQ(notes.size(), std::size_t(1));
    const std::string msg = riftwii::describe_empty_plan("sd:/riivolution/mod.xml", "RZDE01", plan, notes);
    EXPECT_TRUE(msg.find("sd:/riivolution/mod.xml") != std::string::npos);
    EXPECT_TRUE(msg.find("RZDE01") != std::string::npos);
    EXPECT_TRUE(msg.find("0 replaced") != std::string::npos);
    EXPECT_TRUE(msg.find("create=") != std::string::npos);
    // A plan with no steps at all is a different, precise message.
    riftwii::Plan bare;
    const std::string bare_msg =
        riftwii::describe_empty_plan("sd:/riivolution/mod.xml", "RZDE01", bare, std::vector<std::string>());
    EXPECT_TRUE(bare_msg.find("no patches selected") != std::string::npos);
    EXPECT_TRUE(bare_msg.find("RZDE01") != std::string::npos);
}

// Wii Party's folders, of a PAL disc: /locale/en_EU/mess.bin,
// /locale/en_EU/card_EU.bin, /locale/en_EU/UI_EU,
// /locale/en_EU/Menu_EUR, /bonus.bin, /EU_card_EUR.bin.
static riftwii::Fst PalDisc() {
    std::vector<std::uint8_t> root(12, 0);
    root[0] = 1;
    root[11] = 1;
    riftwii::Fst fst;
    std::string err;
    if (!riftwii::Fst::parse(root.data(), root.size(), true, fst, err)) std::abort();
    AddEntries(fst, {{"/locale/en_EU/mess.bin", 0x1000, 0x40}, {"/locale/en_EU/card_EU.bin", 0x2000, 0x40},
                     {"/bonus.bin", 0x3000, 0x40}, {"/EU_card_EUR.bin", 0x4000, 0x40}},
               {"/locale/en_EU/UI_EU", "/locale/en_EU/Menu_EUR"});
    return fst;
}

// "<regions the pack was made for>/<regions its files name>"
static std::string RegionsOf(const std::vector<riftwii::FolderPatch>& folders, ListingProvider& card) {
    const riftwii::Fst fst = PalDisc();
    riftwii::Plan plan;
    plan.folders = folders;
    const riftwii::PackRegions regions = riftwii::find_pack_regions(plan, fst, card);
    return regions.made_for + "/" + regions.named;
}

static void test_other_region() {
    // The tester's pack: another region's language folder.
    ListingProvider us;
    us.add("/mod", "locale", true);
    us.add("/mod/locale", "en_US", true);
    us.add("/mod/locale", "fr_US", true);  // this disc has no French: says nothing by itself
    us.add("/mod/locale/en_US", "mess.bin", false);
    us.dirs["/mod/locale/fr_US"].clear();
    EXPECT_EQ(RegionsOf({Folder("/", "/mod", true, false)}, us), std::string("E/E"));
    // The disc folder named in the XML itself.
    EXPECT_EQ(RegionsOf({Folder("/locale/en_US", "/mod/locale/en_US", true, false)}, us), std::string("E/E"));
    // Single files, in a folder and by name, whatever the letters' case.
    ListingProvider file;
    file.add("/mod", "CARD_jp.bin", false);
    EXPECT_EQ(RegionsOf({Folder("/locale/en_EU", "/mod", true, false)}, file), std::string("J/J"));
    EXPECT_EQ(RegionsOf({Folder("", "/mod", true, false)}, file), std::string("J/J"));
    // Files that only happen to be missing, of the right region or none.
    ListingProvider eu;
    eu.add("/mod", "locale", true);
    eu.add("/mod/locale", "en_EU", true);
        eu.add("/mod/locale/en_EU", "new.bin", false);
    EXPECT_EQ(RegionsOf({Folder("/", "/mod", true, false)}, eu), std::string("/P"));
    ListingProvider other;
    other.add("/mod", "bonkr.bin", false);     // "kr" inside a word
    other.add("/mod", "unknown_US.bin", false);  // no region of it on the disc
    EXPECT_EQ(RegionsOf({Folder("/", "/mod", true, false)}, other), std::string("/E"));

    // The disc folder's path or a file names its region twice, also in two ways.
    ListingProvider twice;
    twice.add("/mod", "a.bin", false);
    EXPECT_EQ(RegionsOf({Folder("/locale/en_US/UI_US", "/mod", true, false)}, twice), std::string("E/E"));
    EXPECT_EQ(RegionsOf({Folder("/locale/en_US/Menu_USA", "/mod", true, false)}, twice), std::string("E/E"));
    ListingProvider name_twice;
    name_twice.add("/mod", "US_card_USA.bin", false);
    EXPECT_EQ(RegionsOf({Folder("/", "/mod", true, false)}, name_twice), std::string("E/E"));
    // A pack with files for this disc's region too: both are named, so the
    // player isn't told that it is for another one.
    ListingProvider both;
    both.add("/mod", "card_US.bin", false);
    both.add("/mod", "card_EU_hd.bin", false);
    EXPECT_EQ(RegionsOf({Folder("/locale/en_EU", "/mod", true, false)}, both), std::string("E/PE"));

    // The same with this region's file in a folder the disc has, in one only
    // the pack has, where the disc has a file, and in a folder of its own.
    ListingProvider in_folders = us;
    in_folders.add("/mod/locale", "en_EU", true);
    in_folders.add("/mod/locale/en_EU", "unknown.bin", false);
    EXPECT_EQ(RegionsOf({Folder("/", "/mod", true, false)}, in_folders), std::string("E/PE"));
    ListingProvider unknown_folder = us;
    unknown_folder.add("/mod/locale/fr_US", "a_EU.bin", false);
    EXPECT_EQ(RegionsOf({Folder("/", "/mod", true, false)}, unknown_folder), std::string("E/EP"));
    ListingProvider kinds;
    kinds.add("/mod", "card_US.bin", false);
    kinds.add("/mod", "UI_EU", false);  // a folder on the disc
    EXPECT_EQ(RegionsOf({Folder("/locale/en_EU", "/mod", true, false)}, kinds), std::string("E/EP"));
    ListingProvider two = us;
    two.add("/mod2/en_EU", "unknown.bin", false);
    EXPECT_EQ(RegionsOf({Folder("/", "/mod", true, false), Folder("/locale", "/mod2/en_EU", true, false)}, two),
              std::string("E/EP"));
    // Folders the patch doesn't enter aren't looked into, and one that is not
    // on the card says nothing.
    EXPECT_EQ(RegionsOf({Folder("/", "/mod", false, false)}, us), std::string("/"));
    EXPECT_EQ(RegionsOf({Folder("/", "/gone", true, false)}, us), std::string("/"));

    // Thousands of files with no twin use up the reads of the file table; the
    // regions they name still count.
    ListingProvider many;
    for (unsigned i = 0; i < 2000; ++i) many.add("/mod", "a" + std::to_string(i) + "_US.bin", false);
    many.add("/mod", "card_US.bin", false);
    many.add("/mod", "z_JP.bin", false);
    EXPECT_EQ(RegionsOf({Folder("", "/mod", true, false)}, many), std::string("/EJ"));

    // Too many files to look at them all: one may be for this disc's region.
    for (unsigned i = 0; i < 4096; ++i) many.add("/mod/more", "d" + std::to_string(i) + ".bin", false);
    many.add("/mod/more", "z_EU.bin", false);
    EXPECT_EQ(RegionsOf({Folder("/locale/en_US", "/mod/more", true, false)}, many), std::string("/"));
    EXPECT_EQ(RegionsOf({Folder("/", "/mod", true, false), Folder("/locale/en_US", "/mod/more", true, false)}, many),
              std::string("/"));
    // The same for a folder inside the pack that can't be listed.
    ListingProvider unreadable = us;
    unreadable.dirs.erase("/mod/locale/fr_US");
    EXPECT_EQ(RegionsOf({Folder("/", "/mod", true, false)}, unreadable), std::string("/"));

    EXPECT_EQ(riftwii::region_of_game_id("SUPE01"), 'E');
    EXPECT_EQ(riftwii::region_of_game_id("SUPP01"), 'P');
    EXPECT_EQ(riftwii::region_of_game_id("RMCD01"), 'P');
    EXPECT_EQ(riftwii::region_of_game_id("SUPJ01"), 'J');
    EXPECT_EQ(riftwii::region_of_game_id("RMCK01"), 'K');
    EXPECT_EQ(riftwii::region_of_game_id("SUP"), '\0');
}

static void test_too_many_files() {
    riftwii::Fst fst = Disc();
    ListingProvider big;
    for (std::size_t i = 0; i < 32768 + 1; ++i) {
        big.add("/mod/Big", "f" + std::to_string(i) + ".bin", false);
    }
    riftwii::Plan plan;
    plan.folders.push_back(Folder("/Stage", "/mod/Big", false, true));
    plan.order.push_back({riftwii::PatchKind::Folder, 0});
    std::vector<riftwii::FilePatch> out;
    std::vector<std::string> notes;
    std::string err;
    EXPECT_FALSE(riftwii::expand_plan(plan, fst, big, out, notes, err));
    EXPECT_TRUE(err.find("too many files") != std::string::npos);
}

static void test_missing_selected_inputs() {
    const riftwii::Fst fst = Disc();
    riftwii::FilePatch patch;
    patch.disc = "/stage/A.ARC";
    EXPECT_TRUE(riftwii::file_patch_replaces_disc_file(patch, fst));
    patch.disc = "/OtherRegion/a.arc";
    EXPECT_FALSE(riftwii::file_patch_replaces_disc_file(patch, fst));
    patch.create = true;  // would only add a file: optional
    EXPECT_FALSE(riftwii::file_patch_replaces_disc_file(patch, fst));
    patch.disc = "/stage/A.ARC";  // creates over a file that is there: replaces it
    EXPECT_TRUE(riftwii::file_patch_replaces_disc_file(patch, fst));
    patch.is_filename = true;
    patch.disc = "missing.arc";
    EXPECT_FALSE(riftwii::file_patch_replaces_disc_file(patch, fst));
    patch.disc = "A.ARC";
    EXPECT_TRUE(riftwii::file_patch_replaces_disc_file(patch, fst));
    patch.disc = "MAIN.DOL";
    EXPECT_TRUE(riftwii::file_patch_replaces_disc_file(patch, fst));
    patch.is_filename = false;
    patch.disc = "/Stage";
    EXPECT_FALSE(riftwii::file_patch_replaces_disc_file(patch, fst));

    std::vector<riftwii::MissingModInput> missing;
    using Kind = riftwii::MissingModInputKind;
    EXPECT_TRUE(riftwii::record_missing_mod_input(missing, "pack.xml", "/mod/a.arc", Kind::File));
    EXPECT_TRUE(riftwii::record_missing_mod_input(missing, "pack.xml", "/mod/a.arc", Kind::File));
    EXPECT_EQ(missing.size(), 1u);
    EXPECT_TRUE(riftwii::record_missing_mod_input(missing, "pack.xml", "/mod/a.arc", Kind::Memory));
    EXPECT_TRUE(riftwii::record_missing_mod_input(missing, "other.xml", "/mod/a.arc", Kind::File));
    EXPECT_EQ(missing.size(), 3u);
    EXPECT_EQ(missing[0].pack, "pack.xml");
    EXPECT_EQ(missing[0].external, "/mod/a.arc");
    EXPECT_TRUE(missing[1].kind == Kind::Memory);
}

// A pack missing only a folder (Mario Kart Wii Deluxe's Race/Kart, which
// its download does not ship) is not asked about; a pack also missing a
// file keeps its folders in the question.
static void test_lone_missing_folders() {
    using Kind = riftwii::MissingModInputKind;
    std::vector<riftwii::MissingModInput> missing;
    EXPECT_TRUE(riftwii::record_missing_mod_input(missing, "deluxe.xml", "/mkwdx/Race/Kart", Kind::Folder));
    EXPECT_TRUE(riftwii::record_missing_mod_input(missing, "half.xml", "/half/Stage", Kind::Folder));
    EXPECT_TRUE(riftwii::record_missing_mod_input(missing, "half.xml", "/half/main.arc", Kind::File));
    EXPECT_TRUE(riftwii::record_missing_mod_input(missing, "code.xml", "/code/Sound", Kind::Folder));
    EXPECT_TRUE(riftwii::record_missing_mod_input(missing, "code.xml", "/code/loader.bin", Kind::Memory));
    riftwii::drop_lone_missing_folders(missing);
    EXPECT_EQ(missing.size(), 4u);
    EXPECT_EQ(missing[0].external, "/half/Stage");
    EXPECT_EQ(missing[1].external, "/half/main.arc");
    EXPECT_EQ(missing[2].external, "/code/Sound");
    EXPECT_EQ(missing[3].external, "/code/loader.bin");

    std::vector<riftwii::MissingModInput> only_folders;
    EXPECT_TRUE(riftwii::record_missing_mod_input(only_folders, "deluxe.xml", "/mkwdx/Race/Kart", Kind::Folder));
    riftwii::drop_lone_missing_folders(only_folders);
    EXPECT_TRUE(only_folders.empty());
}

// A pack's folders that are not there: the note names the device they were
// looked for on, and the ones this disc would take are listed for the
// missing-files question; another region's folder is not.
static void test_missing_folders() {
    riftwii::Fst fst = Disc();
    ListingProvider card = Card();
    riftwii::Plan plan;
    plan.folders.push_back(Folder("/Stage", "usb:/mod/gone", true, false));     // disc folder exists
    plan.folders.push_back(Folder("/EuGerman", "usb:/mod/german", true, false)); // not on this disc
    plan.folders.push_back(Folder("/New", "/mod/created/", true, true));        // would only create: optional
    plan.folders.push_back(Folder("", "/mod/byname", false, false));            // a search: always applies
    plan.folders.push_back(Folder("/Stage", "/mod/Stage", true, false));        // there
    for (std::size_t index = 0; index < plan.folders.size(); ++index) {
        plan.order.push_back({riftwii::PatchKind::Folder, index});
    }
    std::vector<riftwii::FilePatch> out;
    std::vector<std::string> notes;
    std::vector<std::string> missing;
    std::string err;
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err, &missing));
    EXPECT_EQ(notes.size(), std::size_t(5));
    if (notes.size() == 5) {
        EXPECT_EQ(notes[0], std::string("<folder usb:/mod/gone -> /Stage>: not on the USB drive, skipped"));
        EXPECT_EQ(notes[2], std::string("<folder /mod/created/ -> /New>: not on the card, skipped"));
        EXPECT_TRUE(riftwii::note_names_missing(notes[0]));
        EXPECT_TRUE(riftwii::note_names_missing(notes[2]));
        EXPECT_FALSE(riftwii::note_names_missing(notes[4]));
    }
    EXPECT_EQ(missing.size(), std::size_t(2));
    if (missing.size() == 2) {
        EXPECT_EQ(missing[0], std::string("usb:/mod/gone"));
        EXPECT_EQ(missing[1], std::string("/mod/byname"));
    }
    EXPECT_EQ(riftwii::not_on_device("usb:/mod/a.arc"), std::string("not on the USB drive"));
    EXPECT_EQ(riftwii::not_on_device("/mod/a.arc"), std::string("not on the card"));
}

// A create="true" folder whose disc folder holds no file it could replace
// only adds files, so its absence is optional, like Retro Rewind's Mission
// folder over Mario Kart Wii's empty /Race/MissionRun. One that could
// replace a disc file stays in the missing-files question.
static void test_missing_create_folders() {
    riftwii::Fst fst = Disc();
    std::string err;
    // The scan for a file directly inside Mixed must go past the first subfolder.
    AddEntries(fst, {{"/Deep/inner/d.bin", 0x7000, 0x40}, {"/Mixed/first/x.bin", 0x8000, 0x40},
                     {"/Mixed/later.bin", 0x9000, 0x40}}, {"/Empty"});
    ListingProvider card = Card();
    riftwii::Plan plan;
    plan.folders.push_back(Folder("/Empty", "/mod/mission", true, true));   // only adds: optional
    plan.folders.push_back(Folder("/Empty", "/mod/nocreate", true, false)); // no create: as before
    plan.folders.push_back(Folder("/Stage", "/mod/stage2", true, true));    // could replace a.arc
    plan.folders.push_back(Folder("/Deep", "/mod/deep", true, true));       // could replace inner/d.bin
    plan.folders.push_back(Folder("/Deep", "/mod/shallow", false, true));   // no file directly inside
    plan.folders.push_back(Folder("/Stage", "/mod/stage3", false, true));   // a.arc directly inside
    plan.folders.push_back(Folder("/Mixed", "/mod/mixed", false, true));    // later.bin after first/
    for (std::size_t index = 0; index < plan.folders.size(); ++index) {
        plan.order.push_back({riftwii::PatchKind::Folder, index});
    }
    std::vector<riftwii::FilePatch> out;
    std::vector<std::string> notes;
    std::vector<std::string> missing;
    EXPECT_TRUE(riftwii::expand_plan(plan, fst, card, out, notes, err, &missing));
    EXPECT_EQ(notes.size(), std::size_t(7));
    for (const std::string& n : notes) EXPECT_TRUE(riftwii::note_names_missing(n));
    EXPECT_EQ(missing.size(), std::size_t(5));
    if (missing.size() == 5) {
        EXPECT_EQ(missing[0], std::string("/mod/nocreate"));
        EXPECT_EQ(missing[1], std::string("/mod/stage2"));
        EXPECT_EQ(missing[2], std::string("/mod/deep"));
        EXPECT_EQ(missing[3], std::string("/mod/stage3"));
        EXPECT_EQ(missing[4], std::string("/mod/mixed"));
    }
}

int main() {
    test_missing_folders();
    test_lone_missing_folders();
    test_missing_create_folders();
    test_missing_selected_inputs();
    test_rooted();
    test_by_name();
    test_order_and_files();
    test_native_listing();
    test_mac_metadata();
    test_invalid_names();
    test_empty_plan_message();
    test_other_region();
    test_too_many_files();
    if (g_failures == 0) {
        std::cout << "ALL EXPAND TESTS PASSED" << std::endl;
        return 0;
    }
    std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
    return 1;
}
