// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// RiftWii's own piece in a copy of an IOS (riftwii/iospiece.hpp): the image it
// is put into, and its ARM words on the stand-in of arm926.hpp. The images here
// are made up: Nintendo's are not in the repository.
#include "fat32_image.hpp"
#include "iospiece_machine.hpp"
#include "riftwii/disc.hpp"
#include "riftwii/launchargs.hpp"
#include "riftwii/osrestart.hpp"
#include "riftwii/restartlaunch.hpp"
#include "riftwii/sha1.hpp"
#include "riftwii/source.hpp"

using namespace piece_machine;

namespace {

bool same(const Bytes& a, u32 at_a, const Bytes& b, u32 at_b, u32 size) {
    return at_a + size <= a.size() && at_b + size <= b.size() && std::memcmp(&a[at_a], &b[at_b], size) == 0;
}

void test_changed_image() {
    const Bytes before = make_image();
    const Bytes after = changed();
    const IosImage old_image = parsed(before);
    const IosImage image = parsed(after);
    constexpr u32 kShift = 0x60;
    EXPECT_EQ(after.size(), before.size() + kShift + kPieceFileBytes);
    EXPECT_EQ(ios_image_bytes(image), after.size());
    EXPECT_TRUE(image.kernel == old_image.kernel);
    EXPECT_EQ(image.segments.size(), std::size_t{kPieces + 1});

    // The header, loader and ELF header: only the size and the count changed.
    Bytes head(before.begin(), before.begin() + kTableAt);
    put32(head, 8, kElfBytes + kShift + kPieceFileBytes);
    put_be16(&head[kElfAt + 44], kPieces + 1);
    EXPECT_TRUE(same(head, 0, after, 0, kTableAt));

    // The piece is in front of the first one at a higher address: the lists.
    const IosSegment& piece = image.segments[2];
    EXPECT_EQ(piece.virtual_address, ios_piece::kAddress);
    EXPECT_EQ(piece.physical_address, ios_piece::kAddress);
    EXPECT_EQ(piece.file_size, kPieceFileBytes);
    EXPECT_EQ(piece.memory_size, ios_piece::kMemoryBytes);
    EXPECT_EQ(piece.flags, kShared);
    EXPECT_EQ(piece.file_offset + piece.file_size, image.elf_size);
    EXPECT_TRUE(std::is_sorted(image.segments.begin() + 2, image.segments.end(),
                               [](const IosSegment& a, const IosSegment& b) { return a.virtual_address < b.virtual_address; }));

    // The lists' own entries grew, by one entry each, inside the memory they had.
    EXPECT_EQ(image.segments[0].file_size, (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[0].memory_size, (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[1].file_offset, 0x34 + (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[1].virtual_address, 0x138F0000 + (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[1].physical_address, 0x138F0000 + (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[1].file_size, kNotesBytes + 0x28);
    EXPECT_EQ(image.segments[1].memory_size, kNotesBytes + 0x28);
    EXPECT_EQ(image.segments[3].file_offset, 0x34u);
    EXPECT_EQ(image.segments[3].file_size, kListsBytes + kGrowth);
    EXPECT_EQ(image.segments[3].memory_size, kHeapBytes);
    EXPECT_EQ(image.segments[3].file_offset + image.segments[3].file_size,
              image.segments[1].file_offset + image.segments[1].file_size);
    EXPECT_EQ(image.segments[3].virtual_address, 0x138F0000u);

    // Every other piece: the same entry but for its place in the file, and
    // word for word the same content.
    for (u32 i = 3; i < kPieces; ++i) {
        const u32 old_entry = kTableAt + i * 0x20, entry = old_entry + 0x20;
        EXPECT_EQ(get32(after, entry), get32(before, old_entry));
        EXPECT_EQ(get32(after, entry + 4), get32(before, old_entry + 4) + kShift);
        EXPECT_TRUE(same(before, old_entry + 8, after, entry + 8, 0x18));
        const IosSegment& old_segment = old_image.segments[i];
        EXPECT_TRUE(same(before, kElfAt + old_segment.file_offset, after, kElfAt + image.segments[i + 1].file_offset,
                         old_segment.file_size));
    }
    // And everything behind the old lists, padding too.
    const u32 rest = kNotesAt + kNotesBytes;
    EXPECT_TRUE(same(before, rest, after, rest + kShift, static_cast<u32>(before.size()) - rest));

    // The processes: the old ones, and then the piece's.
    const u32 notes = kElfAt + image.segments[1].file_offset;
    EXPECT_EQ(get32(after, notes), 0u);
    EXPECT_EQ(get32(after, notes + 4), kNotesBytes - 12 + 0x28);
    EXPECT_TRUE(same(before, kNotesAt + 8, after, notes + 8, kNotesBytes - 8));
    const u32 process[] = {0x0B, 4, 9, 0x13700000, 0x7D, 0x48, 0x7E, IOSRT_STACK_BYTES, 0x7F, kPieceEnd};
    for (u32 i = 0; i < 10; ++i) EXPECT_EQ(get32(after, notes + kNotesBytes + i * 4), process[i]);

    // The room for the image must be exactly right.
    Bytes out(after.size() + 4);
    std::string error;
    EXPECT_FALSE(put_ios_piece(before.data(), before.size(), old_image, kModules, with_number(1), out.data(), out.size(), error));
    EXPECT_FALSE(put_ios_piece(before.data(), before.size(), old_image, kModules, with_number(1), out.data(), after.size() - 4, error));
    EXPECT_FALSE(put_ios_piece(before.data(), before.size(), old_image, kModules, with_number(1), nullptr, after.size(), error));
    EXPECT_FALSE(error.empty());
    // A changed image does not take a second one.
    EXPECT_FALSE(ios_piece_problem(after.data(), after.size(), image, kModules).empty());
}

// Two instructions change for it and nothing else, or the image is not built.
void test_any_signature() {
    constexpr u32 kMoved = 0x60;  // what the two longer lists take, in whole cache lines
    // Two modules at the parts of IOS58's that hold the checks.
    const auto image_with = [](u32 first, u32 second) {
        Bytes bytes = make_image();
        const u32 address[] = {first & ~0x1Fu, second & ~0x1Fu};
        for (u32 i = 0; i < 2; ++i) {
            const u32 entry = kTableAt + (3 + i) * 0x20;
            put32(bytes, entry + 8, address[i]);
            put32(bytes, entry + 12, address[i]);
            put32(bytes, entry + 20, kModuleBytes);
        }
        put_be16(&bytes[kElfAt + kModulesOffset + (first & 0x1F)], 0x2007);
        put_be16(&bytes[kElfAt + kModulesOffset + kModuleBytes + (second & 0x1F)], 0x2007);
        return bytes;
    };
    const auto put = [](const Bytes& bytes, bool any, std::string& error) {
        const IosImage image = parsed(bytes);
        IosPieceOptions options = with_number(kStartNumber);
        options.take_any_signature = any;
        Bytes out(ios_piece_image_bytes(image));
        const bool done = put_ios_piece(bytes.data(), bytes.size(), image, kModules, options, out.data(), out.size(), error);
        EXPECT_EQ(done, error.empty());
        u32 at[kIosSignatureChecks];
        std::string why;
        const bool found = find_ios_signature_checks(bytes.data(), bytes.size(), image, at, why);
        if (any) EXPECT_EQ(found, done);
        if (any) EXPECT_EQ(why, error);
        return out;
    };
    constexpr u32 kFirst = 0x13A7547A, kSecond = 0x13A75626;
    const u32 file_at[] = {kElfAt + kModulesOffset + (kFirst & 0x1F),
                           kElfAt + kModulesOffset + kModuleBytes + (kSecond & 0x1F)};
    std::string error;
    const Bytes good = image_with(kFirst, kSecond);
    const Bytes checked = put(good, false, error);
    Bytes any = put(good, true, error);
    EXPECT_EQ(error, "");
    for (const u32 at : file_at) {
        EXPECT_EQ(be16(&checked[at + kMoved]), 0x2007);
        EXPECT_EQ(be16(&any[at + kMoved]), 0x2000);
        put_be16(&any[at + kMoved], 0x2007);
    }
    EXPECT_TRUE(any == checked);

    // Another instruction at either place, or nothing at all there.
    for (const u32 at : file_at) {
        Bytes other = good;
        other[at + 1] = 0x06;
        put(other, true, error);
        EXPECT_TRUE(error.find("0x00002006") != std::string::npos);
    }
    put(make_image(), true, error);
    EXPECT_TRUE(error.find("nothing is loaded at 0x13a7547a") != std::string::npos);
    // A module that ends in the middle of the second one.
    Bytes shorter = good;
    put32(shorter, kTableAt + 4 * 0x20 + 16, (kSecond & 0x1F) + 1);
    put(shorter, true, error);
    EXPECT_TRUE(error.find("nothing is loaded at 0x13a75626") != std::string::npos);
    // A file of another size is not looked at.
    u32 at[kIosSignatureChecks];
    EXPECT_FALSE(find_ios_signature_checks(good.data(), good.size() - 4, parsed(good), at, error));
    EXPECT_FALSE(find_ios_signature_checks(nullptr, good.size(), parsed(good), at, error));
}

void test_refused_images() {
    EXPECT_EQ(problem(make_image()), "");
    Bytes bytes = make_image();
    put32(bytes, kElfAt + kKernelOffset + 0x17D4, 0xFFFF2484);
    EXPECT_FALSE(problem(bytes).empty());  // an unknown kernel
    bytes = make_image();
    bytes.resize(bytes.size() + 4);
    EXPECT_TRUE(problem(bytes).find("another size") != std::string::npos);
    const struct {
        u32 at, value;
        const char* reason;
    } damage[] = {
        {kTableAt, 1, "table of pieces"},
        {kTableAt + 4, 0x38, "table of pieces"},
        {kTableAt + 16, kPieces * 0x20 - 0x20, "table of pieces"},
        {kTableAt + 0x20, 1, "list of processes"},
        {kTableAt + 0x24, 0x34 + kPieces * 0x20 + 4, "list of processes"},
        {kTableAt + 0x30, kNotesBytes - 4, "list of processes"},
        {kTableAt + 0x28, 0x138F0000, "list of processes"},
        {kTableAt + 0x40, 0, "not loaded as"},
        {kTableAt + 0x48, 0x138E0000, "not loaded as"},
        {kTableAt + 0x50, kListsBytes - 4, "not loaded as"},
        {kTableAt + 0x50, kListsBytes + 4, "not loaded as"},  // something else behind the lists
        {kTableAt + 0x54, kListsBytes + kGrowth - 4,
         "no room to grow: at 0x138f0000 they fill 0x0000023c of 0x00000280 bytes, and 72 more are needed"},
        {kTableAt + 4 * 0x20 + 12, 0x138F0280,
         "they end at 0x138f023c, and piece 4 is in the way at 0x138f0280 (0x00002000 bytes)"},
        {kTableAt + 4 * 0x20 + 8, 0x20010000, "piece 5 is not in the order"},
        {kTableAt + 3 * 0x20 + 8, 0x13600000, "piece 3 is not in the order"},
        {kTableAt + 5 * 0x20, 4, "unknown kind"},
        {kTableAt + 5 * 0x20 + 4, 0x100, "lies in its two lists"},
        {kNotesAt, 4, "unknown start"},
        {kNotesAt + 4, kNotesBytes, "unknown start"},
        {kNotesAt + 12, 0x0C, "unknown entry"},
        {kNotesAt + 12 + 0x28 + 32, 0x80, "unknown entry"},
    };
    for (const auto& d : damage) {
        bytes = make_image();
        put32(bytes, d.at, d.value);
        const std::string why = problem(bytes);
        if (why.find(d.reason) == std::string::npos)
            std::cerr << "at 0x" << std::hex << d.at << std::dec << ": " << why << std::endl;
        EXPECT_TRUE(why.find(d.reason) != std::string::npos);
    }
}

// The smallest room, and what is said without judging the lists.
void test_room() {
    Bytes bytes = make_image();
    put32(bytes, kTableAt + 0x54, kListsBytes + kGrowth);
    EXPECT_EQ(problem(bytes), "");
    bytes = make_image();
    put32(bytes, kTableAt + 4 * 0x20 + 12, 0x138F0284);
    EXPECT_EQ(problem(bytes), "");
    put32(bytes, kTableAt + 0x54, kListsBytes);
    EXPECT_FALSE(problem(bytes).empty());
    // The piece's own memory is judged apart from that.
    const IosImage image = parsed(bytes);
    EXPECT_EQ(ios_piece_memory_problem(bytes.data(), bytes.size(), image, kModules), "");
    EXPECT_FALSE(ios_piece_memory_problem(bytes.data(), bytes.size(), image, {module_at(0x13700000)}).empty());
    EXPECT_FALSE(ios_piece_memory_problem(bytes.data(), bytes.size() - 4, image, kModules).empty());
    EXPECT_FALSE(ios_piece_memory_problem(nullptr, 0, image, kModules).empty());
    EXPECT_EQ(ios_process_count(image), 2u);
    EXPECT_EQ(ios_process_count(parsed(changed())), 3u);
    EXPECT_EQ(ios_process_count(IosImage{}), 0u);
}

void test_refused_memory() {
    // A piece of the IOS there, by its real address or the one programs see,
    // and by the page IOS rounds it up to.
    for (const u32 word : {8u, 12u}) {
        for (const u32 address : {0x13700000u, 0x136FE000u + 0x1000, 0x136FF000u}) {
            Bytes bytes = make_image();
            put32(bytes, kTableAt + 5 * 0x20 + word, address);
            EXPECT_FALSE(problem(bytes).empty());
        }
    }
    Bytes bytes = make_image();
    put32(bytes, kTableAt + 5 * 0x20 + 8, 0x13780000);  // in the same page table, with its own domain
    EXPECT_TRUE(problem(bytes).find("closes it to others") != std::string::npos);

    // Another file of the IOS.
    EXPECT_FALSE(problem(make_image(), {}).empty());
    EXPECT_TRUE(problem(make_image(), {module_at(0x13B00000), module_at(0x13700000)}).find("module") != std::string::npos);
    EXPECT_FALSE(problem(make_image(), {module_at(0x136FF000, 0x1001)}).empty());
    EXPECT_FALSE(problem(make_image(), {module_at(kPieceEnd - 4, 4)}).empty());
    EXPECT_FALSE(problem(make_image(), {module_at(0x13780000, 0x1000, 0x00300006)}).empty());
    EXPECT_EQ(problem(make_image(), {module_at(0x136FF000)}), "");
    // More in the file than in memory: the larger size counts.
    IosSegment damaged = module_at(0x136FF000);
    damaged.file_size = 0x1100;
    EXPECT_TRUE(problem(make_image(), {damaged}).find("module") != std::string::npos);
    EXPECT_EQ(problem(make_image(), {module_at(kPieceEnd)}), "");
    IosSegment moved = module_at(0x13700000);
    moved.physical_address = 0x13B00000;
    EXPECT_FALSE(problem(make_image(), {moved}).empty());
    moved = module_at(0x13B00000);
    moved.physical_address = 0x13700000;
    EXPECT_FALSE(problem(make_image(), {moved}).empty());

    // The kernel's own list.
    const u32 regions = kElfAt + kRegionsOffset;
    bytes = make_image();
    put32(bytes, regions, 0xFFF00001);
    EXPECT_TRUE(problem(bytes).find("found 0 times") != std::string::npos);
    bytes = make_image();
    for (u32 i = 0; i < 24; i += 4) put32(bytes, regions + 0x200 + i, get32(bytes, regions + i));
    EXPECT_TRUE(problem(bytes).find("found 2 times") != std::string::npos);
    bytes = make_image();
    put32(bytes, regions + 24 + 8, 0);  // ends too early
    EXPECT_TRUE(problem(bytes).find("not as RiftWii knows it (1 parts)") != std::string::npos);
    bytes = make_image();
    put32(bytes, regions + 24, 0x13700000);
    put32(bytes, regions + 24 + 4, 0x13700000);
    EXPECT_TRUE(problem(bytes).find("the kernel uses it") != std::string::npos);
    bytes = make_image();
    put32(bytes, regions + 24, 0x13760000);
    put32(bytes, regions + 24 + 4, 0x13760000);
    put32(bytes, regions + 24 + 8, 0x10000);
    put32(bytes, regions + 24 + 12, 3);
    EXPECT_TRUE(problem(bytes).find("closes it to others") != std::string::npos);
}

void test_piece_answers() {
    Piece p(changed());
    p.ask(1, 0x13400800);  // open: the argument is where the name is
    p.ask(6, IOSRT_ASK_MAGIC);
    p.ask(6, IOSRT_ASK_VERSION);
    p.ask(6, IOSRT_ASK_START_NUMBER);
    p.ask(6, 0);
    p.ask(6, 99);
    p.ask(7, IOSRT_ASK_MAGIC);  // an ioctlv
    p.ask(3, 1);                // a read
    // A state asked for with no, too little or a crooked room.
    p.ask(6, IOSRT_ASK_STATE, 0, sizeof(iosrt_state));
    p.ask(6, IOSRT_ASK_STATE, 0x13600000, sizeof(iosrt_state) - 4);
    p.ask(6, IOSRT_ASK_STATE, 0x13600004, sizeof(iosrt_state));
    p.ask(2, 0);  // close
    const u32 unknown = static_cast<u32>(IOSRT_UNKNOWN_REQUEST), bad = static_cast<u32>(IOSRT_BAD_REQUEST);
    const u32 expected[] = {0,       0x52494654, IOSRT_VERSION,       kStartNumber, unknown, unknown,
                            unknown, unknown,    bad,     bad,          bad,     0};
    p.run();
    EXPECT_FALSE(p.arm.failed);
    EXPECT_EQ(p.devices, "/dev/riftwii\n/dev/sdio/sdhc\n/dev/usb2\n");
    EXPECT_EQ(p.replies.size(), std::size(expected));
    for (std::size_t i = 0; i < p.replies.size() && i < std::size(expected); ++i) {
        EXPECT_EQ(p.replies[i].first, p.requests[i]);
        EXPECT_EQ(p.replies[i].second, expected[i]);
    }
}

// A call IOS refuses ends the process instead of keeping the processor busy.
void test_piece_stops() {
    const std::pair<u32, u32> cases[] = {{0x0A, 1}, {0x1B, 2}, {0x0E, 5}};
    for (const auto& [call, calls] : cases) {
        Piece p(changed());
        p.refused_call = call;
        EXPECT_EQ(p.run(), 0xFFFF0100u);
        EXPECT_FALSE(p.arm.failed);
        EXPECT_EQ(p.arm.r[13], kPieceEnd);
        EXPECT_EQ(p.calls, calls);
        EXPECT_TRUE(p.replies.empty());
    }
}

// Where the kernel's word is in the image with the piece.
u32 module_call_word(const Bytes& bytes) {
    return get32(bytes, kElfAt + kKernelOffset + 0x60 + 0x17D4);
}

void test_kernel_word() {
    const IosDiscModule disc = made_up_disc();
    EXPECT_EQ(module_call_word(changed()), 0xFFFF2488u);
    const Bytes plain = changed();
    const Bytes hooked = changed(disc_options(disc, true));
    EXPECT_EQ(module_call_word(hooked), kModuleHook);
    // Nothing else of the IOS differs.
    Bytes same_word = hooked;
    put32(same_word, kElfAt + kKernelOffset + 0x60 + 0x17D4, 0xFFFF2488);
    EXPECT_TRUE(same(plain, 0, same_word, 0, static_cast<u32>(plain.size()) - kPieceFileBytes));

    // A disc program RiftWii does not know is never used.
    IosDiscModule other = disc;
    other.mark ^= 4;
    const Bytes bytes = make_image();
    const IosImage image = parsed(bytes);
    Bytes out(ios_piece_image_bytes(image));
    std::string error;
    EXPECT_FALSE(put_ios_piece(bytes.data(), bytes.size(), image, kModules, disc_options(other, true), out.data(),
                               out.size(), error));
    EXPECT_TRUE(error.find("another build") != std::string::npos);
    other = made_up_disc(kWiiUBuild);
    other.image_problem = "something";
    EXPECT_FALSE(put_ios_piece(bytes.data(), bytes.size(), image, kModules, disc_options(other, true), out.data(),
                               out.size(), error));
    EXPECT_EQ(error, "it has the word of a Wii U's build, but something");
}

void test_detours() {
    const IosDiscModule disc = made_up_disc();
    Piece p(changed(disc_options(disc, true)));
    p.load_disc_program();
    // Another module first; and the routines run as they are, so the ARM's
    // instruction cache has their old instructions.
    arm926::Arm& arm = p.arm;
    arm.memory[kHeader + 24] = 0x20100000;
    p.module_loaded();
    arm.drop(kHeader, 32);
    arm.memory[kHeader + 24] = kDiscEntry;
    p.check_routines();
    p.module_loaded();
    EXPECT_EQ(arm.memory[ios_disc::kIoctlAt], 0x4B004718u);
    EXPECT_EQ(arm.memory[ios_disc::kIoctlAt + 4], kPieceWords[IOSRT_HEADER_AT / 4 + 2]);
    EXPECT_EQ(arm.memory[ios_disc::kIoctlAt + 8], kRoutineStart[2]);
    EXPECT_EQ(arm.memory[ios_disc::kCommandAt + 4], kPieceWords[IOSRT_HEADER_AT / 4 + 3]);
    p.check_routines();
    p.check_routines();

    const iosrt_state state = p.state();
    EXPECT_EQ(state.module_calls, 2u);
    EXPECT_EQ(state.odd_calls, 0u);
    EXPECT_EQ(state.last_header, kHeader);
    EXPECT_EQ(state.entries[0], 0x20100000u);
    EXPECT_EQ(state.entries[1], kDiscEntry);
    EXPECT_EQ(state.detour, static_cast<u32>(IOSRT_INSTALLED));
    for (u32 i = 0; i < 256; ++i) {
        EXPECT_EQ(state.ioctls[i], i == 0x79 ? 2u : 0u);
        EXPECT_EQ(state.commands[i], i == 0x70 ? 2u : 0u);
    }
}


void check_sum(Piece& p, u32 sector, u32 count) {
    iosrt_sum sum{0, 0};
    for (u32 i = 0; i < count * 128; ++i) iosrt_sum_word(&sum, Slot::word_on_card(sector + i / 128, i % 128));
    EXPECT_EQ(p.now(IOSRT_CARD_SUM, sector, count), 0u);
    EXPECT_EQ(p.arm.memory[0x13600000], sum.words);
    EXPECT_EQ(p.arm.memory[0x13600004], sum.order);
}

void test_card() {
    const struct {
        bool ready, high_capacity, answers_in_cache;
    } cards[] = {{true, true, true},  {true, false, true},  {false, true, true},  {false, false, true},
                 {true, true, false}, {true, false, false}, {false, true, false}, {false, false, false}};
    for (const auto& card : cards) {
        Piece p(changed());
        p.slot.answers_in_cache = card.answers_in_cache;
        p.slot.ready = card.ready;
        p.slot.high_capacity = card.high_capacity;
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        EXPECT_TRUE(p.slot.selected);
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);  // twice is once
        EXPECT_EQ(p.slot.opens, card.ready ? 1 : 2);
        EXPECT_EQ(p.timers, card.ready ? 0 : 2);  // while the card came up
        check_sum(p, 5, 1);
        check_sum(p, 0, 64);
        check_sum(p, 1000, 65);
        check_sum(p, 0x7FFF00, 200);
        // A read that fails is tried again, three times in all.
        p.slot.refused_reads = 2;
        check_sum(p, 77, 3);
        p.slot.refused_reads = 3;
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 77, 3), kCardError);
        const iosrt_card_state state = p.state().card;
        EXPECT_EQ(state.high_capacity, card.high_capacity ? 1u : 0u);
        EXPECT_EQ(state.error, static_cast<u32>(IOSRT_CARD_READ));
        EXPECT_EQ(state.answer, -5);
        EXPECT_EQ(state.detail, 77u);
        EXPECT_EQ(state.sectors, 1u + 64 + 65 + 200 + 3);
        EXPECT_EQ(state.read_errors, 5u);
        EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
        EXPECT_FALSE(p.slot.selected);
        EXPECT_EQ(p.slot.opens, p.slot.closes);
        EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 5, 1), kCardError);
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        check_sum(p, 5, 1);
    }
}

// What must never reach the card.
void test_card_ranges() {
    for (const bool high_capacity : {true, false}) {
        Piece p(changed());
        p.slot.high_capacity = high_capacity;
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 5, 0), kCardError);
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 0xFFFFFFFF, 2), kCardError);
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 2, 0xFFFFFFFF), kCardError);
        if (!high_capacity) {
            EXPECT_EQ(p.now(IOSRT_CARD_SUM, 0x7FFFFF, 2), kCardError);
        }
        EXPECT_EQ(p.state().card.error, static_cast<u32>(IOSRT_CARD_RANGE));
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 5, 1, 4), kBadRequest);
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 5, 1, 8, 0), kBadRequest);
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 5, 1, 8, 0x13600010), kBadRequest);
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 5, 1, 8, 0x13600000, 4), kBadRequest);
        EXPECT_EQ(p.slot.reads, 0);
        // Another range than the one before in the same place: not that one, from the
        // ARM's cache. The old one has a length that would keep the piece busy.
        const u32 next = 0x13500000 + (static_cast<u32>(p.requests.size()) + 1) * 0x40;
        p.arm.memory[next] = 9;
        p.arm.memory[next + 4] = 0x00400000;
        EXPECT_TRUE(p.arm.seen(next) == 9 && p.arm.seen(next + 4) == 0x00400000);
        check_sum(p, 77, 3);
        p.ask(6, IOSRT_CARD_SUM, 0x13600000, 32);  // not in a line of its own
        p.arm.memory[p.requests.back() + 16] = next + 16;
        p.arm.memory[p.requests.back() + 20] = 8;
        p.arm.memory[next + 16] = 5;
        p.arm.memory[next + 20] = 1;
        p.run();
        EXPECT_FALSE(p.arm.failed);
        EXPECT_EQ(p.replies.back().second, kBadRequest);
        check_sum(p, high_capacity ? 0xFFFFFFFF : 0x7FFFFF, 1);
    }
}

