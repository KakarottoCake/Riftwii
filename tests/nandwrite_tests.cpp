// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A file put in the Wii's memory for the title that owns it
// (riftwii/nandwrite.hpp), against a made-up file system. Its rules on
// owners and renames, and its error numbers, are Dolphin's reading of IOS,
// not a Wii's answers; who may open or rename a file is not modelled.
// It refuses a new owner for a file that has something in it, so the copies
// that must succeed here fail if the owner is ever given after the writing.
#include <algorithm>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "riftwii/nandwrite.hpp"

using namespace riftwii;

namespace {

int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::cerr << "Line " << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

constexpr std::int32_t kInvalid = -101, kRefused = -102, kExists = -105, kNotFound = -106, kNotEmpty = -115;
constexpr std::uint32_t kGame = 0x1005, kLoader = 0x1001;
const std::string kTemp = "/tmp/riftwii/banner.bin";
const std::string kFinal = "/title/00010000/54455354/data/banner.bin";

class FakeNand final : public NandFiles {
public:
    struct File {
        std::string bytes;
        NandAttributes attributes;
    };
    std::map<std::string, File> files;
    std::uint32_t user = 0;  // who RiftWii is
    std::uint16_t group = 0;
    std::vector<std::string> calls;
    std::string fail;  // this call answers `fail_with`
    std::int32_t fail_with = -104;
    unsigned fail_on = 0;     // only this one of its calls (from 1); 0: every one
    std::size_t most_read = std::string::npos;  // a read gives at most this
    bool damage = false;     // a write that says it went well, and did not
    bool cut_short = false;  // the last byte written is lost

