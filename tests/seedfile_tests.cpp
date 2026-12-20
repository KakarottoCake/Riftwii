// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/seedfile.hpp"

#include <cstring>
#include <map>
#include <set>
#include <string>
#include <iostream>

using namespace riftwii::seedfile;

namespace {

int failures = 0;
#define EXPECT(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

// A card with named files, and failures to order: a write that fails (and
// leaves half a file), and renames that fail by number.
class FakeCard final : public Store {
public:
    std::map<std::string, std::string> files;
    bool fail_write = false;
    std::set<int> fail_rename;  // 1-based
    bool fail_remove_seed = false;
    bool refuse_rename_over = true;  // FAT: rename onto an existing file fails
    int renames = 0;

    bool exists(const char* path) override { return files.count(path) != 0; }
    bool write(const char* path, const std::uint8_t* data, std::size_t size) override {
        if (fail_write) {
            files[path] = "partial";
            return false;
        }
        files[path].assign(reinterpret_cast<const char*>(data), size);
        return true;
    }
    bool rename(const char* from, const char* to) override {
        ++renames;
        if (fail_rename.count(renames) || !files.count(from)) return false;
        if (refuse_rename_over && files.count(to)) return false;
        files[to] = files[from];
        files.erase(from);
        return true;
    }
    bool remove(const char* path) override {
        if (fail_remove_seed && std::string(path) == "seed") return false;
        return files.erase(path) != 0;
    }
    bool whole() const {
        for (const char* name : {"seed", "tmp"}) {
            const auto found = files.find(name);
            if (found != files.end() && (found->second == "old" || found->second == "new")) return true;
        }
        return false;
    }
};

bool replace_seed(FakeCard& card, bool recovered = false) {
    static const std::uint8_t data[] = {'n', 'e', 'w'};
    return replace(card, "seed", "tmp", data, sizeof(data), recovered);
}

// A refresh that keeps its state between calls, as entropy.cpp does.
bool refresh(FakeCard& card, StartState& state) {
    const std::uint8_t data[] = {'n', 'e', 'w'};
    return replace(card, "seed", "tmp", data, sizeof(data), state);
}

void replacement() {
    // No failures: the new seed is in place, no temp left.
    {
        FakeCard card;
        card.files["seed"] = "old";
        EXPECT(replace_seed(card) && card.files["seed"] == "new" && !card.files.count("tmp"));
    }
    // The write fails: the old seed stays, the partial temp goes.
    {
        FakeCard card;
        card.files["seed"] = "old";
        card.fail_write = true;
        EXPECT(!replace_seed(card) && card.files["seed"] == "old" && !card.files.count("tmp") && card.whole());
    }
    // The first rename fails: the old seed is removed and the second
    // rename puts the new one in.
    {
        FakeCard card;
        card.files["seed"] = "old";
        card.refuse_rename_over = false;
        card.fail_rename = {1};
        EXPECT(replace_seed(card) && card.whole() && card.files["seed"] == "new");
    }
    // The first rename is refused (FAT) and the removal of the old seed
    // fails: the old seed stays.
    {
        FakeCard card;
        card.files["seed"] = "old";
        card.fail_remove_seed = true;
        EXPECT(!replace_seed(card) && card.files["seed"] == "old" && card.whole());
    }
    // The first rename is refused and the second fails after the old seed
    // was removed: the complete temp stays, it is the only seed.
    {
        FakeCard card;
        card.files["seed"] = "old";
        card.fail_rename = {2};
        EXPECT(!replace_seed(card) && !card.files.count("seed") && card.files["tmp"] == "new" && card.whole());
    }
    // Start-up recovered from the temp (no seed file): the refresh promotes
    // it first, then replaces it.
    {
        FakeCard card;
        card.files["tmp"] = "old";
        EXPECT(replace_seed(card, true) && card.files["seed"] == "new" && !card.files.count("tmp"));
    }
    // ... and when the promotion fails, nothing is written over the temp.
    {
        FakeCard card;
        card.files["tmp"] = "old";
        card.fail_rename = {1};
        card.fail_write = true;
        EXPECT(!replace_seed(card, true) && card.files["tmp"] == "old" && !card.files.count("seed") && card.whole());
    }
    // After the promotion, a failed write leaves the promoted seed whole.
    {
        FakeCard card;
        card.files["tmp"] = "old";
        card.fail_write = true;
        EXPECT(!replace_seed(card, true) && card.files["seed"] == "old" && card.whole());
    }
    // An invalid seed file with a whole temp recovered at start: the temp
    // is promoted over it, so a failed write cannot lose the only seed.
    {
        FakeCard card;
        card.files["seed"] = "bad";
        card.files["tmp"] = "old";
        card.fail_write = true;
        EXPECT(!replace_seed(card, true) && card.files["seed"] == "old" && card.whole());
    }
    // ... and when the invalid file cannot be removed, the temp stays whole.
    {
        FakeCard card;
        card.files["seed"] = "bad";
        card.files["tmp"] = "old";
        card.fail_remove_seed = true;
        card.fail_write = true;
        EXPECT(!replace_seed(card, true) && card.files["tmp"] == "old" && card.whole());
    }
    // A promoted temp whose refresh then fails to write is the seed file
    // from then on: the next refresh keeps it and replaces it normally
    // (CodeRabbit: the stale state removed it and promoted a missing temp).
    {
        FakeCard card;
        card.files["seed"] = "bad";
        card.files["tmp"] = "old";
        StartState state;
        state.primary = Primary::Invalid;
        state.temp_valid = true;
        card.fail_write = true;
        EXPECT(!refresh(card, state) && card.files["seed"] == "old" && card.whole());
        EXPECT(state.primary == Primary::Valid && !state.temp_valid);
        card.fail_write = false;
        EXPECT(refresh(card, state) && card.files["seed"] == "new" && !card.files.count("tmp"));
    }
    // A temp left as the only seed after a failed rename is promoted at
    // the next refresh, and a failed write there keeps it.
    {
        FakeCard card;
        card.files["seed"] = "old";
        StartState state;
        card.fail_rename = {1, 2};
        EXPECT(!refresh(card, state) && !card.files.count("seed") && card.files["tmp"] == "new");
        EXPECT(state.recovered());
        card.fail_rename.clear();
        card.fail_write = true;
        EXPECT(!refresh(card, state) && card.files["seed"] == "new" && card.whole());
        card.fail_write = false;
        EXPECT(refresh(card, state) && card.files["seed"] == "new" && !card.files.count("tmp"));
    }
    // The start's states: recovery needs a whole temp and no whole seed
    // file; a seed file that could not be read is not replaced by an
    // unmarked seed, but is by a marked one.
    {
        StartState state;
        EXPECT(!state.recovered());
        state.temp_valid = true;
        EXPECT(!state.recovered());  // the seed file is whole
        for (const Primary primary : {Primary::Missing, Primary::Invalid, Primary::Unreadable}) {
            state.primary = primary;
            EXPECT(state.recovered());
        }
        state.primary = Primary::Unreadable;
        EXPECT(!refresh_allowed(state, false) && refresh_allowed(state, true));
        for (const Primary primary : {Primary::Missing, Primary::Invalid, Primary::Valid}) {
            state.primary = primary;
            EXPECT(refresh_allowed(state, false) && refresh_allowed(state, true));
        }
    }
    // A temp file that could not be read (not one that is absent) while the
    // seed file is no whole seed may be the only marked seed: an unmarked
    // seed is not written over it, a marked one may be; with a whole seed
    // file it is only scratch.
    {
        StartState state;
        state.temp_unreadable = true;
        for (const Primary primary : {Primary::Missing, Primary::Invalid, Primary::Unreadable}) {
            state.primary = primary;
            EXPECT(!refresh_allowed(state, false) && refresh_allowed(state, true));
        }
        state.primary = Primary::Valid;
        EXPECT(refresh_allowed(state, false) && refresh_allowed(state, true));
        // Absent or invalid (read fine, not a seed): scratch space, as before.
        state = StartState{};
        state.primary = Primary::Missing;
        EXPECT(refresh_allowed(state, false));
        // A refresh that went through leaves no unreadable temp behind.
        FakeCard card;
        card.files["seed"] = "old";
        state.primary = Primary::Valid;
        state.temp_unreadable = true;
        EXPECT(refresh(card, state) && !state.temp_unreadable);
    }
    // Neither file (a first start): a failed write leaves nothing to lose.
    {
        FakeCard card;
        card.fail_write = true;
        EXPECT(!replace_seed(card) && card.files.empty());
    }
}

}  // namespace