// A card that is missing or does not answer gives an error, the slot is let go
// of, and the piece goes on answering.
void test_card_failures() {
    const struct {
        bool card, ready, never_up;
        u32 fails_command, error;
    } cases[] = {
        {false, true, false, 0xFFFF, IOSRT_CARD_MISSING}, {true, false, true, 0xFFFF, IOSRT_CARD_IDENTIFY},
        {true, false, false, 2, IOSRT_CARD_IDENTIFY},     {true, true, false, 7, IOSRT_CARD_SELECT},
        {true, true, false, 0x10, IOSRT_CARD_SETTINGS},   {true, true, false, 6, IOSRT_CARD_SETTINGS},
    };
    for (const auto& c : cases) {
        Piece p(changed());
        p.slot.card = c.card;
        p.slot.ready = c.ready;
        p.slot.never_up = c.never_up;
        p.slot.fails_command = c.fails_command;
        EXPECT_EQ(p.now(IOSRT_CARD_START), kCardError);
        const iosrt_card_state state = p.state().card;
        EXPECT_EQ(state.error, c.error);
        EXPECT_EQ(state.started, 0u);
        EXPECT_EQ(p.slot.opens, p.slot.closes);
        EXPECT_TRUE(p.timers <= 100);
        EXPECT_EQ(p.now(IOSRT_ASK_MAGIC), IOSRT_MAGIC);
        // The card is there after all.
        p.slot.card = p.slot.ready = true;
        p.slot.fails_command = 0xFFFF;
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        check_sum(p, 9, 2);
    }
}

// A slot that does not close is still the piece's: no stop says 0 before it has.
void test_card_close_fails() {
    Piece p(changed());
    EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
    p.slot.refused_closes = 2;
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(p.now(IOSRT_CARD_STOP), kCardError);
        const iosrt_card_state state = p.state().card;
        EXPECT_TRUE(state.started == 0 && state.error == IOSRT_CARD_OPEN && state.answer == -4);
        EXPECT_EQ(p.slot.closes, 0);
    }
    EXPECT_EQ(p.now(IOSRT_CARD_SUM, 5, 1), kCardError);  // let go of in between
    EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
    EXPECT_EQ(p.slot.closes, 1);
    EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
    EXPECT_EQ(p.slot.closes, 1);
    // The same after a start that failed: its own reason, and the slot still open.
    p.slot.card = false;
    p.slot.refused_closes = 2;
    EXPECT_EQ(p.now(IOSRT_CARD_START), kCardError);
    EXPECT_EQ(p.state().card.error, static_cast<u32>(IOSRT_CARD_MISSING));
    EXPECT_EQ(p.now(IOSRT_CARD_STOP), kCardError);
    p.slot.card = true;
    EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);  // closes it first
    EXPECT_TRUE(p.slot.opens == 3 && p.slot.closes == 2);
    check_sum(p, 9, 2);
    EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
    EXPECT_EQ(p.slot.opens, p.slot.closes);
}

void check_usb_sum(Piece& p, const FakeDrive& drive, u32 sector, u32 count, int line) {
    iosrt_sum sum{0, 0};
    for (u32 i = 0; i < count * 128; ++i) iosrt_sum_word(&sum, drive.word(sector + i / 128, i % 128));
    const u32 answer = p.now(IOSRT_DRIVE_SUM, sector, count);
    if (answer != 0 || p.arm.memory[0x13600000] != sum.words || p.arm.memory[0x13600004] != sum.order) {
        std::cerr << "FAILED: the drive's sectors, asked for at line " << line << std::endl;
        ++g_failures;
    }
}
#define CHECK_USB(p, sector, count) check_usb_sum(p, p.usb.drives[0], sector, count, __LINE__)
void expect_drive_error(Piece& p, u32 error, std::int32_t answer, int line) {
    const iosrt_drive_state state = p.state().drive;
    if (state.error == error && state.answer == answer) return;
    std::cerr << "FAILED: at line " << line << " the drive's error is " << state.error << " (" << state.answer << ", "
              << state.detail << "), not " << error << " (" << answer << ")" << std::endl;
    ++g_failures;
}
#define EXPECT_USB_ERROR(p, error, answer) expect_drive_error(p, error, answer, __LINE__)
constexpr std::int32_t kUsbStall = static_cast<std::int32_t>(FakeUsb::kStall), kUsbGone = static_cast<std::int32_t>(FakeUsb::kGone);

void test_usb_drive() {
    for (const bool by_processor : {false, true}) {
        Piece p(changed());
        FakeUsb& usb = p.usb;
        usb.by_processor = by_processor;
        FakeDrive drive;
        drive.last_sector = 0xE8E088AF;  // two terabytes, all but a few
        drive.not_ready = 2;
        usb.drives = {drive};
        EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5, 1), kUsbError);
        EXPECT_USB_ERROR(p, IOSRT_DRIVE_NOT_STARTED, 0);
        EXPECT_EQ(usb.opens, 0);
        EXPECT_EQ(start_first(p), 0u);
        EXPECT_EQ(start_first(p), kBadRequest);  // which drive is not changed under way
        EXPECT_EQ(usb.resets, 0);
        CHECK_USB(p, 5, 1);
        CHECK_USB(p, 0, 64);
        CHECK_USB(p, 0x12345, 33);
        CHECK_USB(p, 1000, 200);
        CHECK_USB(p, drive.last_sector - 64, 65);
        // Another range than the one before in the same place, as with the card.
        const u32 next = 0x13500000 + (static_cast<u32>(p.requests.size()) + 1) * 0x40;
        p.arm.memory[next] = 9;
        p.arm.memory[next + 4] = 2;
        EXPECT_TRUE(p.arm.seen(next) == 9 && p.arm.seen(next + 4) == 2);
        CHECK_USB(p, 5, 1);
        const int before = usb.sector_reads;
        for (const auto& [sector, count] : std::vector<std::pair<u32, u32>>{
                 {5, 0}, {drive.last_sector, 2}, {drive.last_sector + 1, 1}, {0xFFFFFFFF, 1}, {2, 0xFFFFFFFF}})
            EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, sector, count), kUsbError);
        EXPECT_EQ(usb.sector_reads, before);
        EXPECT_USB_ERROR(p, IOSRT_DRIVE_RANGE, 0);
        const iosrt_drive_state state = p.state().drive;
        EXPECT_EQ(state.sectors, 1u + 1 + 64 + 33 + 200 + 65 + 1);
        EXPECT_TRUE(state.started == 1 && state.stuck == 0 && state.timeouts == 0 && state.read_errors == 0);
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_TRUE(usb.opens == 1 && usb.closes == 1 && !usb.handle_open);
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5, 1), kUsbError);
        EXPECT_EQ(start_first(p), 0u);
        CHECK_USB(p, 5, 1);
        // Never anything but reading.
        for (const auto& [command, times] : usb.commands)
            EXPECT_TRUE(times != 0 && (command == 0 || command == 3 || command == 0x25 || command == 0x28));
        // The card still works beside it, in the same room.
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        check_sum(p, 5, 3);
        CHECK_USB(p, 5, 3);
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        check_sum(p, 6, 3);
        EXPECT_EQ(p.now(IOSRT_ASK_MAGIC), IOSRT_MAGIC);
    }
}

// The drive must be the one RiftWii saw, and the only one like it.
void test_usb_which_drive() {
    FakeDrive wanted;
    const auto other = [&](u32 id) {
        FakeDrive drive = wanted;
        drive.id = id;
        return drive;
    };
    const auto start = [&](const std::vector<FakeDrive>& drives, u32 error, std::int32_t answer, u32 detail) {
        Piece p(changed());
        p.usb.drives = drives;
        const u32 result = start_drive(p, as_seen(wanted));
        EXPECT_EQ(result, error == 0 ? 0u : kUsbError);
        const iosrt_drive_state state = p.state().drive;
        EXPECT_EQ(state.error, error);
        EXPECT_EQ(state.answer, answer);
        EXPECT_EQ(state.detail, detail);
        EXPECT_EQ(p.usb.handle_open, error == 0);
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_EQ(p.usb.opens, p.usb.closes);
        return p.waited_us;
    };
    FakeDrive small = other(0xE7010001);
    small.last_sector -= 1;
    FakeDrive changed_one = other(0xE7010001);
    changed_one.seed = 8;
    FakeDrive big_sectors = other(0xE7010001);
    big_sectors.sector_bytes = 4096;
    FakeDrive no_drive = other(0xE7010001);
    no_drive.is_storage = false;
    FakeDrive stranger = other(0xE7010001);
    stranger.vendor_product ^= 1;
    FakeDrive empty = other(0xE7010001);
    empty.not_ready = 99;
    empty.sense = 0x023A00;
    start({small}, IOSRT_DRIVE_OTHER, 1, small.last_sector);
    start({changed_one}, IOSRT_DRIVE_OTHER, 2, as_seen(changed_one).first_sector.words);
    start({big_sectors}, IOSRT_DRIVE_SECTOR_BYTES, 0, 4096);
    start({no_drive}, IOSRT_DRIVE_NO_STORAGE, 0, no_drive.id);
    EXPECT_TRUE(start({stranger}, IOSRT_DRIVE_MISSING, 0, 1) <= 5000000);
    EXPECT_TRUE(start({}, IOSRT_DRIVE_MISSING, 0, 0) <= 5000000);
    // A slot for cards with none in it answers at once.
    EXPECT_TRUE(start({empty}, IOSRT_DRIVE_NOT_READY, IOSRT_DRIVE_REFUSED, 0x023A00) == 0);
    // Whichever comes first, the right one is taken, and its sectors are read.
    for (const FakeDrive& wrong : {small, changed_one, big_sectors, no_drive, stranger})
        for (const bool first : {true, false}) {
            Piece p(changed());
            p.usb.drives = first ? std::vector<FakeDrive>{wanted, wrong} : std::vector<FakeDrive>{wrong, wanted};
            EXPECT_EQ(start_drive(p, as_seen(wanted)), 0u);
            check_usb_sum(p, wanted, 4000, 70, __LINE__);
        }
    // Two that are the same in all of it.
    start({wanted, other(0xE7010001)}, IOSRT_DRIVE_SEVERAL, 0, 2);
    // One that can't be looked at might be the same.
    FakeDrive silent = other(0xE7010001);
    silent.deaf = true;
    start({wanted, silent}, IOSRT_DRIVE_DESCRIPTORS, IOSRT_DRIVE_TIMED_OUT, 0x100);
    empty.sense = 0x023A00;
    start({wanted, empty}, IOSRT_DRIVE_NOT_READY, IOSRT_DRIVE_REFUSED, 0x023A00);

    // Another logical unit, configuration, alternate setting and endpoints.
    FakeDrive odd = wanted;
    odd.lun = 3;
    odd.configuration = 2;
    odd.chosen = 1;
    odd.alternates = 2;
    odd.storage_alternate = 1;
    odd.in = 0x8A;
    odd.out = 0x0B;
    Piece p(changed());
    p.usb.drives = {odd};
    EXPECT_EQ(start_first(p), 0u);
    CHECK_USB(p, 77, 40);
    // Its alternate settings are not numbered from 0: the one that is set is the one
    // whose endpoints are used.
    for (u32 storage = 0; storage < 2; ++storage) {
        FakeDrive renumbered = odd;
        renumbered.first_alternate = 1;
        renumbered.storage_alternate = storage;
        Piece q(changed());
        q.usb.drives = {renumbered};
        EXPECT_EQ(start_first(q), 0u);
        CHECK_USB(q, 77, 40);
    }

    // What is no request.
    EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
    EXPECT_EQ(start_drive(p, as_seen(odd), 16), kBadRequest);
    iosrt_drive bad = as_seen(odd);
    bad.lun = 8;
    EXPECT_EQ(start_drive(p, bad), kBadRequest);
    bad = as_seen(odd);
    bad.last_sector = 0;
    EXPECT_EQ(start_drive(p, bad), kBadRequest);
    EXPECT_EQ(p.now(IOSRT_DRIVE_START), kBadRequest);
}

// IOS's side of it: slow to find the drive, of another version, or silent.
void test_usb_device() {
    Piece p(changed());
    FakeUsb& usb = p.usb;
    usb.drives = {FakeDrive()};
    usb.empty_lists = 3;
    EXPECT_EQ(start_first(p), 0u);
    EXPECT_TRUE(usb.opens == 4 && usb.closes == 3 && usb.shutdowns == 0);
    EXPECT_EQ(p.waited_us, std::uint64_t{1500000});
    CHECK_USB(p, 9, 2);
    // A close that fails is tried again, and no stop says 0 before it went well.
    usb.refused_closes = 2;
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), kUsbError);
        EXPECT_USB_ERROR(p, IOSRT_DRIVE_CLOSE, -4);
    }
    EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
    usb.version = 0x00040001;
    EXPECT_EQ(start_first(p), kUsbError);
    EXPECT_USB_ERROR(p, IOSRT_DRIVE_VERSION, 0);
    EXPECT_FALSE(usb.handle_open);
    usb.version = 0x00050001;
    usb.open_answer = static_cast<u32>(-6);
    EXPECT_EQ(start_first(p), kUsbError);
    EXPECT_USB_ERROR(p, IOSRT_DRIVE_OPEN, -6);
    EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
    // An open that is answered when nobody waits any more: the handle is closed.
    usb.open_answer = FakeUsb::kHandle;
    usb.open_is_silent = true;
    EXPECT_EQ(start_first(p), kUsbError);
    EXPECT_USB_ERROR(p, IOSRT_DRIVE_OPEN, IOSRT_DRIVE_STUCK);
    EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), kUsbError);
    EXPECT_EQ(p.now(IOSRT_CARD_START), kBadRequest);
    usb.open_is_silent = false;
    usb.handle_open = true;
    usb.answer_owed(FakeUsb::kHandle);
    EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
    EXPECT_FALSE(usb.handle_open);
    EXPECT_EQ(start_first(p), 0u);
    CHECK_USB(p, 9, 2);
    EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
    // A list that never comes: called off with IOS's own request for that.
    usb.list_is_silent = true;
    const std::uint64_t before = p.waited_us;
    EXPECT_EQ(start_first(p), kUsbError);
    EXPECT_USB_ERROR(p, IOSRT_DRIVE_LIST, IOSRT_DRIVE_TIMED_OUT);
    EXPECT_EQ(usb.shutdowns, 10);
    EXPECT_TRUE(p.waited_us - before <= 30000000);
    EXPECT_FALSE(usb.handle_open);
    // No timer, or no queue for it, means no limit, so nothing is asked at all.
    for (const u32 call : {0x11u, 0x0Au}) {
        Piece q(changed());
        q.usb.drives = {FakeDrive()};
        EXPECT_EQ(q.now(IOSRT_ASK_MAGIC), IOSRT_MAGIC);  // it has its own queue by then
        q.refused_call = call;
        EXPECT_EQ(start_first(q), kUsbError);
        q.refused_call = 0;
        EXPECT_USB_ERROR(q, IOSRT_DRIVE_OPEN, IOSRT_DRIVE_NO_TIMER);
        EXPECT_EQ(q.usb.opens, 0);
        EXPECT_EQ(start_first(q), 0u);
    }
}

// Each thing that can go wrong, at each of the four transfers of a read of 64
// sectors: once, which nobody notices, and again and again.
void test_usb_faults() {
    const FakeUsb::Fault faults[] = {FakeUsb::Stall, FakeUsb::Short, FakeUsb::Silent, FakeUsb::Tag, FakeUsb::Mark,
                                     FakeUsb::Residue, FakeUsb::Phase, FakeUsb::Extra};
    for (const FakeUsb::Fault fault : faults)
        for (int at = 0; at < 4; ++at)
            for (const bool again : {false, true}) {
                const bool of_status = fault == FakeUsb::Tag || fault == FakeUsb::Mark || fault == FakeUsb::Residue ||
                                       fault == FakeUsb::Phase;
                if ((of_status && at != 3) || (fault == FakeUsb::Extra && at == 0)) continue;
                Piece p(changed());
                FakeUsb& usb = p.usb;
                usb.drives = {FakeDrive()};
                EXPECT_EQ(start_first(p), 0u);
                usb.fault = fault;
                usb.fault_at = at;
                const std::uint64_t before = p.waited_us;
                if (!again) {
                    CHECK_USB(p, 5000, 64);
                    EXPECT_EQ(usb.resets, 1);
                    EXPECT_EQ(p.state().drive.read_errors, 0u);
                } else {
                    usb.fault_times = -1;
                    usb.fault_from = at;
                    EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 64), kUsbError);
                    const iosrt_drive_state state = p.state().drive;
                    EXPECT_EQ(state.error, static_cast<u32>(IOSRT_DRIVE_READ));
                    EXPECT_EQ(state.detail, 5000u);
                    EXPECT_EQ(state.answer, fault == FakeUsb::Stall ? kUsbStall
                                            : fault == FakeUsb::Silent ? static_cast<std::int32_t>(IOSRT_DRIVE_TIMED_OUT)
                                            : fault == FakeUsb::Short || fault == FakeUsb::Residue
                                                ? static_cast<std::int32_t>(IOSRT_DRIVE_SHORT)
                                                : static_cast<std::int32_t>(IOSRT_DRIVE_BAD_ANSWER));
                    // An error of IOS's is tried three times, and none of that waits.
                    if (fault == FakeUsb::Stall) EXPECT_TRUE(usb.resets <= 7 && p.waited_us - before <= 1000000);
                    else EXPECT_EQ(usb.resets, 1);
                    usb.fault = FakeUsb::None;
                }
                EXPECT_TRUE(p.waited_us - before <= 21000000);
                EXPECT_TRUE(usb.owed.empty());
                // The next one starts with a reset if it has to, and is right.
                CHECK_USB(p, 6000, 64);
                EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
            }

    // Less than asked for, from a drive that says it sent all.
    {
        Piece p(changed());
        p.usb.drives = {FakeDrive()};
        EXPECT_EQ(start_first(p), 0u);
        p.usb.drives[0].says_all_sent = true;
        p.usb.fault = FakeUsb::Short;
        p.usb.fault_at = p.usb.fault_from = 1;
        p.usb.fault_times = -1;
        EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 64), kUsbError);
        EXPECT_EQ(p.state().drive.answer, static_cast<std::int32_t>(IOSRT_DRIVE_SHORT));
    }

    // The drive says why it did not read: some of that passes.
    const struct {
        u32 sense;
        bool passes;
    } reasons[] = {{0x062900, true}, {0x020401, true}, {0x0B0000, true}, {0x031100, false}, {0x052100, false}, {0x044400, false}};
    for (const auto& reason : reasons) {
        Piece p(changed());
        p.usb.drives = {FakeDrive()};
        EXPECT_EQ(start_first(p), 0u);
        p.usb.fault = FakeUsb::Refuse;
        p.usb.refuse_sense = reason.sense;
        if (reason.passes) CHECK_USB(p, 5000, 64);
        else {
            const int before = p.usb.bulks;
            EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 64), kUsbError);
            // The read's three transfers, with the refused data cleared, and three for the reason.
            EXPECT_EQ(p.usb.bulks - before, 6);
        }
        const iosrt_drive_state state = p.state().drive;
        EXPECT_EQ(state.sense, reason.sense);
        EXPECT_EQ(state.answer, IOSRT_DRIVE_REFUSED);
        EXPECT_EQ(p.usb.resets, 0);
        CHECK_USB(p, 5000, 64);
    }
    // One that has to wake up, whichever way it says so.
    for (const auto refuses : {FakeDrive::Cancelled, FakeDrive::NeedsReset, FakeDrive::Empty}) {
        Piece p(changed());
        p.usb.drives = {FakeDrive()};
        EXPECT_EQ(start_first(p), 0u);
        p.usb.drives[0].refuses = refuses;
        p.usb.drives[0].sense = 0x020401;
        p.usb.drives[0].not_ready = 9;
        CHECK_USB(p, 5000, 64);
        EXPECT_EQ(p.usb.resets, refuses == FakeDrive::NeedsReset ? 2 : 0);
        EXPECT_EQ(p.state().drive.timeouts, 0u);
        p.usb.drives[0].not_ready = 99;
        EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 64), kUsbError);
        EXPECT_TRUE(p.waited_us <= 25000000);
    }
}

