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

Bytes gct(const std::vector<std::uint32_t>& words) {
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
    // Written out: every other branch in these tests is built with encode_b.
    EXPECT_EQ(encode_b(0x80300010, kDolSwitchStub), 0x4BD00FF0u);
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

// The handler moved out of the way of a mod's own code.
void test_moved_handler(const std::string& root) {
    const Bytes original = read_file(root + "/vendor-gecko/codehandleronly.bin");
    EXPECT_EQ(original.size(), 2736u);
    if (original.size() != 2736) return;
    Bytes handler = original;
    EXPECT_TRUE(relocate_code_list(handler.data(), handler.size(), 0x80002CB0));
    EXPECT_TRUE(relocate_code_handler(handler.data(), handler.size(), 0x80002200));
    EXPECT_EQ(get(handler, 0x104), 0x3DE08000u);  // lis r15
    EXPECT_EQ(get(handler, 0x108), 0x61EF2CB0u);  // ori r15
    EXPECT_EQ(get(handler, 0x10C), 0x63E72208u);  // ori r7, r31: the Gecko registers
    std::size_t changed = 0;
    for (std::size_t at = 0; at < handler.size(); at += 4) changed += get(handler, at) != get(original, at);
    EXPECT_EQ(changed, 3u);
    EXPECT_EQ(get(handler, 8), 0x80002B60u);  // the first register: the moved frozenvalue
    // No other word of the handler points into its usual place.
    for (std::size_t at = 0; at < handler.size(); at += 4) {
        const std::uint32_t value = get(handler, at);
        EXPECT_FALSE(value >= kCodeHandlerAddress && value < kCodeHandlerAddress + handler.size() && at != 8);
    }
    const Bytes before = handler;
    EXPECT_FALSE(relocate_code_handler(handler.data(), handler.size(), 0x80002400));
    EXPECT_TRUE(handler == before);
    handler = original;
    EXPECT_FALSE(relocate_code_handler(handler.data(), handler.size(), 0x80008000));  // out of ori's reach
    EXPECT_FALSE(relocate_code_handler(handler.data(), 0x10C, 0x80002200));
    EXPECT_TRUE(handler == original);
    handler[11] ^= 4;  // another first register: another handler
    const Bytes other = handler;
    EXPECT_FALSE(relocate_code_handler(handler.data(), handler.size(), 0x80002200));
    EXPECT_TRUE(handler == other);
}

void test_handler_room() {
    // Newer Super Mario Bros. Wii's loader, 2,552 bytes at the handler's place.
    const MemoryRegion newer{0x80001800, 2552};
    CodeHandlerRoom room = find_code_handler_room({newer}, 2736, kCodeListEnd);
    EXPECT_EQ(room.handler, 0x80002200u);
    EXPECT_EQ(room.list, 0x80002CB0u);
    EXPECT_EQ(room.list_end, 0x80003000u);
    // The return stub at the end keeps its 32 bytes.
    room = find_code_handler_room({newer}, 2736, 0x80002FE0);
    EXPECT_EQ(room.list_end, 0x80002FE0u);
    // With RiftWii's own jumps at 0x80002300 too: the handler after them, the list before.
    room = find_code_handler_room({newer, {0x80002300, 0x180}}, 2736, kCodeListEnd);
    EXPECT_EQ(room.handler, 0x80002480u);
    EXPECT_EQ(room.list, 0x80002200u);
    EXPECT_EQ(room.list_end, 0x80002300u);
    // Code in the middle, and the handler fits on either side: where the list gets most.
    room = find_code_handler_room({{0x80002400, 0x100}}, 2736, kCodeListEnd);
    EXPECT_EQ(room.handler, 0x80002500u);
    EXPECT_EQ(room.list, 0x80001800u);
    EXPECT_EQ(room.list_end, 0x80002400u);
    // Overlapping, unordered and part of a cache line; what starts before or ends after is cut.
    room = find_code_handler_room({{0x80001A00, 0x21}, {0x80001700, 0x200}, {0x80001880, 0x190}, {0x80002FF0, 0x100}},
                                  2736, kCodeListEnd);
    EXPECT_EQ(room.handler, 0x80001A40u);
    EXPECT_EQ(room.list_end, 0x80002FE0u);
    // Everything taken, and an odd length that runs past the address space.
    EXPECT_EQ(find_code_handler_room({{0x80001800, 0x1800}}, 2736, kCodeListEnd).handler, 0u);
    EXPECT_EQ(find_code_handler_room({{0x80001900, 0xFFFFFFF0}}, 2736, kCodeListEnd).handler, 0u);
    // Every second line of what is below the handler's place taken: many
    // small stretches, and the longest one still holds both.
    std::vector<MemoryRegion> every_second_line;
    for (std::uint32_t line = 0x80001800; line < 0x80002400; line += 64) every_second_line.push_back({line, 4});
    room = find_code_handler_room(every_second_line, 2736, kCodeListEnd);
    EXPECT_EQ(room.handler, 0x800023E0u);
    EXPECT_EQ(room.list_end, 0x80003000u);
    // The most stretches there can be, none of them long enough.
    for (std::uint32_t line = 0x80002400; line < kCodeListEnd; line += 64) every_second_line.push_back({line, 4});
    EXPECT_EQ(find_code_handler_room(every_second_line, 2736, kCodeListEnd).handler, 0u);
    EXPECT_EQ(find_code_handler_room(every_second_line, 32, kCodeListEnd).handler, 0x80001820u);
    // Room for the handler but not for one line of codes.
    EXPECT_EQ(find_code_handler_room({{0x800022C0, 0xD40}}, 2736, kCodeListEnd).handler, 0u);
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
    const auto runs = [&](const Bytes& list) { return gct_runs_before_start(list, lo, hi); };
    EXPECT_TRUE(runs(remap));
    // A string write and an E2.
    EXPECT_TRUE(runs(gct({0x06001000, 0x00000005, 0x11223344, 0x55000000, 0xE2000001, 0x00000000})));
    // A condition reads memory the game hasn't set up yet.
    EXPECT_FALSE(runs(gct({0x28345678, 0x00000800, 0x04001000, 0x00000001, 0xE2000001, 0x00000000})));
    EXPECT_TRUE(runs(gct({})));
    // Runs instructions itself.
    EXPECT_FALSE(runs(gct({0xC0000000, 0x00000001, 0x4E800020, 0x00000000})));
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
    EXPECT_FALSE(needs_launch_pipeline(!m.selections().empty(), m.save_mode, false));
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
        std::vector<std::uint32_t> words;
        auto size = sizes.begin();
        for (const std::uint32_t* code : codes) {
            words.insert(words.end(), code, code + *size);
            ++size;
        }
        return gct(words);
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
    // Put in through the pointer (D2) or as a C4, which the handler runs
    // as a C2, it is found as well; a D code's address is past the
    // pointer, so none is given.
    for (const std::uint32_t form : {0xD23F5590u, 0xC43F5590u}) {
        std::uint32_t rex_log_form[sizeof(rex_log) / 4];
        std::copy(std::begin(rex_log), std::end(rex_log), rex_log_form);
        rex_log_form[0] = form;
        list = list_of({rex_log_form}, {log_words});
        off = switch_off_slot_b_codes(list);
        EXPECT_EQ(off.size(), 1u);
        if (off.size() == 1) EXPECT_EQ(off[0].address, form == 0xD23F5590u ? 0u : 0x803F5590u);
        EXPECT_EQ(get(list, 8), 0x66200004u);
    }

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
    EXPECT_TRUE(gct_runs_before_start(list, 0x80A00000u, 0x81800000u));
    EXPECT_EQ(switch_off_slot_b_codes(list).size(), 1u);
    EXPECT_TRUE(gct_runs_before_start(list, 0x80A00000u, 0x81800000u));
    // Only that goto counts: none with no lines, one past the end of the
    // list, or one with anything in its second word.
    const std::uint32_t goto_none[] = {0x66200000, 0x00000000};
    const std::uint32_t goto_past[] = {0x66200003, 0x00000000, 0x60000000, 0x60000000};
    const std::uint32_t goto_value[] = {0x66200001, 0x00000001, 0x60000000, 0x60000000};
    EXPECT_FALSE(gct_runs_before_start(list_of({goto_none}, {2}), 0x80A00000u, 0x81800000u));
    EXPECT_FALSE(gct_runs_before_start(list_of({goto_past}, {4}), 0x80A00000u, 0x81800000u));
    EXPECT_FALSE(gct_runs_before_start(list_of({goto_value}, {4}), 0x80A00000u, 0x81800000u));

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

// Project M EX Remix's table at the top of MEM2, as its list writes it: the
// base set to 0x92000000, a 16-byte string at +0x015ce558, the base back.
// plan_pad_hook asks this of the pad code's memory: the full code build
// with the adapter and a DualSense (code from 0x935ce520) holds it, the
// lean one (from 0x935cf0e0) doesn't.
void test_codes_writing_into_mem2_top() {
    const Bytes table = gct({0x04001000, 0x00000001,  // line 1: low memory
                             0x42000000, 0x92000000,  // line 2: the base to 0x92000000
                             0x075CE558, 0x00000010,  // line 3: "0123456789ABCDEF" at the base + 0x015ce558
                             0x30313233, 0x34353637, 0x38394142, 0x43444546,
                             0x42000000, 0x80000000});  // line 6: the base back
    KeptOutScan scan;
    const std::vector<KeptOutCode> full = codes_writing_into(table.data(), table.size(), 0x935CE520u,
                                                             0x935CE520u + 23904u, &scan, 1);
    EXPECT_EQ(full.size(), 1u);
    if (full.size() == 1) {
        EXPECT_EQ(full[0].line, 3u);
        EXPECT_EQ(full[0].address, 0x935CE558u);
    }
    EXPECT_TRUE(scan.complete);
    EXPECT_EQ(codes_writing_into(table.data(), table.size(), 0x935CF0E0u, 0x935CF0E0u + 20896u, &scan, 1).size(), 0u);
    // Its last byte counts: memory from 0x935CE568 up is clear of it, from one byte lower it isn't.
    EXPECT_EQ(codes_writing_into(table.data(), table.size(), 0x935CE568u, 0x935D0000u, &scan, 1).size(), 0u);
    EXPECT_EQ(codes_writing_into(table.data(), table.size(), 0x935CE567u, 0x935D0000u, &scan, 1).size(), 1u);
    // The window fetch_pad_build looks in for a spare build.
    EXPECT_EQ(codes_writing_into(table.data(), table.size(), 0x93000000u, 0x94000000u, &scan, 1).size(), 1u);

    // gameconfig.txt's pokes, as install_cheats applies them: two words
    // turning line 3 into a goto over its two string lines switch the
    // write off, so nothing is in the pad code's way.
    const std::uint32_t list_start = 0x80566528;
    const std::uint32_t line3 = list_start + 8 + 2 * 8;  // after the header and two lines
    // install_cheats' limits (boot.cpp kPokeLimits).
    const PokeLimits limits{0x80000000u, 0x80A00000u - 4, 0x81800000u - 4};
    // The list with the pokes applied, as launch does it: asked first
    // whether any lands (no copy when none does), then poked in place.
    bool lands = false;
    const auto poked_at = [&](std::uint32_t at, const std::vector<GamePoke>& pokes, bool& known) {
        Bytes list = table;
        known = poke_code_list(nullptr, list.size(), at, pokes, limits, &lands);
        if (known) EXPECT_TRUE(poke_code_list(list.data(), list.size(), at, pokes, limits));
        return list;
    };
    bool known = false;
    std::vector<GamePoke> pokes(2);
    pokes[0].address = line3;
    pokes[0].value = 0x66200002;
    pokes[1].address = line3 + 4;
    pokes[1].value = 0;
    Bytes poked = poked_at(list_start, pokes, known);
    EXPECT_TRUE(known);
    EXPECT_TRUE(lands);
    EXPECT_EQ(codes_writing_into(poked.data(), poked.size(), 0x935CE520u, 0x935D0000u, &scan, 1).size(), 0u);
    // Pokes outside the list leave it as it was, and need no copy.
    pokes[0].address = list_start - 4;
    pokes[1].address = list_start + static_cast<std::uint32_t>(table.size());
    poked = poked_at(list_start, pokes, known);
    EXPECT_TRUE(known);
    EXPECT_FALSE(lands);
    EXPECT_TRUE(poked == table);
    // Pokes install_cheats skips change nothing: an unaligned one (whose
    // bytes would turn a harmless write into the table's) and one past its
    // limit, and a pokeifequal whose check address it won't read.
    pokes.resize(1);
    pokes[0].address = line3 + 1;
    pokes[0].value = 0x66200002;
    poked = poked_at(list_start, pokes, known);
    EXPECT_TRUE(known);
    EXPECT_FALSE(lands);
    EXPECT_TRUE(poked == table);
    pokes[0].address = 0x80A00000u;  // the list placed across the loader's start
    poked = poked_at(0x809FFFE0u, pokes, known);
    EXPECT_TRUE(known);
    EXPECT_TRUE(poked == table);
    pokes[0].address = 0x809FFFF0u;  // and a word below it, which is written
    poked = poked_at(0x809FFFE0u, pokes, known);
    EXPECT_TRUE(lands);
    EXPECT_FALSE(poked == table);
    pokes[0].address = line3;
    pokes[0].conditional = true;
    pokes[0].check_address = 0x81800000u;
    poked = poked_at(list_start, pokes, known);
    EXPECT_TRUE(known);
    EXPECT_TRUE(poked == table);
    EXPECT_TRUE(poke_target_ok(pokes[0], limits));
    EXPECT_FALSE(poke_check_ok(pokes[0], limits));
    // A pokeifequal into the list can't be judged before the install: not
    // known, and the list is left whole even with a plain poke before it.
    pokes[0].check_address = 0x80001000u;
    pokes.insert(pokes.begin(), GamePoke{});
    pokes[0].address = line3 + 4;
    pokes[0].value = 0;
    Bytes list = table;
    EXPECT_FALSE(poke_code_list(list.data(), list.size(), list_start, pokes, limits));
    EXPECT_TRUE(list == table);
}

void test_codes_write_over() {
    // A hook of ours at 0x801D8F50: a code's own hook (C2) or word (04) there,
    // or a string (06) across it, wherever it is in the list.
    const auto over = [](const Bytes& list) { return codes_write_over(list.data(), list.size(), 0x801D8F50u); };
    EXPECT_TRUE(over(gct({0xC21D8F50u, 1u, 0x60000000u, 0u})));
    EXPECT_TRUE(over(gct({0x041D8F50u, 0x60000000u})));
    EXPECT_TRUE(over(gct({0x061D8F48u, 16u, 1u, 2u, 3u, 4u})));
    // Behind a button's condition, which keeps the list from running early.
    EXPECT_TRUE(over(gct({0x04100000u, 1u, 0x28500000u, 0x00000800u, 0xC21D8F50u, 1u, 0x60000000u, 0u,
                         0xE0000000u, 0x80008000u})));
    // Beside it, or instructions that only look like a code there.
    EXPECT_FALSE(over(gct({0xC21D8F54u, 1u, 0x60000000u, 0u, 0x041D8F4Cu, 1u})));
    EXPECT_FALSE(over(gct({0xC2100000u, 1u, 0x041D8F50u, 0u})));
    EXPECT_FALSE(over({}));
    // A list the walk can't follow to its end (a goto back among a skip's
    // lines, before the write; one with no end code) may write there.
    EXPECT_TRUE(over(gct({0x66200001u, 0u, 0x04A00000u, 1u, 0x66000001u, 0u, 0x66200001u, 0u,
                         0x60000000u, 0u, 0x6600FFFBu, 0u, 0x041D8F50u, 0x60000000u})));
    EXPECT_TRUE(over(Bytes{0x00, 0xD0, 0xC0, 0xDE, 0x00, 0xD0, 0xC0, 0xDE}));
    // Through a pointer (48, then 14): the list alone can't say where.
    EXPECT_FALSE(over(gct({0x48000000u, 0x80001800u, 0x14000010u, 0x00000001u})));

    // A whole function of ours, 16 words: its last word counts, the words on either side don't.
    const auto over_function = [](const Bytes& list) {
        return codes_write_over(list.data(), list.size(), 0x801D8F50u, 64);
    };
    EXPECT_TRUE(over_function(gct({0x041D8F50u, 0x60000000u})));
    EXPECT_TRUE(over_function(gct({0x28500000u, 0x00000800u, 0x041D8F8Cu, 0x60000000u, 0xE0000000u, 0x80008000u})));
    EXPECT_FALSE(over_function(gct({0x041D8F4Cu, 1u, 0x041D8F90u, 1u})));
}

void test_codes_writing_into() {
    // The loader's range, as run_codes_before_game keeps it.
    const std::uint32_t lo = 0x80A00000, hi = 0x81800000;
    KeptOutScan scan;
    const auto into = [&](const Bytes& list) { return codes_writing_into(list.data(), list.size(), lo, hi, &scan); };

    // Project+'s kind: a word, a C2 hook and a string written into Brawl's
    // modules (the loader's memory until the game runs), between codes for
    // the game's own memory, which stay.
    const Bytes mixed = gct({0x04001000, 0x00000001,                          // line 1: low memory, stays
                             0x04A1A5B0, 0x60000000,                          // line 2: a word in the loader
                             0xC2AA9D60, 0x00000002, 0x38600001, 0x60000000,  // line 3: a hook, two lines after
                             0x60000000, 0x00000000,
                             0x06B29ADC, 0x0000000C, 0x11223344, 0x55667788,  // line 6: a 12-byte string
                             0x99AABBCC, 0x00000000,
                             0xC2001CE0, 0x00000001, 0x60000000, 0x00000000});  // line 9: a hook in the game, stays
    std::vector<KeptOutCode> found = into(mixed);
    EXPECT_EQ(found.size(), 3u);
    if (found.size() == 3) {
        EXPECT_EQ(found[0].line, 2u);
        EXPECT_EQ(found[0].lines, 0u);
        EXPECT_EQ(found[0].address, 0x80A1A5B0u);
        EXPECT_EQ(found[1].line, 3u);
        EXPECT_EQ(found[1].lines, 2u);
        EXPECT_EQ(found[1].address, 0x80AA9D60u);
        EXPECT_EQ(found[2].line, 6u);
        EXPECT_EQ(found[2].lines, 2u);
    }
    EXPECT_TRUE(scan.valid);
    EXPECT_TRUE(scan.complete);
    EXPECT_EQ(scan.unknown, 0u);
    // Read in place (the list as installed), the same.
    EXPECT_EQ(codes_writing_into(mixed.data(), mixed.size(), lo, hi, &scan).size(), 3u);
    EXPECT_TRUE(scan.complete);
    EXPECT_FALSE(scan.more);
    // At most max_found of them, saying there were more.
    EXPECT_EQ(codes_writing_into(mixed.data(), mixed.size(), lo, hi, &scan, 2).size(), 2u);
    EXPECT_TRUE(scan.more);
    EXPECT_EQ(codes_writing_into(mixed.data(), mixed.size(), lo, hi, &scan, 3).size(), 3u);
    EXPECT_FALSE(scan.more);
    EXPECT_EQ(scan.too_long, 0u);

    // With `with_unknown`, the codes whose target the list can't tell come
    // back too, marked, so a code build's run before the game leaves them
    // out as well: here a C0 (its own instructions) and a write through the
    // pointer, between a loader write and one to low memory, which stays.
    {
        const Bytes unknowns = gct({0x04A1A5B0, 0x60000000,                          // line 1: a word in the loader
                                    0xC0000000, 0x00000001, 0x4E800020, 0x00000000,  // line 2: a C0, one line after
                                    0x14000010, 0x00000001,                          // line 4: through the pointer
                                    0x04001000, 0x00000001});                        // line 5: low memory, stays
        EXPECT_EQ(codes_writing_into(unknowns.data(), unknowns.size(), lo, hi, &scan).size(), 1u);
        EXPECT_EQ(scan.unknown, 2u);
        const std::vector<KeptOutCode> all =
            codes_writing_into(unknowns.data(), unknowns.size(), lo, hi, &scan, SIZE_MAX, true);
        EXPECT_EQ(all.size(), 3u);
        EXPECT_EQ(scan.unknown, 2u);
        EXPECT_TRUE(scan.complete);
        if (all.size() == 3) {
            EXPECT_FALSE(all[0].unknown);
            EXPECT_EQ(all[0].address, 0x80A1A5B0u);
            EXPECT_TRUE(all[1].unknown);
            EXPECT_EQ(all[1].line, 2u);
            EXPECT_EQ(all[1].lines, 1u);
            EXPECT_EQ(all[1].address, 0u);
            EXPECT_TRUE(all[2].unknown);
            EXPECT_EQ(all[2].line, 4u);
            EXPECT_EQ(all[2].lines, 0u);
        }
        // They count toward max_found like the rest.
        EXPECT_EQ(codes_writing_into(unknowns.data(), unknowns.size(), lo, hi, &scan, 2, true).size(), 2u);
        EXPECT_TRUE(scan.more);
    }
    // A C0 too long for one goto (0x8000 lines of instructions) can't be
    // left out: with `with_unknown` it is counted in too_long, so the plan
    // starts the codes with the game.
    {
        std::vector<std::uint32_t> words;
        words.push_back(0xC0000000);
        words.push_back(0x00008000);
        for (int i = 0; i < 0x8000; ++i) {
            words.push_back(0x60000000);
            words.push_back(i == 0x7FFF ? 0x4E800020u : 0x60000000u);
        }
        const Bytes long_c0 = gct(words);
        EXPECT_EQ(codes_writing_into(long_c0.data(), long_c0.size(), lo, hi, &scan, SIZE_MAX, true).size(), 0u);
        EXPECT_EQ(scan.too_long, 1u);
        EXPECT_EQ(scan.unknown, 1u);
        EXPECT_EQ(codes_writing_into(long_c0.data(), long_c0.size(), lo, hi, &scan).size(), 0u);
        EXPECT_EQ(scan.too_long, 0u);
    }

    // A string into the range too long for one goto (0x40000 bytes, 0x8000
    // lines after its first): known to write there, so not "unknown", but
    // not returned either; the plan can't leave it out.
    {
        std::vector<std::uint32_t> words;
        words.push_back(0x06A00000);
        words.push_back(0x00040000);
        words.resize(words.size() + 0x40000 / 4, 0);
        const Bytes huge = gct(words);
        EXPECT_EQ(into(huge).size(), 0u);
        EXPECT_TRUE(scan.complete);
        EXPECT_EQ(scan.too_long, 1u);
        EXPECT_EQ(scan.unknown, 0u);
    }

    // Switched off with gotos of their own length, the list walks the same:
    // the line after each lands where it did, and nothing is left to find.
    Bytes off = mixed;
    for (const KeptOutCode& code : found) {
        const std::size_t at = 8 * code.line;
        const std::uint32_t line = goto_over(code.lines);
        for (int i = 0; i < 4; ++i) off[at + i] = static_cast<std::uint8_t>(line >> (24 - 8 * i));
        for (int i = 4; i < 8; ++i) off[at + i] = 0;
    }
    EXPECT_EQ(get(off, 16), 0x66200000u);
    EXPECT_EQ(get(off, 24), 0x66200002u);
    EXPECT_EQ(into(off).size(), 0u);
    EXPECT_TRUE(scan.complete);

    // Bytes and halfwords repeated into it, a serial write stepping into
    // it, a C6 branch written there, and the uncached address.
    EXPECT_EQ(into(gct({0x009FFFFE, 0x00040011})).size(), 1u);
    EXPECT_EQ(into(gct({0x029FFFFC, 0x00010011})).size(), 0u);  // two halfwords, up to the loader
    EXPECT_EQ(into(gct({0x029FFFFC, 0x00020011})).size(), 1u);  // a third reaches it
    EXPECT_EQ(into(gct({0x089FFF00, 0x00000001, 0x20010080, 0x00000000})).size(), 0u);  // ends at 0x809FFF84
    EXPECT_EQ(into(gct({0x089FFF00, 0x00000001, 0x20020080, 0x00000000})).size(), 1u);  // its third word reaches it
    EXPECT_EQ(into(gct({0xC6A00000, 0x80001000})).size(), 1u);
    EXPECT_EQ(into(gct({0xE0000000, 0xC0000000, 0x04A00000, 0x00000001})).size(), 1u);
    // A word right below it, and MEM2 or the hardware, stay.
    EXPECT_EQ(into(gct({0x049FFFFC, 0x00000001})).size(), 0u);
    EXPECT_EQ(into(gct({0xE0000000, 0x90000000, 0x04A00000, 0x00000001})).size(), 0u);
    EXPECT_EQ(into(gct({0xE0000000, 0xCC000000, 0x04006814, 0x00000001})).size(), 0u);

    // The base: set by a 42 code to an address in the list (kept to its top
    // seven bits), then reset by E0. One loaded from memory makes the
    // writes after it unknown until then.
    EXPECT_EQ(into(gct({0x42000000, 0x80000000, 0x04A00000, 0x00000001})).size(), 1u);
    EXPECT_EQ(into(gct({0x42000000, 0x90000000, 0x04A00000, 0x00000001})).size(), 0u);
    EXPECT_EQ(into(gct({0x40000000, 0x80001234, 0x04A00000, 0x00000001})).size(), 0u);
    EXPECT_EQ(scan.unknown, 1u);
    EXPECT_EQ(into(gct({0x40000000, 0x80001234, 0xE0000000, 0x80008000, 0x04A00000, 0x00000001})).size(), 1u);
    EXPECT_EQ(scan.unknown, 0u);
    // A 42 that adds a Gecko register: unknown. One under a condition (the
    // handler runs it only while the condition holds) leaves both bases
    // possible: a write is found if either puts it in the range. Once an
    // E0 has ended the condition, a 42 sets it again.
    EXPECT_EQ(into(gct({0x42001001, 0x80000000, 0x04A00000, 0x00000001})).size(), 0u);
    EXPECT_EQ(scan.unknown, 1u);
    EXPECT_EQ(into(gct({0x20001000, 0x00000001, 0x42000000, 0x90000000, 0x04A00000, 0x00000001})).size(), 1u);
    EXPECT_EQ(scan.unknown, 0u);
    EXPECT_EQ(into(gct({0x20001000, 0x00000001, 0x42000000, 0x90000000, 0x04004000, 0x00000001})).size(), 0u);
    EXPECT_EQ(scan.unknown, 0u);
    EXPECT_EQ(into(gct({0x20001000, 0x00000001, 0x42000000, 0x80100000, 0x04A00000, 0x00000001})).size(), 1u);
    EXPECT_EQ(scan.unknown, 0u);
    // A 46 points the base into the code list, which is in MEM1.
    EXPECT_EQ(into(gct({0x42000000, 0x90000000, 0x46000010, 0x00000000, 0x04A00000, 0x00000001})).size(), 1u);
    EXPECT_EQ(scan.unknown, 0u);
    EXPECT_EQ(into(gct({0x20001000, 0x00000001, 0xE0000000, 0x00000000, 0x42000000, 0x80000000, 0x04A00000,
                        0x00000001})).size(), 1u);
    EXPECT_EQ(scan.unknown, 0u);
    // A goto that may skip a 42 (taken while the condition holds): the
    // write after it lands at 0x80A00000 or in MEM2, so it is found; one at
    // 0x80004000 or in MEM2 stays. A reset by an E0 it may skip keeps the
    // base it may have had.
    EXPECT_EQ(into(gct({0x66000001, 0x00000000, 0x42000000, 0x90000000, 0x04A00000, 0xDEADBEEF})).size(), 1u);
    EXPECT_EQ(into(gct({0x66000001, 0x00000000, 0x42000000, 0x90000000, 0x04004000, 0xDEADBEEF})).size(), 0u);
    EXPECT_EQ(scan.unknown, 0u);
    EXPECT_EQ(into(gct({0x66000001, 0x00000000, 0xE0000000, 0x80008000, 0x04A00000, 0x00000001})).size(), 1u);
    EXPECT_EQ(scan.unknown, 0u);
    EXPECT_EQ(into(gct({0x66000001, 0x00000000, 0x42000000, 0x90000000, 0xE0000000, 0x90000000, 0x04A00000,
                        0x00000001})).size(), 1u);
    // A base loaded from memory under a condition keeps the known ones too.
    EXPECT_EQ(into(gct({0x20001000, 0x00000001, 0x40000000, 0x80001234, 0x04A00000, 0x00000001})).size(), 1u);
    EXPECT_EQ(into(gct({0x20001000, 0x00000001, 0x40000000, 0x80001234, 0x04004000, 0x00000001})).size(), 0u);
    EXPECT_EQ(scan.unknown, 1u);
    // An E2 ends only its count of conditions: with one of two still open,
    // a 42 to MEM2 may not run, so 0x80000000 stays possible.
    EXPECT_EQ(into(gct({0x20001000, 0x00000001, 0x20001004, 0x00000001, 0xE2000001, 0x00000000, 0x42000000,
                        0x90000000, 0x04A00000, 0x00000001})).size(), 1u);
    EXPECT_EQ(into(gct({0x20001000, 0x00000001, 0x20001004, 0x00000001, 0xE0000000, 0x00000000, 0x42000000,
                        0x90000000, 0x04A00000, 0x00000001})).size(), 0u);
    // The handler reads only an E2's low five bits: a count of 0x20 ends
    // none, so the condition stays open and 0x80000000 stays possible.
    EXPECT_EQ(into(gct({0x20001000, 0x00000001, 0xE2000020, 0x00000000, 0x42000000, 0x90000000, 0x04A00000,
                        0x00000001})).size(), 1u);
    EXPECT_EQ(into(gct({0x20001000, 0x00000001, 0xE2000021, 0x00000000, 0x42000000, 0x90000000, 0x04A00000,
                        0x00000001})).size(), 0u);
    // An E2 with its else bit that closes the last condition turns the
    // codes after it off until an E0: the 42 to MEM2 may not run, so
    // 0x80000000 stays possible. Without the else bit, or after an E0, the
    // 42 runs.
    EXPECT_EQ(into(gct({0x20001000, 0x00000001, 0xE2100001, 0x00000000, 0x42000000, 0x90000000, 0x04A00000,
                        0x00000001})).size(), 1u);
    EXPECT_EQ(into(gct({0x20001000, 0x00000001, 0xE2000001, 0x00000000, 0x42000000, 0x90000000, 0x04A00000,
                        0x00000001})).size(), 0u);
    EXPECT_EQ(into(gct({0x20001000, 0x00000001, 0xE2100001, 0x00000000, 0xE0000000, 0x00000000, 0x42000000,
                        0x90000000, 0x04A00000, 0x00000001})).size(), 0u);
    // So may a CC on/off switch: the 42 after it may not run, and the E0
    // that follows it keeps 0x80000000, so the write is found. After the
    // E0, a 42 runs again.
    EXPECT_EQ(into(gct({0xCC000000, 0x00000003, 0x42000000, 0x90000000, 0xE0000000, 0x00000000, 0x04A00000,
                        0x00000001})).size(), 1u);
    EXPECT_EQ(into(gct({0xCC000000, 0x00000003, 0xE0000000, 0x00000000, 0x42000000, 0x90000000, 0x04A00000,
                        0x00000001})).size(), 0u);

    // A serial write's stores are checked one by one: bytes at 0x80001000
    // and 0x80001008 don't write the four bytes between them.
    {
        const Bytes serial = gct({0x08001000, 0x00000000, 0x00010008, 0x00000000});
        EXPECT_EQ(codes_writing_into(serial.data(), serial.size(), 0x80001004u, 0x80001008u, &scan).size(), 0u);
        EXPECT_EQ(scan.unknown, 0u);
        EXPECT_EQ(codes_writing_into(serial.data(), serial.size(), 0x80001004u, 0x80001009u, &scan).size(), 1u);
        EXPECT_EQ(codes_writing_into(serial.data(), serial.size(), 0x80000FFFu, 0x80001001u, &scan).size(), 1u);
    }

    // Writes the list alone can't place: through the pointer, by a C0's
    // instructions, or a copy to an address a Gecko register holds (M not
    // 0xF). Counted, not switched off.
    EXPECT_EQ(into(gct({0x14A00000, 0x00000001, 0xC0000000, 0x00000001, 0x4E800020, 0x00000000,
                        0x8C001001, 0x00000000, 0x8A001000, 0x00000000})).size(), 0u);
    EXPECT_EQ(scan.unknown, 4u);
    // A Gecko register stored at an address in the list (84): there, or
    // past the base with Y; ZZZ + 1 stores of its size (U) in a row. Two
    // words from 0x809FFFFC reach the range; one doesn't.
    EXPECT_EQ(into(gct({0x84200000, 0x80A00000})).size(), 1u);
    EXPECT_EQ(scan.unknown, 0u);
    EXPECT_EQ(into(gct({0x84200000, 0x90A00000})).size(), 0u);
    EXPECT_EQ(into(gct({0x84200000, 0x809FFFFC})).size(), 0u);
    EXPECT_EQ(into(gct({0x84200010, 0x809FFFFC})).size(), 1u);
    EXPECT_EQ(into(gct({0x84000010, 0x809FFFFF})).size(), 1u);  // two bytes
    EXPECT_EQ(into(gct({0x84210000, 0x00A00000})).size(), 1u);  // past the base, 0x80000000
    EXPECT_EQ(into(gct({0x42000000, 0x90000000, 0x84210000, 0x00A00000})).size(), 0u);
    // The handler's sum is 32 bits: 0x90000000 plus 0xF0A00000 wraps round
    // to 0x80A00000, for an 84 and an 8A alike.
    EXPECT_EQ(into(gct({0x42000000, 0x90000000, 0x84210000, 0xF0A00000})).size(), 1u);
    EXPECT_EQ(into(gct({0x42000000, 0x90000000, 0x8A00100F, 0xF0A00000})).size(), 1u);
    // Only the base's top seven bits are added (codehandleronly.s,
    // _readcodes: rlwinm r12,r6,0,0,6), so a base of 0x90010000 adds
    // 0x90000000 and 0xF09F8000 lands at 0x809F8000, below the range.
    EXPECT_EQ(into(gct({0x42000000, 0x90010000, 0x84210000, 0xF09F8000})).size(), 0u);
    // Unaffected by a base the list can't tell, when it has no Y.
    EXPECT_EQ(into(gct({0x40000000, 0x80001234, 0x84200000, 0x80A00000})).size(), 1u);
    // A copy to the base (M = 0xF): 8A to the value past it, 8C to the
    // base itself, YYYY bytes. Only the base's top seven bits count, so a
    // base of 0x80A00000 still copies to 0x80000000.
    EXPECT_EQ(into(gct({0x8A00100F, 0x00A00000})).size(), 1u);
    EXPECT_EQ(into(gct({0x8A00100F, 0x009FFF00})).size(), 0u);  // 16 bytes, below
    EXPECT_EQ(into(gct({0x42000000, 0x80A00000, 0x8C00100F, 0x00000000})).size(), 0u);
    EXPECT_EQ(scan.unknown, 0u);
    // An 8E is run as an 8C (codehandleronly.s, _op56): YYYY bytes to the
    // base with M = 0xF, which lands in a range at 0x80000000; to a
    // register's address it can't be told.
    const Bytes crossing = gct({0x8E00100F, 0x00000000});
    EXPECT_EQ(codes_writing_into(crossing.data(), crossing.size(), 0x80000000u, 0x80000010u, &scan).size(), 1u);
    EXPECT_EQ(into(gct({0x8E001001, 0x00000000})).size(), 0u);
    EXPECT_EQ(scan.unknown, 1u);
    // A 94 stores a Gecko register as an 84 does: at the value's own
    // address without Y, past the pointer (unknown) with it.
    EXPECT_EQ(into(gct({0x94200000, 0x80A00000})).size(), 1u);
    EXPECT_EQ(scan.unknown, 0u);
    EXPECT_EQ(into(gct({0x94210000, 0x00A00000})).size(), 0u);
    EXPECT_EQ(scan.unknown, 1u);
    // Brawl's own cheats use the pointer's forms of instructions put in
    // (D2), range checks (DE), Gecko registers (90 to 9E) and register
    // conditions (B0 up): sized as the codes without the pointer bit, so
    // the walk goes on past them, their writes unknown. A C4 is put in as
    // a C2 is.
    found = into(gct({0xD2001000, 0x00000001, 0x60000000, 0x00000000,  // line 1: D2, one line after
                      0xDE000000, 0x80008180, 0x92210001, 0x00000010,  // lines 3, 4: DE, a 92 load
                      0x96010001, 0x00000001, 0x9A00100F, 0x00000000,  // lines 5, 6: [r1] changed, a copy past po
                      0xB0000000, 0x00000000, 0xE0000000, 0x80008000,  // lines 7, 8: B0, the end
                      0xC4A00000, 0x00000001, 0x60000000, 0x00000000,  // line 9: a C4 into the range
                      0x04A00010, 0x00000001}));                       // line 11
    EXPECT_TRUE(scan.complete);
    EXPECT_EQ(scan.unknown, 3u);  // D2, 96, 9A
    EXPECT_EQ(found.size(), 2u);
    if (found.size() == 2) {
        EXPECT_EQ(found[0].line, 9u);
        EXPECT_EQ(found[0].lines, 1u);
        EXPECT_EQ(found[1].line, 11u);
    }
    // 70 to 7E run as 60 to 6E: a 76 goto may skip the 42 as a 66 would,
    // so 0x80000000 stays possible. A C8 range check is a condition and a
    // DC an on/off switch, as a CE and a CC are.
    EXPECT_EQ(into(gct({0x76000001, 0x00000000, 0x42000000, 0x90000000, 0x04A00000, 0xDEADBEEF})).size(), 1u);
    EXPECT_EQ(into(gct({0xC8000000, 0x80008100, 0x42000000, 0x90000000, 0x04A00000, 0x00000001})).size(), 1u);
    EXPECT_EQ(into(gct({0xDC000000, 0x00000003, 0x42000000, 0x90000000, 0xE0000000, 0x00000000, 0x04A00000,
                        0x00000001})).size(), 1u);
    // Checked instructions (F2 on the base address, F4 through the pointer)
    // and a search (F6) are sized, so the walk goes on past them: F2's
    // branch is placed as a C2's, F4's can't be, and the codes after an F6
    // run only if it finds its lines, as after a condition.
    found = into(gct({0xF2A00010, 0x00001202, 0x38600001, 0x60000000, 0x60000000, 0x00000000,  // F2, 2 lines
                      0xF4001000, 0x00001201, 0x60000000, 0x00000000,                          // F4, 1 line
                      0xF6000001, 0x80008000, 0x38600001, 0x60000000,                          // F6, 1 line
                      0x42000000, 0x90000000, 0x04A00020, 0x00000001}));
    EXPECT_TRUE(scan.complete);
    EXPECT_EQ(scan.unknown, 1u);
    EXPECT_EQ(found.size(), 2u);
    if (found.size() == 2) {
        EXPECT_EQ(found[0].line, 1u);
        EXPECT_EQ(found[0].lines, 2u);
        EXPECT_EQ(found[0].address, 0x80A00010u);
        EXPECT_EQ(found[1].line, 9u);  // the 42 after the F6 may not run: 0x80000000 stays
    }
    // A register operation (86, 88) writes memory only when its first value
    // is where a register points (its lowest Y bit); otherwise it changes
    // the register alone.
    EXPECT_EQ(into(gct({0x86010000, 0x00000001, 0x88010000, 0x00000001})).size(), 0u);
    EXPECT_EQ(scan.unknown, 2u);
    EXPECT_EQ(into(gct({0x86000000, 0x00000001, 0x88020000, 0x00000001})).size(), 0u);
    EXPECT_EQ(scan.unknown, 0u);
    // Conditions only read: nothing to count.
    EXPECT_EQ(into(gct({0x20A00000, 0x00000001, 0xE2000001, 0x00000000})).size(), 0u);
    EXPECT_EQ(scan.unknown, 0u);

    // A word (04) is written aligned down, as the handler does: one coded
    // for 0x809FFFFF lands at 0x809FFFFC and stays; one coded for
    // 0x80A00003 lands at 0x80A00000.
    EXPECT_EQ(into(gct({0x049FFFFF, 0x00000001})).size(), 0u);
    found = into(gct({0x04A00003, 0x00000001}));
    EXPECT_EQ(found.size(), 1u);
    if (found.size() == 1) EXPECT_EQ(found[0].address, 0x80A00000u);

    // The 5x codes are the 4x ones through the pointer: 52 sets the base
    // as 42 does (without its flags), 50 loads it as 40 does, 56 points it
    // into the list as 46 does, and 54 and 5C store the base or pointer.
    EXPECT_EQ(into(gct({0x52000000, 0x90000000, 0x04A00000, 0x00000001})).size(), 0u);
    EXPECT_EQ(scan.unknown, 0u);
    EXPECT_EQ(into(gct({0x42000000, 0x90000000, 0x52000000, 0x80000000, 0x04A00000, 0x00000001})).size(), 1u);
    EXPECT_EQ(into(gct({0x42000000, 0x90000000, 0x50000000, 0x00001234, 0x04A00000, 0x00000001})).size(), 0u);
    EXPECT_EQ(scan.unknown, 1u);
    EXPECT_EQ(into(gct({0x52010000, 0x00000000, 0x04A00000, 0x00000001})).size(), 0u);  // plus the pointer
    EXPECT_EQ(scan.unknown, 1u);
    EXPECT_EQ(into(gct({0x42000000, 0x90000000, 0x56000010, 0x00000000, 0x04A00000, 0x00000001})).size(), 1u);
    EXPECT_EQ(into(gct({0x54000000, 0x00A00000, 0x5C000000, 0x00A00004})).size(), 0u);
    EXPECT_EQ(scan.unknown, 2u);
    // 44 and 4C store the base or pointer as a word at the value past the
    // base (Y or not); with a Gecko register added (Z) it can't be told.
    EXPECT_EQ(into(gct({0x44000000, 0x00A00000})).size(), 1u);
    EXPECT_EQ(into(gct({0x4C010000, 0x00A00000})).size(), 1u);
    EXPECT_EQ(into(gct({0x44000000, 0x00004000})).size(), 0u);
    EXPECT_EQ(scan.unknown, 0u);
    EXPECT_EQ(into(gct({0x42000000, 0x90000000, 0x4C000000, 0x00A00000})).size(), 0u);
    EXPECT_EQ(into(gct({0x44001001, 0x00A00000})).size(), 0u);
    EXPECT_EQ(scan.unknown, 1u);

    // In Project+, REX and PMEX: the base set to the list's own address
    // (46), then stored at a Brawl module's address (44), which is the
    // loader's memory before the game starts.
    EXPECT_EQ(into(gct({0x46000010, 0x00000000, 0x44000000, 0x00AD8724})).size(), 1u);

    // Lines the handler may run again: a repeat that writes with a MEM2
    // base, then resets the base to MEM1 before going back. The write is
    // checked against both bases, and its MEM1 one is in the loader.
    const Bytes repeat = gct({0x42000000, 0x90000000,   // line 1: MEM2
                              0x60000001, 0x00000000,   // line 2: set a repeat, once more
                              0x04A00000, 0x00000001,   // line 3: 0x90A00000, then 0x80A00000
                              0xE0000000, 0x80000000,   // line 4: back to MEM1
                              0x62000000, 0x00000000}); // line 5: run the repeat
    found = into(repeat);
    EXPECT_EQ(found.size(), 1u);
    if (found.size() == 1) {
        EXPECT_EQ(found[0].line, 3u);
        EXPECT_EQ(found[0].address, 0x80A00000u);
    }
    EXPECT_EQ(scan.unknown, 0u);
    // A goto with a negative count is taken as going back over the base
    // set too. (This handler masks the count so it never goes back, but a
    // list made for another handler may. As this handler takes it, it
    // lands far past the end of a list this short, so the scan also says
    // it may jump out: jump_out_line, tested below.)
    EXPECT_EQ(into(gct({0x42000000, 0x90000000, 0x04A00000, 0x00000001, 0x42000000, 0x80000000, 0x6610FFFD,
                        0x00000000})).size(), 1u);
    // With a base loaded from memory in the stretch, a write that no
    // known base puts in the loader is unknown.
    EXPECT_EQ(into(gct({0x42000000, 0x90000000, 0x60000001, 0x00000000, 0x04004000, 0x00000001, 0x40000000,
                        0x80001234, 0x62000000, 0x00000000})).size(), 0u);
    EXPECT_EQ(scan.unknown, 1u);
    // A return with nothing before it that saved where to: the whole list
    // may run again, so the first write is checked against the later base.
    EXPECT_EQ(into(gct({0x42000000, 0x90000000, 0x04A00000, 0x00000001, 0x42000000, 0x80000000, 0x64000000,
                        0x00000000})).size(), 1u);
    // Gotos forward only (as in Project+ and REX): nothing runs again, and
    // a write keeps the base it had.
    EXPECT_EQ(into(gct({0x42000000, 0x90000000, 0x04A00000, 0x00000001, 0x66100001, 0x00000000, 0x42000000,
                        0x80000000})).size(), 0u);
    EXPECT_EQ(scan.unknown, 0u);
    // A goto forward that may skip a MEM2 base before a repeat that sets
    // only MEM2: the write may still run with the first base, 0x80000000.
    EXPECT_EQ(into(gct({0x66000001, 0x00000000, 0x42000000, 0x90000000, 0x60000001, 0x00000000, 0x04A00000,
                        0x00000001, 0x42000000, 0x90000000, 0x62000000, 0x00000000})).size(), 1u);

    // A code switched off on a Wii U (slot B) is a goto over lines that
    // aren't codes: skipped, not read as codes.
    EXPECT_EQ(into(gct({0x66200002, 0x00000000, 0x04A00000, 0x00000001, 0x60000000, 0x00000000,
                        0x04A00004, 0x00000001})).size(), 1u);
    EXPECT_TRUE(scan.complete);
    // But when another goto may land among those lines (an if/else built
    // from gotos), they are codes that may run: the walk stops at the
    // skip-goto rather than hide them.
    EXPECT_EQ(into(gct({0x66000001, 0x00000000, 0x66200001, 0x00000000, 0x04A00000, 0x60000000})).size(), 0u);
    EXPECT_FALSE(scan.complete);
    EXPECT_EQ(scan.stopped_line, 2u);
    EXPECT_EQ(scan.stopped_type, 0x66u);
    // A goto later in the list, back among the first skip-goto's lines (as
    // a signed count), is found though a skip between them also has a goto
    // landing among its lines: the walk stops at the first skip-goto.
    EXPECT_EQ(into(gct({0x66200001, 0x00000000, 0x04A00000, 0x00000001, 0x66000001, 0x00000000, 0x66200001,
                        0x00000000, 0x60000000, 0x00000000, 0x6600FFFB, 0x00000000})).size(), 0u);
    EXPECT_FALSE(scan.complete);
    EXPECT_EQ(scan.stopped_line, 1u);
    // A goto landing after the skipped lines (on the line the skip-goto
    // lands on too) leaves the skip as it is.
    EXPECT_EQ(into(gct({0x66000002, 0x00000000, 0x66200001, 0x00000000, 0x60000000, 0x00000000,
                        0x04A00000, 0x60000000})).size(), 1u);
    EXPECT_TRUE(scan.complete);
    // A goto with a negative count lands where this handler takes it: the
    // count times 8 masked to bits 9 to 28, so 66008001 on the first line
    // goes 0x7C0008 bytes past the next line, onto a string's bytes there.
    {
        std::vector<std::uint32_t> words;
        words.push_back(0x66008001);
        words.push_back(0);
        // The eight-byte header is added later by gct().
        constexpr std::size_t payload_words = (0x7C0010 - 8) / 4;
        while (words.size() < payload_words) {
            words.push_back(0x04001000);
            words.push_back(0);
        }
        words.push_back(0x06000000);
        words.push_back(0x00000008);
        words.push_back(0x04A00000);
        words.push_back(0x60000000);
        const Bytes far = gct(words);
        EXPECT_EQ(into(far).size(), 0u);
        EXPECT_FALSE(scan.complete);
        EXPECT_EQ(scan.stopped_type, 0x06u);
    }
    // The same for any code's own data: a goto landing on a string's bytes
    // runs them as codes, so the walk stops at the string. Landing after
    // them leaves it as it is.
    EXPECT_EQ(into(gct({0x66000001, 0x00000000, 0x06001000, 0x00000008, 0x04A00000, 0x60000000})).size(), 0u);
    EXPECT_FALSE(scan.complete);
    EXPECT_EQ(scan.stopped_line, 2u);
    EXPECT_EQ(scan.stopped_type, 0x06u);
    EXPECT_EQ(into(gct({0x66000002, 0x00000000, 0x06001000, 0x00000008, 0x60000000, 0x00000000,
                        0x04A00000, 0x60000000})).size(), 1u);
    EXPECT_TRUE(scan.complete);
    // Many gotos are each checked once (the landings are sorted): 8,192
    // gotos and zero-length skips in turn walk to the end.
    {
        std::vector<std::uint32_t> words;
        for (int i = 0; i < 8192; ++i) {
            words.push_back(0x66000000);
            words.push_back(0);
            words.push_back(0x66200000);
            words.push_back(0);
        }
        const Bytes many = gct(words);
        EXPECT_EQ(into(many).size(), 0u);
        EXPECT_TRUE(scan.complete);
    }
    // A goto (its condition may hold) over the list's end code: the
    // handler runs what is after the list, here a loader write a poke put
    // there, which the scan of the list's own bytes never sees. The scan
    // says where it can leave and isn't complete, so the codes start with
    // the game.
    {
        const Bytes list = gct({0x66000002, 0x00000000, 0x04001000, 0x00000001});
        Bytes installed = list;
        put(installed, 0x04A00000);
        put(installed, 0x60000000);
        put(installed, 0xF0000000);
        put(installed, 0);
        const std::vector<KeptOutCode> found =
            codes_writing_into(installed.data(), list.size(), lo, hi, &scan, SIZE_MAX);
        EXPECT_EQ(found.size(), 0u);
        EXPECT_FALSE(scan.complete);
        EXPECT_EQ(scan.jump_out_line, 1u);
    }
    // A gosub past the end, and a goto with a negative count (this handler
    // takes it far forward), are the same.
    EXPECT_EQ(into(gct({0x04001000, 0x00000001, 0x68000001, 0x00000000})).size(), 0u);
    EXPECT_FALSE(scan.complete);
    EXPECT_EQ(scan.jump_out_line, 2u);
    EXPECT_EQ(into(gct({0x6600FFFF, 0x00000000})).size(), 0u);
    EXPECT_EQ(scan.jump_out_line, 1u);
    // A goto landing on the end code itself just ends the run.
    EXPECT_EQ(into(gct({0x66000001, 0x00000000, 0x04A00000, 0x00000001})).size(), 1u);
    EXPECT_TRUE(scan.complete);
    EXPECT_EQ(scan.jump_out_line, 0u);

    // A type it can't size stops the walk, saying where; what came before
    // is still found.
    EXPECT_EQ(into(gct({0x04A00000, 0x00000001, 0xE4000000, 0x00000000, 0x04A00004, 0x00000001})).size(), 1u);
    EXPECT_FALSE(scan.complete);
    EXPECT_EQ(scan.stopped_line, 2u);
    EXPECT_EQ(scan.stopped_type, 0xE4u);
    // A string running past the list's end stops it too.
    EXPECT_EQ(into(gct({0x06A00000, 0x00000100, 0x11223344, 0x55667788})).size(), 0u);
    EXPECT_FALSE(scan.complete);
    // Not a list: nothing looked at.
    EXPECT_EQ(into(Bytes{0x00, 0xD0, 0xC0, 0xDE}).size(), 0u);
    EXPECT_FALSE(scan.valid);
    EXPECT_FALSE(scan.complete);
    // An empty list: nothing to find.
    EXPECT_EQ(into(gct({})).size(), 0u);
    EXPECT_TRUE(scan.complete);
}

// The plan for a code build's run before the game holds Project M 3.6's
// list: 457 codes that write into the loader and 155 whose target the list
// can't tell. At 512 it couldn't, so the launch gave up the run and the
// game stopped at a black screen at its scBoot scene.
void test_left_out_plan_size() {
    const std::uint32_t lo = 0x80A00000, hi = 0x81800000;
    std::vector<std::uint32_t> words;
    std::size_t known = 0, unknown = 0;
    for (std::size_t i = 0; known + unknown < 612; ++i) {
        if ((i % 3 == 2 && unknown < 155) || known == 457) {
            words.push_back(0x14000010);  // through the pointer: where can't be told
            words.push_back(0x00000001);
            ++unknown;
        } else {
            words.push_back(0x04A10000 + 4 * static_cast<std::uint32_t>(known));  // a word in the loader
            words.push_back(0x60000000);
            ++known;
        }
    }
    const Bytes list = gct(words);
    KeptOutScan scan;
    const std::vector<KeptOutCode> found =
        codes_writing_into(list.data(), list.size(), lo, hi, &scan, kMaxLeftOutCodes, true);
    EXPECT_EQ(found.size(), 612u);
    EXPECT_FALSE(scan.more);
    EXPECT_TRUE(scan.complete);
    EXPECT_EQ(scan.unknown, 155u);
    EXPECT_EQ(scan.too_long, 0u);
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
    test_moved_handler(argv[1]);
    test_handler_room();
    test_join();
    test_runs_before_start();
    test_slot_b_codes();
    test_codes_write_over();
    test_codes_writing_into();
    test_codes_writing_into_mem2_top();
    test_left_out_plan_size();
    test_model();
    if (g_failures == 0) std::cout << "codebuild tests passed" << std::endl;
    return g_failures == 0 ? 0 : 1;
}
