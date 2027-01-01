// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/seedfile.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <iostream>

using namespace riftwii::seedfile;

namespace {

int failures = 0;
#define EXPECT(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

// A card with named files (their bytes), and failures to order: files that
// read back with an error, a write that fails (and leaves half a file), a
// write that lands different bytes, renames that fail by number.
class FakeCard final : public Store {
public:
    std::map<std::string, std::string> files;
    std::set<std::string> unreadable;
    std::set<std::string> bad_after_write;  // a file that reads with an error once it is written
    std::set<int> fail_rename;  // 1-based
    std::set<std::string> fail_remove;
    bool fail_write = false;
    bool corrupt_write = false;
    bool refuse_rename_over = true;  // FAT: rename onto an existing file fails
    int renames = 0;

    ReadResult read(const char* path, std::uint8_t* out, std::size_t capacity, std::size_t& got) override {
        got = 0;
        if (unreadable.count(path)) return ReadResult::Error;
        const auto found = files.find(path);
        if (found == files.end()) return ReadResult::Absent;
        got = std::min(capacity, found->second.size());
        std::memcpy(out, found->second.data(), got);
        return ReadResult::Ok;
    }
    bool write(const char* path, const std::uint8_t* data, std::size_t size) override {
        if (fail_write) {
            files[path] = "partial";
            return false;
        }
        unreadable.erase(path);  // a file made anew reads again
        if (bad_after_write.count(path)) unreadable.insert(path);
        files[path].assign(reinterpret_cast<const char*>(data), size);
        if (corrupt_write) files[path][0] ^= 1;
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
        if (fail_remove.count(path)) return false;
        unreadable.erase(path);
        return files.erase(path) != 0;
    }
};

const Paths kPaths = {"seed", "tmp", "new", "alt"};

std::string file_of(std::uint8_t first, bool marked) {
    std::uint8_t seed[kSeedBytes];
    std::memset(seed, first, sizeof(seed));
    std::uint8_t bytes[kMaxFileBytes];
    const std::size_t count = encode(seed, marked, bytes);
    return std::string(reinterpret_cast<const char*>(bytes), count);
}
const std::string kOldPlain = file_of(1, false);
const std::string kOldMarked = file_of(2, true);
const std::string kNewPlain = file_of(3, false);
const std::string kNewMarked = file_of(4, true);

Refresh run(FakeCard& card, const std::string& data) {
    return refresh(card, kPaths, reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
}

// What start-up takes: the first byte of the seed, and whether it counts.
int started(FakeCard& card, bool& qualifying) {
    std::uint8_t seed[kSeedBytes];
    return load(card, kPaths, seed, qualifying) ? seed[0] : -1;
}

void replacement() {
    bool q = false;
    // No trouble: the new seed is in place, nothing left over.
    {
        FakeCard card;
        card.files["seed"] = kOldPlain;
        EXPECT(run(card, kNewPlain) == Refresh::Written && card.files["seed"] == kNewPlain && card.files.size() == 1);
        card.files["seed"] = kOldMarked;
        EXPECT(run(card, kNewMarked) == Refresh::Written && card.files["seed"] == kNewMarked && card.files.size() == 1);
    }
    // A first start: nothing there to lose.
    {
        FakeCard card;
        EXPECT(run(card, kNewPlain) == Refresh::Written && card.files["seed"] == kNewPlain);
    }
    // A failed staging write (or one that reads back wrong) leaves both
    // originals as they were, and no partial staging file.
    for (const bool corrupt : {false, true}) {
        FakeCard card;
        card.files["seed"] = kOldMarked;
        card.files["tmp"] = kOldPlain;
        card.fail_write = !corrupt;
        card.corrupt_write = corrupt;
        EXPECT(run(card, kNewMarked) == Refresh::Failed);
        EXPECT(card.files["seed"] == kOldMarked && card.files["tmp"] == kOldPlain && !card.files.count("new"));
    }
    // A complete unmarked seed file with a marked temp beside it: start
    // takes the marked one, and an unmarked refresh neither overwrites
    // nor removes it (it is promoted, and kept).
    {
        FakeCard card;
        card.files["seed"] = kOldPlain;
        card.files["tmp"] = kOldMarked;
        EXPECT(started(card, q) == 2 && q);
        EXPECT(run(card, kNewPlain) == Refresh::Kept);
        EXPECT(card.files["seed"] == kOldMarked && !card.files.count("new"));
        EXPECT(started(card, q) == 2 && q);
    }
    // ... the same when the seed file is gone, or is not a seed.
    for (const char* bad : {"", "short"}) {
        FakeCard card;
        if (*bad) card.files["seed"] = bad;
        card.files["tmp"] = kOldMarked;
        EXPECT(started(card, q) == 2 && q);
        EXPECT(run(card, kNewPlain) == Refresh::Kept && card.files["seed"] == kOldMarked);
    }
    // An unreadable temp (no seed file, or an unmarked one) is not
    // truncated by a marked refresh, nor by an unmarked one; the marked
    // seed is written and re-read first, and only then does the temp go.
    {
        FakeCard card;
        card.files["tmp"] = kOldMarked;
        card.unreadable.insert("tmp");
        EXPECT(run(card, kNewPlain) == Refresh::Kept && card.files["tmp"] == kOldMarked && !card.files.count("seed"));
        card.fail_write = true;
        EXPECT(run(card, kNewMarked) == Refresh::Failed);
        EXPECT(card.files["tmp"] == kOldMarked && !card.files.count("seed") && !card.files.count("new"));
        card.fail_write = false;
        EXPECT(run(card, kNewMarked) == Refresh::Written && card.files["seed"] == kNewMarked);
        EXPECT(card.files.size() == 1);  // the unreadable temp went after the marked seed was in place
    }
    {
        FakeCard card;
        card.files["seed"] = kOldPlain;
        card.files["tmp"] = kOldMarked;
        card.unreadable.insert("tmp");
        EXPECT(run(card, kNewPlain) == Refresh::Kept && card.files["tmp"] == kOldMarked && card.files["seed"] == kOldPlain);
    }
    // An unreadable or marked seed file is not replaced by an unmarked seed;
    // a marked one may, once written and re-read.
    for (const bool marked : {false, true}) {
        FakeCard card;
        card.files["seed"] = marked ? kOldMarked : kOldPlain;
        card.unreadable.insert("seed");
        EXPECT(run(card, kNewPlain) == Refresh::Kept && card.files["seed"] == (marked ? kOldMarked : kOldPlain));
        card.fail_write = true;
        EXPECT(run(card, kNewMarked) == Refresh::Failed && card.files["seed"] == (marked ? kOldMarked : kOldPlain));
        card.fail_write = false;
        card.unreadable.clear();
        EXPECT(run(card, kNewMarked) == Refresh::Written && card.files["seed"] == kNewMarked);
    }
    // A seed file that cannot be removed stays, and the staged one goes.
    {
        FakeCard card;
        card.files["seed"] = kOldMarked;
        card.fail_remove.insert("seed");
        EXPECT(run(card, kNewMarked) == Refresh::Failed && card.files["seed"] == kOldMarked && !card.files.count("new"));
    }
    // The seed file is removed and the final rename fails: the staged seed
    // stays whole, and start-up and the next refresh use it.
    {
        FakeCard card;
        card.files["seed"] = kOldPlain;
        card.fail_rename = {1};
        EXPECT(run(card, kNewMarked) == Refresh::Failed && !card.files.count("seed") && card.files["new"] == kNewMarked);
        EXPECT(started(card, q) == 4 && q);
        card.fail_rename.clear();
        EXPECT(run(card, kNewPlain) == Refresh::Kept && card.files["seed"] == kNewMarked);
    }
    // A plain temp stands in for a missing seed file; a stale staged marked
    // seed is promoted before a new one is written.
    {
        FakeCard card;
        card.files["tmp"] = kOldPlain;
        EXPECT(started(card, q) == 1 && !q);
        EXPECT(run(card, kNewPlain) == Refresh::Written && card.files["seed"] == kNewPlain && card.files.size() == 1);
        FakeCard staged;
        staged.files["new"] = kOldMarked;
        EXPECT(started(staged, q) == 2 && q);
        EXPECT(run(staged, kNewPlain) == Refresh::Kept && staged.files["seed"] == kOldMarked);
    }
    // An unreadable seed.new: an unmarked refresh is Kept (it would be
    // written beside a file that may be marked); a marked one writes, re-reads
    // and replaces it, so it does not block every refresh after it.
    {
        FakeCard card;
        card.files["seed"] = kOldPlain;
        card.files["new"] = kOldMarked;
        card.unreadable.insert("new");
        EXPECT(run(card, kNewPlain) == Refresh::Kept && card.files["seed"] == kOldPlain && card.files["new"] == kOldMarked);
        EXPECT(run(card, kNewMarked) == Refresh::Written && card.files["seed"] == kNewMarked);
        EXPECT(!card.files.count("new") && card.files.size() == 1);
        card.unreadable.clear();
        EXPECT(run(card, kNewPlain) == Refresh::Kept);  // the marked seed is kept, as it should be
    }
    // An unreadable seed.new that may hold the only marked seed is never
    // written into or removed while no whole marked seed exists: a marked
    // refresh stages to seed.alt, and seed.new survives a staging write that
    // fails and one whose re-read fails.
    for (const char* failure : {"write", "reread"}) {
        FakeCard card;
        card.files["seed"] = kOldPlain;
        card.files["new"] = kOldMarked;
        card.unreadable.insert("new");
        if (std::string(failure) == "write") card.fail_write = true; else card.bad_after_write.insert("alt");
        EXPECT(run(card, kNewMarked) == Refresh::Failed);
        EXPECT(card.files["new"] == kOldMarked && card.unreadable.count("new") && card.files["seed"] == kOldPlain);
        EXPECT(!card.files.count("alt"));
        // Seed file gone as well: the same.
        card.files.erase("seed");
        EXPECT(run(card, kNewMarked) == Refresh::Failed && card.files["new"] == kOldMarked && !card.files.count("seed"));
    }
    // ... and when it works, the marked seed comes in through seed.alt, and
    // only then is the unreadable seed.new removed.
    {
        FakeCard card;
        card.files["new"] = kOldMarked;
        card.unreadable.insert("new");
        EXPECT(run(card, kNewMarked) == Refresh::Written && card.files["seed"] == kNewMarked);
        EXPECT(!card.files.count("new") && !card.files.count("alt") && card.files.size() == 1);
    }
    // An unmarked refresh leaves seed.new and seed.alt alone.
    {
        FakeCard card;
        card.files["new"] = kOldMarked;
        card.unreadable.insert("new");
        EXPECT(run(card, kNewPlain) == Refresh::Kept && card.files["new"] == kOldMarked && !card.files.count("alt"));
    }
    // An unreadable seed.tmp or seed.new beside a whole marked seed file is
    // removed (the way out), and an unmarked refresh is then still Kept
    // for the marked one.
    for (const char* name : {"tmp", "new"}) {
        FakeCard card;
        card.files["seed"] = kOldMarked;
        card.files[name] = kOldPlain;
        card.unreadable.insert(name);
        EXPECT(run(card, kNewPlain) == Refresh::Kept && !card.files.count(name) && card.files["seed"] == kOldMarked);
    }
    // A marked temp is promoted over an unreadable seed file.
    {
        FakeCard card;
        card.files["seed"] = kOldPlain;
        card.unreadable.insert("seed");
        card.files["tmp"] = kOldMarked;
        EXPECT(run(card, kNewPlain) == Refresh::Kept);
        EXPECT(card.files["seed"] == kOldMarked && !card.files.count("tmp"));
        card.unreadable.clear();
        EXPECT(started(card, q) == 2 && q);
    }
    // ... but a plain temp is not promoted over an unreadable seed file.
    {
        FakeCard card;
        card.files["seed"] = kOldMarked;
        card.unreadable.insert("seed");
        card.files["tmp"] = kOldPlain;
        EXPECT(run(card, kNewPlain) == Refresh::Kept && card.files["seed"] == kOldMarked && card.files["tmp"] == kOldPlain);
    }
    // A rename that fails during the promotion: the temp stays whole and
    // marked, and start-up still takes it.
    {
        FakeCard card;
        card.files["seed"] = kOldPlain;
        card.files["tmp"] = kOldMarked;
        card.fail_rename = {1};
        card.refuse_rename_over = false;
        EXPECT(run(card, kNewMarked) == Refresh::Failed && card.files["tmp"] == kOldMarked && !card.files.count("new"));
        EXPECT(started(card, q) == 2 && q);
        card.fail_rename.clear();
        EXPECT(run(card, kNewMarked) == Refresh::Written && card.files["seed"] == kNewMarked && card.files.size() == 1);
    }
    // A seed file that reads with an error is replaced by a marked refresh
    // when the card lets a rename go over an existing file.
    {
        FakeCard card;
        card.refuse_rename_over = false;
        card.files["seed"] = kOldMarked;
        card.unreadable.insert("seed");
        EXPECT(run(card, kNewMarked) == Refresh::Written && card.files["seed"] == kNewMarked);
    }
    // Two refreshes in a row: neither stalls the next, with no leftovers.
    {
        FakeCard card;
        EXPECT(run(card, kNewPlain) == Refresh::Written && run(card, kNewPlain) == Refresh::Written);
        EXPECT(run(card, kNewMarked) == Refresh::Written && run(card, kOldMarked) == Refresh::Written);
        EXPECT(card.files["seed"] == kOldMarked && card.files.size() == 1);
        EXPECT(run(card, kNewPlain) == Refresh::Kept && run(card, kNewPlain) == Refresh::Kept);
        EXPECT(card.files["seed"] == kOldMarked && card.files.size() == 1);
    }
    // The best seed: marked before plain whichever file; the seed file first among equals.
    {
        FakeCard card;
        card.files["seed"] = kOldPlain;
        card.files["new"] = kNewPlain;
        EXPECT(started(card, q) == 1 && !q);
        card.files["new"] = kNewMarked;
        EXPECT(started(card, q) == 4 && q);
        EXPECT(started(card, q) == 4);
        card.files.clear();
        EXPECT(started(card, q) == -1 && !q);
    }
}

// A Kept result holds refreshes back for a minute, not for good.
void kept_pause() {
    KeptPause pause;
    EXPECT(pause.due(0));
    EXPECT(pause.note(Refresh::Kept, 5000));
    EXPECT(!pause.due(5000) && !pause.due(5000 + KeptPause::kMilliseconds - 1));
    EXPECT(pause.due(5000 + KeptPause::kMilliseconds));
    EXPECT(!pause.note(Refresh::Kept, 70000));  // said once
    EXPECT(!pause.due(70001));
    EXPECT(!pause.note(Refresh::Written, 140000) && pause.due(140000));
    EXPECT(pause.note(Refresh::Kept, 140001));  // a new spell is said again
    EXPECT(!pause.note(Refresh::Failed, 210000) && pause.due(210000));

    // Both staging files out of reach, then back: the marked refresh is
    // Kept, and the one after the pause renews the seed.
    FakeCard card;
    KeptPause again;
    card.files["seed"] = kOldPlain;
    card.unreadable = {"new", "alt"};
    EXPECT(again.note(run(card, kNewMarked), 1000));
    EXPECT(card.files["seed"] == kOldPlain);
    card.unreadable.clear();
    EXPECT(again.due(61000));
    EXPECT(run(card, kNewMarked) == Refresh::Written && card.files["seed"] == kNewMarked);
}

}  // namespace

int main() {
    replacement();
    kept_pause();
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