// A drive that waits for START STOP UNIT gets that one command, once in a read, and
// then as long as any other to get ready.
void test_usb_wakes() {
    constexpr u32 kWake[3] = IOSRT_WAKE_DRIVE;
    EXPECT_TRUE(kWake[0] == 0x1B010000 && kWake[1] == 0x01000000 && kWake[2] == 0);
    const auto started = [](Piece& p) {
        p.usb.drives = {FakeDrive()};
        EXPECT_EQ(start_first(p), 0u);
    };
    for (const int turns : {0, 9}) {
        Piece p(changed());
        started(p);
        for (u32 times = 1; times <= 2; ++times) {  // it may go to sleep again
            p.usb.drives[0].stopped = true;
            p.usb.drives[0].turns_after = turns;
            CHECK_USB(p, 5000, 64);
            EXPECT_EQ(p.usb.commands[0x1B], times);
            EXPECT_EQ(p.state().drive.wakes, times);
        }
        EXPECT_EQ(p.usb.resets, 0);
        CHECK_USB(p, 6000, 64);
        EXPECT_EQ(p.usb.commands[0x1B], 2u);
    }
    // It takes too long, rejects the command, never answers it, or refuses to read
    // whatever it was told.
    for (const int way : {0, 1, 2, 3}) {
        Piece p(changed());
        started(p);
        FakeDrive& drive = p.usb.drives[0];
        drive.stopped = true;
        drive.turns_after = way == 3 ? 0 : 99;
        drive.rejects_start = way == 1;
        drive.start_is_silent = way == 2;
        drive.only_reads_wait = way == 3;
        const std::uint64_t before = p.waited_us;
        EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 64), kUsbError);
        EXPECT_EQ(p.usb.commands[0x1B], 1u);
        // Silence is waited for once.
        EXPECT_TRUE(p.waited_us - before <= (way == 2 ? 11000000 : 11500000));
        drive = FakeDrive();
        CHECK_USB(p, 5000, 64);
    }
    // Any other reason: never.
    for (const u32 sense : {0x020400u, 0x020401u, 0x020403u, 0x023A00u, 0x062900u, 0x062A02u, 0x010402u, 0x052402u}) {
        Piece p(changed());
        started(p);
        p.usb.drives[0].sense = sense;
        p.usb.drives[0].not_ready = 30;
        p.now(IOSRT_DRIVE_SUM, 5000, 64);
        EXPECT_EQ(p.usb.commands[0x1B], 0u);
        EXPECT_EQ(p.state().drive.wakes, 0u);
    }
    // Nor for a short answer, whose missing end is still that of an older one.
    for (const u32 bytes : {8u, 12u, 13u}) {
        Piece p(changed());
        p.usb.drives = {FakeDrive()};
        FakeDrive& drive = p.usb.drives[0];
        drive.sense = IOSRT_WAITS_TO_START;
        drive.not_ready = 2;
        EXPECT_EQ(start_first(p), 0u);
        drive.sense = 0x020401;
        drive.sense_bytes = bytes;
        drive.not_ready = 2;
        CHECK_USB(p, 5000, 64);
        EXPECT_EQ(p.usb.commands[0x1B], 0u);
        EXPECT_EQ(p.state().drive.sense, 0x020000u);
    }
    // Nor at the start, when RiftWii has only just read the drive.
    Piece p(changed());
    p.usb.drives = {FakeDrive()};
    p.usb.drives[0].stopped = true;
    EXPECT_EQ(start_first(p), kUsbError);
    EXPECT_USB_ERROR(p, IOSRT_DRIVE_NOT_READY, IOSRT_DRIVE_REFUSED);
    EXPECT_EQ(p.usb.commands[0x1B], 0u);
    // Nor for the sector that shows which drive it is: it may be another one.
    p.usb.drives[0].only_reads_wait = true;
    EXPECT_EQ(start_first(p), kUsbError);
    EXPECT_USB_ERROR(p, IOSRT_DRIVE_READ, IOSRT_DRIVE_REFUSED);
    EXPECT_TRUE(p.usb.commands[0x28] != 0 && p.usb.commands[0x1B] == 0 && p.state().drive.wakes == 0);
}

// A stalled status is cleared and asked for once more, without a reset.
void test_usb_stalled_status() {
    Piece p(changed());
    p.usb.drives = {FakeDrive()};
    EXPECT_EQ(start_first(p), 0u);
    p.usb.fault = FakeUsb::StatusOnce;
    p.usb.fault_at = 3;
    CHECK_USB(p, 5000, 64);
    EXPECT_EQ(p.usb.resets, 0);
    EXPECT_EQ(p.state().drive.read_errors, 0u);
}

// Unplugged at any moment: an error soon, no waiting, and the handle can go.
void test_usb_unplugged() {
    for (int at = 0; at < 15; ++at) {
        Piece p(changed());
        FakeUsb& usb = p.usb;
        usb.drives = {FakeDrive()};
        usb.fault = FakeUsb::Unplug;
        usb.fault_at = at;
        const bool started = start_first(p) == 0;
        EXPECT_EQ(started, at >= 8);  // two for TEST UNIT READY, three and three for the others
        if (started) EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 200), kUsbError);
        const iosrt_drive_state state = p.state().drive;
        EXPECT_TRUE(state.answer == kUsbGone && state.stuck == 0);
        EXPECT_TRUE(p.waited_us <= 200000);
        for (int i = 0; started && i < 3; ++i) EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 1, 1), kUsbError);
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_FALSE(usb.handle_open);
        // Back again, it is found again.
        usb.fault = FakeUsb::None;
        usb.drives[0] = FakeDrive();
        EXPECT_EQ(start_first(p), 0u);
        CHECK_USB(p, 3, 3);
    }
}

// A request IOS neither answers nor calls off: it may still write to the room, so
// nothing else does, and nobody is told that the drive is free.
void test_usb_lost_request() {
    for (const int at : {0, 1, 3}) {
        Piece p(changed());
        FakeUsb& usb = p.usb;
        usb.drives = {FakeDrive()};
        EXPECT_EQ(start_first(p), 0u);
        usb.fault = FakeUsb::Lost;
        usb.fault_at = at;
        EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 64), kUsbError);
        EXPECT_USB_ERROR(p, IOSRT_DRIVE_READ, IOSRT_DRIVE_STUCK);
        EXPECT_EQ(p.state().drive.stuck, 1u);
        EXPECT_EQ(usb.owed.size(), std::size_t{1});
        const int bulks = usb.bulks;
        for (int i = 0; i < 2; ++i) {
            EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 64), kUsbError);
            EXPECT_EQ(p.now(IOSRT_CARD_START), kBadRequest);
            EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), kUsbError);
            EXPECT_USB_ERROR(p, IOSRT_DRIVE_CLOSE, IOSRT_DRIVE_STUCK);
            EXPECT_EQ(start_first(p), kUsbError);
        }
        EXPECT_TRUE(usb.bulks == bulks && usb.handle_open);
        // It is answered after all.
        usb.answer_owed();
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_FALSE(usb.handle_open);
        usb.fault = FakeUsb::None;
        usb.drives[0] = FakeDrive();
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        EXPECT_EQ(start_first(p), 0u);
        CHECK_USB(p, 3, 3);
    }
}

// The same rule where the piece brings the card up itself, which opens the slot anew.
void test_card_reopen_fails() {
    {
        Piece p(changed());
        p.slot.ready = false;
        p.slot.fails_open = 2;
        EXPECT_EQ(p.now(IOSRT_CARD_START), kCardError);
        const iosrt_card_state state = p.state().card;
        EXPECT_TRUE(state.error == IOSRT_CARD_OPEN && state.answer == -6 && state.detail == 1);
        EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);  // nothing is open
        EXPECT_EQ(p.slot.opens, p.slot.closes);
        EXPECT_EQ(p.state().card.answer, -6);
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        check_sum(p, 9, 2);
    }
    // The close before that refused, once and more often.
    for (const int refused : {1, 2, 3}) {
        Piece p(changed());
        p.slot.ready = false;
        p.slot.refused_closes = refused;
        EXPECT_EQ(p.now(IOSRT_CARD_START), kCardError);
        const iosrt_card_state state = p.state().card;
        EXPECT_TRUE(state.error == IOSRT_CARD_OPEN && state.answer == -4 && state.detail == 2);
        EXPECT_EQ(p.slot.opens, 1);
        // The start itself tries a second time to let go.
        if (refused == 3) EXPECT_EQ(p.now(IOSRT_CARD_STOP), kCardError);
        EXPECT_EQ(p.slot.closes, refused == 1 ? 1 : 0);
        EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
        EXPECT_EQ(p.slot.closes, 1);
    }
}

void check_shared(Piece& p, u32 sector, u32 count, u32 to) {
    const u32 past = to + count * 512;
    p.arm.memory[past] = 0x600D600D;
    EXPECT_EQ(p.shared_read(sector, count, to, count * 512), 0u);
    bool right = true;
    for (u32 i = 0; i < count * 128; ++i)
        right = right && p.arm.memory[to + i * 4] == Slot::word_on_card(sector + i / 128, i % 128);
    EXPECT_TRUE(right);
    EXPECT_EQ(p.arm.memory[past], 0x600D600Du);
}

// The card for others, as d2x's clients ask for it.
void test_shared_card() {
    Piece p(changed());
    // The name an open came with decides what its later requests are for.
    p.arm.memory[0x13400800] = 0x2F646576;  // "/dev/sdio/sdhc"
    p.arm.memory[0x13400804] = 0x2F736469;
    p.arm.memory[0x13400808] = 0x6F2F7364;
    p.arm.memory[0x1340080C] = 0x68630000;
    p.ask(1, 0x13400800);
    p.run();
    EXPECT_EQ(p.replies.back().second, 1u);
    p.arm.memory[0x13400840] = 0x2F646576;  // "/dev/sdio/sdh": another device
    p.arm.memory[0x13400844] = 0x2F736469;
    p.arm.memory[0x13400848] = 0x6F2F7364;
    p.arm.memory[0x1340084C] = 0x68000000;
    p.ask(1, 0x13400840);
    p.run();
    EXPECT_EQ(p.replies.back().second, 0u);

    // It never starts the card itself.
    EXPECT_EQ(p.shared(IOSRT_SHARED_INIT, 0, 0, 0), kCardError);
    EXPECT_EQ(p.shared(IOSRT_SHARED_INSERTED, 0, 0, 0), kCardError);
    EXPECT_EQ(p.shared_read(5, 1, 0x00700000, 512), kCardError);
    EXPECT_TRUE(p.slot.opens == 0 && p.slot.reads == 0);
    EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
    EXPECT_EQ(p.shared(IOSRT_SHARED_INIT, 0, 0, 0), 0u);
    EXPECT_EQ(p.shared(IOSRT_SHARED_INSERTED, 0, 0, 0), 0u);
    check_shared(p, 5, 1, 0x00700000);
    check_shared(p, 1000, 200, 0x10000000);
    check_shared(p, 0xFFFFFFFF, 1, 0x01800000 - 1024);
    p.slot.refused_reads = 2;
    check_shared(p, 77, 3, 0x13600000 - 1536);
    p.slot.refused_reads = 3;
    EXPECT_EQ(p.shared_read(77, 3, 0x00700000, 1536), kCardError);

    // A write never reaches the card, and nor does a request for the wrong device.
    EXPECT_EQ(p.shared_vectors({{Piece::kWordsAt, 4}, {Piece::kWordsAt + 4, 4}, {0x00700000, 512}}, 3, 0,
                               IOSRT_SHARED_WRITE),
              static_cast<u32>(IOSRT_READ_ONLY));
    const int reads = p.slot.reads;
    const u32 unknown = static_cast<u32>(IOSRT_UNKNOWN_REQUEST);
    EXPECT_EQ(p.shared(0, 0, 0, 0), unknown);
    EXPECT_EQ(p.shared(9, 0, 0, 0), unknown);
    EXPECT_EQ(p.shared(IOSRT_SHARED_READ, 2, 1, Piece::kVectorsAt, 0), unknown);
    EXPECT_EQ(p.shared(IOSRT_CARD_STOP, 0, 0, 0, 1, 6), unknown);
    EXPECT_EQ(p.shared(IOSRT_SHARED_READ, 2, 1, Piece::kVectorsAt, 1, 4), unknown);  // IOS's own write
    EXPECT_EQ(p.slot.reads, reads);

    // A close leaves the card as it is.
    EXPECT_EQ(p.shared(0, 0, 0, 0, 1, 2), 0u);
    EXPECT_EQ(p.slot.closes, 0);
    check_shared(p, 9, 2, 0x00700000);

    const iosrt_state state = p.state();
    EXPECT_TRUE(state.shared.registered == 1 && state.shared.opens == 1);
    EXPECT_EQ(state.shared.reads, 7u);
    EXPECT_EQ(state.shared.sectors, 1u + 200 + 1 + 3 + 2);
    EXPECT_EQ(state.shared.failed, 2u);
    EXPECT_EQ(state.shared.writes, 1u);
    EXPECT_EQ(state.shared.bad_requests, 2u);
    EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
    EXPECT_EQ(p.shared(IOSRT_SHARED_INSERTED, 0, 0, 0), kCardError);
}

// Lists and rooms that are not what they must be reach neither the card nor memory.
void test_shared_card_bad_requests() {
    Piece p(changed());
    EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
    const u32 words = Piece::kWordsAt, to = 0x00700000;
    p.arm.memory[words] = 5;
    p.arm.memory[words + 4] = 1;
    p.arm.memory[words + 8] = 0;           // no sectors
    p.arm.memory[words + 12] = 0x10000;    // one more than there may be
    p.arm.memory[words + 16] = 0x800000;   // * 512 is 0 again
    p.arm.memory[words + 20] = 2;
    const std::pair<u32, u32> sector{words, 4}, count{words + 4, 4}, good{to, 512};
    EXPECT_EQ(p.shared_vectors({sector, count, good}, 1, 1), kBadRequest);
    EXPECT_EQ(p.shared_vectors({sector, count, good}, 2, 0), kBadRequest);
    EXPECT_EQ(p.shared_vectors({sector, count, good}, 3, 1), kBadRequest);
    const Piece::Vectors bad[] = {
        {{words, 8}, count, good},
        {{0, 4}, count, good},
        {{words + 2, 4}, count, good},
        {{0x13700000, 4}, count, good},  // the piece's own
        {{0xFFFFFFFC, 4}, count, good},
        {sector, {words + 4, 0}, good},
        {sector, {0x138F0000, 4}, good},
        {sector, {words + 8, 4}, good},
        {sector, {words + 12, 4}, {0x10000000, 0x2000000}},
        {sector, {words + 16, 4}, good},
        {sector, count, {to, 511}},
        {sector, {words + 20, 4}, {to, 512}},
        {sector, count, {0, 512}},
        {sector, count, {to + 16, 512}},
        {sector, count, {0x01800000, 512}},
        {sector, {words + 20, 4}, {0x01800000 - 512, 1024}},
        {sector, {words + 20, 4}, {0x13600000 - 512, 1024}},
        {sector, count, {0x13600000, 512}},
        {sector, count, {0x13700000, 512}},
        {sector, count, {0x20200000, 512}},
        {sector, {words + 20, 4}, {0xFFFFFE00, 1024}},
    };
    for (const Piece::Vectors& vectors : bad) EXPECT_EQ(p.shared_vectors(vectors), kBadRequest);
    for (const u32 at : {0u, Piece::kVectorsAt + 2, 0x13700000u, 0xFFFFFFF0u, 0x13600000u - 16, 0x13600000u})
        EXPECT_EQ(p.shared(IOSRT_SHARED_READ, 2, 1, at), kBadRequest);
    EXPECT_EQ(p.slot.reads, 0);
    EXPECT_EQ(p.state().shared.bad_requests, 3u + std::size(bad) + 6);
    // Sectors the card can't have.
    EXPECT_EQ(p.shared_read(0xFFFFFFFF, 2, to, 1024), kCardError);
    EXPECT_EQ(p.slot.reads, 0);
    check_shared(p, 5, 1, to);
}

// Without the second device the piece still does its other work, and says so.
void test_no_shared_device() {
    Piece p(changed());
    p.no_shared_device = true;
    EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
    check_sum(p, 5, 1);
    EXPECT_TRUE(p.state().shared.registered == 0 && p.state().shared_drive.registered == 0);
}

// Everything that leaves the disc drive's program word for word as it was.
void test_left_alone(const ios_disc::Build& build, const ios_disc::Build& other) {
    const IosDiscModule disc = made_up_disc(build);
    const struct {
        bool put_detours;
        u32 at, value;  // changed in memory first
        u32 header;
        u32 detour, odd;
    } cases[] = {
        {false, 0x13000000, 0, kHeader, IOSRT_ONLY_LOOKED, 0},
        {true, ios_disc::kMarkAt, 0x20207DB8, kHeader, IOSRT_OTHER_BUILD, 0},
        {true, ios_disc::kMarkAt, other.mark, kHeader, IOSRT_OTHER_BUILD, 0},
        {false, ios_disc::kMarkAt, other.mark, kHeader, IOSRT_OTHER_BUILD, 0},
        {true, ios_disc::kIoctlAt, 0xB5F01C05, kHeader, IOSRT_OTHER_WORDS, 0},
        {true, ios_disc::kCommandAt + 8, 0x27021C67, kHeader, IOSRT_OTHER_WORDS, 0},
        {true, kHeader + 24, 0x20200004, kHeader, IOSRT_NOT_SEEN, 0},
        {true, kHeader, 0x7F454C47, kHeader, IOSRT_NOT_SEEN, 1},
        {true, 0x13000000, 0, kHeader + 2, IOSRT_NOT_SEEN, 1},
        {true, 0x13000000, 0, 0, IOSRT_NOT_SEEN, 1},
        {true, 0x13000000, 0, 0x12FFFFFC, IOSRT_NOT_SEEN, 1},
        {true, 0x13000000, 0, 0x14000000, IOSRT_NOT_SEEN, 1},
    };
    for (const auto& c : cases) {
        Piece p(changed(disc_options(disc, c.put_detours)));
        p.load_disc_program(build);
        p.arm.memory[c.at] = c.value;
        const auto before = p.arm.memory;
        p.module_loaded(c.header);
        for (const u32 at : {ios_disc::kIoctlAt, ios_disc::kCommandAt})
            for (u32 i = 0; i < 16; i += 4) EXPECT_EQ(p.arm.seen(at + i), before.at(at + i));
        const iosrt_state state = p.state();
        EXPECT_EQ(state.detour, c.detour);
        EXPECT_EQ(state.odd_calls, c.odd);
        EXPECT_EQ(state.last_header, c.header);
    }
}



// kMap has the game at 9000 (3), 5000 (100), 7000 (497) and 100000 (8) of the card.
void test_writes() {
    WritableGame p;
    p.slot.stays_busy = 5;
    p.fill(1);
    EXPECT_EQ(p.shared_write(1, 1, p.kFrom), 0u);
    EXPECT_TRUE(p.is_there(1, 1));
    EXPECT_EQ(p.slot.statuses, 7);  // one before it
    p.fill(300);
    EXPECT_EQ(p.shared_write(8000, 300, p.kFrom), 0u);
    EXPECT_TRUE(p.is_there(8000, 300));
    p.fill(2);
    EXPECT_EQ(p.shared_write(199999, 2, p.kFrom), 0u);  // up to the last sector
    // What a reader gets then, and the game's own reads in between.
    p.check_read(0x01000000, 64, 0);
    const u32 stamp = p.stamp;
    EXPECT_EQ(p.shared_read(199999, 2, 0x00900000, 1024), 0u);
    EXPECT_TRUE(p.arm.memory[0x00900000] == stamp && p.arm.memory[0x00900000 + 255 * 4] == stamp + 255 * 0x10001);
    const iosrt_state state = p.state();
    EXPECT_TRUE(state.shared.written == 3 && state.shared.written_sectors == 303 && state.shared.writes == 0);
    EXPECT_TRUE(state.shared.failed_writes == 0 && state.card.write_errors == 0 && state.card.writes_stopped == 0);
    EXPECT_EQ(p.slot.writes.size(), 3u);

    // A card without high capacity is told the byte, for each try too.
    WritableGame small;
    EXPECT_EQ(small.now(IOSRT_DISC_CLEAR), 0u);
    EXPECT_EQ(small.now(IOSRT_CARD_STOP), 0u);
    small.slot.high_capacity = false;
    small.start();
    EXPECT_EQ(allow(small, write_list(1, 200000)), 0u);
    small.slot.refused_writes = 2;
    small.fill(4);
    EXPECT_EQ(small.shared_write(8000, 4, small.kFrom), 0u);
    EXPECT_TRUE(small.is_there(8000, 4));
    const std::vector<std::pair<u32, u32>> thrice(3, {8000, 4});
    EXPECT_TRUE(small.slot.writes == thrice);
}

