// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// HeldWrites::write running out of memory at each of its requests in turn:
// it must fail the write and leave what waits, and the game's memory, as
// they were. Linux only, as covermemory_tests: it replaces malloc with the
// linker's wrapper.
#include "riftwii/mempatch.hpp"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

namespace {

unsigned checks = 0;
unsigned refuse_check = 0;  // this malloc and every later one is refused; 0: none
int failures = 0;

void expect(bool condition, const char* message) {
    if (condition) return;
    std::cerr << message << " (request " << refuse_check << ")\n";
    ++failures;
}

constexpr std::uint32_t kBase = 0x80000000u;

class Memory final : public riftwii::MemoryAccess {
public:
    std::uint8_t bytes[0x400] = {};
    bool read(std::uint32_t address, std::uint8_t* out, std::size_t length) override {
        std::memcpy(out, bytes + (address - kBase), length);
        return true;
    }
    bool write(std::uint32_t address, const std::uint8_t* data, std::size_t length) override {
        std::memcpy(bytes + (address - kBase), data, length);
        return true;
    }
};

}  // namespace

extern "C" void* __real_malloc(std::size_t bytes);
extern "C" void* __wrap_malloc(std::size_t bytes) {
    if (refuse_check != 0 && ++checks >= refuse_check) return nullptr;
    return __real_malloc(bytes);
}

int main() {
    std::uint8_t early[0x10], late[0x300];
    std::memset(early, 0x11, sizeof(early));
    std::memset(late, 0x22, sizeof(late));
    unsigned refused = 0;
    bool finished = false;
    for (unsigned request = 1; request < 100 && !finished; ++request) {
        Memory memory;
        // Two held places, so the second write waits in two pieces with the
        // game's memory before, between and after them.
        riftwii::HeldWrites held(memory, {{kBase + 0x40, 0x40}, {kBase + 0x100, 0x100}});
        expect(held.write(kBase + 0x40, early, sizeof(early)), "The first write must wait");
        checks = 0;
        refuse_check = request;
        const bool written = held.write(kBase, late, sizeof(late));
        finished = checks < request;  // more requests than the write makes
        const unsigned refused_request = refuse_check;
        refuse_check = 0;
        std::uint8_t seen[sizeof(late)];
        held.read(kBase, seen, sizeof(seen));
        refuse_check = refused_request;  // named in the messages
        if (finished) {
            expect(written && held.waiting() == 3, "With memory free, the write must be taken");
            expect(std::memcmp(seen, late, sizeof(late)) == 0, "With memory free, the write must be seen whole");
        } else {
            ++refused;
            expect(!written, "Without memory, the write must fail");
            expect(held.waiting() == 1, "A refused write must leave what waits as it was");
            std::uint8_t before[sizeof(late)] = {};
            std::memcpy(before + 0x40, early, sizeof(early));
            expect(std::memcmp(seen, before, sizeof(before)) == 0, "A refused write must change no memory");
        }
        refuse_check = 0;
    }
    expect(finished, "The write must stop asking for memory");
    // The range, two subtractions of three lists each, the list of new pieces,
    // both pieces' bytes and the list of what waits.
    expect(refused >= 12, "Every request of the write must be checked");
    if (failures != 0) return 1;
    std::cout << "A held write handles every refused request for memory.\n";
    return 0;
}
