// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// channel/common/keepaccess.c on memory at IOS's addresses: what it changes
// in the running IOS, and putting it back when the reload didn't happen.
#include "../channel/common/keepaccess.c"

#include <cstring>
#include <iostream>
#include <vector>

#if defined(__linux__)
#include <sys/mman.h>
#endif

namespace {
u16 protection = 1;
bool hardware = true;
bool stuck = false;
}  // namespace

u16 read16(u32) { return protection; }
u32 read32(u32) { return hardware ? 0xFFFFFFFF : 0; }
void write16(u32, u16 value) {
    if (!stuck || value != 2) protection = value == 2 ? 0 : value;
}

int main() {
#if defined(__linux__)
    void* const at = reinterpret_cast<void*>(static_cast<std::uintptr_t>(0xD3400000u));
    void* const mapped = mmap(at, 0xC00000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    u8* const code = mapped == MAP_FAILED ? nullptr : static_cast<u8*>(mapped);
#else
    u8* const code = nullptr;
#endif
    if (code == nullptr) {
        std::cout << "No memory at the Wii's addresses\n";
        return 77;
    }
    int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::cerr << "Line " << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)
    // The start of the sequence keepaccess.c looks for, and more code.
    const u8 rights[] = {0x68, 0x5B, 0x22, 0xEC, 0x00, 0x52, 0x18, 0x9B, 0x68, 0x1B, 0x46, 0x98, 0x07, 0xDB};
    std::vector<u8> original(0x400, 0x5A);
    std::memcpy(original.data() + 0x102, rights, sizeof rights);
    const auto fresh = [&] { std::memcpy(code, original.data(), original.size()); };
    const auto same = [&] { return std::memcmp(code, original.data(), original.size()) == 0; };

    fresh();
    CHECK(keepaccess_undo() == 0 && same());
    CHECK(keepaccess_for_next_ios() == 1 && !same() && protection == 1);
    CHECK(keepaccess_undo() == 1 && same() && protection == 1);
    CHECK(keepaccess_undo() == 0 && same());

    // Asked twice before the reload fails: still the first original.
    CHECK(keepaccess_for_next_ios() == 1 && keepaccess_for_next_ios() == 1);
    CHECK(keepaccess_undo() == 1 && same());

    // Another IOS runs by then: its code is not touched.
    CHECK(keepaccess_for_next_ios() == 1);
    fresh();
    CHECK(keepaccess_undo() == 0 && same());

    // Not reachable: left alone, and undone once it is.
    CHECK(keepaccess_for_next_ios() == 1);
    hardware = false;
    CHECK(keepaccess_undo() == 0 && !same());
    hardware = true;
    stuck = true;
    CHECK(keepaccess_undo() == 0 && !same() && protection == 1);
    CHECK(keepaccess_for_next_ios() == KEEPACCESS_PROTECTION_ON);
    stuck = false;
    CHECK(keepaccess_undo() == 1 && same());
    std::cout << failures << " failures\n";
    return failures ? 1 : 0;
}