// Nothing goes to the card without the request that allows it, or where it may not.
void test_refused_writes() {
    Game never;
    never.start();
    EXPECT_EQ(never.shared_write(8000, 1, 0x00700000), kReadOnly);
    EXPECT_EQ(never.state().shared.writes, 1u);

    Game early;  // before there is an image to keep clear of
    EXPECT_EQ(allow(early, write_list(1, 200000)), kBadRequest);
    EXPECT_EQ(early.now(IOSRT_CARD_START), 0u);
    EXPECT_EQ(allow(early, write_list(1, 200000)), kBadRequest);
    early.start();
    const Bytes good_list = write_list(1, 200000);
    const auto with = [&good_list](u32 at, u32 value) {
        Bytes out = good_list;
        put32(out, at, value);
        return out;
    };
    const u32 last = static_cast<u32>(good_list.size()) - 8;
    // Each after a good one, which it ends.
    const std::pair<Bytes, u32> bad_lists[] = {
        {with(0, 0), 0}, {with(0, 0xFFFFFFF0), 0},         // the card's first sector; past every card's end
        {with(8, 0), 0}, {with(8, 0x20000001), 0},         // another number of places than there are
        {with(8, get32(good_list, 8) + 1), 0}, {good_list, last}, {good_list, last + 4}, {good_list, 12},
        {good_list, 8}, {Bytes(good_list.begin(), good_list.begin() + 12), 0},
        {with(last + 4, 0), 0}, {with(last, 0xFFFFFFF0), 0},  // a place that is none
        {good_list, 0x7FFFFFFC},
    };
    for (const auto& [list, bytes] : bad_lists) {
        EXPECT_EQ(allow(early, good_list), 0u);
        EXPECT_EQ(allow(early, list, kWritesAt, bytes), kBadRequest);
        EXPECT_EQ(early.shared_write(8000, 1, 0x00700000), kReadOnly);
    }
    EXPECT_EQ(allow(early, good_list), 0u);
    EXPECT_EQ(allow(early, good_list, kWritesAt + 16), kBadRequest);
    EXPECT_EQ(early.shared_write(8000, 1, 0x00700000), kReadOnly);
    EXPECT_EQ(allow(early, good_list), 0u);
    EXPECT_EQ(allow(early, Bytes(12)), 0u);  // no sectors: the end of it
    EXPECT_EQ(early.shared_write(8000, 1, 0x00700000), kReadOnly);

    WritableGame p;
    p.fill(700);
    const std::pair<u32, u32> not_there[] = {
        {0, 1}, {0, 2}, {200001, 1}, {200000, 2}, {199990, 700}, {0xFFFFFFFF, 1}, {0xFFFFFFFF, 2},
        {9000, 1}, {9002, 1}, {8999, 2}, {9002, 5}, {8990, 100},
        {5000, 1}, {5099, 1}, {4999, 700}, {4400, 601}, {7000, 1}, {7496, 1}, {7496, 700}, {100000, 8}, {100007, 1},
        // The game's files where the disc has nothing: around it, and one it does not use at all.
        {4990, 1}, {4989, 2}, {5100, 1}, {5119, 2}, {7497, 1}, {7599, 1}, {99000, 1}, {99999, 1}, {150000, 1},
        {150063, 1}, {140000, 10064}, {60, 1}, {61, 1}, {59, 2},
    };
    for (const auto& [sector, count] : not_there) {
        EXPECT_EQ(p.shared_write(sector, count, p.kFrom), kReadOnly);
        EXPECT_EQ(p.state().shared.refused_at, sector);
    }
    // The same lists as for a read, and a read's list is none for a write.
    const u32 words = Piece::kWordsAt;
    p.arm.memory[words] = 8000;
    p.arm.memory[words + 4] = 1;
    p.arm.memory[words + 8] = 0;
    p.arm.memory[words + 12] = 0x10000;
    const std::pair<u32, u32> sector{words, 4}, count{words + 4, 4}, good{p.kFrom, 512};
    EXPECT_EQ(p.shared_vectors({sector, count, good}, 2, 1, IOSRT_SHARED_WRITE), kBadRequest);
    EXPECT_EQ(p.shared_vectors({sector, count, good}, 3, 0, IOSRT_SHARED_READ), kBadRequest);
    for (const Piece::Vectors& vectors : {Piece::Vectors{sector, {words + 8, 4}, good},
                                          {sector, {words + 12, 4}, {0x10000000, 0x2000000}},
                                          {sector, count, {p.kFrom, 511}},
                                          {sector, count, {p.kFrom + 16, 512}},
                                          {sector, count, {0x13700000, 512}},
                                          {sector, count, {0x20200000, 512}}})
        EXPECT_EQ(p.shared_vectors(vectors, 3, 0, IOSRT_SHARED_WRITE), kBadRequest);
    EXPECT_TRUE(p.slot.writes.empty());
    EXPECT_EQ(p.state().shared.writes, static_cast<u32>(std::size(not_there)));
    // Right beside the game is fine.
    EXPECT_EQ(p.shared_write(8999, 1, p.kFrom), 0u);
    EXPECT_EQ(p.shared_write(9003, 1, p.kFrom), 0u);
    EXPECT_EQ(p.slot.writes.size(), 2u);
    // Another range, in the same place as the last: not the old one from the ARM's cache.
    EXPECT_EQ(allow(p, write_list(300, 100, {{350, 1}})), 0u);
    EXPECT_EQ(p.shared_write(8999, 1, p.kFrom), kReadOnly);
    EXPECT_EQ(p.shared_write(350, 1, p.kFrom), kReadOnly);
    EXPECT_EQ(p.shared_write(5000, 1, p.kFrom), kReadOnly);
    EXPECT_EQ(p.slot.writes.size(), 2u);
    EXPECT_EQ(allow(p, write_list(1, 200000, {{350, 1}})), 0u);  // the disc's own pieces are safe without a file
    EXPECT_EQ(p.shared_write(5000, 1, p.kFrom), kReadOnly);
    EXPECT_EQ(p.shared_write(7497, 1, p.kFrom), 0u);
    EXPECT_EQ(p.slot.writes.size(), 3u);
    // The image's end is the writes' end, also for the next image.
    EXPECT_EQ(p.now(IOSRT_DISC_CLEAR), 0u);
    EXPECT_EQ(p.shared_write(8000, 1, p.kFrom), kReadOnly);
    EXPECT_EQ(set_disc(p, disc_list(kMap)), 0u);
    EXPECT_EQ(p.shared_write(8000, 1, p.kFrom), kReadOnly);
    EXPECT_EQ(p.slot.writes.size(), 3u);
}

void test_write_list() {
    // In order, and joined.
    const Bytes list = write_list(5, 6, {{50, 3}, {10, 4}, {14, 6}, {15, 1}, {53, 0}, {52, 4}, {0xFFFFFFFF, 1}});
    const u32 expected[] = {5, 6, 3, 10, 10, 50, 6, 0xFFFFFFFF, 1};
    EXPECT_EQ(list.size(), sizeof(expected));
    for (u32 i = 0; i < std::size(expected) && i * 4 < list.size(); ++i) EXPECT_EQ(get32(list, i * 4), expected[i]);
    Bytes to(ios_write_list_bytes(IOSRT_DISC_PIECES * 3 / 2 + 1));
    const auto refused = [&to](u32 count, std::vector<Fragment> places, const char* why, std::size_t bytes) {
        std::string error;
        std::size_t filled = 1;
        EXPECT_FALSE(put_ios_write_list(5, count, places, to.data(), bytes, filled, error));
        EXPECT_TRUE(filled == 0 && error.find(why) != std::string::npos);
    };
    refused(6, {}, "nothing", to.size());
    refused(6, {{7, 0}}, "nothing", to.size());
    refused(0, {{1, 1}}, "nothing", to.size());
    refused(6, {{0xFFFFFFFF, 2}}, "no card", to.size());
    refused(6, {{1, 1}, {3, 1}}, "too many", ios_write_list_bytes(1));

    // As many as there is room for beside the disc's list, and one more.
    std::vector<Fragment> many;
    const u32 room = (IOSRT_DISC_PIECES - 7) * 3 / 2;
    EXPECT_EQ(ios_write_places(7), room);
    EXPECT_TRUE(ios_write_places(0) == IOSRT_DISC_PIECES * 3 / 2 && ios_write_places(IOSRT_DISC_PIECES - 1) == 1 &&
                ios_write_places(IOSRT_DISC_PIECES) == 0 && ios_write_places(0xFFFFFFFF) == 0);
    for (u32 i = 0; i < room; ++i) many.push_back({200000 + i * 2, 1});
    WritableGame p;
    p.fill(1);
    EXPECT_EQ(allow(p, write_list(1, 400000, many)), 0u);
    for (const u32 place : {0u, room / 2, room - 1}) {
        EXPECT_EQ(p.shared_write(200000 + place * 2, 1, p.kFrom), kReadOnly);
        EXPECT_EQ(p.shared_write(200001 + place * 2, 1, p.kFrom), 0u);
    }
    p.check_read(0x01000000, 64, 0);  // the disc's own list is whole
    p.check_read(0x01000000, 64, (kDiscSectors - 1) * 128);
    many.push_back({100, 1});
    EXPECT_EQ(allow(p, write_list(1, 400000, many)), kBadRequest);
    while (many.size() <= IOSRT_DISC_PIECES * 3 / 2) many.push_back({200000 + many.size() * 2, 1});
    refused(400000, many, "too many", to.size());

    // What of the files the disc has nothing of.
    const std::vector<Fragment> rest = outside_of_disc(kFiles, kMap);
    const std::pair<u32, u32> wanted[] = {{4990, 10}, {5100, 20}, {7497, 103}, {99000, 1000}, {150000, 64}};
    EXPECT_EQ(rest.size(), std::size(wanted));
    for (std::size_t i = 0; i < rest.size() && i < std::size(wanted); ++i)
        EXPECT_TRUE(rest[i].sector == wanted[i].first && rest[i].sector_count == wanted[i].second);
    EXPECT_TRUE(outside_of_disc({{5000, 100}}, kMap).empty());
}

bool same_places(const std::vector<Fragment>& a, const std::vector<Fragment>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Fragment& x, const Fragment& y) {
        return x.sector == y.sector && x.sector_count == y.sector_count;
    });
}

// Which files are the game's, and what of the card is left to write to.
// A Reset's request counts for the card it was made on and the game it names, and for nothing else.
void test_piece_request() {
    using Args = std::vector<std::string>;
    const Args reset = {"game=RMCP01", "from=sd", "path=sd:/wbfs/RMCP01.wbfs", "reset=1"};
    std::string error;
    PieceRequest request;
    Args args = reset;
    EXPECT_TRUE(!has_piece_request(args) && !take_piece_request(args, 0x718, request, error) && args == reset);
    EXPECT_TRUE(!add_piece_request(args, 0) && args == reset);  // a card without a serial number
    EXPECT_TRUE(add_piece_request(args, 0x718) && has_piece_request(args));
    EXPECT_EQ(args.back(), std::string("piece=saves:RMCP01:00000718"));
    const Args good = args;
    EXPECT_TRUE(take_piece_request(args, 0x718, request, error) && args == reset);
    EXPECT_TRUE(request.game == "RMCP01" && request.card == 0x718);

    const auto refused = [&](Args changed, std::uint32_t card, const char* why) {
        const Args before = changed;
        error.clear();
        EXPECT_FALSE(take_piece_request(changed, card, request, error));
        EXPECT_TRUE(changed == before && request.game.empty() && request.card == 0);
        EXPECT_TRUE(error.find(why) != std::string::npos);
    };
    const auto with = [&](std::size_t line, const char* text) {
        Args changed = good;
        changed[line] = text;
        return changed;
    };
    refused(good, 0x719, "another SD card");
    refused(good, 0, "another SD card");
    refused(with(4, "piece=saves:RMCP01:00000000"), 0, "another SD card");
    refused(with(0, "game=RMCE01"), 0x718, "another game");
    refused(with(4, "piece=saves:RMCE01:00000718"), 0x718, "another game");
    refused(with(4, "piece=saves"), 0x718, "older RiftWii");
    refused(with(4, "piece=saves:RMCP01:718"), 0x718, "older RiftWii");
    refused(with(4, "piece=saves:RMCP01:00000718 "), 0x718, "older RiftWii");
    refused(with(4, "piece="), 0x718, "older RiftWii");
    refused(with(0, "game=RMC"), 0x718, "one game");
    refused(with(0, "gamecube"), 0x718, "one game");
    refused(with(2, "game=RMCP01"), 0x718, "one game");
    refused(with(2, "piece=saves:RMCP01:00000718"), 0x718, "one game");
    refused(with(1, "from=usb"), 0x718, "reset itself");
    refused(with(3, "reset=0"), 0x718, "reset itself");
    refused(with(2, "path="), 0x718, "reset itself");
    refused(with(2, "path=usb:/wbfs/RMCP01.wbfs"), 0x718, "reset itself");
    // Nor is such a line ever added.
    for (const auto& [line, text] : {std::pair<std::size_t, const char*>{1, "from=disc"}, {1, "from=usb"}, {2, "path="}, {3, "reset=0"}}) {
        Args changed = reset;
        changed[line] = text;
        const Args before = changed;
        EXPECT_TRUE(!add_piece_request(changed, 0x718) && changed == before);
    }

    std::uint8_t sector[512] = {};
    sector[67] = 0x18;
    sector[68] = 0x07;
    sector[70] = 0xA0;
    EXPECT_EQ(fat32_serial(sector), 0u);
    sector[66] = 0x29;
    EXPECT_EQ(fat32_serial(sector), 0xA0000718u);
    sector[66] = 0x28;
    EXPECT_EQ(fat32_serial(sector), 0xA0000718u);
}

// Each step is a letter: r and w mount to read and to write, u unmounts, l looks, a asks,
// d deletes, g reads the card back, x ends all writes.
struct AgainCard : PieceAgainCard {
    PieceRequestFound found = PieceRequestFound::Whole;
    PieceAnswer answer = PieceAnswer::Start;
    std::string steps;
    std::string fails;           // the step, by all letters up to and with it, that does not work
    std::string write_fails_in;  // the same, for a write that goes wrong in that step
    bool bad_write = false;
    bool first_ends = false;     // the driver's part, tests/d2xsd_tests.cpp
    int written_after = 0;       // steps that got a write to the card after the one that failed
    bool step(char letter) {
        steps += letter;
        const bool writes = letter == 'w' || letter == 'd' || letter == 'u';
        if (writes && bad_write && !first_ends) ++written_after;
        // After the answer no step may reach the card to write without the driver's guard.
        if (writes && steps.find('a') != std::string::npos) EXPECT_TRUE(first_ends);
        if (steps == write_fails_in) bad_write = true;
        return steps != fails;
    }
    bool mount_to_read() override { return step('r'); }
    bool mount_to_write() override { return step('w'); }
    void unmount() override { step('u'); }
    PieceRequestFound look(std::string& why) override {
        step('l');
        if (found == PieceRequestFound::Refused || found == PieceRequestFound::Unclear) why = "refused";
        return found;
    }
    PieceAnswer ask(PieceRequestFound asked, const std::string& why) override {
        step('a');
        EXPECT_TRUE(asked == found && why == (found == PieceRequestFound::Whole ? "" : "refused"));
        EXPECT_FALSE(first_ends);
        return answer;
    }
    bool remove_request() override { return step('d'); }
    bool request_is_gone() override { return step('g'); }
    bool write_failed() override { return bad_write; }
    void first_failure_ends_writes(bool on) override { first_ends = on; }
    void write_nothing_more() override { step('x'); }
};

void test_piece_question() {
    using Found = PieceRequestFound;
    using Answer = PieceAnswer;
    using Again = PieceAgain;
    const auto run = [](Found found, Answer answer, const char* fails, const char* write_fails, const char* steps) {
        AgainCard card;
        card.found = found;
        card.answer = answer;
        card.fails = fails;
        card.write_fails_in = write_fails;
        std::string why;
        const Again again = piece_again(card, why);
        EXPECT_EQ(card.steps, std::string(steps));
        const bool refused = found == Found::Refused || found == Found::Unclear;
        EXPECT_EQ(why.empty(), again != Again::Failed && !(refused && card.steps != "r"));
        // Only while the request is taken off: a failure in RiftWii's own writes later is as ever.
        EXPECT_EQ(card.first_ends, again == Again::Failed);
        EXPECT_EQ(card.written_after, 0);
        return again;
    };
    EXPECT_TRUE(run(Found::Whole, Answer::Start, "r", "", "r") == Again::NoCard);
    EXPECT_TRUE(run(Found::None, Answer::Start, "", "", "rlw") == Again::NoRequest);
    EXPECT_TRUE(run(Found::None, Answer::Start, "rlw", "", "rlw") == Again::NoCard);
    EXPECT_TRUE(run(Found::Whole, Answer::Start, "", "", "rlawdugw") == Again::Start);
    EXPECT_TRUE(run(Found::Whole, Answer::Menu, "", "", "rlawdugw") == Again::Menu);
    EXPECT_TRUE(run(Found::Refused, Answer::Menu, "", "", "rlawdugw") == Again::Menu);
    EXPECT_TRUE(run(Found::Unclear, Answer::Menu, "", "", "rlawdugw") == Again::Menu);
    // Nothing is mounted to write, let alone written.
    EXPECT_TRUE(run(Found::Unclear, Answer::Leave, "", "", "rla") == Again::Leave);
    EXPECT_TRUE(run(Found::Unclear, Answer::Start, "", "", "rla") == Again::Leave);
    EXPECT_TRUE(run(Found::Whole, Answer::Leave, "", "", "rla") == Again::Leave);
    EXPECT_TRUE(run(Found::Whole, Answer::None, "", "", "rla") == Again::Leave);
    EXPECT_TRUE(run(Found::Refused, Answer::Leave, "", "", "rla") == Again::Leave);
    EXPECT_TRUE(run(Found::Refused, Answer::Start, "", "", "rla") == Again::Leave);
    for (const Answer answer : {Answer::Start, Answer::Menu}) {
        // No unmount after a failed delete: it would write what libfat holds.
        EXPECT_TRUE(run(Found::Whole, answer, "rlaw", "", "rlawx") == Again::Failed);
        EXPECT_TRUE(run(Found::Whole, answer, "rlawd", "", "rlawdx") == Again::Failed);
        EXPECT_TRUE(run(Found::Whole, answer, "rlawdug", "", "rlawdugx") == Again::Failed);
        EXPECT_TRUE(run(Found::Whole, answer, "rlawdugw", "", "rlawdugwx") == Again::Failed);
        EXPECT_TRUE(run(Found::Whole, answer, "", "rlaw", "rlawx") == Again::Failed);
        EXPECT_TRUE(run(Found::Whole, answer, "", "rlawd", "rlawdx") == Again::Failed);
        EXPECT_TRUE(run(Found::Whole, answer, "", "rlawdu", "rlawdux") == Again::Failed);
        EXPECT_TRUE(run(Found::Whole, answer, "", "rlawdugw", "rlawdugwx") == Again::Failed);
    }

    for (const Found found : {Found::None, Found::Whole, Found::Refused, Found::Unclear}) {
        AgainCard card;
        card.found = found;
        EXPECT_TRUE(piece_mount_without_asking(card) == (found == Found::None ? PieceLateCard::Mounted : PieceLateCard::LeftAlone));
        EXPECT_EQ(card.steps, std::string(found == Found::None ? "rlw" : "rlu"));
    }
    for (const char* const fails : {"r", "rlw"}) {
        AgainCard card;
        card.found = Found::None;
        card.fails = fails;
        EXPECT_TRUE(piece_mount_without_asking(card) == PieceLateCard::NotMounted);
        EXPECT_EQ(card.steps, std::string(fails));
    }

    const std::vector<std::string> lines = {"--launch", "game=RMCP01", "from=sd", "reset=1", "piece=saves:RMCP01:00000718"};
    const auto find = [&](const std::string& text) {
        std::vector<std::string> args;
        std::string why;
        const Found found = find_piece_request(text, args, why);
        EXPECT_EQ(why.empty(), found != Found::Unclear);
        EXPECT_TRUE(found != Found::Whole || args == lines);
        return found;
    };
    for (const bool armed : {true, false}) {
        std::vector<std::uint8_t> sector;
        std::string why;
        EXPECT_TRUE(launch_request_sector(lines, armed, 512, sector, why));
        EXPECT_TRUE(find(std::string(sector.begin(), sector.end())) == (armed ? Found::Whole : Found::None));
    }
    EXPECT_TRUE(find("") == Found::None && find("--launch\ngame=RMCP01\nreset=1\n") == Found::None);
    for (const std::string& damaged : {std::string(512, '\xB6'), std::string(512, '\0'), std::string("game=RMCP01\nreset=1\n"),
                                       std::string("gXme=RMCP01\npiece=saves:RMCP01:00000718\n")})
        EXPECT_TRUE(find(damaged) == Found::Unclear);

    const std::string ask = piece_question_text(Found::Whole, "A Game (RMCP01)", "");
    const std::string refused = piece_question_text(Found::Refused, "", "the reason");
    const std::string unclear = piece_question_text(Found::Unclear, "", "the reason");
    const auto has = [](const std::string& text, const char* part) { return text.find(part) != std::string::npos; };
    EXPECT_TRUE(has(ask, "ASKING: start A Game (RMCP01) again") && has(ask, "\nA  ") && has(ask, "\nB  ") && has(ask, "\nHOME  "));
    for (const std::string& text : {refused, unclear}) {
        EXPECT_TRUE(has(text, "NOT TAKEN: the reason. Nothing was written") && !has(text, "\nA  "));
        EXPECT_TRUE(has(text, "\nB  ") && has(text, "\nHOME  ") && has(text, "THE CARD MAY BE DAMAGED"));
    }
    EXPECT_TRUE(has(refused, "On this card is a request") && !has(refused, "It may be"));
    EXPECT_TRUE(has(unclear, "There may be a request") && !has(unclear, "is a request") && !has(unclear, "the game did"));

    EXPECT_TRUE(piece_buttons_answer(true, false, false, true) == Answer::Start);
    EXPECT_TRUE(piece_buttons_answer(true, false, false, false) == Answer::None);
    EXPECT_TRUE(piece_buttons_answer(false, true, false, true) == Answer::Menu);
    EXPECT_TRUE(piece_buttons_answer(false, false, true, false) == Answer::Leave);
    EXPECT_TRUE(piece_buttons_answer(false, false, false, true) == Answer::None);
    EXPECT_TRUE(piece_buttons_answer(true, true, false, true) == Answer::None);
    EXPECT_TRUE(piece_buttons_answer(false, true, true, true) == Answer::None);
    EXPECT_TRUE(piece_buttons_answer(true, true, true, true) == Answer::None);
    for (const char* const word : {"yes", "menu", "leave", "fail"})
        EXPECT_TRUE(piece_file_answer(word, false, true) == Answer::None);
    EXPECT_TRUE(piece_file_answer("yes", true, true) == Answer::Start);
    EXPECT_TRUE(piece_file_answer("yes", true, false) == Answer::None);
    EXPECT_TRUE(piece_file_answer("fail", true, true) == Answer::Start);
    EXPECT_TRUE(piece_file_answer("fail", true, false) == Answer::None);
    EXPECT_TRUE(piece_file_answer("menu", true, false) == Answer::Menu);
    EXPECT_TRUE(piece_file_answer("leave", true, true) == Answer::Leave);
    for (const char* const word : {"", "no", "yes\n", "Yes"})
        EXPECT_TRUE(piece_file_answer(word, true, true) == Answer::None);
}

