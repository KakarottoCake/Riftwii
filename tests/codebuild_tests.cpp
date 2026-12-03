// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Code builds: gameconfig.txt, the code handler's hooks and relocated code
// list (the WiiRD debugger handlers' too), joined code lists, and code
// builds in the launch model. Takes the source tree's root, for the
// handlers RiftWii ships (vendor-gecko).
#include "riftwii/cheats.hpp"
#include "riftwii/codehook.hpp"
#include "riftwii/gameconfig.hpp"
#include "riftwii/launch.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) do { if (cond) { std::cerr << "FAILED: false expected for " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;
using Bytes = std::vector<std::uint8_t>;

namespace {

void put(Bytes& b, std::uint32_t v) {
    b.push_back(static_cast<std::uint8_t>(v >> 24));
    b.push_back(static_cast<std::uint8_t>(v >> 16));
    b.push_back(static_cast<std::uint8_t>(v >> 8));
    b.push_back(static_cast<std::uint8_t>(v));
}

std::uint32_t get(const Bytes& b, std::size_t at) {
    return (std::uint32_t(b[at]) << 24) | (std::uint32_t(b[at + 1]) << 16) | (std::uint32_t(b[at + 2]) << 8) | b[at + 3];
}

Bytes gct(std::initializer_list<std::uint32_t> words) {
    Bytes b;
    put(b, 0x00D0C0DE);
    put(b, 0x00D0C0DE);
    for (std::uint32_t w : words) put(b, w);
    put(b, 0xF0000000);
    put(b, 0);
    return b;
}

// A Project+ build's gameconfig.txt, as it ships.
const char* kProjectPlusConfig =
    "RSBE01:\n"
    "codeliststart = 80566528\n"
    "codelistend = 80597800\n"
    "hooktype = 7\n"
    "poke(800042B8, 60000000)\n"
    "pokeifequal(803E9930, 4BFECA1D, 803E9930, 60000000)\n";

void test_gameconfig() {
    GameConfig c = parse_gameconfig(kProjectPlusConfig, "RSBE01");
    EXPECT_TRUE(c.found);
    EXPECT_EQ(c.codelist_start, 0x80566528u);
    EXPECT_EQ(c.codelist_end, 0x80597800u);
    EXPECT_EQ(c.hooktype, 7);
    EXPECT_EQ(c.pokes.size(), 2u);
    EXPECT_FALSE(c.pokes[0].conditional);
    EXPECT_EQ(c.pokes[0].address, 0x800042B8u);
    EXPECT_EQ(c.pokes[0].value, 0x60000000u);
    EXPECT_TRUE(c.pokes[1].conditional);
    EXPECT_EQ(c.pokes[1].check_address, 0x803E9930u);
    EXPECT_EQ(c.pokes[1].check_value, 0x4BFECA1Du);
    EXPECT_TRUE(c.ignored.empty());
    // Another game: nothing.
    c = parse_gameconfig(kProjectPlusConfig, "RMCE01");
    EXPECT_FALSE(c.found);
    EXPECT_TRUE(c.pokes.empty());
    // Sections by prefix, comments, 0x, CRLF, unknown lines kept aside.
    c = parse_gameconfig("# hello\r\nRSB:\r\nhooktype = 1 # retrace\r\ncodeliststart = 0x80570000\r\nfoo = bar\r\n"
                         "RMCE01:\r\npoke(80001000, 1)\r\n",
                         "RSBE01");
    EXPECT_TRUE(c.found);
    EXPECT_EQ(c.hooktype, 1);
    EXPECT_EQ(c.codelist_start, 0x80570000u);
    EXPECT_TRUE(c.pokes.empty());
    EXPECT_EQ(c.ignored.size(), 1u);
    // Project+'s gc.txt: '?' matches any character.
    c = parse_gameconfig("RSBE??:\ncodeliststart = 80566528\ncodelistend = 80580000\nhooktype = 7\n", "RSBE01");
    EXPECT_TRUE(c.found);
    EXPECT_EQ(c.codelist_end, 0x80580000u);
    EXPECT_FALSE(parse_gameconfig("RSBE??:\nhooktype = 7\n", "RSBP01").found);
    EXPECT_FALSE(parse_gameconfig("RSBE??:\nhooktype = 7\n", "RSBE").found);
    // A bad poke is set aside, not half read.
    c = parse_gameconfig("RSBE01:\npoke(80001000)\npoke(8000100G, 1)\n", "RSBE01");
    EXPECT_TRUE(c.pokes.empty());
    EXPECT_EQ(c.ignored.size(), 2u);
}

void test_hooks() {
    // A made-up text: the audio frame pattern, then a few words, then blr.
    Bytes text;
    put(text, 0x60000000);
    for (std::uint32_t w : {0x3800000Eu, 0x7FE3FB78u, 0xB0050000u, 0x38800080u, 0x60000000u, 0x4E800020u}) put(text, w);
    put(text, 0x7CE33B78);  // the retrace pattern's first word only
    std::vector<CodeRange> ranges{{0x80200000, text.data(), text.size()}};
    EXPECT_EQ(find_code_hook(ranges, CodeHook::AudioFrame), 0x80200018u);
    EXPECT_EQ(find_code_hook(ranges, CodeHook::Retrace), 0u);
    EXPECT_EQ(find_cheat_hook(ranges), 0u);
    Bytes vi;
    for (std::uint32_t w : {0x7CE33B78u, 0x38870034u, 0x38A70038u, 0x38C7004Cu, 0x4E800020u}) put(vi, w);
    std::vector<CodeRange> vr{{0x801E99F4, vi.data(), vi.size()}};
    EXPECT_EQ(find_cheat_hook(vr), 0x801E9A04u);
    EXPECT_EQ(find_code_hook(vr, CodeHook::AudioFrame), 0u);
    // A GameCube SDK's retrace handler: its check of the second display
    // interrupt, the callbacks it calls (blrl, not its end), then its blr.
    Bytes gc;
    for (std::uint32_t w : {0x3C60CC00u, 0xA4832034u, 0x54800421u, 0x41820010u, 0x7D8803A6u, 0x4E800021u,
                            0x7C0803A6u, 0x4E800020u})
        put(gc, w);
    std::vector<CodeRange> gr{{0x8034ED58, gc.data(), gc.size()}};
    EXPECT_EQ(find_gc_cheat_hook(gr), 0x8034ED74u);
    EXPECT_EQ(find_cheat_hook(gr), 0u);  // a Wii game's search does not take it
    // A GameCube game built like a Wii one: the Wii pattern as a fallback.
    EXPECT_EQ(find_gc_cheat_hook(vr), 0x801E9A04u);
    EXPECT_EQ(find_gc_cheat_hook(ranges), 0u);
    EXPECT_EQ(code_hook_pattern(CodeHook::GcRetrace)[1], 0xA4832034u);
}

void test_dol_jumps() {
    Bytes text;
    put(text, 0x60000000);
    for (std::uint32_t w : {0x7C0004ACu, 0x4C00012Cu, 0x7FE903A6u, 0x4E800420u}) put(text, w);
    for (std::uint32_t w : {0x7C0004ACu, 0x4C00012Cu, 0x7FE903A6u, 0x4E800421u}) put(text, w);  // bctrl: not it
    std::vector<CodeRange> ranges{{0x80300000, text.data(), text.size()}};
    const std::vector<std::uint32_t> jumps = find_dol_jumps(ranges);
    EXPECT_EQ(jumps.size(), 1u);
    if (!jumps.empty()) EXPECT_EQ(jumps[0], 0x80300010u);
    EXPECT_EQ(encode_b(0x80300010, kDolSwitchStub), 0x48000000u | ((kDolSwitchStub - 0x80300010u) & 0x03FFFFFCu));
    EXPECT_EQ(code_hook_pattern(CodeHook::Retrace)[0], 0x7CE33B78u);
    EXPECT_EQ(code_hook_pattern(CodeHook::AudioFrame)[0], 0x3800000Eu);
}

// A Sylverant-patched Phantasy Star Online branches to the handler's
// entry itself: found whether the branch links or not, and nothing
// found in a game that only branches elsewhere.
void test_builtin_handler_branch() {
    Bytes text;
    put(text, 0x60000000);
    put(text, encode_b(0x80300004, 0x80300000));  // b elsewhere
    put(text, encode_b(0x80300008, kCodeHandlerEntry) | 1u);  // bl to the entry
    put(text, encode_b(0x8030000C, kCodeHandlerEntry));  // b to the entry
    std::vector<CodeRange> ranges{{0x80300000, text.data(), text.size()}};
    EXPECT_EQ(find_builtin_handler_branch(ranges), 0x80300008u);
    Bytes plain;
    put(plain, 0x60000000);
    put(plain, encode_b(0x80300004, kCodeHandlerAddress));  // the handler's start, not its entry
    std::vector<CodeRange> none{{0x80300000, plain.data(), plain.size()}};
    EXPECT_EQ(find_builtin_handler_branch(none), 0u);
    // A plain `b` alone is found too.
    Bytes only_b;
    put(only_b, 0x60000000);
    put(only_b, encode_b(0x80300004, kCodeHandlerEntry));
    std::vector<CodeRange> b_range{{0x80300000, only_b.data(), only_b.size()}};
    EXPECT_EQ(find_builtin_handler_branch(b_range), 0x80300004u);
    // The same bits with AA set are an absolute branch somewhere else: not it.
    Bytes absolute;
    put(absolute, encode_b(0x80300000, kCodeHandlerEntry) | 2u);
    std::vector<CodeRange> absolute_range{{0x80300000, absolute.data(), absolute.size()}};
    EXPECT_EQ(find_builtin_handler_branch(absolute_range), 0u);
    // A branch in a later text section, after one with none.
    Bytes later;
    put(later, 0x60000000);
    put(later, encode_b(0x80400004, kCodeHandlerEntry) | 1u);
    std::vector<CodeRange> two{{0x80300000, plain.data(), plain.size()}, {0x80400000, later.data(), later.size()}};
    EXPECT_EQ(find_builtin_handler_branch(two), 0x80400004u);
}

void test_relocate() {
    Bytes handler(0x200, 0);
    handler[0x104] = 0x3D; handler[0x105] = 0xE0; handler[0x106] = 0x80; handler[0x107] = 0x00;
    handler[0x108] = 0x61; handler[0x109] = 0xEF; handler[0x10A] = 0x22; handler[0x10B] = 0xA8;
    EXPECT_TRUE(relocate_code_list(handler.data(), handler.size(), 0x80566528));
    EXPECT_EQ(get(handler, 0x104), 0x3DE08056u);
    EXPECT_EQ(get(handler, 0x108), 0x61EF6528u);
    // Not the expected instructions any more: refused, untouched.
    const Bytes before = handler;
    EXPECT_FALSE(relocate_code_list(handler.data(), handler.size(), 0x80570000));
    EXPECT_TRUE(handler == before);
    EXPECT_FALSE(relocate_code_list(handler.data(), 0x100, 0x80570000));
}

Bytes read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// The shipped debugger handlers (slot B and slot A): the entry, list and
// pause word install_cheats uses are where these bytes have them.
void test_debugger_handlers(const std::string& root) {
    for (const char* name : {"codehandler.bin", "codehandlerslota.bin"}) {
        Bytes handler = read_file(root + "/vendor-gecko/" + name);
        EXPECT_EQ(handler.size(), 4288u);
        if (handler.size() != 4288) continue;
        // The entry's first instruction, stwu r1,-168(r1), as in the plain handler.
        EXPECT_EQ(get(handler, kCodeHandlerEntry - kCodeHandlerAddress), 0x9421FF58u);
        // The handler's own pointer to the word it reads its pause state from.
        EXPECT_EQ(get(handler, 8), kDebuggerPauseFlag);
        EXPECT_EQ(get(handler, kDebuggerPauseFlag - kCodeHandlerAddress), 0u);
        // The list starts in the last 8 bytes, its own empty one.
        EXPECT_EQ(kDebuggerCodeListAddress - kCodeHandlerAddress + 8, handler.size());
        EXPECT_TRUE(relocate_debugger_code_list(handler.data(), handler.size(), 0x80566528));
        EXPECT_EQ(get(handler, 0x4DC), 0x3D808056u);  // lis r12
        EXPECT_EQ(get(handler, 0x4E0), 0x618C6528u);  // ori r12
        EXPECT_EQ(get(handler, 0x758), 0x3DE08056u);  // lis r15
        EXPECT_EQ(get(handler, 0x75C), 0x61EF6528u);  // ori r15
        // Moved already: the second time finds other words and leaves it.
        const Bytes before = handler;
        EXPECT_FALSE(relocate_debugger_code_list(handler.data(), handler.size(), 0x80570000));
        EXPECT_TRUE(handler == before);
        // The plain handler's place for its list is not the debugger's.
        EXPECT_FALSE(relocate_code_list(handler.data(), handler.size(), 0x80570000));
    }
    Bytes plain = read_file(root + "/vendor-gecko/codehandleronly.bin");
    EXPECT_FALSE(relocate_debugger_code_list(plain.data(), plain.size(), 0x80570000));
}

void test_runs_before_start() {
    // A tester's Mario Kart Wii cheats: 04 writes and a C2 insertion.
    const Bytes remap = gct({0x041C87C0, 0x38000000, 0x041C87CC, 0x38000000, 0xC21C87E4, 0x00000002, 0x7003DD5B,
                             0x70040020, 0x60000000, 0x00000000, 0x0451E468, 0x38000001});
    // The loader's range, kept out of the codes' writes.
    const std::uint32_t lo = 0x80A00000, hi = 0x81800000;
    const auto runs = [&](const Bytes& list) { return gct_runs_before_start(list, {{lo, hi}}); };
    EXPECT_TRUE(runs(remap));
    // A string write and an E2.
    EXPECT_TRUE(runs(gct({0x06001000, 0x00000005, 0x11223344, 0x55000000, 0xE2000001, 0x00000000})));
    // A condition reads memory the game hasn't set up yet.
    EXPECT_FALSE(runs(gct({0x28345678, 0x00000800, 0x04001000, 0x00000001, 0xE2000001, 0x00000000})));
    EXPECT_TRUE(runs(gct({})));
    // Runs instructions itself.
    EXPECT_FALSE(runs(gct({0xC0000000, 0x00000001, 0x4E800020, 0x00000000})));
    // With the loader's MEM2 (0x90800000 up: its stack, code and heap) kept
    // out too: an E0 that moves the base to MEM2, then 64 KiB of zeros at
    // 0x90819000, over the main thread's stack, waits for the game; the
    // same write low in MEM2, where the game's arena starts, still runs.
    const auto runs_both = [&](const Bytes& list) {
        return gct_runs_before_start(list, {{lo, hi}, {0x90800000u, 0x94000000u}});
    };
    const Bytes over_stack = gct({0xE0000000, 0x90000000, 0x00819000, 0xFFFF0000});
    EXPECT_TRUE(runs(over_stack));
    EXPECT_FALSE(runs_both(over_stack));
    EXPECT_TRUE(runs_both(gct({0xE0000000, 0x90000000, 0x00001000, 0x00FF0000})));
    EXPECT_TRUE(runs_both(remap));
    // A write through the pointer, and a load of it from the game's memory.
    EXPECT_FALSE(runs(gct({0x14000010, 0x00000001})));
    EXPECT_FALSE(runs(gct({0x48000000, 0x80001234})));
    // A search that keeps what it found, and a serial write.
    EXPECT_FALSE(runs(gct({0xF6000001, 0x80008180, 0x38000000, 0x00000000})));
    EXPECT_FALSE(runs(gct({0x08001000, 0x00000001, 0x20010004, 0x00000001})));
    // A C2 with no instructions (the handler's branch back would land on
    // the next code).
    EXPECT_FALSE(runs(gct({0xC21C87E4, 0x00000000, 0x04001000, 0x00000001})));
    // A C2 whose lines run past the list's end, and no list at all.
    EXPECT_FALSE(runs(gct({0xC2001000, 0x00000004, 0x60000000, 0x00000000})));
    EXPECT_FALSE(runs(Bytes{}));
    // Counts that would wrap round a 32-bit size: refused, not looped on.
    EXPECT_FALSE(runs(gct({0xC2001000, 0xFFFFFFFF, 0x60000000, 0x00000000})));
    EXPECT_FALSE(runs(gct({0x06001000, 0xFFFFFFFF, 0x11223344, 0x55667788})));
    // Writes into the loader: a word at its start, a branch in it, bytes
    // running into it, and one after E0 set a base (kept to its top seven
    // bits, so 0x80A00000 is 0x80000000 and its 0x10 is low memory).
    EXPECT_FALSE(runs(gct({0x04A00000, 0x60000000})));
    EXPECT_FALSE(runs(gct({0xC3000010, 0x00000001, 0x60000000, 0x00000000})));
    EXPECT_FALSE(runs(gct({0x009FFFFE, 0x00040011})));
    EXPECT_FALSE(runs(gct({0xE0000000, 0x80A00000, 0x04A00010, 0x00000001})));
    EXPECT_TRUE(runs(gct({0xE0000000, 0x80A00000, 0x04000010, 0x00000001})));
    // A base above the loader that the handler masks back to 0x80000000,
    // and a word write aligned down into the loader.
    EXPECT_FALSE(runs(gct({0xE0000000, 0x81800000, 0x04A00000, 0x00000001})));
    EXPECT_FALSE(runs(gct({0x04A00002, 0x00000001})));
    EXPECT_FALSE(runs(gct({0xC2A00002, 0x00000001, 0x60000000, 0x00000000})));
    // The loader through its uncached address, and a write to no memory
    // at all (above MEM1's end, or a base of 0).
    EXPECT_FALSE(runs(gct({0xE0000000, 0xC0000000, 0x04A00000, 0x00000001})));
    EXPECT_FALSE(runs(gct({0x05800000, 0x00000001})));
    EXPECT_FALSE(runs(gct({0xE0000000, 0x01000000, 0x04001000, 0x00000001})));
    // Right up to the loader, and MEM2, cached and not.
    EXPECT_TRUE(runs(gct({0x049FFFFC, 0x00000001})));
    EXPECT_TRUE(runs(gct({0xE0000000, 0x90000000, 0x04001000, 0x00000001})));
    EXPECT_TRUE(runs(gct({0xE0000000, 0xD0000000, 0x04001000, 0x00000001})));
}

void test_join() {
    const Bytes a = gct({0x04000000, 0x1}), b = gct({0x04000004, 0x2, 0x04000008, 0x3});
    EXPECT_TRUE(valid_gct(a));
    EXPECT_TRUE(valid_gct(b));
    const Bytes j = join_gct(a, b);
    EXPECT_TRUE(valid_gct(j));
    EXPECT_EQ(j.size(), a.size() + b.size() - 16);
    EXPECT_EQ(get(j, 8), 0x04000000u);
    EXPECT_EQ(get(j, 16), 0x04000004u);
    EXPECT_TRUE(join_gct(a, {}) == a);
    EXPECT_TRUE(join_gct({}, b) == b);
    Bytes bad = a;
    bad.pop_back();
    EXPECT_FALSE(valid_gct(bad));
    EXPECT_FALSE(valid_gct(Bytes{0, 0xD0, 0xC0, 0xDE}));
}

void test_model() {
    DiscIdentity brawl;
    brawl.id = "RSBE01";
    LaunchModel m;
    m.add_code_build("rex_/RSBE01.GCT", "sd:/rex_", "sd:/rex_/RSBE01.GCT", "RSBE01", &brawl);
    m.add_code_build("pm/RMCE01.GCT", "sd:/pm", "sd:/pm/RMCE01.GCT", "RMCE01", &brawl);
    EXPECT_EQ(m.packages.size(), 2u);
    EXPECT_TRUE(m.packages[0].code_build());
    EXPECT_TRUE(show_package(m.packages[0]));
    EXPECT_FALSE(show_package(m.packages[1]));  // another game's
    EXPECT_TRUE(m.code_builds().empty());
    EXPECT_TRUE(m.set_enabled(0, true));
    EXPECT_FALSE(m.set_enabled(1, true));
    EXPECT_EQ(m.code_builds().size(), 1u);
    EXPECT_EQ(m.code_builds()[0]->gct_path, std::string("sd:/rex_/RSBE01.GCT"));
    // Never compiled: no Riivolution work, so a plain boot.
    EXPECT_TRUE(m.selections().empty());
    EXPECT_FALSE(needs_launch_pipeline(!m.selections().empty(), m.save_mode));
    // Remembered like a pack.
    const std::string saved = m.save();
    LaunchModel again;
    again.add_code_build("rex_/RSBE01.GCT", "sd:/rex_", "sd:/rex_/RSBE01.GCT", "RSBE01", &brawl);
    again.restore(saved);
    EXPECT_EQ(again.code_builds().size(), 1u);

    PackIndex index;
    EXPECT_FALSE(index.has_packs("RSBE01"));
    index.add_game("RSBE01");
    EXPECT_TRUE(index.has_packs("RSBE01"));
    EXPECT_FALSE(index.has_packs("RMCE01"));
}


// A code build's looser check: everything runs first unless a code writes
// into RiftWii's MEM2 (0x90800000 up).
void test_keeps_clear_of() {
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> loader = {{0x90800000u, 0x94000000u}};
    const auto clear = [&](const Bytes& list) { return gct_keeps_clear_of(list, loader); };
    // What a player's cheats may not do before the game, a build may: a
    // condition, C0 instructions, a pointer write and a load from memory.
    EXPECT_TRUE(clear(gct({0x28345678, 0x00000800, 0x04001000, 0x00000001, 0xE2000001, 0x00000000})));
    EXPECT_TRUE(clear(gct({0xC0000000, 0x00000001, 0x4E800020, 0x00000000})));
    EXPECT_TRUE(clear(gct({0x14000010, 0x00000001, 0x48000000, 0x80001234, 0x14000010, 0x00000001})));
    // The default base and pointer can't reach MEM2 (0x80000000 plus at
    // most 0x01FFFFFF), the 0x01000000 bit included.
    EXPECT_TRUE(clear(gct({0x05FFFFFC, 0xFFFFFFFF})));
    // The base moved to MEM2 by an E0, then a write over the main stack:
    // held back; the same write low in MEM2 (the game's arena) is not.
    EXPECT_FALSE(clear(gct({0xE0000000, 0x90000000, 0x00819000, 0xFFFF0000})));
    EXPECT_TRUE(clear(gct({0xE0000000, 0x90000000, 0x00001000, 0x00FF0000})));
    // The pointer set to MEM2 by an E0's low half or a 4A, then a po write.
    EXPECT_FALSE(clear(gct({0xE0000000, 0x00009080, 0x14000010, 0x00000001})));
    EXPECT_FALSE(clear(gct({0x4A000000, 0x90900000, 0x14000010, 0x00000001})));
    // A 42 that sets the base, then a C2 there (the handler keeps the
    // base's top seven bits, the code adds the rest); an uncached address too.
    EXPECT_FALSE(clear(gct({0x42000000, 0x90A00000, 0xC2A00010, 0x00000001, 0x60000000, 0x00000000})));
    EXPECT_FALSE(clear(gct({0xE0000000, 0xD0A00000, 0x04A00010, 0x00000001})));
    // A pointer loaded from memory: the game's, not judged.
    EXPECT_TRUE(clear(gct({0x48000000, 0x80001234, 0x14000010, 0x00000001})));
    // A serial write from 8 bytes under 0x90800000: three 4-byte writes 8
    // bytes apart reach past it; from 32 under, two stop short.
    EXPECT_FALSE(clear(gct({0xE0000000, 0x90000000, 0x087FFFF8, 0x00000001, 0x20020008, 0x00000000})));
    EXPECT_TRUE(clear(gct({0xE0000000, 0x90000000, 0x087FFFE0, 0x00000001, 0x20010008, 0x00000000})));
    // Not a whole list, or a code it can't walk past (a C2 longer than the list).
    EXPECT_FALSE(clear(Bytes{0x00, 0xD0, 0xC0, 0xDE}));
    EXPECT_FALSE(clear(gct({0xC2000010, 0x00000005, 0x60000000, 0x00000000})));
    EXPECT_TRUE(clear(gct({})));
    // An E2 that moves the pointer to MEM2, then a po write: held back.
    EXPECT_FALSE(clear(gct({0xE2000000, 0x00009090, 0x14000010, 0x00000001})));
    // After a search the pointer is what it found: not judged, so a po
    // write that would hit MEM2 with the old pointer no longer counts.
    EXPECT_TRUE(clear(gct({0x4A000000, 0x90900000, 0xF6000001, 0x80008180, 0x38000000, 0x00000000,
                           0x14000010, 0x00000001})));
    // A store of the base or pointer at the base plus the value: from the
    // default base, 0x10800000 on is RiftWii's MEM2 (the sum cut to 32 bits
    // as the handler adds it); 0x1800 is low MEM1.
    EXPECT_FALSE(clear(gct({0x44000000, 0x10800000})));
    EXPECT_FALSE(clear(gct({0x4C000000, 0x10A00000})));
    EXPECT_TRUE(clear(gct({0x44000000, 0x00001800})));
    // With the base moved to MEM2 by a 42, a small offset lands there too;
    // after a 40 (the base read from memory) it isn't judged.
    EXPECT_FALSE(clear(gct({0x42000000, 0x90000000, 0x44000000, 0x00900000})));
    EXPECT_TRUE(clear(gct({0x40000000, 0x80001234, 0x44000000, 0x10800000})));
    // A code switched off by a goto (as a Wii U's REX builds have): its
    // instructions are stepped over, not read as codes.
    EXPECT_TRUE(clear(gct({0x66200002, 0x00000000, 0x7D9CE2A6, 0x7C0802A6, 0x4E800020, 0x00000000,
                           0x04001000, 0x00000001})));
    EXPECT_FALSE(clear(gct({0x66200000, 0x00000000})));
    // A whole REX-style list through switch_off_slot_b_codes, then the check.
    Bytes rex = gct({0xC2001000, 0x00000002, 0x3C60CC00, 0x80636814, 0x60000000, 0x00000000});
    EXPECT_FALSE(switch_off_slot_b_codes(rex, nullptr).empty());
    EXPECT_TRUE(clear(rex));
    // A zero-byte string writes nothing, even strictly inside the range.
    EXPECT_TRUE(gct_keeps_clear_of(gct({0xE0000000, 0x90000000, 0x06900000, 0x00000000}), loader));
    // A goto that isn't the unconditional one, a return and a gosub.
    EXPECT_FALSE(clear(gct({0x66000001, 0x00000000, 0x04001000, 0x00000001, 0x04001000, 0x00000001})));
    EXPECT_FALSE(clear(gct({0x64200000, 0x00000000})));
    // DE is a one-line condition, like CE.
    EXPECT_TRUE(clear(gct({0xDE000000, 0x80000000, 0x04001000, 0x00000001, 0xE0000000, 0x00000000})));
    // An execute block needs an instruction.
    EXPECT_FALSE(clear(gct({0xC0000000, 0x00000000, 0x04001000, 0x00000001})));
    // 5400 stores through the pointer: a pointer set into MEM2 is held back.
    EXPECT_FALSE(clear(gct({0xE0000000, 0x00009080, 0x54000000, 0x00000000})));
    EXPECT_FALSE(clear(gct({0xE0000000, 0x00009080, 0x5C000000, 0x00000000})));
    // 4401 still stores at the base (Y doesn't pick the register): the pointer is no matter.
    EXPECT_TRUE(clear(gct({0xE0000000, 0x00009080, 0x44010000, 0x00000000})));
    EXPECT_FALSE(clear(gct({0xE0000000, 0x90000000, 0x44010000, 0x00900000})));
    // A conditional 4A leaves the old pointer possible: held back.
    EXPECT_FALSE(clear(gct({0xE0000000, 0x00009080, 0x28000000, 0x00000000, 0x4A000000, 0x80000000, 0xE0000000,
                            0x00000000, 0x14000010, 0x00000001})));
    EXPECT_TRUE(clear(gct({0xE0000000, 0x00009080, 0x4A000000, 0x80000000, 0x14000010, 0x00000001})));
    // After an E2 with the else bit the next 4A may be skipped: the pointer
    // set to MEM2 first stays possible (a plain E2 ends the conditions).
    EXPECT_FALSE(clear(gct({0xE0000000, 0x00009080, 0xE2100000, 0x00000000, 0x4A000000, 0x80000000, 0x54000000,
                            0x00000000})));
    EXPECT_TRUE(clear(gct({0xE0000000, 0x00009080, 0xE2000000, 0x00000000, 0x4A000000, 0x80000000, 0x54000000,
                           0x00000000})));
    // The CC switch is off on some passes: its codes are conditional too.
    EXPECT_FALSE(clear(gct({0xE0000000, 0x00009080, 0xCC000000, 0x00000000, 0x4A000000, 0x80000000, 0x54000000,
                            0x00000000})));
    // 5A is 4A with the pointer added: 0x80000000 + 0x10800000 is loader MEM2;
    // adding nothing leaves the pointer where it was; 52 adds to the base.
    EXPECT_FALSE(clear(gct({0x5A010000, 0x10800000, 0x54000000, 0x00000000})));
    EXPECT_TRUE(clear(gct({0x5A010000, 0x00000000, 0x54000000, 0x00000000})));
    EXPECT_FALSE(clear(gct({0x4A010000, 0x10800000, 0x54000000, 0x00000000})));
    EXPECT_FALSE(clear(gct({0x52010000, 0x10800000, 0x04800000, 0x00000000})));
    EXPECT_FALSE(clear(gct({0x4A110000, 0x10000000, 0x4A110000, 0x00800000, 0x54000000, 0x00000000})));
    // A set into the safe range stays safe, and a 32-bit sum wraps as the handler's does
    // (0x80000000 + 0x90000000 is 0x10000000).
    EXPECT_TRUE(clear(gct({0x5A010000, 0x00001000, 0x54000000, 0x00000000})));
    EXPECT_TRUE(clear(gct({0x4A010000, 0x90000000, 0x54000000, 0x00000000})));
}

}  // namespace