    std::int32_t create_file(const std::string& path, const NandAttributes& attributes) override {
        if (failing("create")) return fail_with;
        if (files.count(path)) return kExists;
        files[path].attributes = attributes;
        files[path].attributes.owner = user;
        files[path].attributes.group = group;
        return 0;
    }
    std::int32_t get_attributes(const std::string& path, NandAttributes& attributes) override {
        if (failing("get")) return fail_with;
        if (!files.count(path)) return kNotFound;
        attributes = files[path].attributes;
        return 0;
    }
    std::int32_t set_attributes(const std::string& path, const NandAttributes& attributes) override {
        if (failing("set")) return fail_with;
        const auto found = files.find(path);
        if (found == files.end()) return kNotFound;
        const std::uint32_t owner = found->second.attributes.owner;
        if (user != 0 && (user != owner || attributes.owner != owner)) return kRefused;
        if (attributes.owner != owner && !found->second.bytes.empty()) return kNotEmpty;
        found->second.attributes = attributes;
        return 0;
    }
    std::int32_t open(const std::string& path, bool for_writing) override {
        if (failing(for_writing ? "open to write" : "open to read")) return fail_with;
        if (!files.count(path)) return kNotFound;
        open_path_ = path;
        at_ = 0;
        return 1;
    }
    std::int32_t read(std::int32_t, void* data, std::uint32_t bytes) override {
        if (failing("read")) return fail_with;
        const std::string& from = files[open_path_].bytes;
        const std::size_t take = std::min({static_cast<std::size_t>(bytes), from.size() - at_, most_read});
        std::memcpy(data, from.data() + at_, take);
        at_ += take;
        return static_cast<std::int32_t>(take);
    }
    std::int32_t write(std::int32_t, const void* data, std::uint32_t bytes) override {
        if (failing("write")) return fail_with;
        std::string& to = files[open_path_].bytes;
        to.append(static_cast<const char*>(data), bytes);
        if (damage) to.back() ^= 1;
        if (cut_short) to.pop_back();
        return static_cast<std::int32_t>(bytes);
    }
    std::int32_t close(std::int32_t) override {
        const bool failed = failing("close");
        CHECK(!open_path_.empty());
        open_path_.clear();
        return failed ? fail_with : 0;
    }
    std::int32_t remove(const std::string& path) override {
        if (failing("remove")) return fail_with;
        return files.erase(path) ? 0 : kNotFound;
    }
    std::int32_t rename(const std::string& from, const std::string& to) override {
        if (failing("rename")) return fail_with;
        if (!files.count(from)) return kNotFound;
        if (from.substr(from.rfind('/')) != to.substr(to.rfind('/'))) return kInvalid;
        files[to] = files[from];
        files.erase(from);
        return 0;
    }
    bool called(const std::string& call) const { return std::count(calls.begin(), calls.end(), call) != 0; }
    bool all_closed() const { return open_path_.empty(); }

private:
    bool failing(const std::string& call) {
        calls.push_back(call);
        return call == fail && (fail_on == 0 || std::count(calls.begin(), calls.end(), call) == fail_on);
    }
    std::string open_path_;
    std::size_t at_ = 0;
};

struct Source {
    std::string bytes;
    std::size_t at = 0;
    std::size_t stop_at = std::string::npos;  // the card is pulled out here
};

bool read_source(void* context, void* data, std::uint32_t bytes) {
    Source& source = *static_cast<Source*>(context);
    if (source.at + bytes > std::min(source.bytes.size(), source.stop_at)) return false;
    std::memcpy(data, source.bytes.data() + source.at, bytes);
    source.at += bytes;
    return true;
}

NandAttributes game_attributes() {
    NandAttributes attributes;
    attributes.owner = kGame;
    attributes.group = 0x3031;
    attributes.group_perm = 0;
    return attributes;
}

FakeNand with_old_file() {
    FakeNand nand;
    nand.files[kFinal] = {"old save", game_attributes()};
    return nand;
}

bool g_changed = false;

bool copy(FakeNand& nand, Source source, std::string& error) {
    std::uint8_t buffer[1024];
    NandFileWrite file;
    file.temporary = kTemp;
    file.destination = kFinal;
    file.wanted = game_attributes();
    file.size = source.bytes.size();
    file.read_source = read_source;
    file.source = &source;
    file.buffer = buffer;
    file.buffer_bytes = sizeof(buffer);
    error.clear();
    g_changed = false;
    return write_nand_file(nand, file, g_changed, error);
}

const std::string kNew(2500, 'n');

void owner_given_while_empty() {
    std::string error;
    FakeNand nand = with_old_file();
    CHECK(copy(nand, {kNew}, error) && error.empty());
    CHECK(nand.files.size() == 1 && nand.files[kFinal].bytes == kNew);
    CHECK(nand.files[kFinal].attributes == game_attributes());
    const auto set = std::find(nand.calls.begin(), nand.calls.end(), "set");
    const auto write = std::find(nand.calls.begin(), nand.calls.end(), "write");
    CHECK(set != nand.calls.end() && set < write);

    // No file there before, and an empty one.
    FakeNand none;
    CHECK(copy(none, {kNew}, error) && none.files[kFinal].bytes == kNew);
    CHECK(copy(none, {""}, error) && none.files[kFinal].bytes.empty());
    CHECK(none.files[kFinal].attributes == game_attributes());
}

void owner_trial() {
    const std::string path = "/tmp/riftwii/rwowner.tmp";
    NandOwnerTrial trial;
    std::string error;
    FakeNand nand = with_old_file();
    CHECK(try_nand_owner(nand, path, game_attributes(), trial, error) && error.empty());
    CHECK(describe_nand_owner_trial(trial) == "a new file of RiftWii's has owner 0x00000000 group 0x0000; "
                                              "giving it to owner 0x00001005 group 0x3031: allowed (0)");
    CHECK(nand.files.size() == 1 && !nand.called("write") && !nand.called("rename"));

    nand.user = kLoader;
    nand.group = 0x4842;
    CHECK(!try_nand_owner(nand, path, game_attributes(), trial, error));
    CHECK(trial.asked && trial.result == kRefused);
    CHECK(error == "the Wii does not let RiftWii give files to the title they belong to (ISFS_SetAttr error -102): "
                   "a new file of RiftWii's has owner 0x00001001 group 0x4842; giving it to owner 0x00001005 group 0x3031: "
                   "refused (-102)");
    CHECK(nand.files.size() == 1);

    nand.user = kGame;
    nand.group = 0x3031;
    CHECK(try_nand_owner(nand, path, game_attributes(), trial, error) && !trial.asked);
    CHECK(describe_nand_owner_trial(trial).find("not needed (0)") != std::string::npos);

    for (const char* call : {"create", "get", "remove"}) {
        nand = with_old_file();
        nand.fail = call;
        error.clear();
        CHECK(!try_nand_owner(nand, path, game_attributes(), trial, error));
        CHECK(error.find("the test file " + path) != std::string::npos && error.find("error -104)") != std::string::npos);
        CHECK(nand.files[kFinal].bytes == "old save");
    }
}

void exact_and_short_reads() {
    // Whole buffers and nothing over.
    std::string error;
    FakeNand nand = with_old_file();
    const std::string exact(2 * 1024, 'e');
    CHECK(copy(nand, {exact}, error) && nand.files[kFinal].bytes == exact && g_changed);
    CHECK(std::count(nand.calls.begin(), nand.calls.end(), "write") == 2);
    // A read that gives less than asked for in the middle is not the end.
    nand = with_old_file();
    nand.most_read = 700;
    CHECK(copy(nand, {kNew}, error) && nand.files[kFinal].bytes == kNew);
    // Only the close after the check fails: not put in place.
    nand = with_old_file();
    nand.fail = "close";
    nand.fail_on = 2;
    CHECK(!copy(nand, {kNew}, error) && !g_changed);
    CHECK(error.find("could not be closed after checking it (ISFS_Close error -104)") != std::string::npos);
    CHECK(nand.files.size() == 1 && nand.files[kFinal].bytes == "old save");
}

void nothing_to_set() {
    // RiftWii's own files are right as they are created.
    std::string error;
    FakeNand nand = with_old_file();
    nand.user = kGame;
    nand.group = 0x3031;
    CHECK(copy(nand, {kNew}, error) && nand.files[kFinal].bytes == kNew);
    CHECK(!nand.called("set"));
}

void owner_refused() {
    std::string error;
    FakeNand nand = with_old_file();
    nand.user = kLoader;
    CHECK(!copy(nand, {kNew}, error));
    CHECK(error == "the Wii did not let RiftWii give the new file for " + kFinal +
                       " to the title it belongs to (ISFS_SetAttr error -102); nothing was written to that file");
    CHECK(!nand.called("open to write") && !nand.called("write") && !nand.called("rename"));
    CHECK(nand.files.size() == 1 && nand.files[kFinal].bytes == "old save");

    // The owner is right and only the group is not: another reason.
    nand.user = kGame;
    nand.fail = "set";
    CHECK(!copy(nand, {kNew}, error));
    CHECK(error.find("the group and permissions of") == 0 && error.find("(ISFS_SetAttr error -104)") != std::string::npos);
}

void each_step_is_named() {
    const struct {
        const char* call;
        const char* says;
    } steps[] = {
        {"create", "could not be created (ISFS_CreateFile error -104)"},
        {"get", "could not be read (ISFS_GetAttr error -104)"},
        {"set", "to the title it belongs to (ISFS_SetAttr error -104)"},
        {"open to write", "could not be opened to write it (ISFS_Open error -104)"},
        {"write", "could not be written at byte 0 (ISFS_Write error -104)"},
        {"close", "could not be closed after writing it (ISFS_Close error -104)"},
        {"open to read", "could not be opened to check it (ISFS_Open error -104)"},
        {"read", "could not be read back at byte 0 (ISFS_Read error -104)"},
        {"rename", "could not be moved into place (ISFS_Rename error -104)"},
    };
    std::string error;
    for (const auto& step : steps) {
        FakeNand nand = with_old_file();
        nand.fail = step.call;
        CHECK(!copy(nand, {kNew}, error));
        if (error.find(step.says) == std::string::npos) {
            std::cerr << step.call << ": " << error << "\n";
            ++failures;
        }
        CHECK(error.find(kFinal) != std::string::npos);
        CHECK(g_changed == (step.call == std::string("rename")));
        CHECK(nand.files.size() == 1 && nand.files[kFinal].bytes == "old save" && nand.all_closed());
    }

    FakeNand nand = with_old_file();
    nand.fail = "write";
    nand.fail_with = 100;
    CHECK(!copy(nand, {kNew}, error) && error.find("at byte 0 (ISFS_Write took 100 of 1024 bytes)") != std::string::npos);

    nand = with_old_file();
    nand.damage = true;
    CHECK(!copy(nand, {kNew}, error) && error.find("does not read back as it was written") != std::string::npos);
    CHECK(nand.files.size() == 1 && nand.files[kFinal].bytes == "old save");

    nand = with_old_file();
    nand.cut_short = true;
    CHECK(!copy(nand, {kNew}, error) && error.find("wrong size (2497 bytes, not 2500)") != std::string::npos);

    nand = with_old_file();
    CHECK(!copy(nand, {kNew, 0, 2000}, error) && error.find("could not be read at byte 1024") != std::string::npos);
    CHECK(nand.files.size() == 1 && nand.files[kFinal].bytes == "old save" && nand.all_closed());

    // The file left behind is named too.
    nand = with_old_file();
    nand.user = kLoader;
    nand.fail = "remove";
    CHECK(!copy(nand, {kNew}, error));
    CHECK(error.find("; the unfinished " + kTemp + " could not be removed (ISFS_Delete error -104)") != std::string::npos);
    CHECK(nand.files[kTemp].bytes.empty());
}

}  // namespace

int main() {
    owner_given_while_empty();
    owner_trial();
    exact_and_short_reads();
    nothing_to_set();
    owner_refused();
    each_step_is_named();
    return failures ? 1 : 0;
}