// Only what the request is made from (wii/menu/frontend.hpp has the real ones).
struct RequestState {
    struct Image {
        int device = 0;
        std::string path, id, title;
        UsbImageFormat format = UsbImageFormat::Iso;
        int revision = 0, disc_number = 0;
        bool share = false;
    };
    struct Catalog {
        std::vector<Image> games;
    };
    std::string game_id, choices_path, disc_title, disc_status;
    int game_revision = 0, game_disc_number = 0;
    LaunchModel model;
    Catalog usb_catalog, sd_catalog;
    bool use_usb = false, use_sd = false;
    std::size_t usb_index = 0, sd_index = 0;
};
struct RequestExtras {
    std::string code_builds;
    bool code_build_crash_logs = false;
};

HeadlessLaunch launch_as_written(const RequestState& state, const RequestExtras& extras) {
    using ImageGame = RequestState::Image;
    constexpr const char* kChoicesDir = "sd:/riftwii/choices";
#include "../wii/menu/restartlaunch.inc"
    return h;
}

// From what autorun or the menu picked to what RiftWii finds at its next start.
void test_piece_request_as_written() {
    struct Case {
        const char* path;
        const char* id;
        UsbImageFormat format;
    };
    const std::vector<Case> cases = {
        {"sd:/wbfs/RMCP01.wbfs", "RMCP01", UsbImageFormat::Wbfs},                              // one or more files
        {"sd:/wbfs/A Game [SB4P01]/SB4P01.wbfs", "SB4P01", UsbImageFormat::Wbfs},
        {"sd:/games/A Game.iso", "RMGP01", UsbImageFormat::Iso},
        {"sd:/games/SMNP01.rvz", "SMNP01", UsbImageFormat::Rvz},
    };
    const DiscIdentity* const any_disc = nullptr;
    for (const Case& c : cases) {
        for (const bool from_menu : {false, true}) {
            for (int packs = 0; packs < 3; ++packs) {
                for (const bool usb : {false, true}) {
                    RequestState state;
                    RequestState::Image image;
                    image.path = usb ? "usb:/" + std::string(c.path + 4) : c.path;
                    image.id = c.id;
                    image.format = c.format;
                    if (from_menu) {
                        state.game_id = c.id;
                        state.choices_path = "sd:/riftwii/choices/" + image.id + ".txt";
                        (usb ? state.usb_catalog : state.sd_catalog).games = {RequestState::Image(), image};
                        (usb ? state.usb_index : state.sd_index) = 1;
                        (usb ? state.use_usb : state.use_sd) = true;
                    } else {
                        set_up_image_launch(state, image, usb, "sd:/riftwii/choices");
                    }
                    for (int i = 0; i < packs; ++i) {
                        const std::string file = "p" + std::to_string(i) + ".xml";
                        state.model.add(file, (i == 0 ? "sd:/riivolution/" : "sd:/mods/") + file,
                                        "<wiidisc version=\"1\"><options/></wiidisc>", any_disc);
                        state.model.packages.back().enabled = true;
                    }
                    std::vector<std::string> args = headless_launch_arguments(launch_as_written(state, RequestExtras()));
                    const std::vector<std::string> plain = args;
                    PieceWritePlaces places;
                    places.allowed = true;
                    places.card = 0x718;
                    std::string why;
                    const bool taken = piece_takes_reset(places, args, why);
                    EXPECT_EQ(taken, !usb);
                    if (!taken) {
                        EXPECT_TRUE(args == plain && !has_piece_request(args) && !why.empty());
                        continue;
                    }
                    std::vector<std::uint8_t> armed, idle;
                    RestartCios cios = RestartCios::Unchanged;
                    EXPECT_TRUE(restart_request_sectors(args, 58, 512, armed, idle, cios, why));
                    std::vector<std::string> found;
                    EXPECT_TRUE(find_piece_request(std::string(idle.begin(), idle.end()), found, why) == PieceRequestFound::None);
                    EXPECT_TRUE(find_piece_request(std::string(armed.begin(), armed.end()), found, why) == PieceRequestFound::Whole);
                    PieceRequest request;
                    EXPECT_TRUE(take_piece_request(found, 0x718, request, why));
                    EXPECT_TRUE(found == plain && request.game == image.id);
                    HeadlessLaunch launch;
                    EXPECT_TRUE(parse_headless_launch(found, launch, why));
                    EXPECT_TRUE(launch.reset && launch.from == "sd" && launch.path == c.path && launch.game == image.id);
                    EXPECT_TRUE(launch.choices == image.id + ".txt" && launch.packs_given);
                    EXPECT_TRUE(launch.xmls == std::vector<std::string>(
                        packs == 0 ? std::vector<std::string>()
                                   : packs == 1 ? std::vector<std::string>{"p0.xml"}
                                                : std::vector<std::string>{"p0.xml", "sd:/mods/p1.xml"}));
                }
            }
        }
    }
}

// restart.txt could not be opened: only a card that is read and has none is one without.
void test_piece_request_unopened() {
    enum { kRoot = 2, kRiftwii = 5, kFile = 6 };
    const auto card = [](bool folder, bool file) {
        fatimg::Image image{512, 2, 63};
        image.write_dir({kRoot}, folder ? fatimg::short_entry("RIFTWII    ", 0x10, kRiftwii, 0) : Bytes());
        image.write_dir({kRiftwii}, file ? fatimg::short_entry("RESTART TXT", 0x20, kFile, 512) : Bytes());
        image.write_data({kFile}, Bytes(512, 'x'));
        return image;
    };
    using Seen = PieceFileSeen;
    std::string why;
    const auto look = [&why](bool missing, const BlockReader& reader) {
        why.clear();
        const PieceRequestFound found = unread_piece_request(missing ? Seen::Absent : Seen::Unknown, reader, why);
        EXPECT_EQ(why.empty(), found == PieceRequestFound::None);
        EXPECT_TRUE(found == PieceRequestFound::None || found == PieceRequestFound::Unclear);
        return found == PieceRequestFound::None;
    };
    const fatimg::Image fresh = card(false, false), without = card(true, false), with = card(true, true);
    EXPECT_TRUE(look(true, fresh.reader()));  // no riftwii folder yet
    EXPECT_TRUE(look(true, without.reader()));
    EXPECT_FALSE(look(true, with.reader()));  // libfat did not see what is there
    for (const fatimg::Image* const image : {&fresh, &without, &with}) EXPECT_FALSE(look(false, image->reader()));
    // The same with one part of the card that can't be read.
    const auto look_past = [&](const fatimg::Image& image, std::uint64_t bad) {
        const BlockReader good = image.reader();
        return look(true, [&](std::uint64_t first, std::uint32_t count, std::uint8_t* out) {
            return (bad < first || bad >= first + count) && good(first, count, out);
        });
    };
    for (const std::uint64_t bad : {std::uint64_t(0), without.volume_lba, without.cluster_lba(kRoot), without.cluster_lba(kRiftwii)})
        EXPECT_FALSE(look_past(without, bad));
    // Where a folder goes on is in the FAT, which a folder that ends in its first cluster does not need.
    fatimg::Image longer = card(false, false);
    Bytes entries;
    for (int i = 0; i < 40; ++i) {
        const Bytes entry = fatimg::short_entry(("FILE" + std::to_string(10 + i) + "     ").c_str(), 0x20, 0, 0);
        entries.insert(entries.end(), entry.begin(), entry.end());
    }
    EXPECT_TRUE(longer.write_dir({kRoot, 7}, entries));
    EXPECT_TRUE(look(true, longer.reader()));
    EXPECT_FALSE(look_past(longer, longer.volume_lba + longer.reserved));
    EXPECT_FALSE(look_past(longer, longer.cluster_lba(7)));
    const BlockReader none = [](std::uint64_t, std::uint32_t, std::uint8_t*) { return false; };
    EXPECT_FALSE(look(true, none));
    // It is only said to be on the card when a reader saw it.
    const char* const there = "restart.txt is on the card but can't be read";
    const char* const unknown = "RiftWii can't tell whether there is a restart.txt on the card";
    const char* const disagree = "RiftWii's two ways to read the card disagree on whether there is a restart.txt";
    const struct { Seen libfat; const BlockReader card; const char* why; } words[] = {
        {Seen::Absent, with.reader(), disagree},   {Seen::Absent, none, unknown},
        {Seen::Present, without.reader(), there},  {Seen::Present, with.reader(), there}, {Seen::Present, none, there},
        {Seen::Unknown, without.reader(), unknown}, {Seen::Unknown, with.reader(), there}, {Seen::Unknown, none, unknown},
    };
    for (const auto& w : words) {
        why.clear();
        EXPECT_TRUE(unread_piece_request(w.libfat, w.card, why) == PieceRequestFound::Unclear);
        EXPECT_EQ(why, std::string(w.why));
    }

    // FAT12 and FAT16, which no request is made on: libfat's word is enough. `at`: behind a partition table.
    const auto small = [](std::uint32_t total, std::uint32_t fat, std::uint32_t at) {
        Bytes image((at + 1) * 512);
        std::uint8_t* const b = &image[at * 512];
        b[0] = 0xEB;
        fatimg::put16(b + 0x0B, 512);
        b[0x0D] = 4;
        fatimg::put16(b + 0x0E, 1);
        b[0x10] = 2;
        fatimg::put16(b + 0x11, 512);
        if (total < 0x10000) fatimg::put16(b + 0x13, total);
        else fatimg::put32(b + 0x20, total);
        fatimg::put16(b + 0x16, fat);
        if (at != 0) {
            image[0x1BE + 4] = 6;
            fatimg::put32(&image[0x1BE + 8], at);
            fatimg::put32(&image[0x1BE + 12], total);
        }
        for (const std::size_t end : {std::size_t(0), std::size_t(at) * 512}) {
            image[end + 0x1FE] = 0x55;
            image[end + 0x1FF] = 0xAA;
        }
        return image;
    };
    const auto reader_of = [](const Bytes& image) -> BlockReader {
        return [&image](std::uint64_t first, std::uint32_t count, std::uint8_t* out) {
            if ((first + count) * 512 > image.size()) return false;
            std::memcpy(out, &image[first * 512], count * 512);
            return true;
        };
    };
    for (const std::uint32_t at : {0u, 63u}) {
        for (const Bytes& image : {small(80000, 80, at), small(8000, 6, at)}) {
            EXPECT_TRUE(is_small_fat_card(reader_of(image)));
            EXPECT_TRUE(look(true, reader_of(image)));
            EXPECT_FALSE(look(false, reader_of(image)));
            for (const bool gone : {true, false}) EXPECT_EQ(piece_request_gone(reader_of(image), [&] { return gone; }), gone);
            // Nothing that is not whole counts: its first sector, or the partition's, is junk or can't be read.
            for (const std::size_t part : {std::size_t(0x0B), std::size_t(0x0D), std::size_t(0x0E), std::size_t(0x10), std::size_t(0x11),
                                           std::size_t(0x16), std::size_t(0x1FE)}) {
                Bytes junk = image;
                junk[at * 512 + part] = 0;
                if (part == 0x0B || part == 0x11) junk[at * 512 + part + 1] = 0;  // 512 has its bits there
                EXPECT_FALSE(look(true, reader_of(junk)));
            }
            const BlockReader good = reader_of(image);
            for (const std::uint64_t bad : {std::uint64_t(0), std::uint64_t(at)})
                EXPECT_FALSE(look(true, [&](std::uint64_t first, std::uint32_t count, std::uint8_t* out) {
                    return first != bad && good(first, count, out);
                }));
        }
    }
    EXPECT_FALSE(look(true, reader_of(small(80000, 70, 0))));   // a FAT too small for its clusters
    EXPECT_FALSE(look(true, reader_of(small(400000, 400, 0))));  // more clusters than FAT16 has
    EXPECT_FALSE(look(true, reader_of(Bytes(512, 0xB6))));
    Bytes exfat = small(80000, 80, 0);
    std::memcpy(&exfat[3], "EXFAT   ", 8);
    std::fill(exfat.begin() + 11, exfat.begin() + 64, 0);
    EXPECT_FALSE(look(true, reader_of(exfat)));
    // FAT32 has our own reader's word, whatever libfat says.
    for (const bool says : {true, false}) {
        EXPECT_TRUE(piece_request_gone(without.reader(), [&] { return says; }));
        EXPECT_FALSE(piece_request_gone(with.reader(), [&] { return says; }));
        EXPECT_FALSE(piece_request_gone(none, [&] { return says; }));
    }
    for (const fatimg::Image* const image : {&fresh, &without, &with}) EXPECT_FALSE(is_small_fat_card(image->reader()));
    // A second partition that can't be read could be FAT32.
    Bytes two = small(80000, 80, 63);
    two[0x1CE + 4] = 0x0C;
    fatimg::put32(&two[0x1CE + 8], 90000);
    EXPECT_FALSE(look(true, reader_of(two)));

    // The number of the card that the request is for: one that can't be read is not another one.
    fatimg::Image numbered = card(true, true);
    numbered.boot()[66] = 0x29;
    fatimg::put32(numbered.boot() + 67, 0x718);
    Fat32Volume volume;
    std::string error;
    std::uint32_t serial = 1;
    EXPECT_TRUE(Fat32Volume::mount(numbered.reader(), volume, error));
    EXPECT_FALSE(read_fat32_serial(none, volume, serial));
    EXPECT_TRUE(read_fat32_serial(numbered.reader(), volume, serial) && serial == 0x718);
}

// The file that the request names, with made-up discs in it.
void test_piece_image() {
    const auto disc = [](const char* id, u32 magic) {
        Bytes out(0x100);
        std::memcpy(out.data(), id, 6);
        put_be32(&out[0x18], magic);
        return out;
    };
    const Bytes game = disc("RMCP01", kWiiMagic);
    const auto problem = [](const Bytes& file, const char* name) {
        return piece_image_problem(MemorySource(file), name, "RMCP01");
    };
    const auto wbfs = [](const Bytes& inside) {
        Bytes out(512);
        std::memcpy(out.data(), "WBFS", 4);
        out[8] = 9;
        out[9] = 21;
        out[12] = 1;
        out.insert(out.end(), inside.begin(), inside.end());
        return out;
    };
    const auto rvz = [](const Bytes& inside) {
        Bytes out(0x48 + 0xDC);
        std::memcpy(out.data(), "RVZ\x01", 4);
        put_be32(&out[0x0C], 0xDC);
        put_be32(&out[0x48], 2);
        put_be32(&out[0x48 + 0x0C], 0x20000);
        std::copy(inside.begin(), inside.begin() + 0x80, out.begin() + 0x48 + 0x10);
        const auto inner = sha1(&out[0x48], 0xDC);
        std::copy(inner.begin(), inner.end(), out.begin() + 0x10);
        const auto outer = sha1(out.data(), 0x34);
        std::copy(outer.begin(), outer.end(), out.begin() + 0x34);
        return out;
    };
    const Bytes other = disc("SMNP01", kWiiMagic);
    EXPECT_EQ(problem(game, "a.iso"), std::string());
    EXPECT_EQ(problem(wbfs(game), "RMCP01.WBFS"), std::string());
    EXPECT_EQ(problem(rvz(game), "a.rvz"), std::string());
    for (const std::string& why : {problem(other, "a.iso"), problem(wbfs(other), "a.wbfs"), problem(rvz(other), "a.rvz")})
        EXPECT_TRUE(why.find("holds another game now, SMNP01") != std::string::npos && why.find("header") == std::string::npos);
    // One of another kind, cut short, or no disc at all.
    Bytes no_disc = wbfs(game), damaged = rvz(game), gamecube = disc("RMCP01", 0);
    no_disc[12] = 0;
    damaged[0x60] ^= 1;
    put_be32(&gamecube[0x1C], kGameCubeMagic);
    for (const std::string& why : {problem(gamecube, "a.iso"), problem(wbfs(gamecube), "a.wbfs"), problem(rvz(gamecube), "a.rvz"),
                                   problem(disc("SMNP01", 0), "a.iso")})
        EXPECT_TRUE(why.find("it has no Wii disc's header") != std::string::npos && why.find("another game") == std::string::npos);
    EXPECT_FALSE(problem(no_disc, "a.wbfs").empty());
    EXPECT_FALSE(problem(damaged, "a.rvz").empty());
    EXPECT_FALSE(problem(game, "a.wbfs").empty());
    EXPECT_FALSE(problem(game, "a.rvz").empty());
    EXPECT_FALSE(problem(wbfs(game), "a.iso").empty());
    EXPECT_FALSE(problem(game, "a.ciso").empty());
    EXPECT_FALSE(problem(Bytes(0x7F, 0), "a.iso").empty());
    EXPECT_FALSE(problem(Bytes(), "a.iso").empty() || problem(Bytes(), "a.wbfs").empty() || problem(Bytes(), "a.rvz").empty());
    EXPECT_FALSE(problem(Bytes(0x200), "a.iso").empty());
}

void test_console_text() {
    EXPECT_EQ(console_text("one two three", 7, 2), std::string("  one two\n  three\n"));
    EXPECT_EQ(console_text("A   one two three", 11, 1), std::string(" A   one two\n     three\n"));
    EXPECT_EQ(console_text("a\n\nb", 7, 2), std::string("  a\n\n  b\n"));
    EXPECT_EQ(console_text("abcdefghij", 4, 0), std::string("abcd\nefgh\nij\n"));
    EXPECT_EQ(console_text("", 7, 2), std::string("\n"));
}

// Without RiftWii's runtime: the piece has the card, not d2x, but the other reasons stay.
void test_pad_reset_blocked() {
    const auto reason = [](const PadResetLaunch& launch) {
        const char* why = nullptr;
        EXPECT_FALSE(pad_hook_takes_reset(launch, why));
        why = piece_pad_reset_blocked(launch, why);
        return std::string(why != nullptr ? why : "");
    };
    PadResetLaunch launch;
    launch.reset_wanted = launch.pads_on = true;
    launch.sd_card_free = false;
    EXPECT_EQ(reason(launch), std::string("RiftWii's piece in IOS has the SD card the request is written to"));
    PadResetLaunch code = launch;
    code.code_build = true;
    EXPECT_TRUE(reason(code).find("code build") != std::string::npos);
    PadResetLaunch checked = launch;
    checked.hooks_allowed = false;
    EXPECT_TRUE(reason(checked).find("checks its own code") != std::string::npos);
    PadResetLaunch none = launch;
    none.pads_on = false;
    EXPECT_EQ(reason(none), std::string());
}

// What the launch asks for its saves and its Reset, in its order.
void test_piece_launch() {
    PieceWritePlaces places;
    const std::vector<std::string> reset = {"game=RMCP01", "from=sd", "path=sd:/wbfs/RMCP01.wbfs", "reset=1"};
    std::vector<std::string> args = reset;
    std::string why;
    places.card = 0x718;
    places.keep_out = {{1, 2}};
    EXPECT_FALSE(piece_keeps_saves(true, places));
    EXPECT_TRUE(!piece_takes_reset(places, args, why) && args == reset && !why.empty());
    places.allowed = true;
    EXPECT_FALSE(piece_keeps_saves(false, places));
    EXPECT_TRUE(piece_keeps_saves(true, places));
    places.give_back_list();  // BeginPieceSaves
    EXPECT_TRUE(piece_keeps_saves(true, places) && piece_takes_reset(places, args, why));
    EXPECT_EQ(args.back(), std::string("piece=saves:RMCP01:00000718"));
    args = {"from=sd", "reset=1", "path=sd:/a.iso"};
    why.clear();
    EXPECT_TRUE(!piece_takes_reset(places, args, why) && args.size() == 3 && !why.empty());
}

