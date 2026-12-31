// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Putting a file in the Wii's memory for the title that owns it, one step
// at a time, with every step's failure named (wii/storage/emunandmanage.cpp).
// The calls to IOS go through NandFiles, so the host tests run the same
// steps against a made-up file system. Its rules on owners and renames are
// Dolphin's reading of IOS, not a Wii's answers.
#include <cstddef>
#include <cstdint>
#include <string>

namespace riftwii {

// Who a file or folder belongs to, and who may read (1) and write (2) it.
struct NandAttributes {
    std::uint32_t owner = 0;
    std::uint16_t group = 0;
    std::uint8_t flags = 0;
    std::uint8_t owner_perm = 3;
    std::uint8_t group_perm = 3;
    std::uint8_t other_perm = 0;
};

inline bool operator==(const NandAttributes& a, const NandAttributes& b) {
    return a.owner == b.owner && a.group == b.group && a.flags == b.flags && a.owner_perm == b.owner_perm &&
           a.group_perm == b.group_perm && a.other_perm == b.other_perm;
}

// IOS's file calls. Each returns what IOS answers: negative is an error.
class NandFiles {
public:
    virtual std::int32_t create_file(const std::string& path, const NandAttributes& attributes) = 0;
    virtual std::int32_t get_attributes(const std::string& path, NandAttributes& attributes) = 0;
    virtual std::int32_t set_attributes(const std::string& path, const NandAttributes& attributes) = 0;
    virtual std::int32_t open(const std::string& path, bool for_writing) = 0;
    virtual std::int32_t read(std::int32_t file, void* data, std::uint32_t bytes) = 0;
    virtual std::int32_t write(std::int32_t file, const void* data, std::uint32_t bytes) = 0;
    virtual std::int32_t close(std::int32_t file) = 0;
    virtual std::int32_t remove(const std::string& path) = 0;
    virtual std::int32_t rename(const std::string& from, const std::string& to) = 0;

protected:
    ~NandFiles() = default;
};

// " (ISFS_Write error -102)": how an error names the call IOS refused.
std::string nand_call_error(const char* call, std::int32_t result);

// Gives `path` the attributes in `wanted`, or does nothing when `current`
// is the same already. `what` names it in `error`. By IOS's rules, as
// Dolphin follows them, only user 0 may change an owner (else error -102),
// and a file's owner changes only while the file is empty (else -115).
bool set_nand_attributes(NandFiles& nand, const std::string& path, const std::string& what,
                         const NandAttributes& current, const NandAttributes& wanted, std::string& error);

// What came of giving a new, empty file away (try_nand_owner).
struct NandOwnerTrial {
    NandAttributes created;  // as IOS made it: its owner and group are RiftWii's own
    NandAttributes wanted;
    bool asked = false;      // false: created as wanted, nothing to ask
    std::int32_t result = 0;  // ISFS_SetAttr's answer
};

// Whether IOS lets RiftWii give a new file the attributes in `wanted`, tried
// on an empty file at `temporary` (a path nothing is at), which is removed
// again. False when any step was refused, named in `error`; `trial` is
// whole once `asked` or true is returned.
bool try_nand_owner(NandFiles& nand, const std::string& temporary, const NandAttributes& wanted, NandOwnerTrial& trial,
                    std::string& error);

// The facts of a trial in one line, for the log and a refusal's reason.
std::string describe_nand_owner_trial(const NandOwnerTrial& trial);

// The next `bytes` of the new file into `data`, or false.
using NandFileSource = bool (*)(void* context, void* data, std::uint32_t bytes);

// The new file: `size` bytes from `read_source`, which end up at
// `destination` with the attributes in `wanted`. `temporary` is where it is
// written first: a path nothing is at, with `destination`'s file name (IOS
// lets a move keep only that). `buffer` (32-byte aligned on the Wii) holds
// `buffer_bytes`.
struct NandFileWrite {
    std::string temporary;
    std::string destination;
    NandAttributes wanted;
    std::uint64_t size = 0;
    NandFileSource read_source = nullptr;
    void* source = nullptr;
    std::uint8_t* buffer = nullptr;
    std::uint32_t buffer_bytes = 0;
};

// Creates the temporary file, gives it its owner while it is still empty,
// writes it, reads it back and moves it into place, replacing the file
// there in one step. On any failure the temporary file is removed and
// `error` names the step and IOS's answer. `changed` is set when the move
// is asked for; until then the file at `destination` is as it was.
bool write_nand_file(NandFiles& nand, const NandFileWrite& file, bool& changed, std::string& error);

}  // namespace riftwii
