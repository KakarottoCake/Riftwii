// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/playerorder.hpp"

#include <cstring>
#include <iostream>

namespace {

int g_failures = 0;
#define EXPECT_TRUE(condition) do { if (!(condition)) { \
    std::cerr << "FAILED: " #condition " at line " << __LINE__ << '\n'; ++g_failures; } } while (0)

using namespace riftwii;

PlayerAddress Address(unsigned number) {
    return {static_cast<std::uint8_t>(number), 2, 3, 4, 5, 6};
}

PlayerDevices Devices() {
    PlayerDevices devices{};
    devices.registered_count = 5;
    for (unsigned i = 0; i < devices.registered_count; ++i) {
        devices.registered[i].address = Address(i + 1);
        devices.registered[i].name.fill(static_cast<char>('a' + i));
    }
    for (unsigned i = 0; i < devices.active.size(); ++i) devices.active[i] = devices.registered[i];
    devices.balance_board.name.fill('B');
    devices.unknown.name.fill('U');
    // Unused registered records and nonterminated names are opaque data.
    devices.registered[9].name.fill('X');
    return devices;
}

PlayerOrder Order(const PlayerDevices& devices) {
    PlayerOrder order{};
    for (unsigned player = 0; player < order.size(); ++player) order[player] = devices.active[player].address;
    return order;
}

bool SameBytes(const PlayerDevices& left, const PlayerDevices& right) {
    return std::memcmp(&left, &right, sizeof(left)) == 0;
}

void TestUnchanged() {
    auto input = Devices();
    // Keep stale active-name bytes too; no edit must be byte-for-byte idle.
    input.active[0].name.fill('z');
    input.active[3].address = {};
    PlayerDevices output{};
    EXPECT_TRUE(reorder_players(input, Order(input), output) == PlayerOrderResult::Unchanged);
    EXPECT_TRUE(SameBytes(input, output));
}

void TestAssignments() {
    const auto input = Devices();
    PlayerOrder order = Order(input);
    assign_player(order, 0, Address(3));
    EXPECT_TRUE(order[0] == Address(3));
    EXPECT_TRUE(player_address_empty(order[2]));
    EXPECT_TRUE(!player_order_contains(order, Address(1)));
    assign_player(order, 2, Address(1));
    EXPECT_TRUE(order[2] == Address(1));
    const auto beforeInvalid = order;
    assign_player(order, 4, Address(2));
    assign_player(order, 0, {});
    EXPECT_TRUE(order == beforeInvalid);

    PlayerDevices output{};
    EXPECT_TRUE(reorder_players(input, order, output) == PlayerOrderResult::Changed);
    EXPECT_TRUE(std::memcmp(&output.active[0], &input.active[2], sizeof(PlayerDevice)) == 0);
    EXPECT_TRUE(std::memcmp(&output.active[2], &input.active[0], sizeof(PlayerDevice)) == 0);
    auto restored = output;
    restored.active = input.active;
    EXPECT_TRUE(SameBytes(input, restored));
}

void TestEmptyAndPreviouslyInactive() {
    const auto input = Devices();
    PlayerOrder order{};
    order[3] = Address(5);
    PlayerDevices output{};
    EXPECT_TRUE(reorder_players(input, order, output) == PlayerOrderResult::Changed);
    for (unsigned i = 0; i < 3; ++i) {
        EXPECT_TRUE(player_address_empty(output.active[i].address));
        EXPECT_TRUE(output.active[i].name == PlayerDevice{}.name);
    }
    EXPECT_TRUE(output.active[3].address == Address(5));
    EXPECT_TRUE(output.active[3].name == input.registered[4].name);
    auto restored = output;
    restored.active = input.active;
    EXPECT_TRUE(SameBytes(input, restored));
}

void ExpectRefused(const PlayerDevices& input, const PlayerOrder& order) {
    PlayerDevices output{};
    EXPECT_TRUE(reorder_players(input, order, output) == PlayerOrderResult::Invalid);
    EXPECT_TRUE(SameBytes(input, output));
}

void TestInvalid() {
    auto input = Devices();
    auto order = Order(input);
    order[0] = Address(99);
    ExpectRefused(input, order);
    order = Order(input);
    order[1] = order[0];
    ExpectRefused(input, order);
    order = Order(input);
    input.registered_count = 11;
    ExpectRefused(input, order);
    input = Devices();
    input.registered[1].address = input.registered[0].address;
    ExpectRefused(input, order);
    input = Devices();
    input.registered[0].address = {};
    ExpectRefused(input, order);
    input = Devices();
    input.active[1].address = input.active[0].address;
    ExpectRefused(input, order);
    input = {};
    PlayerDevices output{};
    EXPECT_TRUE(reorder_players(input, {}, output) == PlayerOrderResult::Unchanged);
    ExpectRefused(input, order);
}

// A player slot whose controller was unpaired since (8 pairings, then 7)
// no longer refuses the screen: the order can leave it empty or give it to
// a paired controller, and the other players keep their records.
void TestStaleActiveEntry() {
    auto input = Devices();
    input.active[1].address = Address(99);
    PlayerOrder order = Order(input);
    drop_unpaired_players(input, order);
    EXPECT_TRUE(player_address_empty(order[1]));
    PlayerDevices output{};
    EXPECT_TRUE(reorder_players(input, order, output) == PlayerOrderResult::Changed);
    EXPECT_TRUE(player_address_empty(output.active[1].address));
    EXPECT_TRUE(output.active[1].name == PlayerDevice{}.name);
    EXPECT_TRUE(std::memcmp(&output.active[0], &input.active[0], sizeof(PlayerDevice)) == 0);
    EXPECT_TRUE(std::memcmp(&output.active[2], &input.active[2], sizeof(PlayerDevice)) == 0);
    EXPECT_TRUE(std::memcmp(&output.active[3], &input.active[3], sizeof(PlayerDevice)) == 0);

    // The stale slot given to a paired controller that had no number.
    order[1] = Address(5);
    EXPECT_TRUE(reorder_players(input, order, output) == PlayerOrderResult::Changed);
    EXPECT_TRUE(output.active[1].address == Address(5));
    EXPECT_TRUE(output.active[1].name == input.registered[4].name);

    // The order itself still can't name an unpaired controller.
    order[1] = Address(99);
    ExpectRefused(input, order);
}

void TestDropUnpaired() {
    const auto devices = Devices();
    PlayerOrder order{};
    order[0] = Address(2);
    order[1] = Address(9);  // not paired
    order[3] = Address(5);
    drop_unpaired_players(devices, order);
    EXPECT_TRUE(order[0] == Address(2));
    EXPECT_TRUE(player_address_empty(order[1]));
    EXPECT_TRUE(player_address_empty(order[2]));
    EXPECT_TRUE(order[3] == Address(5));
    // A paired list that claims too many entries is read only as far as it goes.
    auto damaged = devices;
    damaged.registered_count = 200;
    order[1] = Address(1);
    drop_unpaired_players(damaged, order);
    EXPECT_TRUE(order[1] == Address(1));
    PlayerDevices output{};
    EXPECT_TRUE(reorder_players(devices, order, output) != PlayerOrderResult::Invalid);
}

}  // namespace

int main() {
    TestUnchanged();
    TestAssignments();
    TestEmptyAndPreviouslyInactive();
    TestInvalid();
    TestStaleActiveEntry();
    TestDropUnpaired();
    if (g_failures == 0) std::cout << "Player order tests passed.\n";
    return g_failures == 0 ? 0 : 1;
}