void test_write_places() {
    std::vector<std::string> paths;
    std::string error;
    const std::vector<std::string> folder = {"RMCP01.wbfs", "rmcp01.WBF1", "RMCP01.wbf2", "other.wbf1", "RMCP01.txt"};
    using Paths = std::vector<std::string>;
    EXPECT_TRUE(piece_game_paths("sd:/wbfs/RMCP01.wbfs", UsbImageFormat::Wbfs, "RMCP01", "sd:/made", folder, paths, error));
    EXPECT_TRUE(paths == Paths({"sd:/wbfs/RMCP01.wbfs", "sd:/wbfs/RMCP01.wbf1", "sd:/wbfs/RMCP01.wbf2"}));
    EXPECT_TRUE(piece_game_paths("sd:/games/a.iso", UsbImageFormat::Iso, "RMCP01", "sd:/made", {"a.iso"}, paths, error));
    EXPECT_TRUE(paths == Paths({"sd:/games/a.iso"}));
    EXPECT_TRUE(piece_game_paths("sd:/wbfs/a.rvz", UsbImageFormat::Rvz, "SMNP01", "sd:/made", {"a.rvz"}, paths, error));
    EXPECT_TRUE(paths == Paths({"sd:/wbfs/a.rvz", "sd:/made/SMNP01.stub", "sd:/made/SMNP01.groups"}));
    // A part that is missing, or a name alone.
    EXPECT_FALSE(piece_game_paths("sd:/wbfs/RMCP01.wbfs", UsbImageFormat::Wbfs, "RMCP01", "sd:/made",
                                  {"RMCP01.wbfs", "RMCP01.wbf2"}, paths, error));
    EXPECT_FALSE(piece_game_paths("RMCP01.wbfs", UsbImageFormat::Wbfs, "RMCP01", "sd:/made", folder, paths, error));

    Fat32Geometry volume;
    volume.volume_lba = 8192;
    volume.bytes_per_sector = 512;
    volume.sectors_per_cluster = 64;
    volume.reserved_sectors = 32;
    volume.fat_count = 2;
    volume.fat_sectors = 1000;
    volume.data_start_sector = 2032;
    volume.cluster_count = 1000;
    volume.total_sectors = 2032 + 64000 + 17;
    PieceWritePlaces places;
    const std::vector<Fragment> game = {{20000, 64}, {30000, 640}}, packs = {{50000, 3}};
    EXPECT_TRUE(!places.allowed && piece_reset_problem(places) != nullptr);
    EXPECT_TRUE(piece_write_places(volume, game, packs, places, error));
    {
        // The launch gives the list back before it gets the game's Reset ready.
        PieceWritePlaces later = places;
        EXPECT_TRUE(later.allowed && piece_reset_problem(later) != nullptr);  // which card it is, is not known
        later.card = 1;
        EXPECT_TRUE(piece_reset_problem(later) == nullptr);
        later.give_back_list();
        EXPECT_TRUE(later.keep_out.empty() && later.allowed && piece_reset_problem(later) == nullptr);
        EXPECT_FALSE(piece_write_places(volume, {}, packs, later, error));
        EXPECT_TRUE(!later.allowed && piece_reset_problem(later) != nullptr);
    }
    EXPECT_TRUE(places.first == 8193 && places.count == 2031 + 64000 && places.behind == 17);
    EXPECT_TRUE(same_places(places.keep_out, {{20000, 64}, {30000, 640}, {50000, 3}, {8194, 30}}));
    // The data ends where the volume does: the last cluster is all there, and nothing behind it.
    volume.total_sectors -= 17;
    EXPECT_TRUE(piece_write_places(volume, game, {}, places, error));
    EXPECT_TRUE(std::uint64_t{places.first} + places.count == volume.cluster_lba(1001) + 64 && places.behind == 0);
    {
        WritableGame p;
        EXPECT_EQ(allow(p, write_list(places.first, places.count, places.keep_out)), 0u);
        p.fill(64);
        const u32 last = static_cast<u32>(volume.cluster_lba(1001));
        EXPECT_EQ(p.shared_write(last, 64, p.kFrom), 0u);
        EXPECT_TRUE(p.is_there(last, 64));
        EXPECT_EQ(p.shared_write(8193, 1, p.kFrom), 0u);
        for (const auto& [sector, count] : std::vector<std::pair<u32, u32>>{
                 {last + 63, 2}, {last + 64, 1}, {8192, 1}, {8192, 2}, {8193, 2}, {8194, 1}, {8223, 1}, {8223, 2},
                 {20000, 1}, {20063, 1}, {30639, 1}, {29999, 2}})
            EXPECT_EQ(p.shared_write(sector, count, p.kFrom), kReadOnly);
        for (const u32 sector : {8224u, 19999u, 20064u, 29999u, 30640u})
            EXPECT_EQ(p.shared_write(sector, 1, p.kFrom), 0u);
    }
    // Sectors of 2048 bytes: all of FSInfo's may be written.
    Fat32Geometry large = volume;
    large.bytes_per_sector = 2048;
    EXPECT_TRUE(piece_write_places(large, game, {}, places, error));
    EXPECT_TRUE(places.first == 8193 && std::uint64_t{places.first} + places.count == large.cluster_lba(1001) + 256);
    // Nothing to guard, nothing to write to, or numbers that are none.
    const auto refused = [&](const Fat32Geometry& with, const std::vector<Fragment>& its) {
        PieceWritePlaces out;
        std::string why;
        EXPECT_TRUE(!piece_write_places(with, its, packs, out, why) && !out.allowed && out.count == 0 && !why.empty());
    };
    refused(volume, {});
    refused(volume, {{20000, 0}});
    refused(Fat32Geometry{}, game);
    Fat32Geometry odd = volume;
    odd.cluster_count = 1001;
    refused(odd, game);
    odd = volume;
    odd.reserved_sectors = 1;
    refused(odd, game);
    odd = volume;
    odd.volume_lba = 0xFFFFFFF0;
    refused(odd, game);
}

// Once it is not sure what a write left on the card, no other is tried. Reads go on.
void test_failed_writes() {
    for (int way = 0; way < 5; ++way) {
        WritableGame p;
        std::size_t tries = 3;
        p.fill(2);
        switch (way) {
        case 0: p.slot.refused_writes = 3; break;
        case 1: p.slot.stays_busy = 5000; tries = 1; break;            // it never says that it is done
        case 2: p.slot.quiet_after_write = 5000; tries = 1; break;     // it does not say anything
        case 3: p.refused_call = 0x11; p.slot.stays_busy = 1; tries = 1; break;  // IOS gives no timer
        default: p.slot.fails_command = 0x19; tries = 0; break;
        }
        EXPECT_EQ(p.shared_write(8000, 2, p.kFrom), kCardError);
        EXPECT_EQ(p.slot.writes.size(), tries);
        const int statuses = p.slot.statuses;
        EXPECT_TRUE(statuses <= 1001);
        p.slot.refused_writes = p.slot.stays_busy = p.slot.busy = 0;
        p.slot.quiet_after_write = p.slot.quiet = 0;
        p.slot.fails_command = 0xFFFF;
        p.refused_call = 0;
        EXPECT_EQ(p.shared_write(8010, 1, p.kFrom), kCardError);
        EXPECT_EQ(allow(p, write_list(1, 200000)), 0u);  // that does not help
        EXPECT_EQ(p.shared_write(8010, 1, p.kFrom), kCardError);
        EXPECT_TRUE(p.slot.writes.size() == tries && p.slot.statuses == statuses);
        const iosrt_state state = p.state();
        EXPECT_TRUE(state.card.writes_stopped == 1 && state.shared.failed_writes == 3 && state.shared.written == 0);
        // The first one's reason stays.
        EXPECT_TRUE(state.card.error == IOSRT_CARD_WRITE && state.card.detail == 8000);
        p.check_read(0x01000000, 64, 0);
        check_shared(p, 300, 3, 0x00900000);
        // A card that is started anew may be written again, once that is allowed.
        EXPECT_EQ(p.now(IOSRT_DISC_CLEAR), 0u);
        EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
        p.start();
        EXPECT_EQ(p.shared_write(8010, 1, p.kFrom), kReadOnly);
        EXPECT_EQ(allow(p, write_list(1, 200000)), 0u);
        EXPECT_EQ(p.shared_write(8010, 1, p.kFrom), 0u);
    }
    // The card took it, and then says that something was wrong: again, and right.
    WritableGame p;
    p.fill(2);
    p.slot.status_errors = 0x00080000;
    EXPECT_EQ(p.shared_write(8000, 2, p.kFrom), 0u);
    EXPECT_TRUE(p.slot.writes.size() == 2 && p.is_there(8000, 2));
    EXPECT_EQ(p.state().card.write_errors, 1u);

    // Each thing a card may hold against a write, in the answer to it and in the status after it.
    for (const u32 bit : {31u, 30u, 29u, 26u, 25u, 23u, 22u, 21u, 20u, 19u}) {
        for (const bool in_status : {false, true}) {
            WritableGame one;
            one.fill(2);
            (in_status ? one.slot.status_errors : one.slot.write_answer) = 1u << bit | (in_status ? 0 : 0x900);
            EXPECT_EQ(one.shared_write(8000, 2, one.kFrom), 0u);
            EXPECT_TRUE(one.slot.writes.size() == 2 && one.is_there(8000, 2));
            EXPECT_EQ(one.state().card.write_errors, 1u);
        }
    }
}

// A card that does not answer for a while after a write is asked again, and only a bound ends that.
void test_quiet_card() {
    for (const bool good : {true, false}) {
        for (const u32 quiet : {1u, 7u, 59u, 60u}) {
            WritableGame p;
            p.fill(9);
            p.slot.quiet_after_write = quiet;
            p.slot.refused_writes = good ? 0 : 1;
            p.slot.waits_for_more = good ? 0 : 1;
            const bool fine = quiet < 60;
            EXPECT_EQ(p.shared_write(8000, 9, p.kFrom), fine ? 0u : kCardError);
            EXPECT_EQ(p.slot.writes.size(), good || !fine ? 1u : 2u);
            EXPECT_EQ(p.slot.stops, good ? 0 : 1);
            if (fine) EXPECT_TRUE(p.is_there(8000, 9));
            const iosrt_state state = p.state();
            EXPECT_EQ(state.card.writes_stopped, fine ? 0u : 1u);
            EXPECT_EQ(state.card.quiet, good || !fine ? quiet : 2 * quiet);
            p.slot.quiet_after_write = p.slot.quiet = 0;
            EXPECT_EQ(p.shared_write(8010, 1, p.kFrom), fine ? 0u : kCardError);
        }
    }
    WritableGame before;  // the same before a write
    before.fill(1);
    before.slot.quiet = 59;
    EXPECT_EQ(before.shared_write(8000, 1, before.kFrom), 0u);
    before.slot.quiet = 60;
    EXPECT_EQ(before.shared_write(8000, 1, before.kFrom), kCardError);
    EXPECT_TRUE(before.slot.writes.size() == 1 && before.state().card.error == IOSRT_CARD_CHANGED);
}

// Another card, or none, between two writes: not a byte goes to it, now or later.
void test_swapped_card() {
    for (int way = 0; way < 6; ++way) {
        WritableGame p;
        p.fill(2);
        EXPECT_EQ(p.shared_write(8000, 2, p.kFrom), 0u);
        const Bytes theirs(512 * 9000, 0x3C);
        Bytes other = theirs;
        switch (way) {
        case 0: p.slot.card = false; p.slot.swap(&other, false, 0); break;   // out
        case 1: p.slot.swap(&other, false, 0); break;                        // in, and nobody has set it up
        case 2: p.slot.swap(&other, true, 0x56780000); break;                // IOS's driver did, by itself
        case 3: p.slot.swap(&other, true, 0x12340000); break;                // with the same address by chance
        case 4: p.slot.swap(&other, true, 0x56780000); p.slot.high_capacity = false; break;
        default: p.slot.gone = true; break;                                  // nothing answers
        }
        for (int again = 0; again < 3; ++again) EXPECT_EQ(p.shared_write(8000, 2, p.kFrom), kCardError);
        // The first one back again in time changes nothing.
        p.slot.card = p.slot.ready = p.slot.high_capacity = true;
        p.slot.gone = false;
        p.slot.address = 0x12340000;
        p.slot.selected = true;
        EXPECT_EQ(p.shared_write(8000, 2, p.kFrom), kCardError);
        EXPECT_TRUE(p.slot.writes.size() == 1 && other == theirs);
        const iosrt_state state = p.state();
        EXPECT_TRUE(state.card.writes_stopped == 1 && state.card.error == IOSRT_CARD_CHANGED);
        EXPECT_TRUE(state.shared.failed_writes == 4 && state.shared.written == 1);
    }
}

// A card that still waits for blocks is told to stop, and only then.
void test_stopped_writes() {
    for (const int stays_busy : {0, 4}) {
        WritableGame p;  // IOS gives an error in the middle of a write
        p.fill(3);
        p.slot.stays_busy = stays_busy;
        p.slot.refused_writes = p.slot.waits_for_more = 1;
        EXPECT_EQ(p.shared_write(8000, 3, p.kFrom), 0u);
        EXPECT_TRUE(p.slot.stops == 1 && p.slot.writes.size() == 2 && p.is_there(8000, 3));
        EXPECT_TRUE(p.state().card.write_errors == 1 && p.state().card.good_stops == 0);
        p.check_read(0x01000000, 64, 0);
    }
    {
        WritableGame p;  // each time: no more writes, but the card can be read
        p.fill(3);
        p.slot.refused_writes = p.slot.waits_for_more = 3;
        EXPECT_EQ(p.shared_write(8000, 3, p.kFrom), kCardError);
        EXPECT_TRUE(p.slot.stops == 3 && !p.slot.receiving && p.state().card.writes_stopped == 1);
        p.check_read(0x01000000, 64, 0);
    }
    {
        WritableGame p;  // it went well, but nobody told the card that it is over
        p.fill(3);
        p.slot.waits_for_more = 1;
        EXPECT_EQ(p.shared_write(8000, 3, p.kFrom), 0u);
        EXPECT_TRUE(p.slot.stops == 1 && p.slot.writes.size() == 1 && p.slot.statuses > 20 && p.is_there(8000, 3));
        EXPECT_TRUE(p.state().card.write_errors == 0 && p.state().card.good_stops == 1);
    }
    for (const u32 bit : {26u, 19u}) {
        WritableGame p;  // the same, and only the answer to the stop says that it did not go well
        p.fill(3);
        p.slot.waits_for_more = 1;
        p.slot.stop_answer = 1u << bit | 0xC00;
        EXPECT_EQ(p.shared_write(8000, 3, p.kFrom), 0u);
        EXPECT_TRUE(p.slot.stops == 1 && p.slot.writes.size() == 2 && p.is_there(8000, 3));
        EXPECT_TRUE(p.state().card.write_errors == 1 && p.state().card.good_stops == 1);
    }
    {
        WritableGame p;  // no stop helps
        p.fill(3);
        p.slot.refused_writes = p.slot.waits_for_more = 1;
        p.slot.fails_command = 0x0C;
        EXPECT_EQ(p.shared_write(8000, 3, p.kFrom), kCardError);
        EXPECT_TRUE(p.slot.stops == 0 && p.slot.writes.size() == 1 && p.state().card.writes_stopped == 1);
    }
}

// The USB drive for others, as d2x's clients ask for it.
struct SharedDrive : Game {
    static constexpr u32 kTo = 0x10400000, kUnknown = static_cast<u32>(IOSRT_UNKNOWN_REQUEST);
    static constexpr u32 request(u32 number) { return IOSRT_SHARED_DRIVE_REQUEST + number; }
    u32 open_drive() {
        arm.memory[0x134F0000] = 0x2F646576;  // "/dev/usb2"
        arm.memory[0x134F0004] = 0x2F757362;
        arm.memory[0x134F0008] = 0x32000000;
        ask(1, 0x134F0000);
        run();
        EXPECT_FALSE(arm.failed);
        return replies.back().second;
    }
    u32 drive_vectors(const Vectors& vectors, u32 ins = 2, u32 outs = 1, u32 number = IOSRT_SHARED_DRIVE_READ) {
        for (u32 i = 0; i < vectors.size(); ++i) {
            arm.memory[kVectorsAt + i * 8] = vectors[i].first;
            arm.memory[kVectorsAt + i * 8 + 4] = vectors[i].second;
        }
        return shared(request(number), ins, outs, kVectorsAt, 2);
    }
    u32 drive_read(u32 sector, u32 count, u32 to = kTo) {
        arm.memory[kWordsAt] = sector;
        arm.memory[kWordsAt + 4] = count;
        return drive_vectors({{kWordsAt, 4}, {kWordsAt + 4, 4}, {to, count * 512}});
    }
    // In memory, where the other processor looks, and nothing beside it.
    void check_drive(u32 sector, u32 count, u32 to, int line) {
        const u32 past = to + count * 512;
        arm.memory[to - 4] = arm.memory[past] = 0x600D600D;
        for (u32 i = 0; i < count * 128; ++i) arm.memory[to + i * 4] = 0xBADBAD00;
        for (u32 i = 0; i < count * 128; i += 8) arm.seen(to + i * 4);  // the cache may have it from before
        const u32 answer = drive_read(sector, count, to);
        bool right = answer == 0 && arm.memory[to - 4] == 0x600D600D && arm.memory[past] == 0x600D600D;
        for (u32 i = 0; i < count * 128; ++i)
            right = right && arm.memory[to + i * 4] == usb.drives[0].word(sector + i / 128, i % 128);
        if (right) return;
        std::cerr << "FAILED: the shared drive's sectors, asked for at line " << line << std::endl;
        ++g_failures;
    }
    // Not one command that is not for reading, whatever was asked of it.
    // IOS's answers through the processor's cache or around it, and no data cache at all.
    enum Way { Around, Through, NoCache };
    static constexpr Way kWays[] = {Around, Through, NoCache};
    void set_way(Way way) {
        usb.by_processor = way == Through;
        if (way != NoCache) return;
        arm.no_data_cache();
        slot.answers_in_cache = false;
    }
    void only_read() {
        for (const auto& [command, times] : usb.commands)
            EXPECT_TRUE(times != 0 && (command == 0 || command == 3 || command == 0x25 || command == 0x28));
    }
};
#define CHECK_SHARED_DRIVE(p, sector, count, to) (p).check_drive(sector, count, to, __LINE__)

void test_shared_drive() {
    for (const SharedDrive::Way way : SharedDrive::kWays) {
        SharedDrive p;
        p.set_way(way);
        FakeDrive drive;
        drive.last_sector = 0xE8E088AF;
        p.usb.drives = {drive};
        const u32 to = SharedDrive::kTo;
        // Not there without a drive, and it never starts one.
        EXPECT_EQ(p.open_drive(), kUsbError);
        const auto capacity = [&] {
            p.arm.seen(Piece::kWordsAt);
            p.arm.memory[Piece::kWordsAt] = 0;
            p.arm.memory[Piece::kWordsAt + 4] = 77;  // of the same cache line
            return p.drive_vectors({{Piece::kWordsAt, 4}}, 0, 1, IOSRT_SHARED_DRIVE_CAPACITY);
        };
        EXPECT_EQ(p.shared(p.request(IOSRT_SHARED_DRIVE_INIT), 0, 0, 0, 2), kUsbError);
        EXPECT_EQ(capacity(), kUsbError);
        EXPECT_EQ(p.drive_read(5, 1), kUsbError);
        EXPECT_EQ(p.usb.opens, 0);
        EXPECT_EQ(start_first(p), 0u);
        EXPECT_EQ(p.open_drive(), 2u);
        EXPECT_EQ(p.shared(p.request(IOSRT_SHARED_DRIVE_INIT), 0, 0, 0, 2), 0u);
        EXPECT_EQ(capacity(), drive.last_sector + 1);
        EXPECT_EQ(p.arm.memory[Piece::kWordsAt], 512u);
        EXPECT_EQ(p.arm.memory[Piece::kWordsAt + 4], 77u);
        CHECK_SHARED_DRIVE(p, 0, 1, to);
        CHECK_SHARED_DRIVE(p, 5, 64, to);
        CHECK_SHARED_DRIVE(p, 0x12345, 33, 0x00700000);
        CHECK_SHARED_DRIVE(p, drive.last_sector - 15, 16, 0x01800000 - 17 * 512);
        CHECK_SHARED_DRIVE(p, drive.last_sector, 1, 0x13600000 - 1024);
        CHECK_SHARED_DRIVE(p, 9, 2, to);  // over what was there before
        // Sectors that it does not have: nothing of them is read.
        const int before = p.usb.sector_reads;
        EXPECT_EQ(p.drive_read(drive.last_sector, 2), kUsbError);
        EXPECT_EQ(p.drive_read(0xFFFFFFFF, 1), kUsbError);
        EXPECT_EQ(p.drive_read(drive.last_sector - 39, 41), kUsbError);  // most of them it has
        // A write never gets to the drive, nor does d2x's choosing of a port, or a request
        // that is another device's.
        p.arm.memory[Piece::kWordsAt] = 5;
        p.arm.memory[Piece::kWordsAt + 4] = 1;
        const Piece::Vectors one = {{Piece::kWordsAt, 4}, {Piece::kWordsAt + 4, 4}, {to, 512}};
        const int bulks = p.usb.bulks;
        EXPECT_EQ(p.drive_vectors(one, 3, 0, IOSRT_SHARED_DRIVE_WRITE), static_cast<u32>(IOSRT_READ_ONLY));
        EXPECT_EQ(p.drive_vectors(one, 2, 1, IOSRT_SHARED_DRIVE_WRITE), static_cast<u32>(IOSRT_READ_ONLY));
        const u32 unknown = SharedDrive::kUnknown;
        for (const u32 number : {0u, 5u, 6u, 0x10u, 0x80u, 0x83u}) EXPECT_EQ(p.drive_vectors(one, 1, 0, number), unknown);
        EXPECT_EQ(p.shared(IOSRT_SHARED_READ, 2, 1, Piece::kVectorsAt, 2), unknown);
        EXPECT_EQ(p.shared(p.request(IOSRT_SHARED_DRIVE_READ), 2, 1, Piece::kVectorsAt, 1), unknown);
        EXPECT_EQ(p.shared(p.request(IOSRT_SHARED_DRIVE_READ), 2, 1, Piece::kVectorsAt, 0), unknown);
        EXPECT_EQ(p.shared(IOSRT_DRIVE_STOP, 0, 0, 0, 2, 6), unknown);
        EXPECT_EQ(p.shared(p.request(IOSRT_SHARED_DRIVE_READ), 2, 1, Piece::kVectorsAt, 2, 4), unknown);
        EXPECT_TRUE(p.usb.sector_reads == before && p.usb.bulks == bulks);
        // A close leaves the drive as it is.
        EXPECT_EQ(p.shared(0, 0, 0, 0, 2, 2), 0u);
        EXPECT_TRUE(p.usb.handle_open);
        CHECK_SHARED_DRIVE(p, 70, 3, to);
        const iosrt_shared_state state = p.state().shared_drive;
        EXPECT_TRUE(state.registered == 1 && state.opens == 1);
        EXPECT_EQ(state.reads, 1u + 7 + 3);
        EXPECT_EQ(state.sectors, 1u + 64 + 33 + 16 + 1 + 2 + 3);
        EXPECT_TRUE(state.failed == 4 && state.writes == 2 && state.bad_requests == 7);
        // The card stays another thing, and neither is in the other's way.
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        check_shared(p, 5, 9, 0x00700000);
        CHECK_SHARED_DRIVE(p, 5, 9, to);
        check_sum(p, 5, 3);
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_EQ(p.drive_read(5, 1), kUsbError);
        EXPECT_EQ(p.open_drive(), kUsbError);
        check_shared(p, 6, 1, 0x00700000);
        p.only_read();
    }
}