// Memory card slot B codes on a Wii U (grantendo/wiiu#37): REX's USB
// Gecko log, in short, with its two neighbours from the same file.
void test_slot_b_codes() {
    // REX's log hook on Brawl's __fwrite (USBGecko.asm): the hardware's
    // high half and slot B's registers, then the instruction it replaced.
    const std::uint32_t rex_log[] = {
        0xC23F5590, 0x00000004,
        0x7D9CE2A6, 0x3D00CD00,  // mfspr r12, 924; lis r8, 0xCD00
        0x61086814, 0x61296820,  // ori r8, r8, 0x6814; ori r9, r9, 0x6820
        0x91880000, 0x812900CC,  // stw r12, 0(r8); lwz r9, 0xCC(r9)
        0x9421FFD0, 0x00000000,  // stwu r1, -0x30(r1); the branch back
    };
    // Its other two hooks read a flag in MEM1 and never touch slot B.
    const std::uint32_t rex_flag[] = {
        0xC2001CE0, 0x00000002,
        0x3D808058, 0x618C0FE0,  // lis r12, 0x8058; ori r12, r12, 0x0FE0
        0x818C0000, 0x00000000,  // lwz r12, 0(r12)
    };
    const auto list_of = [](std::initializer_list<const std::uint32_t*> codes,
                            std::initializer_list<std::size_t> sizes) {
        Bytes b;
        put(b, 0x00D0C0DE);
        put(b, 0x00D0C0DE);
        auto size = sizes.begin();
        for (const std::uint32_t* code : codes) {
            for (std::size_t i = 0; i < *size; ++i) put(b, code[i]);
            ++size;
        }
        put(b, 0xF0000000);
        put(b, 0x00000000);
        return b;
    };
    const std::size_t log_words = sizeof(rex_log) / 4, flag_words = sizeof(rex_flag) / 4;

    // The log hook becomes a goto over its four lines; the flag hook stays.
    Bytes list = list_of({rex_flag, rex_log}, {flag_words, log_words});
    const Bytes before = list;
    std::vector<SlotBCode> off = switch_off_slot_b_codes(list);
    EXPECT_EQ(off.size(), 1u);
    if (off.size() == 1) {
        EXPECT_EQ(off[0].address, 0x803F5590u);
        EXPECT_EQ(off[0].lines, 4u);
    }
    EXPECT_EQ(list.size(), before.size());
    EXPECT_TRUE(valid_gct(list));
    const std::size_t log_at = 8 + flag_words * 4;
    EXPECT_EQ(get(list, log_at), 0x66200004u);
    EXPECT_EQ(get(list, log_at + 4), 0u);
    EXPECT_TRUE(std::equal(list.begin(), list.begin() + log_at, before.begin()));  // the flag hook as it was
    EXPECT_TRUE(std::equal(list.begin() + log_at + 8, list.end(), before.begin() + log_at + 8));  // its instructions too
    // A second pass finds nothing more: the goto is not a code that runs instructions.
    EXPECT_EQ(switch_off_slot_b_codes(list).size(), 0u);

    // Inside a condition, after a string write, and with the address bit
    // set (C3: 0x01000000 added), it is still found.
    const std::uint32_t string_write[] = {0x06001000, 0x00000005, 0x11223344, 0x55000000};
    const std::uint32_t condition[] = {0x20001000, 0x11223344};
    const std::uint32_t end_if[] = {0xE2000001, 0x00000000};
    std::uint32_t rex_log_high[sizeof(rex_log) / 4];
    std::copy(std::begin(rex_log), std::end(rex_log), rex_log_high);
    rex_log_high[0] = 0xC33F5590;
    list = list_of({string_write, condition, rex_log_high, end_if}, {4, 2, log_words, 2});
    EXPECT_EQ(switch_off_slot_b_codes(list).size(), 1u);
    EXPECT_EQ(get(list, 8 + 6 * 4), 0x66200004u);

    // Pointer codes (bit 0x10: a 14 word write, a 16 string write, a 30
    // condition and its end) before the hook are sized like their base
    // types, so the walk reaches the hook.
    const std::uint32_t po_codes[] = {0x48000000, 0x80570000, 0x14000010, 0x00000000, 0x16000020, 0x00000005,
                                      0x11223344, 0x55000000, 0x30000040, 0x00000001, 0xE2000001, 0x00000000};
    list = list_of({po_codes, rex_log}, {12, log_words});
    SlotBScan po_scan;
    EXPECT_EQ(switch_off_slot_b_codes(list, &po_scan).size(), 1u);
    EXPECT_TRUE(po_scan.complete);
    EXPECT_EQ(get(list, 8 + 12 * 4), 0x66200004u);

    // The whole address as data (0xCC006820) counts too.
    const std::uint32_t data_address[] = {0xC2002000, 0x00000002, 0x60000000, 0xCC006820, 0x60000000, 0x00000000};
    list = list_of({data_address}, {6});
    EXPECT_EQ(switch_off_slot_b_codes(list).size(), 1u);

    // Through a base register and an offset: lis r8, 0xCD00; ori r8, r8,
    // 0x6800 (slot A's channel); stw r12, 0x14(r8) lands on 0xCD006814.
    const std::uint32_t base_offset[] = {0xC2002000, 0x00000002, 0x3D00CD00, 0x61086800, 0x91880014, 0x00000000};
    list = list_of({base_offset}, {6});
    EXPECT_EQ(switch_off_slot_b_codes(list).size(), 1u);
    // The same with an update form after an addi (stwu r12, 4(r8) from
    // 0xCD006810), and a load (lwz r0, 0x20(r9) after lis r9, 0xCC00;
    // addi r9, r9, 0x6800).
    const std::uint32_t update_form[] = {0xC2002000, 0x00000002, 0x3D00CD00, 0x39086810, 0x95880004, 0x00000000};
    const std::uint32_t load_offset[] = {0xC2002000, 0x00000002, 0x3D20CC00, 0x39296800, 0x80090020, 0x00000000};
    for (const std::uint32_t* code : {update_form, load_offset}) {
        list = list_of({code}, {6});
        EXPECT_EQ(switch_off_slot_b_codes(list).size(), 1u);
    }

    // A register copied (mr r8, r9) keeps its value: still slot B. An
    // indexed store (li r9, 0x14; stwx r12, r8, r9) counts too.
    const std::uint32_t copied[] = {0xC2002000, 0x00000003, 0x3D20CD00, 0x61296800, 0x7D284B78, 0x91880014,
                                    0x60000000, 0x00000000};
    const std::uint32_t indexed[] = {0xC2002000, 0x00000003, 0x3D00CD00, 0x61086800, 0x39200014, 0x7D88492E,
                                     0x60000000, 0x00000000};
    for (const std::uint32_t* code : {copied, indexed}) {
        list = list_of({code}, {8});
        EXPECT_EQ(switch_off_slot_b_codes(list).size(), 1u);
    }
    // A register overwritten from something unknown (mr r8, r3; or
    // lwz r8, 0(r3)) no longer holds slot A's base: its store is RAM's.
    const std::uint32_t overwritten[] = {0xC2002000, 0x00000003, 0x3D00CD00, 0x61086800, 0x7C681B78, 0x91880014,
                                         0x60000000, 0x00000000};
    const std::uint32_t loaded[] = {0xC2002000, 0x00000003, 0x3D00CD00, 0x61086800, 0x81030000, 0x91880014,
                                    0x60000000, 0x00000000};
    for (const std::uint32_t* code : {overwritten, loaded}) {
        list = list_of({code}, {8});
        const Bytes same = list;
        EXPECT_EQ(switch_off_slot_b_codes(list).size(), 0u);
        EXPECT_TRUE(list == same);
    }

    // A string code whose byte count would wrap when rounded up (0xFFFFFFFF
    // on a 32-bit size): too long for the list, so the walk stops there.
    const std::uint32_t huge_string[] = {0x06001000, 0xFFFFFFFF};
    list = list_of({huge_string, rex_log}, {2, log_words});
    const Bytes before_huge = list;
    SlotBScan huge_scan;
    EXPECT_EQ(switch_off_slot_b_codes(list, &huge_scan).size(), 0u);
    EXPECT_TRUE(list == before_huge);
    EXPECT_FALSE(huge_scan.complete);
    EXPECT_EQ(huge_scan.stopped_type, 0x06u);

    // Switching a code off keeps the list runnable before the game starts:
    // the goto is understood there, and the lines it skips don't run.
    list = list_of({rex_flag, rex_log}, {flag_words, log_words});
    EXPECT_TRUE(gct_runs_before_start(list, {{0x80A00000u, 0x81800000u}}));
    EXPECT_EQ(switch_off_slot_b_codes(list).size(), 1u);
    EXPECT_TRUE(gct_runs_before_start(list, {{0x80A00000u, 0x81800000u}}));
    // Only that goto counts: none with no lines, one past the end of the
    // list, or one with anything in its second word.
    const std::uint32_t goto_none[] = {0x66200000, 0x00000000};
    const std::uint32_t goto_past[] = {0x66200003, 0x00000000, 0x60000000, 0x60000000};
    const std::uint32_t goto_value[] = {0x66200001, 0x00000001, 0x60000000, 0x60000000};
    EXPECT_FALSE(gct_runs_before_start(list_of({goto_none}, {2}), {{0x80A00000u, 0x81800000u}}));
    EXPECT_FALSE(gct_runs_before_start(list_of({goto_past}, {4}), {{0x80A00000u, 0x81800000u}}));
    EXPECT_FALSE(gct_runs_before_start(list_of({goto_value}, {4}), {{0x80A00000u, 0x81800000u}}));

    // A C0 code (it runs where it is) has no address of its own.
    std::uint32_t rex_log_c0[sizeof(rex_log) / 4];
    std::copy(std::begin(rex_log), std::end(rex_log), rex_log_c0);
    rex_log_c0[0] = 0xC0000000;
    list = list_of({rex_log_c0}, {log_words});
    off = switch_off_slot_b_codes(list);
    EXPECT_EQ(off.size(), 1u);
    if (off.size() == 1) {
        EXPECT_EQ(off[0].address, 0u);
        EXPECT_EQ(off[0].lines, 4u);
    }

    // A goto reaches 0x7FFF lines at most: a code that long is switched
    // off, one line longer is left as it is.
    for (const std::uint32_t lines : {0x7FFFu, 0x8000u}) {
        std::vector<std::uint32_t> long_code(2 + lines * 2, 0u);
        long_code[0] = 0xC2002000;
        long_code[1] = lines;
        long_code[2] = 0x3D00CD00;  // lis r8, 0xCD00
        long_code[3] = 0x61086814;  // ori r8, r8, 0x6814
        list = list_of({long_code.data()}, {long_code.size()});
        const Bytes before_long = list;
        const std::size_t expected = lines == 0x7FFFu ? 1u : 0u;
        EXPECT_EQ(switch_off_slot_b_codes(list).size(), expected);
        if (lines == 0x7FFFu) {
            EXPECT_EQ(get(list, 8), 0x66207FFFu);
        } else {
            EXPECT_TRUE(list == before_long);
        }
    }

    // Not slot B: slot A's channel (0x6800, it also serves the clock),
    // channel 2 (0x6828), and 0x6820 with no hardware high half.
    const std::uint32_t slot_a[] = {0xC2002000, 0x00000002, 0x3D00CD00, 0x61086800, 0x91880000, 0x00000000};
    const std::uint32_t channel_2[] = {0xC2002000, 0x00000002, 0x3D00CD00, 0x61086828, 0x91880000, 0x00000000};
    const std::uint32_t no_high_half[] = {0xC2002000, 0x00000002, 0x3D008058, 0x61086820, 0x91880000, 0x00000000};
    for (const std::uint32_t* code : {slot_a, channel_2, no_high_half}) {
        list = list_of({code}, {6});
        const Bytes same = list;
        EXPECT_EQ(switch_off_slot_b_codes(list).size(), 0u);
        EXPECT_TRUE(list == same);
    }

    // A code type it can't size (F6, a search) stops the walk: the log
    // hook after it is left alone rather than guessed at, and the scan
    // says where it stopped and that something after it reaches slot B.
    const std::uint32_t search[] = {0xF6000001, 0x80008180, 0x11223344, 0x55667788};
    list = list_of({search, rex_log}, {4, log_words});
    Bytes unchanged = list;
    SlotBScan scan;
    EXPECT_EQ(switch_off_slot_b_codes(list, &scan).size(), 0u);
    EXPECT_TRUE(list == unchanged);
    EXPECT_FALSE(scan.complete);
    EXPECT_EQ(scan.stopped_line, 1u);
    EXPECT_EQ(scan.stopped_type, 0xF6u);
    EXPECT_TRUE(scan.slot_b_after_stop);
    // The same stop with nothing about slot B after it.
    list = list_of({search, rex_flag}, {4, flag_words});
    EXPECT_EQ(switch_off_slot_b_codes(list, &scan).size(), 0u);
    EXPECT_FALSE(scan.complete);
    EXPECT_FALSE(scan.slot_b_after_stop);
    // A list it walks to the end says so.
    list = list_of({rex_flag, rex_log}, {flag_words, log_words});
    EXPECT_EQ(switch_off_slot_b_codes(list, &scan).size(), 1u);
    EXPECT_TRUE(scan.complete);

    // Not a list: untouched.
    Bytes broken = {0x00, 0xD0, 0xC0, 0xDE, 0x00, 0xD0, 0xC0, 0xDE, 0xC2, 0x3F};
    unchanged = broken;
    EXPECT_EQ(switch_off_slot_b_codes(broken, &scan).size(), 0u);
    EXPECT_TRUE(broken == unchanged);
    EXPECT_FALSE(scan.valid);
    EXPECT_FALSE(scan.complete);
    // Headed and in whole lines, but without the end code: not whole
    // either, so not looked at (and kept out on a Wii U).
    Bytes no_end;
    put(no_end, 0x00D0C0DE);
    put(no_end, 0x00D0C0DE);
    for (const std::uint32_t w : rex_log) put(no_end, w);
    unchanged = no_end;
    EXPECT_EQ(switch_off_slot_b_codes(no_end, &scan).size(), 0u);
    EXPECT_TRUE(no_end == unchanged);
    EXPECT_FALSE(scan.valid);
    // A whole list says so.
    list = list_of({rex_flag}, {flag_words});
    switch_off_slot_b_codes(list, &scan);
    EXPECT_TRUE(scan.valid);
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: codebuild_tests <source tree>" << std::endl;
        return 1;
    }
    test_gameconfig();
    test_hooks();
    test_dol_jumps();
    test_builtin_handler_branch();
    test_relocate();
    test_debugger_handlers(argv[1]);
    test_join();
    test_runs_before_start();
    test_keeps_clear_of();
    test_slot_b_codes();
    test_model();
    if (g_failures == 0) std::cout << "codebuild tests passed" << std::endl;
    return g_failures == 0 ? 0 : 1;
}
