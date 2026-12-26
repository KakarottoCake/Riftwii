// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "rtvsd.h"

#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <memory>

namespace {
// The card with its extent table behind it, as the blob's state lays it out.
struct CardDeleter {
    void operator()(rtvsd_card* card) const { std::free(card); }
};
using CardPtr = std::unique_ptr<rtvsd_card, CardDeleter>;

CardPtr make_card_sized(std::uint32_t sectors, std::size_t capacity) {
    const std::size_t bytes = sizeof(rtvsd_card) + rtvsd_extent_bytes(capacity);
    rtvsd_card* card = static_cast<rtvsd_card*>(std::calloc(1, bytes));
    card->sectors = sectors;
    return CardPtr(card);
}

CardPtr make_card(std::uint32_t sectors, std::initializer_list<rtvsd_extent> extents) {
    CardPtr card = make_card_sized(sectors, extents.size());
    for (const rtvsd_extent& e : extents) rtvsd_extents(card.get())[card->extent_count++] = e;
    return card;
}
}  // namespace