void test_shared_drive_bad_requests() {
    SharedDrive p;
    p.usb.drives = {FakeDrive()};
    EXPECT_EQ(start_first(p), 0u);
    const u32 words = Piece::kWordsAt, to = SharedDrive::kTo;
    p.arm.memory[words] = 5;
    p.arm.memory[words + 4] = 1;
    p.arm.memory[words + 8] = 0;
    p.arm.memory[words + 12] = 65;        // one more than there may be
    p.arm.memory[words + 16] = 0x800000;  // * 512 is 0 again
    p.arm.memory[words + 20] = 2;
    const std::pair<u32, u32> sector{words, 4}, count{words + 4, 4}, good{to, 512};
    const int bulks = p.usb.bulks;
    const Piece::Vectors bad[] = {
        {{words, 8}, count, good},
        {{0, 4}, count, good},
        {{words + 2, 4}, count, good},
        {{0x13700000, 4}, count, good},
        {sector, {0x138F0000, 4}, good},
        {sector, {words + 8, 4}, good},
        {sector, {words + 12, 4}, {to, 65 * 512}},
        {sector, {words + 16, 4}, good},
        {sector, count, {to, 511}},
        {sector, {words + 20, 4}, {to, 512}},
        {sector, count, {0, 512}},
        {sector, count, {to + 16, 512}},
        {sector, count, {0x01800000, 512}},
        {sector, {words + 20, 4}, {0x13600000 - 512, 1024}},
        {sector, count, {0x13700000, 512}},
        {sector, count, {0x20200000, 512}},
        {sector, {words + 20, 4}, {0xFFFFFE00, 1024}},
    };
    for (const Piece::Vectors& vectors : bad) EXPECT_EQ(p.drive_vectors(vectors), kBadRequest);
    EXPECT_EQ(p.drive_vectors({sector, count, good}, 1, 1), kBadRequest);
    EXPECT_EQ(p.drive_vectors({sector, count, good}, 3, 0), kBadRequest);
    for (const u32 at : {0u, Piece::kVectorsAt + 2, 0x13700000u, 0x13600000u - 16})
        EXPECT_EQ(p.shared(p.request(IOSRT_SHARED_DRIVE_READ), 2, 1, at, 2), kBadRequest);
    const Piece::Vectors no_word[] = {{{0, 4}}, {{words, 8}}, {{words + 2, 4}}, {{0x13700000, 4}}, {{0x01800000, 4}}};
    for (const Piece::Vectors& vectors : no_word)
        EXPECT_EQ(p.drive_vectors(vectors, 0, 1, IOSRT_SHARED_DRIVE_CAPACITY), kBadRequest);
    EXPECT_EQ(p.drive_vectors({{words, 4}}, 1, 0, IOSRT_SHARED_DRIVE_CAPACITY), kBadRequest);
    EXPECT_EQ(p.usb.bulks, bulks);
    EXPECT_EQ(p.state().shared_drive.bad_requests, std::size(bad) + 2 + 4 + std::size(no_word) + 1);
    CHECK_SHARED_DRIVE(p, 5, 1, to);
    p.only_read();
}

// Packs beside a game on the same drive, and an RVZ on the drive beside its headers on
// the card.
void test_shared_drive_beside_game() {
    for (const SharedDrive::Way way : SharedDrive::kWays) {
        SharedDrive p;
        p.set_way(way);
        p.start_on_drive();
        for (u32 i = 0; i < 6; ++i) {
            p.check_read(0x00400000 + i * 0x20000, 0x8000, 90 * 128 + i);
            CHECK_SHARED_DRIVE(p, 3000 + i * 64, 1 + i * 12, SharedDrive::kTo);
        }
        // Between the answer to a read of the game's and the copy its thread makes of it.
        p.between = [&p] { EXPECT_EQ(p.drive_read(3000, 64, 0x00F00000), 0u); };
        p.check_read(0x00400000, 0x8000, 90 * 128);
        p.between = nullptr;
        EXPECT_EQ(p.state().disc.failed, 0u);
        p.only_read();

        SharedDrive rvz;
        rvz.set_way(way);
        rvz.usb.drives = {FakeDrive()};
        EXPECT_EQ(start_first(rvz), 0u);
        rvz.start();
        for (u32 i = 0; i < 4; ++i) {
            rvz.check_read(0x00400000 + i * 0x20000, 0x4000, 90 * 128 + i);
            CHECK_SHARED_DRIVE(rvz, 7000 + i, 64, SharedDrive::kTo);
            check_shared(rvz, 40 + i, 3, 0x00700000);
        }
        rvz.between = [&rvz] { EXPECT_EQ(rvz.drive_read(3000, 64, 0x00F00000), 0u); };
        rvz.check_read(0x00400000, 0x8000, 90 * 128);
        rvz.between = nullptr;
        EXPECT_EQ(rvz.now(IOSRT_DISC_CLEAR), 0u);
        EXPECT_EQ(rvz.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_EQ(rvz.now(IOSRT_CARD_STOP), 0u);
        EXPECT_TRUE(!rvz.usb.handle_open && rvz.slot.opens == rvz.slot.closes);
        rvz.only_read();
    }
}

// What the drive does wrong is an error for who asked, and never reaches their memory.
void test_shared_drive_faults() {
    const u32 to = SharedDrive::kTo;
    SharedDrive p;
    p.start_on_drive();
    // One that a second try makes good.
    p.usb.fault = FakeUsb::Stall;
    p.usb.fault_at = 1;
    CHECK_SHARED_DRIVE(p, 100, 40, to);
    EXPECT_EQ(p.state().drive.resets, 1u);
    // Unplugged.
    p.usb.fault = FakeUsb::Unplug;
    p.usb.fault_at = 0;
    p.usb.fault_times = 1;
    p.arm.memory[to] = 0x11111111;
    EXPECT_EQ(p.drive_read(100, 1), kUsbError);
    EXPECT_EQ(p.arm.memory[to], 0x11111111u);
    EXPECT_EQ(p.command(0xA8, 0x200, 0, 0x00400000, 0x200), kDriveError);
    EXPECT_EQ(p.state().shared_drive.failed, 1u);

    // IOS keeps a request for good, and answers it with what the drive had long after:
    // that may only ever land in the piece's own memory (FakeUsb::check_room), and until
    // then nobody gets anything more from the drive.
    SharedDrive lost;
    lost.start_on_drive();
    lost.usb.fault = FakeUsb::Lost;
    lost.usb.fault_at = 1;
    lost.arm.memory[to] = 0x11111111;
    EXPECT_EQ(lost.drive_read(100, 1), kUsbError);
    EXPECT_EQ(lost.state().drive.stuck, 1u);
    EXPECT_TRUE(lost.usb.owed.size() == 1 && lost.usb.owed[0].data >= ios_piece::kAddress + kPieceFileBytes);
    EXPECT_EQ(lost.drive_read(200, 1), kUsbError);
    EXPECT_EQ(lost.command(0xA8, 0x200, 0, 0x00400000, 0x200), kDriveError);
    EXPECT_EQ(lost.arm.memory[to], 0x11111111u);
    lost.usb.answer_owed();
    CHECK_SHARED_DRIVE(lost, 200, 20, to);
    lost.check_read(0x00400000, 0x200, 0);
    lost.only_read();
}

// Writing to the card and the USB drive never go together, and nothing at all goes to a drive.
struct BothDevices : SharedDrive {
    static constexpr u32 kFrom = 0x00700000;
    BothDevices() { slot.takes_writes = true; }
    // Not a byte, whoever asks for it and however.
    void refuses_writes(int line) {
        const std::size_t writes = slot.writes.size();
        const Vectors one = {{kWordsAt, 4}, {kWordsAt + 4, 4}, {kFrom, 512}};
        const bool right = allow(*this, write_list(1, 200000)) == kBadRequest && shared_write(8000, 1, kFrom) == kReadOnly &&
                           shared_write(0, 1, kFrom) == kReadOnly &&
                           drive_vectors(one, 3, 0, IOSRT_SHARED_DRIVE_WRITE) == kReadOnly &&
                           drive_vectors(one, 2, 1, IOSRT_SHARED_DRIVE_WRITE) == kReadOnly;
        only_read();
        const iosrt_state now = state();
        if (right && slot.writes.size() == writes && now.shared.writable_sectors == 0 && now.shared.written == 0 &&
            now.shared.failed_writes == 0 && now.shared_drive.written == 0 && now.shared_drive.writable_sectors == 0)
            return;
        std::cerr << "FAILED: a write beside a USB drive was not refused, at line " << line << std::endl;
        ++g_failures;
    }
};
#define EXPECT_NO_WRITES(p) (p).refuses_writes(__LINE__)

void test_writes_beside_usb_game() {
    for (const SharedDrive::Way way : SharedDrive::kWays) {
        // The game on the drive, without the card and with it.
        for (const bool with_card : {false, true}) {
            BothDevices p;
            p.set_way(way);
            if (with_card) EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
            p.start_on_drive();
            EXPECT_NO_WRITES(p);
            p.check_read(0x01000000, 64, 0);
            CHECK_SHARED_DRIVE(p, 5000, 3, 0x00F00000);
            if (with_card) check_shared(p, 300, 3, 0x00900000);
            EXPECT_EQ(p.now(IOSRT_DISC_CLEAR), 0u);
            EXPECT_NO_WRITES(p);
        }
        // An RVZ on the drive: its headers are the disc's image, and that is on the card. The
        // image alone would not tell that this is a USB game.
        BothDevices p;
        p.set_way(way);
        p.usb.drives = {FakeDrive()};
        EXPECT_EQ(start_first(p), 0u);
        p.start();
        EXPECT_NO_WRITES(p);
        p.check_read(0x01000000, 64, 0);
        check_shared(p, 300, 3, 0x00900000);
        CHECK_SHARED_DRIVE(p, 5000, 40, 0x00F00000);
        // A game on the card after it, in the same start of the piece, may write.
        EXPECT_EQ(p.now(IOSRT_DISC_CLEAR), 0u);
        EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        p.start();
        EXPECT_EQ(allow(p, write_list(1, 200000)), 0u);
        EXPECT_EQ(p.shared_write(8000, 1, p.kFrom), 0u);
        EXPECT_EQ(p.slot.writes.size(), 1u);
    }
    // A drive that IOS still owes an answer: it may write to the room the card's reads use.
    BothDevices p;
    p.start();
    p.usb.drives = {FakeDrive()};
    p.usb.open_is_silent = true;
    EXPECT_EQ(start_first(p), kUsbError);
    EXPECT_EQ(p.state().drive.stuck, 1u);
    EXPECT_NO_WRITES(p);
}

// Saves of a game on the card, with the USB half of the program there and asked all the time.
void test_writes_with_usb_there() {
    for (const bool in_cache : {true, false}) {
        Slot::usual_answers_in_cache = in_cache;
        BothDevices p;
        p.usb.drives = {FakeDrive()};
        p.start();
        EXPECT_EQ(allow(p, write_list(1, 200000)), 0u);
        for (u32 i = 0; i < 64 * 128; ++i) p.arm.memory[p.kFrom + i * 4] = 0x51000000 + i;
        for (u32 round = 0; round < 3; ++round) {
            EXPECT_EQ(p.open_drive(), kUsbError);
            EXPECT_EQ(p.drive_read(5, 1), kUsbError);
            // No drive is started while the card may be written, so none can come beside it.
            EXPECT_EQ(start_first(p), kBadRequest);
            EXPECT_EQ(p.shared_write(8000 + round * 64, 64, p.kFrom), 0u);
            EXPECT_EQ(p.shared_write(5000, 1, p.kFrom), kReadOnly);
            p.check_read(0x01000000, 64, 0);
        }
        EXPECT_EQ(p.usb.opens, 0);
        EXPECT_EQ(p.slot.writes.size(), 3u);
        bool there = true;
        for (u32 i = 0; i < 64 * 128; ++i) {
            const auto now = p.slot.written.find(8064 * 128 + i);
            there = there && now != p.slot.written.end() && now->second == 0x51000000 + i;
        }
        EXPECT_TRUE(there);
        const iosrt_state state = p.state();
        EXPECT_TRUE(state.shared.written == 3 && state.shared.written_sectors == 192 && state.shared.writes == 3);
        EXPECT_TRUE(state.drive.started == 0 && state.shared_drive.sectors == 0 && state.shared_drive.written == 0);
        // Once writes are over a drive may be started, and then they can't be allowed again.
        EXPECT_EQ(allow(p, Bytes(12)), 0u);
        EXPECT_EQ(start_first(p), 0u);
        CHECK_SHARED_DRIVE(p, 5, 3, 0x00F00000);
        EXPECT_EQ(allow(p, write_list(1, 200000)), kBadRequest);
        EXPECT_EQ(p.shared_write(8000, 1, p.kFrom), kReadOnly);
        EXPECT_EQ(p.slot.writes.size(), 3u);
        p.only_read();
    }
    Slot::usual_answers_in_cache = true;
}

// What a launch is refused for, by the words, where the game is and what would be kept.
void test_saves_problem() {
    const auto why = [](bool allowed, bool on_usb, bool PieceSaves::*what = nullptr, bool PieceSaves::*more = nullptr) {
        PieceSaves asked;
        asked.allowed = allowed;
        asked.game_on_usb = on_usb;
        if (what != nullptr) asked.*what = true;
        if (more != nullptr) asked.*more = true;
        return piece_saves_problem(asked);
    };
    const auto says = [](const std::string& text, const char* part) { return text.find(part) != std::string::npos; };
    EXPECT_TRUE(why(false, false).empty() && why(true, false).empty() && why(false, true).empty());
    for (bool PieceSaves::*what : {&PieceSaves::folder, &PieceSaves::savegame, &PieceSaves::dlc}) {
        EXPECT_TRUE(why(true, false, what).empty());
        EXPECT_TRUE(says(why(false, false, what), "only reads the card"));
        EXPECT_TRUE(says(why(false, true, what), "USB drive"));
        EXPECT_TRUE(says(why(true, true, what), "for a game on the SD card only"));
    }
    EXPECT_TRUE(says(why(true, true), "for a game on the SD card only"));  // the words alone
    EXPECT_TRUE(says(why(false, true, &PieceSaves::savegame), "save"));
    EXPECT_TRUE(says(why(false, true, &PieceSaves::dlc), "downloadable content"));
    EXPECT_TRUE(says(why(true, false, &PieceSaves::folder, &PieceSaves::folder_on_usb), "USB drive"));
    EXPECT_TRUE(says(why(true, false, &PieceSaves::folder, &PieceSaves::whole_nand), "whole emulated NAND"));
}

void test_disc_list() {
    const Bytes list = disc_list(kMap);
    const u32 expected[] = {kDiscSectors, 7, IOSRT_ON_CARD,
                            0, 5000, 100, 100, 9000, 3, 103, 7000, 497, 600, 0xFFFFFFFF, 400, 1000, 100000, 8,
                            1008, 0xFFFFFFFF, kDiscSectors - 2 - 1008, kDiscSectors - 2, 60, 2};
    EXPECT_EQ(list.size(), sizeof(expected));
    for (u32 i = 0; i < std::size(expected) && i * 4 < list.size(); ++i) EXPECT_EQ(get32(list, i * 4), expected[i]);
    // One that ends before the disc does.
    EXPECT_EQ(get32(disc_list({100, {{0, 7, 60}}}), 4), 2u);

    Bytes out(ios_piece::kDiscListBytes);
    std::size_t bytes = 0;
    std::string error;
    const auto refused = [&](const D2xFragmentList& map, const char* reason, std::size_t room) {
        EXPECT_FALSE(put_ios_disc_list(map, IOSRT_ON_CARD, out.data(), room, bytes, error));
        EXPECT_TRUE(error.find(reason) != std::string::npos);
        EXPECT_EQ(bytes, std::size_t{0});
    };
    refused({0, {{0, 7, 1}}}, "no Wii disc", out.size());
    refused({IOSRT_DISC_MOST_SECTORS + 1, {{0, 7, 1}}}, "no Wii disc", out.size());
    refused({100, {}}, "nothing in it", out.size());
    refused({100, {{0, 7, 0}}}, "damaged", out.size());
    refused({100, {{0, 7, 10}, {9, 50, 1}}}, "damaged", out.size());
    refused({100, {{10, 7, 10}, {0, 50, 1}}}, "damaged", out.size());
    refused({100, {{0, 7, 101}}}, "damaged", out.size());
    refused({100, {{100, 7, 1}}}, "damaged", out.size());
    refused({100, {{0, 0xFFFFFFFE, 3}}}, "damaged", out.size());
    refused({100, {{0, 0xFFFFFFFF, 1}}}, "damaged", out.size());  // the number that stands for a gap
    // The last sectors there can be.
    EXPECT_EQ(get32(disc_list({100, {{0, 0xFFFFFFFE, 2}}}), 16), 0xFFFFFFFEu);
    EXPECT_EQ(get32(disc_list(kMap, IOSRT_ON_DRIVE), 8), static_cast<u32>(IOSRT_ON_DRIVE));
    refused(kMap, "too many pieces: 7", 12 + 6 * 12);
    D2xFragmentList most{IOSRT_DISC_PIECES + 1, {}};
    for (u32 i = 0; i < IOSRT_DISC_PIECES; ++i) most.entries.push_back({i, 10 + i * 2, 1});
    refused(most, "too many pieces: 19001, at most 19000", out.size());
    most.size = IOSRT_DISC_PIECES;
    EXPECT_TRUE(put_ios_disc_list(most, IOSRT_ON_CARD, out.data(), out.size(), bytes, error));
    EXPECT_EQ(bytes, out.size());
    // The piece takes that one, and finds both ends of it.
    Game g;
    EXPECT_EQ(g.now(IOSRT_CARD_START), 0u);
    EXPECT_EQ(set_disc(g, out), 0u);
    for (const u32 sector : {0u, IOSRT_DISC_PIECES - 1}) {
        EXPECT_EQ(g.command(0xA8, 4, sector * 128 + 5, 0x1000, 4), 0u);
        EXPECT_EQ(g.arm.memory[0x1000], Slot::word_on_card(10 + sector * 2, 5));
    }
}

// Who has the card or the drive after each way a hand-over can go.
template <class Turn>
void test_turn(u32 start, u32 stop, std::int32_t failed) {
    Turn turn;
    EXPECT_TRUE(turn.is_over());
    // The piece's device does not open: it was never told to take the card.
    turn.begin();
    EXPECT_TRUE(turn.is_over());
    // All goes well, or the piece refuses something in between.
    for (const std::int32_t set : {0, IOSRT_BAD_REQUEST, failed}) {
        turn.asked(start);
        EXPECT_FALSE(turn.is_over());
        turn.answered(0);
        EXPECT_FALSE(turn.is_over());
        turn.asked(IOSRT_DISC_SET);
        turn.answered(set);
        turn.asked(IOSRT_DISC_CLEAR);
        turn.answered(0);
        EXPECT_FALSE(turn.is_over());
        turn.asked(stop);
        EXPECT_FALSE(turn.is_over());
        turn.answered(0);
        EXPECT_TRUE(turn.is_over());
        turn.begin();
    }
    // A start that failed may have got as far as the card: a stop settles it.
    turn.asked(start);
    turn.answered(failed);
    EXPECT_FALSE(turn.is_over());
    turn.asked(stop);
    turn.answered(0);
    EXPECT_TRUE(turn.is_over());
    // A stop that failed, and the next one.
    turn.begin();
    turn.asked(start);
    turn.answered(0);
    turn.asked(stop);
    turn.answered(failed);
    EXPECT_FALSE(turn.is_over());
    turn.asked(stop);
    turn.answered(0);
    EXPECT_TRUE(turn.is_over());
    turn.begin();
    turn.asked(start);
    turn.answered(0);
    turn.no_device();  // another IOS runs
    EXPECT_TRUE(turn.is_over());
    // No answer in time, to whatever it was: the piece may still be at it.
    for (const u32 silent :
         {start, static_cast<u32>(IOSRT_DISC_SET), static_cast<u32>(IOSRT_CARD_SUM), static_cast<u32>(IOSRT_DRIVE_SUM),
          static_cast<u32>(IOSRT_ASK_STATE), static_cast<u32>(IOSRT_DISC_CLEAR), stop}) {
        turn.begin();
        if (silent != start) {
            turn.asked(start);
            turn.answered(0);
        }
        turn.asked(silent);
        EXPECT_FALSE(turn.is_over());
    }
}
void test_turns() {
    test_turn<IosCardTurn>(IOSRT_CARD_START, IOSRT_CARD_STOP, IOSRT_CARD_ERROR);
    test_turn<IosDriveTurn>(IOSRT_DRIVE_START, IOSRT_DRIVE_STOP, IOSRT_DRIVE_ERROR);
    // Neither ends with the other's stop.
    IosDriveTurn drive;
    drive.asked(IOSRT_DRIVE_START);
    drive.answered(0);
    drive.asked(IOSRT_CARD_STOP);
    drive.answered(0);
    EXPECT_FALSE(drive.is_over());
}

// Lists and requests the loader would never send.
void test_bad_lists() {
    const Bytes good = disc_list(kMap);
    const auto with = [&good](u32 word, u32 value) {
        Bytes list = good;
        put32(list, word * 4, value);
        return list;
    };
    Game g;
    EXPECT_EQ(set_disc(g, good), kBadRequest);  // the card first
    EXPECT_EQ(g.now(IOSRT_CARD_START), 0u);
    const Bytes bad[] = {with(0, 0),          with(0, IOSRT_DISC_MOST_SECTORS + 1), with(0, kDiscSectors - 1),
                         with(0, kDiscSectors + 1), with(1, 0),                     with(1, 6),
                         with(1, 8),          with(1, 0xFFFFFFFF),                  with(1, 0x15555556 + 7),
                         with(3, 1),          with(5, 0),                           with(5, 99),
                         with(5, 101),        with(5, 0xFFFFFFFF),                  with(6, 99),
                         with(7, 0xFFFFFFFE), with(23, 3),
                         with(2, 0),          with(2, 3),                           with(2, IOSRT_ON_DRIVE)};
    for (const Bytes& list : bad) {
        EXPECT_EQ(set_disc(g, list), kBadRequest);
        EXPECT_EQ(g.state().disc.set, 0u);
    }
    EXPECT_EQ(set_disc(g, good, kListAt + 4), kBadRequest);
    EXPECT_EQ(set_disc(g, good, kListAt, 4), kBadRequest);
    EXPECT_EQ(set_disc(g, good, kListAt, 0xFFFFFFF0), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_READ, 0, 1), kBadRequest);  // no disc yet
    EXPECT_EQ(set_disc(g, good), 0u);
    EXPECT_EQ(set_disc(g, good), kBadRequest);  // one at a time
    // Requests that only the detours send, made by someone else.
    EXPECT_EQ(g.now(IOSRT_DISC_READ, 0, 0), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_READ, 0, 65), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_READ, kDiscSectors, 1), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_READ, kDiscSectors - 1, 2), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_READ, 0xFFFFFFFF, 2), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_READ, 0, 1, 4), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_READ, kDiscSectors - 1, 1), 0u);
    // The card is the game's meanwhile.
    EXPECT_EQ(g.now(IOSRT_CARD_SUM, 5, 1), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_CARD_STOP), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_CLEAR), 0u);
    EXPECT_EQ(g.now(IOSRT_CARD_STOP), 0u);
    EXPECT_EQ(g.slot.opens, g.slot.closes);

    // Without its detours.
    const IosDiscModule disc = made_up_disc();
    Piece plain(changed(disc_options(disc, false)));
    plain.load_disc_program();
    plain.module_loaded();
    EXPECT_EQ(plain.now(IOSRT_CARD_START), 0u);
    EXPECT_EQ(set_disc(plain, good), kBadRequest);
}

