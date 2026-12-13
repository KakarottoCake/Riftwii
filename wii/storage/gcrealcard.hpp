// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <vector>

namespace riftwii::wii {

// Called before the menu's heap spills into MEM2. The shared CARD workarea
// also supplies the bounce buffer for raw EXI DMA; both must be in MEM1.
void InitGcRealCards();

// Whether something answers in the slot's memory card port (0: A, 1: B),
// without mounting it: for saying which slots hold a card. False on a Wii
// U and while a card session is open.
bool GcRealSlotHasCard(int slot);

// Whether a memory card itself answers in the slot, not just any device
// (a USB Gecko there is not one). Same limits as GcRealSlotHasCard.
bool GcRealSlotHasMemoryCard(int slot);

// One read-only session. Removal is sticky until the next Open, even when
// another card is inserted while the player reads a confirmation popup.
class GcRealCard {
public:
    GcRealCard() = default;
    ~GcRealCard();
    GcRealCard(const GcRealCard&) = delete;
    GcRealCard& operator=(const GcRealCard&) = delete;

    // Called after each 512-byte read with the bytes read so far and the
    // total, so a long read (a 16 MB card is 32,768 of them) can show how
    // far it is. It runs on the reading thread; keep it cheap.
    // A plain function and its context, not a std::function: the DOL has
    // little room to spare.
    using Progress = void (*)(unsigned done, unsigned total, void* context);
    void SetProgress(Progress progress, void* context) {
        progress_ = progress;
        progress_context_ = context;
    }

    int Open(int slot);
    void Close();
    int Read(std::vector<std::uint8_t>& raw);
    int ReadSystem(std::vector<std::uint8_t>& system);
    bool Unchanged(const std::vector<std::uint8_t>& raw);
    unsigned Bytes() const { return bytes_; }

private:
    int ReadBlocks(unsigned bytes, std::vector<std::uint8_t>& out);
    int slot_ = -1;
    unsigned bytes_ = 0;
    unsigned latency_ = 0;
    Progress progress_ = nullptr;
    void* progress_context_ = nullptr;
};

}  // namespace riftwii::wii
