// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

// gameconfig.txt: the per-game code handler settings Gecko OS introduced
// and the USB loaders read (USB Loader GX, WiiFlow, Configurable USB
// Loader). Mods built from Gecko codes (Project+ builds, for instance)
// ship one beside their codes:
//
//   RSBE01:                        a game ID (or its first letters), then ':'
//   codeliststart = 80566528       where the code list goes (hex)
//   codelistend = 80597800         and where its room ends
//   hooktype = 7                   what runs the code handler (below)
//   poke(800042B8, 60000000)       a word written before the game starts
//   pokeifequal(803E9930, 4BFECA1D, 803E9930, 60000000)
//                                  written only where the first word holds
//                                  the second (so one file fits every revision)
//
// Lines until the next ID belong to that ID; '#' starts a comment. Hook
// types: 1 the video retrace (RiftWii's own choice), 7 the audio frame
// (AXNextFrame); Gecko OS's others (2-6) are not supported.
namespace riftwii {

struct GamePoke {
    std::uint32_t address = 0;
    std::uint32_t value = 0;
    bool conditional = false;  // pokeifequal
    std::uint32_t check_address = 0;
    std::uint32_t check_value = 0;
};

struct GameConfig {
    bool found = false;               // a section for the game was there
    std::uint32_t codelist_start = 0; // 0: not set
    std::uint32_t codelist_end = 0;
    int hooktype = 0;                 // 0: not set
    std::vector<GamePoke> pokes;
    std::vector<std::string> ignored; // lines of the game's sections not understood
};

// The settings for `game_id` in `text`. Several sections may match (by
// prefix): their lines add up in file order, later values winning.
GameConfig parse_gameconfig(const std::string& text, const std::string& game_id);

// Where install_cheats lets a poke write, and where a pokeifequal may look:
// whole words, from `lowest` to `highest` (a word's first byte) and
// `check_highest`.
struct PokeLimits {
    std::uint32_t lowest = 0;
    std::uint32_t highest = 0;
    std::uint32_t check_highest = 0;
};
// Whether install_cheats writes `p` at all (its address in the limits), and
// whether a pokeifequal's check address is one it reads (else it is skipped).
bool poke_target_ok(const GamePoke& p, const PokeLimits& limits);
bool poke_check_ok(const GamePoke& p, const PokeLimits& limits);

// Applies to a code list (`bytes` long, as written at `list_start`) the
// pokes that land in it, in place, as install_cheats leaves it before the
// codes' first run (the pokes it skips, skipped). A pokeifequal into the
// list can't be judged before then (what it checks is only there at
// install): false, with the list left as it was. With `list` null nothing
// is written, and `lands` only tells whether a poke would change it, so the
// caller copies the list only when one does.
bool poke_code_list(std::uint8_t* list, std::size_t bytes, std::uint32_t list_start,
                    const std::vector<GamePoke>& pokes, const PokeLimits& limits, bool* lands = nullptr);

}  // namespace riftwii