int main() {
    replacement();
    std::uint8_t seed[kSeedBytes];
    for (std::size_t i = 0; i < kSeedBytes; ++i) seed[i] = static_cast<std::uint8_t>(i + 1);
    std::uint8_t file[kMaxFileBytes + 1];
    std::uint8_t back[kSeedBytes];
    bool qualifying = true;

    // A file made from material anyone could guess carries no mark and does
    // not count, however many starts have passed.
    std::size_t size = encode(seed, false, file);
    EXPECT(size == kSeedBytes);
    EXPECT(decode(file, size, back, qualifying) && !qualifying && std::memcmp(back, seed, kSeedBytes) == 0);

    // One made from a real source does.
    size = encode(seed, true, file);
    EXPECT(size == kMaxFileBytes);
    EXPECT(decode(file, size, back, qualifying) && qualifying && std::memcmp(back, seed, kSeedBytes) == 0);

    // An old file (the seed alone) is a seed that doesn't count.
    EXPECT(decode(seed, kSeedBytes, back, qualifying) && !qualifying);

    // A wrong mark, a mark that is cut short and a short file.
    size = encode(seed, true, file);
    file[kSeedBytes] ^= 1;
    EXPECT(decode(file, size, back, qualifying) && !qualifying);
    file[kSeedBytes] ^= 1;
    EXPECT(decode(file, size - 1, back, qualifying) && !qualifying);
    EXPECT(!decode(file, kSeedBytes - 1, back, qualifying) && !qualifying);
    EXPECT(!decode(file, 0, back, qualifying));

    // Writing from a non-qualifying pool never produces a qualifying file,
    // so a first start with nothing readable stays unseeded on the next.
    std::uint8_t first[kMaxFileBytes];
    const std::size_t first_size = encode(seed, false, first);
    EXPECT(decode(first, first_size, back, qualifying) && !qualifying);

    if (failures) std::cerr << failures << " seedfile checks failed\n";
    return failures ? 1 : 0;
}
