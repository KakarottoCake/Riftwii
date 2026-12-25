// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netplaylist.hpp"

#include <string_view>

namespace riftwii::wii {

std::uint32_t NetPackMemoryPrint(const std::vector<MemoryPatch>& memory, std::uint32_t hash) {
    for (const MemoryPatch& patch : memory) {
        hash = net_pack_hash_word(static_cast<std::uint32_t>(patch.offset >> 32), hash);
        hash = net_pack_hash_word(static_cast<std::uint32_t>(patch.offset), hash);
        hash = net_pack_hash_word(static_cast<std::uint32_t>(patch.value.size()), hash);
        hash = net_pack_hash(patch.value.data(), patch.value.size(), hash);
        hash = net_pack_hash(patch.original.data(), patch.original.size(), hash);
        hash = net_pack_hash_word((patch.ocarina ? 1u : 0u) | (patch.search ? 2u : 0u), hash);
    }
    return hash;
}

NetPackList LaunchNetPacks(NetPackList packs, std::uint32_t files, const LaunchExtras& extras) {
    const bool any_pack = !packs.entries.empty();
    // "rex_, Project+" (codebuilds.cpp's names, for the log).
    const std::string_view names = extras.code_builds;
    for (std::size_t start = 0; start < names.size();) {
        std::size_t end = names.find(", ", start);
        if (end == std::string_view::npos) end = names.size();
        if (end > start) net_pack_add(packs, NetPackKind::CodeBuild, names.substr(start, end - start), 0);
        start = end + 2;
    }
    const bool code_config = extras.code_hooktype != 0 || extras.code_list_start != 0 || extras.code_list_end != 0;
    if (!extras.cheat_gct.empty() || !extras.pokes.empty() || code_config) {
        // The builds' codes and the cheats, how they run (hook type and
        // code-list bounds), then the words the builds write before the game starts.
        std::uint32_t codes = net_pack_hash(extras.cheat_gct.data(), extras.cheat_gct.size());
        codes = net_pack_hash_word(static_cast<std::uint32_t>(extras.code_hooktype), codes);
        codes = net_pack_hash_word(extras.code_list_start, codes);
        codes = net_pack_hash_word(extras.code_list_end, codes);
        for (const GamePoke& poke : extras.pokes) {
            codes = net_pack_hash_word(poke.address, codes);
            codes = net_pack_hash_word(poke.value, codes);
            codes = net_pack_hash_word(poke.conditional ? 1u : 0u, codes);
            codes = net_pack_hash_word(poke.check_address, codes);
            codes = net_pack_hash_word(poke.check_value, codes);
        }
        net_pack_add(packs, NetPackKind::Codes, "", codes);
    }
    if (any_pack) net_pack_add(packs, NetPackKind::Files, "", files);
    return packs;
}

}  // namespace riftwii::wii