void test_game_reads() {
    for (const bool high_capacity : {true, false}) {
        Game g;
        g.slot.high_capacity = high_capacity;
        g.start();
        g.shared_between = true;
        g.check_read(0x00400000, 32, 0);
        g.check_read(0x00400020, 0x8000, 0);           // over pieces of the card
        g.check_read(0x10000040, 0x18000, 90 * 128);   // more than the room holds, into the first gap
        g.check_read(0x00500020, 0x1000, 598 * 128 + 8);
        g.check_read(0x20210000, 0x40, 1000 * 128 + 3);  // into the drive program's own memory
        g.check_read(0x01000000, 0x2000, 990 * 128 + 127);
        g.check_read(0x00400020, 0x400, (kDiscSectors - 2) * 128);  // the disc's end
        // Not whole words.
        g.arm.memory[0x00600000] = 0x11223344;
        EXPECT_EQ(g.command(0xA8, 3, 0, 0x00600000, 3), 0u);
        EXPECT_EQ(g.arm.memory[0x00600000], (word_on_disc(0) & 0xFFFFFF00) | 0x44);
        EXPECT_EQ(g.command(0xD0, 1, 25, 0x00600020, 2048), 0u);  // in sectors of 2 KB
        EXPECT_EQ(g.arm.memory[0x00600020 + 2044], word_on_disc(25 * 512 + 511));
        EXPECT_EQ(g.command(0x8D, 64, 77, 0x00601000, 64), 0u);
        EXPECT_EQ(g.arm.memory[0x00601000], word_on_disc(77));
        EXPECT_EQ(g.command(0xA8, 0x40, 0, 0x135FFFC0, 0x40), 0u);  // up to the end of the game's memory
        EXPECT_EQ(g.arm.memory[0x135FFFFC], word_on_disc(15));
        const iosrt_disc_state disc = g.state().disc;
        EXPECT_EQ(disc.reads, 11u);
        EXPECT_EQ(disc.refused + disc.failed + disc.bad_places + disc.short_rooms, 0u);
        EXPECT_EQ(g.device_opens, 1);
        EXPECT_EQ(g.slot.opens, 1);
    }
}

// The same game from a USB drive, with the card left alone.
void test_game_on_drive() {
    for (const bool by_processor : {false, true}) {
        Game g;
        g.usb.by_processor = by_processor;
        g.start_on_drive();
        g.check_read(0x00400000, 32, 0);
        g.check_read(0x10000040, 0x18000, 90 * 128);
        g.check_read(0x01000000, 0x2000, 990 * 128 + 127);
        g.check_read(0x00400020, 0x400, (kDiscSectors - 2) * 128);
        EXPECT_EQ(g.state().disc.failed, 0u);
        // The game's MEM2 ends where it does for a game on the card, whichever command
        // reads, and the drive is not asked for what can't go anywhere.
        g.check_read(0x135FFFC0, 0x40, 0);
        const int bulks = g.usb.bulks;
        u32 bad = g.state().disc.bad_places;
        for (const u32 out : {0x135FFFE0u, 0x13600000u, 0x13617FC0u, 0x13700000u})
            for (const u32 number : {0xA8u, 0x8Du, 0xD0u, 0xDAu, 0x70u}) {
                const u32 last = g.arm.memory[0x13600000], there = g.arm.memory[out];
                const bool by_sector = number == 0xD0;
                EXPECT_EQ(g.command(number, by_sector ? 1 : 0x40, 0, out, by_sector ? 0x800 : 0x40), kDriveError);
                EXPECT_TRUE(g.arm.memory[0x13600000] == last && g.arm.memory[out] == there);
                EXPECT_EQ(g.state().disc.bad_places, ++bad);
            }
        EXPECT_EQ(g.usb.bulks, bulks);
        // The drive is the game's meanwhile, and nobody starts it a second time.
        EXPECT_EQ(g.now(IOSRT_DRIVE_SUM, 5, 1), kBadRequest);
        EXPECT_EQ(g.now(IOSRT_DRIVE_STOP), kBadRequest);
        EXPECT_EQ(start_first(g), kBadRequest);
        EXPECT_EQ(g.slot.opens, 0);
        EXPECT_EQ(g.slot.reads, 0);
        EXPECT_EQ(g.now(IOSRT_DISC_CLEAR), 0u);
        EXPECT_EQ(g.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_FALSE(g.usb.handle_open);
    }
    // A list that goes past the drive's end, and one for the device not started.
    Game g;
    g.usb.drives = {FakeDrive()};
    g.usb.drives[0].last_sector = 100006;  // the piece with the highest sector ends at 100007
    EXPECT_EQ(start_first(g), 0u);
    EXPECT_EQ(set_disc(g, disc_list(kMap, IOSRT_ON_DRIVE)), kBadRequest);
    EXPECT_EQ(set_disc(g, disc_list(kMap, IOSRT_ON_CARD)), kBadRequest);
    EXPECT_EQ(g.state().disc.set, 0u);
    // With both started, a device that is neither.
    EXPECT_EQ(g.now(IOSRT_CARD_START), 0u);
    for (const u32 neither : {0u, 3u, 0xFFFFFFFFu}) EXPECT_EQ(set_disc(g, disc_list(kMap, neither)), kBadRequest);
    EXPECT_EQ(g.state().disc.set, 0u);
    // Asleep in the middle of the game, and it says so until it runs again: the same
    // read waits for it. One that takes too long is an error, and later reads work.
    Game asleep;
    asleep.start_on_drive();
    asleep.check_read(0x00400020, 0x200, 0);
    std::uint64_t before = asleep.waited_us;
    asleep.usb.drives[0].sense = 0x020401;  // becoming ready
    asleep.usb.drives[0].not_ready = 13;  // the read, and then one every half second
    asleep.check_read(0x00400020, 0x200, 0);
    EXPECT_TRUE(asleep.waited_us - before >= 5000000 && asleep.waited_us - before <= 7000000);
    EXPECT_EQ(asleep.state().disc.failed, 0u);
    EXPECT_EQ(asleep.state().drive.resets, 0u);
    before = asleep.waited_us;
    asleep.usb.drives[0].not_ready = 1000;
    EXPECT_EQ(asleep.command(0xA8, 0x200, 0, 0x00400000, 0x200), kDriveError);
    EXPECT_TRUE(asleep.waited_us - before <= 11000000);
    asleep.usb.drives[0].not_ready = 0;
    asleep.check_read(0x00400020, 0x200, 0);
    // Unplugged: every read is an error.
    Game gone;
    gone.start_on_drive();
    gone.check_read(0x00400020, 0x200, 0);
    gone.usb.fault = FakeUsb::Unplug;
    gone.usb.fault_at = 0;
    for (int i = 0; i < 3; ++i) EXPECT_EQ(gone.command(0xA8, 0x200, 0, 0x00400000, 0x200), kDriveError);
    EXPECT_EQ(gone.state().disc.last_answer, IOSRT_DRIVE_ERROR);
    // IOS keeps a request for good: it may write to the room at any time, so not
    // even the zeroes of a gap are given any more.
    Game lost;
    lost.start_on_drive();
    lost.usb.fault = FakeUsb::Lost;
    lost.usb.fault_at = 1;
    EXPECT_EQ(lost.command(0xA8, 0x200, 0, 0x00400000, 0x200), kDriveError);
    EXPECT_EQ(lost.state().drive.stuck, 1u);
    EXPECT_EQ(lost.command(0xA8, 0x200, 700 * 128, 0x00400000, 0x200), kDriveError);
    EXPECT_EQ(lost.now(IOSRT_DISC_CLEAR), 0u);
    EXPECT_EQ(set_disc(lost, disc_list(kMap, IOSRT_ON_DRIVE)), kBadRequest);
    EXPECT_EQ(lost.now(IOSRT_DRIVE_STOP), kUsbError);
    lost.usb.answer_owed();
    EXPECT_EQ(lost.now(IOSRT_DRIVE_STOP), 0u);
}

// A read that can't be answered: an error for the drive's program, at once, and
// what the card has elsewhere is never given instead.
void test_game_errors() {
    Game g;
    g.start();
    const auto last_error = [&g] {
        EXPECT_EQ(g.command(0xE0, 0, 0, 0x00700000, 4), 0u);
        return g.arm.memory[0x00700000];
    };
    const u32 end = kDiscSectors * 128;
    const int reads = g.slot.reads;
    for (const auto& [bytes, word] : {std::pair<u32, u32>{4, end}, {8, end - 1}, {5, end - 1}, {0x400, 0xFFFFFFFF},
                                      {0xFFFFFFFF, end - 0x3FFFFFFF}, {0xFFFFFFFC, end - 4}}) {
        EXPECT_EQ(g.command(0xA8, bytes, word, 0x00400000, bytes), kDriveError);
        EXPECT_EQ(last_error(), 0x052100u);
    }
    EXPECT_EQ(g.command(0xD0, 1u << 21, 0, 0x00400000, 32), kDriveError);
    EXPECT_EQ(g.command(0xD0, 1, 1u << 23, 0x00400000, 32), kDriveError);
    EXPECT_EQ(g.state().disc.refused, 8u);
    // An offset that takes the read round the end of all numbers.
    EXPECT_EQ(g.command(0xD9, 0, 0x10000), 0u);
    EXPECT_EQ(g.command(0xA8, 4, 0xFFFF0008, 0x00400000, 4), kDriveError);
    EXPECT_EQ(g.command(0xD9, 0, 0), 0u);
    EXPECT_EQ(g.state().disc.refused, 9u);
    // Not the game's memory, nor the drive program's.
    for (const u32 out : {0x017FFFE0u, 0x01800000u, 0x0FFFFFE0u, 0x135FFFE0u, 0x13600000u, 0x13700000u,
                          0x20100000u, 0x2022DFE0u, 0xFFFFFFE0u, 0xFFFF0000u}) {
        const u32 before = g.arm.memory[out];
        EXPECT_EQ(g.command(0xA8, 0x40, 0, out, 0x40), kDriveError);
        EXPECT_EQ(g.arm.memory[out], before);
    }
    EXPECT_EQ(g.command(0xA8, 0xFFFFFFFF, 0, 0x00400000, 32), kDriveError);  // round the end of all addresses
    EXPECT_EQ(g.state().disc.bad_places, 11u);
    EXPECT_EQ(g.slot.reads, reads);
    // The card fails, for good and then for a while.
    g.slot.refused_reads = 3;
    EXPECT_EQ(g.command(0xA8, 0x200, 0, 0x00400000, 0x200), kDriveError);
    EXPECT_EQ(last_error(), 0x031100u);
    iosrt_state state = g.state();
    EXPECT_EQ(state.disc.failed, 1u);
    EXPECT_EQ(state.disc.last_answer, IOSRT_CARD_ERROR);
    EXPECT_EQ(state.card.error, static_cast<u32>(IOSRT_CARD_READ));
    g.slot.refused_reads = 2;
    g.check_read(0x00400020, 0x200, 0);
    EXPECT_EQ(last_error(), 0u);
    // Longer than the room it names: nothing of it is written.
    for (const auto& [bytes, room] : {std::pair<u32, u32>{0x40, 0x20}, {0x21, 0x20}, {4, 0}}) {
        g.arm.memory[0x00400800] = 0x77777777;
        const int before = g.slot.reads;
        EXPECT_EQ(g.command(0xA8, bytes, 0, 0x00400800, room), kDriveError);
        EXPECT_EQ(last_error(), 0x052400u);
        EXPECT_EQ(g.arm.seen(0x00400800), 0x77777777u);
        EXPECT_EQ(g.slot.reads, before);
    }
    EXPECT_EQ(g.command(0xD0, 1, 0, 0x00400800, 2047), kDriveError);
    EXPECT_EQ(g.state().disc.short_rooms, 4u);

    // The drive's program asks before RiftWii's device is there: an error too.
    Game early;
    early.no_device = true;
    early.start();
    EXPECT_EQ(early.command(0xA8, 0x20, 0, 0x00400000, 0x20), kDriveError);
    EXPECT_EQ(early.state().disc.last_answer, -6);
    early.no_device = false;
    early.check_read(0x00400020, 0x20, 0);
}

// Two images in one start: the second begins as the first did, whatever that left.
void test_second_image() {
    Game g;
    g.start();
    g.check_read(0x00400020, 0x200, 0);
    EXPECT_EQ(g.command(0xA8, 4, kDiscSectors * 128, 0x00400000, 4), kDriveError);
    EXPECT_EQ(g.command(0xA8, 0x40, 0, 0x13700000, 0x40), kDriveError);
    g.slot.refused_reads = 3;
    EXPECT_EQ(g.command(0xA8, 0x200, 0, 0x00400000, 0x200), kDriveError);
    EXPECT_EQ(g.command(0xD9, 0, 0x8000), 0u);
    EXPECT_EQ(g.command(0xA4), kDriveError);
    const iosrt_disc_state first = g.state().disc;
    EXPECT_TRUE(first.reads == 4 && first.refused == 1 && first.bad_places == 1 && first.failed == 1);
    EXPECT_EQ(g.now(IOSRT_DISC_CLEAR), 0u);
    EXPECT_EQ(g.state().disc.reads, 4u);  // still there to be looked at
    EXPECT_EQ(g.now(IOSRT_CARD_STOP), 0u);
    g.start();
    const iosrt_disc_state second = g.state().disc;
    EXPECT_TRUE(second.set == 1 && second.sectors == kDiscSectors && second.pieces == 7);
    EXPECT_EQ(second.reads + second.read_sectors + second.refused + second.failed + second.bad_places +
                  second.short_rooms + second.last_at + second.last_bytes + second.last_to, 0u);
    EXPECT_EQ(second.last_answer, 0);
    EXPECT_EQ(g.command(0xE0, 0, 0, 0x00700000, 4), 0u);
    EXPECT_EQ(g.arm.memory[0x00700000], 0u);
    g.check_read(0x00400020, 0x200, 0);  // without the first one's offset
    EXPECT_EQ(g.state().disc.reads, 1u);
}

// The rest of what the drive is asked, with the image and without.
void test_game_commands(const ios_disc::Build& build, const ios_disc::Build& other) {
    Game g(made_up_disc(build), build);
    g.check_routines();  // no image yet: all goes to the drive's program
    EXPECT_EQ(g.command(0xA8, 32, 0, 0x00400000, 32), 0x00400005u);
    EXPECT_EQ(g.device_opens, 0);
    g.start();
    EXPECT_EQ(g.ioctl(0x79, 0), 1u);
    EXPECT_EQ(g.ioctl(0x86, 0), 1u);
    for (const u32 at : {0x00700000u, 0x00700020u, 0x00700040u}) {
        g.arm.memory[at] = 0x99;
        EXPECT_EQ(g.arm.seen(at), 0x99u);  // from now on in the cache, where a write stays
    }
    EXPECT_EQ(g.ioctl(0x7A, 0x00700000), 1u);
    EXPECT_EQ(g.arm.memory[0x00700000], 0u);
    EXPECT_EQ(g.ioctl(0x88, 0x00700020), 1u);
    EXPECT_EQ(g.arm.memory[0x00700020], 2u);
    EXPECT_EQ(g.ioctl(0x95, 0x00700040), 1u);
    EXPECT_EQ(g.arm.memory[0x00700040], 0x0Au);
    EXPECT_EQ(g.ioctl(0x88, 0x13700000), 0u);
    EXPECT_EQ(g.ioctl(0x71, 0x00700000), 37u);  // the rest passes, a game's reads among it
    for (const u32 number : {0x8Au, 0xABu, 0xE4u}) EXPECT_EQ(g.command(number), 0u);
    for (const u32 number : {0x12u, 0x8Bu, 0x8Cu}) EXPECT_EQ(g.command(number, 0, 0, 60), 65u);
    EXPECT_EQ(g.command(0xA4), kDriveError);
    EXPECT_EQ(g.command(0xE0, 0, 0, 0x00700000, 4), 0u);
    EXPECT_EQ(g.arm.memory[0x00700000], 0x053100u);
    EXPECT_EQ(g.command(0xDA, 0, 0, 0x00700000, 64), 0u);
    EXPECT_EQ(g.arm.memory[0x00700000], word_on_disc(0x40));
    // Every read is counted from here on.
    EXPECT_EQ(g.command(0xD9, 0, 0x8000), 0u);
    EXPECT_EQ(g.command(0xA8, 4, 1, 0x00700000, 4), 0u);
    EXPECT_EQ(g.arm.memory[0x00700000], word_on_disc(0x8001));
    EXPECT_EQ(g.command(0xD9, 0, 0), 0u);

    // A disc's ID: with the word of a Wii's, its hash is read, once.
    EXPECT_EQ(g.command(0x70, 0, 0, 0x00700000, 32), 0u);
    EXPECT_EQ(g.arm.memory[0x00700000], word_on_disc(0));
    EXPECT_EQ(g.arm.seen(build.read_control_at & ~3u), 0u);
    g.slot.wii_sector = 5000;
    EXPECT_EQ(g.command(0x70, 0, 0, 0x00700000, 32), kHashAnswer);
    EXPECT_EQ(g.arm.seen(build.read_control_at & ~3u) >> 24, 1u);
    EXPECT_EQ(g.arm.seen(other.read_control_at & ~3u), 0u);
    g.arm.put(build.read_control_at & ~3u, 0x01010000);
    EXPECT_EQ(g.command(0x70, 0, 0, 0x00700000, 32), 0u);

    // The image is taken away: the drive's program is asked again.
    EXPECT_EQ(g.now(IOSRT_DISC_CLEAR), 0u);
    g.check_routines();
    EXPECT_EQ(g.now(IOSRT_CARD_STOP), 0u);
    EXPECT_EQ(g.slot.opens, g.slot.closes);
}

void test_other_files() {
    const Bytes image = make_image();
    const Bytes elf(image.begin() + kElfAt, image.end());
    std::vector<IosSegment> segments;
    std::string error;
    EXPECT_TRUE(is_ios_module(elf.data(), elf.size()));
    EXPECT_FALSE(is_ios_module(image.data(), image.size()));
    EXPECT_FALSE(is_ios_module(elf.data(), 0x33));
    EXPECT_FALSE(is_ios_module(nullptr, 0));
    EXPECT_TRUE(parse_ios_module(elf.data(), elf.size(), segments, error));
    EXPECT_TRUE(parse_ios_module(elf.data(), elf.size(), segments, error));  // the next one is added
    EXPECT_EQ(segments.size(), std::size_t{2 * kPieces});
    EXPECT_EQ(segments[kPieces + 5].virtual_address, module_address(5));
    EXPECT_EQ(segments[5].flags, 0x00500005u);
    EXPECT_FALSE(parse_ios_module(elf.data(), 0x100, segments, error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(parse_ios_module(nullptr, 0, segments, error));
}

}  // namespace

void test_refused_games() {
    for (const char* id : {"RFPE01", "RFPP01", "RCDE52", "RCDX52"}) EXPECT_FALSE(ios_piece_game_problem(id).empty());
    for (const char* id : {"RMGP01", "RFNE01", "RCCE01", "", "RF"}) EXPECT_TRUE(ios_piece_game_problem(id).empty());

    // A hold left over from a stop that failed refuses the next launch, whichever device that needs.
    EXPECT_TRUE(ios_piece_held_problem(false, false).empty());
    const std::string card = ios_piece_held_problem(true, false), drive = ios_piece_held_problem(false, true),
                      both = ios_piece_held_problem(true, true);
    EXPECT_TRUE(card.find("the card from before") != std::string::npos);
    EXPECT_TRUE(drive.find("the USB drive from before") != std::string::npos);
    EXPECT_TRUE(both.find("the card and the USB drive from before") != std::string::npos);

    Bytes program(64, 0x2F);
    EXPECT_FALSE(names_sd_slot(program.data(), program.size()));
    const std::string name = "/dev/sdio/slot0";
    for (const std::size_t at : {std::size_t(0), std::size_t(17), program.size() - name.size()}) {
        Bytes with = program;
        std::memcpy(with.data() + at, name.data(), name.size());
        EXPECT_TRUE(names_sd_slot(with.data(), with.size()));
        with[at + name.size() - 1] = '1';
        EXPECT_FALSE(names_sd_slot(with.data(), with.size()));
    }
    EXPECT_FALSE(names_sd_slot(reinterpret_cast<const std::uint8_t*>(name.data()), name.size() - 1));
    EXPECT_FALSE(names_sd_slot(nullptr, 0));

    // A program whose second part waits elsewhere, because this loader is in its place.
    Bytes waiting(64, 0x22);
    DolHeader dol;
    dol.sections[0] = {0x100, 0x80004000, 64, true};
    dol.sections[9] = {0x140, 0x81000000, 64, false};
    const auto find = [&] {
        return names_sd_slot(dol, [&](const DolSection& section) {
            EXPECT_TRUE(section.used());
            return section.address == 0x81000000 ? waiting.data() : program.data();
        });
    };
    EXPECT_FALSE(find());
    std::memcpy(waiting.data() + 8, name.data(), name.size());
    EXPECT_TRUE(find());
}

int main() {
    test_piece_request();
    test_piece_question();
    test_pad_reset_blocked();
    test_piece_launch();
    test_piece_request_as_written();
    test_console_text();
    test_piece_image();
    test_piece_request_unopened();
    test_refused_games();
    test_changed_image();
    test_any_signature();
    test_refused_images();
    test_room();
    test_refused_memory();
    test_piece_answers();
    test_piece_stops();
    test_kernel_word();
    test_detours();
    test_left_alone(kWiiBuild, kWiiUBuild);
    test_left_alone(kWiiUBuild, kWiiBuild);
    test_card();
    test_card_ranges();
    test_card_failures();
    test_card_close_fails();
    test_usb_drive();
    test_usb_which_drive();
    test_usb_device();
    test_usb_faults();
    test_usb_wakes();
    test_usb_stalled_status();
    test_usb_unplugged();
    test_usb_lost_request();
    test_card_reopen_fails();
    test_shared_card();
    test_shared_card_bad_requests();
    test_no_shared_device();
    test_shared_drive();
    test_shared_drive_bad_requests();
    test_shared_drive_beside_game();
    test_shared_drive_faults();
    test_writes_beside_usb_game();
    test_writes_with_usb_there();
    test_saves_problem();
    for (const bool in_cache : {true, false}) {
        Slot::usual_answers_in_cache = in_cache;
        test_writes();
        test_refused_writes();
        test_quiet_card();
        test_write_places();
        test_swapped_card();
        test_failed_writes();
        test_stopped_writes();
        test_write_list();
    }
    Slot::usual_answers_in_cache = true;
    test_disc_list();
    test_bad_lists();
    test_game_reads();
    test_game_on_drive();
    test_game_errors();
    test_second_image();
    test_turns();
    test_game_commands(kWiiBuild, kWiiUBuild);
    test_game_commands(kWiiUBuild, kWiiBuild);
    test_other_files();
    if (g_failures == 0) std::cout << "All iospiece tests passed." << std::endl;
    return g_failures == 0 ? 0 : 1;
}
