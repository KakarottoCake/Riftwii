// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/nandwrite.hpp"

#include <algorithm>
#include <cstdio>

#include "riftwii/sha1.hpp"

namespace riftwii {
namespace {

// What a read or write that did not take every byte did instead.
std::string transfer_error(const char* call, std::int32_t result, std::uint32_t asked, std::uint64_t at) {
    const std::string where = " at byte " + std::to_string(at);
    if (result < 0) return where + nand_call_error(call, result);
    return where + " (" + call + " took " + std::to_string(result) + " of " + std::to_string(asked) + " bytes)";
}

bool write_contents(NandFiles& nand, const NandFileWrite& file, const std::string& what, Sha1Digest& digest,
                    std::string& error) {
    const std::int32_t handle = nand.open(file.temporary, true);
    if (handle < 0) {
        error = what + " could not be opened to write it" + nand_call_error("ISFS_Open", handle);
        return false;
    }
    Sha1 hash;
    std::uint64_t done = 0;
    bool ok = true;
    while (ok && done < file.size) {
        const std::uint32_t bytes = static_cast<std::uint32_t>(std::min<std::uint64_t>(file.buffer_bytes, file.size - done));
        if (!file.read_source(file.source, file.buffer, bytes)) {
            error = "the source of " + file.destination + " could not be read at byte " + std::to_string(done);
            ok = false;
            break;
        }
        hash.update(file.buffer, bytes);
        const std::int32_t written = nand.write(handle, file.buffer, bytes);
        if (written != static_cast<std::int32_t>(bytes)) {
            error = what + " could not be written" + transfer_error("ISFS_Write", written, bytes, done);
            ok = false;
        }
        done += bytes;
    }
    const std::int32_t closed = nand.close(handle);
    if (ok && closed < 0) {
        error = what + " could not be closed after writing it" + nand_call_error("ISFS_Close", closed);
        ok = false;
    }
    digest = hash.finish();
    return ok;
}

bool check_contents(NandFiles& nand, const NandFileWrite& file, const std::string& what, const Sha1Digest& expected,
                    std::string& error) {
    const std::int32_t handle = nand.open(file.temporary, false);
    if (handle < 0) {
        error = what + " could not be opened to check it" + nand_call_error("ISFS_Open", handle);
        return false;
    }
    Sha1 hash;
    std::uint64_t total = 0;
    std::int32_t got = 0;
    while (total <= file.size && (got = nand.read(handle, file.buffer, file.buffer_bytes)) > 0) {
        hash.update(file.buffer, static_cast<std::size_t>(got));
        total += static_cast<std::uint32_t>(got);
    }
    const std::int32_t closed = nand.close(handle);
    if (got < 0) {
        error = what + " could not be read back" + transfer_error("ISFS_Read", got, file.buffer_bytes, total);
    } else if (total != file.size) {
        error = what + " reads back with the wrong size (" + std::to_string(total) +
                (total > file.size ? " bytes or more" : " bytes") + ", not " + std::to_string(file.size) + ")";
    } else if (hash.finish() != expected) {
        error = what + " does not read back as it was written (" + std::to_string(file.size) + " bytes, other contents)";
    } else if (closed < 0) {
        error = what + " could not be closed after checking it" + nand_call_error("ISFS_Close", closed);
    } else {
        return true;
    }
    return false;
}

bool fill_and_publish(NandFiles& nand, const NandFileWrite& file, const std::string& what, bool& changed,
                      std::string& error) {
    NandAttributes created;
    const std::int32_t read = nand.get_attributes(file.temporary, created);
    if (read < 0) {
        error = "the owner of " + what + " could not be read" + nand_call_error("ISFS_GetAttr", read);
        return false;
    }
    // Before a byte is written: IOS refuses a new owner for a file with
    // something in it.
    if (!set_nand_attributes(nand, file.temporary, what, created, file.wanted, error)) {
        error += "; nothing was written to that file";
        return false;
    }
    Sha1Digest digest{};
    if (!write_contents(nand, file, what, digest, error)) return false;
    if (!check_contents(nand, file, what, digest, error)) return false;
    changed = true;
    const std::int32_t moved = nand.rename(file.temporary, file.destination);
    if (moved < 0) {
        error = what + " could not be moved into place" + nand_call_error("ISFS_Rename", moved);
        return false;
    }
    return true;
}

}  // namespace

std::string nand_call_error(const char* call, std::int32_t result) {
    return std::string(" (") + call + " error " + std::to_string(result) + ")";
}

bool set_nand_attributes(NandFiles& nand, const std::string& path, const std::string& what,
                         const NandAttributes& current, const NandAttributes& wanted, std::string& error) {
    if (current == wanted) return true;
    const std::int32_t result = nand.set_attributes(path, wanted);
    if (result >= 0) return true;
    if (current.owner != wanted.owner) {
        error = "the Wii did not let RiftWii give " + what + " to the title it belongs to" +
                nand_call_error("ISFS_SetAttr", result);
    } else {
        error = "the group and permissions of " + what + " could not be set" + nand_call_error("ISFS_SetAttr", result);
    }
    return false;
}

std::string describe_nand_owner_trial(const NandOwnerTrial& trial) {
    char text[160];
    std::snprintf(text, sizeof(text), "a new file of RiftWii's has owner 0x%08x group 0x%04x; giving it to owner 0x%08x group 0x%04x: %s (%d)",
                  static_cast<unsigned>(trial.created.owner), static_cast<unsigned>(trial.created.group),
                  static_cast<unsigned>(trial.wanted.owner), static_cast<unsigned>(trial.wanted.group),
                  !trial.asked ? "not needed" : trial.result >= 0 ? "allowed" : "refused", static_cast<int>(trial.result));
    return text;
}

bool try_nand_owner(NandFiles& nand, const std::string& temporary, const NandAttributes& wanted, NandOwnerTrial& trial,
                    std::string& error) {
    trial = {};
    trial.wanted = wanted;
    const std::string what = "the test file " + temporary;
    const std::int32_t created = nand.create_file(temporary, wanted);
    if (created < 0) {
        error = what + " could not be created" + nand_call_error("ISFS_CreateFile", created);
        return false;
    }
    const std::int32_t read = nand.get_attributes(temporary, trial.created);
    if (read < 0) {
        error = "the owner of " + what + " could not be read" + nand_call_error("ISFS_GetAttr", read);
    } else if (!(trial.created == wanted)) {
        trial.asked = true;
        trial.result = nand.set_attributes(temporary, wanted);
        if (trial.result < 0) {
            error = "the Wii does not let RiftWii give files to the title they belong to" +
                    nand_call_error("ISFS_SetAttr", trial.result) + ": " + describe_nand_owner_trial(trial);
        }
    }
    const std::int32_t removed = nand.remove(temporary);
    const bool ok = read >= 0 && trial.result >= 0;
    if (removed >= 0) return ok;
    const std::string left = what + " could not be removed" + nand_call_error("ISFS_Delete", removed);
    error = ok ? left : error + "; " + left;
    return false;
}

bool write_nand_file(NandFiles& nand, const NandFileWrite& file, bool& changed, std::string& error) {
    const std::string what = "the new file for " + file.destination;
    const std::int32_t created = nand.create_file(file.temporary, file.wanted);
    if (created < 0) {
        error = what + " could not be created" + nand_call_error("ISFS_CreateFile", created);
        return false;
    }
    if (fill_and_publish(nand, file, what, changed, error)) return true;
    const std::int32_t removed = nand.remove(file.temporary);
    if (removed < 0) {
        error += "; the unfinished " + file.temporary + " could not be removed" + nand_call_error("ISFS_Delete", removed);
    }
    return false;
}

}  // namespace riftwii
