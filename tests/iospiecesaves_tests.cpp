// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Saves on the card while a game plays through RiftWii's piece in IOS: the runtime's own
// FAT code (runtime/rtfs.c, runtime/rtfat.c) on one side, the piece's ARM words and a
// made-up card slot on the other. A game's save is made, grown, changed, renamed and
// deleted, a pack uses the "file" device, and then the same again with something going
// wrong at every single write in turn.
//
// Without an argument: everything that takes no time. `cuts <way> <part> <parts>`: the
// writes that go wrong, spread over several runs.
#include <algorithm>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#if defined(_WIN32) || defined(__CYGWIN__)
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#include "fat32_image.hpp"
#include "high_memory.hpp"
#include "iospiece_machine.hpp"
#include "resident/rt_hook.h"
#include "riftwii/launchargs.hpp"
#include "rtfs.h"

// As high_runtime_rt_hook.cpp has it.
int rt_on_ipc(rt_context* context, std::uint32_t entry, HighAddress* arguments, std::uint32_t* result);

bool TakeHighMemory(std::size_t bytes) {
    constexpr std::uint64_t kStep = 0x100000000ull;
    if (sizeof(void*) < 8) return false;
#if defined(_WIN32) || defined(__CYGWIN__)
    void* const room = VirtualAlloc(nullptr, static_cast<std::size_t>(2 * kStep), MEM_RESERVE, PAGE_READWRITE);
    if (room == nullptr) return false;
#else
    void* const room = mmap(nullptr, static_cast<std::size_t>(2 * kStep), PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (room == MAP_FAILED) return false;
#endif
    const std::uint64_t base = (reinterpret_cast<std::uintptr_t>(room) + kStep - 1) & ~(kStep - 1);
    HighAddress::base = reinterpret_cast<std::uint8_t*>(static_cast<std::uintptr_t>(base));
#if defined(_WIN32) || defined(__CYGWIN__)
    return VirtualAlloc(HighAddress::base + kHighMemoryAt, bytes, MEM_COMMIT, PAGE_READWRITE) != nullptr;
#else
    return mprotect(HighAddress::base + kHighMemoryAt, bytes, PROT_READ | PROT_WRITE) == 0;
#endif
}

using namespace piece_machine;

namespace {

using After = Slot::After;
constexpr u32 kTries = 8;  // RT_SD_TRANSFER_TRIES: the runtime asks so often (resident/rt_hook.h)

// --- the card ----------------------------------------------------------------------

constexpr u32 kVolumeAt = 64, kClusters = 700;
constexpr u32 kRoot = 2, kGames = 10, kPack = 11, kSaves = 12, kOwn = 13;
constexpr char kPrefix[] = "/title/00010004/524d4345/data";

Bytes numbered(u32 bytes, u32 seed) {
    Bytes out(bytes);
    for (u32 i = 0; i < bytes; ++i) out[i] = static_cast<u8>(((i + seed) * 2654435761u) >> 24);
    return out;
}
std::vector<u32> clusters(u32 from, u32 count) {
    std::vector<u32> out(count);
    for (u32 i = 0; i < count; ++i) out[i] = from + i;
    return out;
}
void add(Bytes& folder, const Bytes& entry) { folder.insert(folder.end(), entry.begin(), entry.end()); }
Bytes folder_start(u32 self) {
    Bytes out = fatimg::short_entry(".          ", 0x10, self, 0);
    add(out, fatimg::short_entry("..         ", 0x10, 0, 0));
    return out;
}

struct Card {
    fatimg::Image image{512, 2, kVolumeAt, kClusters};
    std::vector<Fragment> read_only;  // the game's file, and the pack's
    D2xFragmentList disc;
    u32 log_sector = 0;

    Card() {
        Bytes root = fatimg::short_entry("GAMES      ", 0x10, kGames, 0);
        add(root, fatimg::short_entry("PACK       ", 0x10, kPack, 0));
        add(root, fatimg::short_entry("SAVES      ", 0x10, kSaves, 0));
        add(root, fatimg::short_entry("RIFTWII    ", 0x10, kOwn, 0));
        add(root, file("NOTES   TXT", clusters(20, 2), 1700, 1));
        image.write_dir({kRoot}, root);

        std::vector<u32> game = clusters(100, 50);
        for (const u32 more : clusters(200, 30)) game.push_back(more);
        Bytes games = folder_start(kGames);
        add(games, file("GAME    ISO", game, 80 * 1024, 2));
        image.write_dir({kGames}, games);

        Bytes pack = folder_start(kPack);
        add(pack, file("READ    SZS", clusters(300, 10), 9 * 1024 + 5, 3));
        add(pack, file("ONCE    BIN", {24}, 900, 4));
        image.write_dir({kPack}, pack);

        // Nearly full, so that new names make the folder grow.
        Bytes saves = folder_start(kSaves);
        add(saves, file("SAVE    BIN", {400, 402}, 1800, 5));
        add(saves, file("BANNER  BIN", {404}, 700, 6));
        for (u32 i = 0; i < 24; ++i) {
            const std::string name = "E" + std::to_string(10 + i) + "     BIN";
            add(saves, fatimg::short_entry(name.c_str(), 0x20, 0, 0));
        }
        image.write_dir({kSaves}, saves);

        Bytes own = folder_start(kOwn);
        add(own, file("CARDLOG BIN", {420}, 512, 7));
        image.write_dir({kOwn}, own);

        const auto at = [&](u32 cluster) { return static_cast<u32>(image.cluster_lba(cluster)); };
        log_sector = at(420);
        // As card_places and piece_game_files give them.
        read_only = {{at(100), 100}, {at(200), 60}, {at(300), 20}};
        disc = {kDiscSectors, {{0, at(100), 100}, {200, at(200), 60}}};
    }
    Bytes file(const char* name, const std::vector<u32>& where, u32 bytes, u32 seed) {
        image.write_data(where, numbered(bytes, seed));
        return fatimg::short_entry(name, 0x20, where.front(), bytes);
    }
};

// --- what is on it -------------------------------------------------------------------

struct Found {
    Bytes data;
    u32 first = 0, size = 0;
    bool folder = false;
    bool operator==(const Found& o) const { return folder == o.folder && size == o.size && data == o.data; }
};
using Tree = std::map<std::string, Found>;

// A strict look at the whole volume, with one of the two FATs. `wrong`: what makes a
// volume damaged. The rest is counted: clusters nobody has, names without a file (the
// long ones of a deletion that was cut), chains longer than their file needs, and files
// under two names.
struct Look {
    Tree tree;
    std::string wrong;
    u32 lost = 0, loose_names = 0, long_chains = 0;
    std::vector<std::pair<std::string, std::string>> twice;
    std::set<u32> used;
};

struct Reader {
    const Bytes& card;
    const fatimg::Image& shape;
    u32 copy;
    Look look;
    std::map<u32, std::string> owner;

    u32 le(std::size_t at, u32 bytes) const {
        u32 out = 0;
        for (u32 i = 0; i < bytes; ++i) out |= u32{card[at + i]} << (i * 8);
        return out;
    }
    u32 fat(u32 cluster) const {
        return le((kVolumeAt + shape.reserved + std::size_t{copy} * shape.fat_sectors) * 512 + cluster * 4, 4) & 0x0FFFFFFF;
    }
    void bad(const std::string& what) {
        if (look.wrong.empty()) look.wrong = what;
    }
    std::vector<u32> chain(u32 first, const std::string& name) {
        std::vector<u32> out;
        for (u32 at = first;;) {
            if (at < 2 || at >= kClusters + 2) {
                bad(name + ": a cluster that is not there");
                return out;
            }
            if (std::find(out.begin(), out.end(), at) != out.end()) {
                bad(name + ": a chain that goes round");
                return out;
            }
            out.push_back(at);
            const u32 next = fat(at);
            if (next >= 0x0FFFFFF8) return out;
            if (next == 0) {
                bad(name + ": a chain into a free cluster");
                return out;
            }
            at = next;
        }
    }
    void own(const std::vector<u32>& all, const std::string& name) {
        for (std::size_t i = 0; i < all.size(); ++i) {
            const auto [it, is_new] = owner.emplace(all[i], name);
            if (is_new) continue;
            if (i == 0) {
                look.twice.emplace_back(it->second, name);
                return;  // the same chain: both start with it, or it is caught here
            }
            bad(name + " shares a cluster with " + it->second);
            return;
        }
    }
    Bytes bytes_of(const std::vector<u32>& all) const {
        Bytes out;
        for (const u32 cluster : all) {
            const auto from = card.begin() + static_cast<std::ptrdiff_t>(shape.cluster_lba(cluster) * 512);
            out.insert(out.end(), from, from + shape.cluster_bytes());
        }
        return out;
    }
    void folder(u32 first, const std::string& path, u32 parent) {
        const std::vector<u32> all = chain(first, path + "/");
        own(all, path + "/");
        if (!look.wrong.empty()) return;
        const Bytes bytes = bytes_of(all);
        std::set<std::string> names, short_names;
        std::string long_name;
        u32 parts_left = 0, sum = 0;
        for (std::size_t at = 0; at < bytes.size(); at += 32) {
            const u8* const e = &bytes[at];
            if (e[0] == 0) break;
            if (e[0] == 0xE5) {
                if (parts_left != 0 || !long_name.empty()) ++look.loose_names;
                parts_left = 0;
                long_name.clear();
                continue;
            }
            if (e[11] == 0x0F) {
                if ((e[0] & 0x40) != 0) {
                    if (!long_name.empty()) ++look.loose_names;
                    parts_left = e[0] & 0x3F;
                    sum = e[13];
                    long_name.clear();
                }
                if (parts_left == 0 || (e[0] & 0x3Fu) != parts_left || e[13] != sum) {
                    ++look.loose_names;
                    parts_left = 0;
                    long_name.clear();
                    continue;
                }
                std::string part;
                for (const u32 i : {1u, 3u, 5u, 7u, 9u, 14u, 16u, 18u, 20u, 22u, 24u, 28u, 30u}) {
                    if (e[i] == 0 && e[i + 1] == 0) break;
                    if (e[i] != 0xFF) part += static_cast<char>(e[i]);
                }
                long_name = part + long_name;
                --parts_left;
                continue;
            }
            std::string name(reinterpret_cast<const char*>(e), 11);
            int long_name_used = 0;
            const bool is_folder = (e[11] & 0x10) != 0;
            const u32 cluster = le_of(e + 0x14) << 16 | le_of(e + 0x1A), size = be_free(e + 0x1C);
            if ((e[11] & 0xC8) != 0) bad(path + "/" + name + ": attributes no file has");
            if (!short_names.insert(name).second) bad(path + "/" + name + ": two of the same short name");
            if (!long_name.empty()) {
                if (parts_left != 0 || fatimg::checksum11(name.c_str()) != sum) ++look.loose_names;
                else name = long_name, long_name_used = 1;
            }
            parts_left = 0;
            long_name.clear();
            if (name == ".          " || name == "..         ") {
                const u32 wanted = name[1] == ' ' ? first : (parent == kRoot ? 0 : parent);
                if (at != (name[1] == ' ' ? 0u : 32u) || !is_folder || cluster != wanted) bad(path + ": wrong . or ..");
                continue;
            }
            if (path != "" && at < 64) bad(path + ": no . and ..");
            if (name.size() == 11 && long_name_used == 0) name = plain(name);
            for (char& c : name) c = c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c;
            if (!names.insert(name).second) bad(path + "/" + name + ": two of the same name");
            const std::string whole = path + "/" + name;
            Found found;
            found.first = cluster;
            found.size = size;
            found.folder = is_folder;
            if (is_folder) {
                if (size != 0) bad(whole + ": a folder with a size");
                folder(cluster, whole, first);
            } else if (cluster == 0) {
                if (size != 0) bad(whole + ": a size without clusters");
            } else {
                const std::vector<u32> its = chain(cluster, whole);
                own(its, whole);
                found.data = bytes_of(its);
                if (found.data.size() < size) bad(whole + ": a chain shorter than the file");
                else if (found.data.size() >= size + shape.cluster_bytes()) ++look.long_chains;
                found.data.resize(size);
            }
            look.tree[whole] = std::move(found);
        }
        if (!long_name.empty()) ++look.loose_names;
    }
    // "SAVE    BIN" as people write it.
    static std::string plain(const std::string& name) {
        const auto trimmed = [](std::string part) { return part.substr(0, part.find_last_not_of(' ') + 1); };
        const std::string end = trimmed(name.substr(8));
        return trimmed(name.substr(0, 8)) + (end.empty() ? "" : "." + end);
    }
    static u32 le_of(const u8* p) { return p[0] | u32{p[1]} << 8; }
    static u32 be_free(const u8* p) { return le_of(p) | le_of(p + 2) << 16; }

    Look all() {
        if (fat(0) != 0x0FFFFFF8 || fat(1) != 0x0FFFFFFF) bad("the FAT's first two entries");
        folder(kRoot, "", 0);
        for (u32 cluster = 2; cluster < kClusters + 2; ++cluster) {
            if (owner.count(cluster) != 0) look.used.insert(cluster);
            else if (fat(cluster) != 0) ++look.lost;
        }
        return look;
    }
};
Look look_at(const Bytes& card, const fatimg::Image& shape, u32 copy = 0) { return Reader{card, shape, copy, {}, {}}.all(); }

// Sectors in which the two FATs differ.
u32 fats_differ(const Bytes& card, const fatimg::Image& shape) {
    u32 out = 0;
    const std::size_t one = (kVolumeAt + shape.reserved) * 512, bytes = shape.fat_sectors * 512;
    for (std::size_t at = 0; at < bytes; at += 512)
        out += !std::equal(card.begin() + static_cast<std::ptrdiff_t>(one + at), card.begin() + static_cast<std::ptrdiff_t>(one + at + 512),
                           card.begin() + static_cast<std::ptrdiff_t>(one + bytes + at));
    return out;
}

// Every sector the scenario may touch: the FATs, the save folder and what is in it, the
// pack's folder and its one file that is written, the card's log, and what was free.
std::set<u32> may_change() {
    const Card card;  // as it was at the start
    std::set<u32> out;
    const Look before = look_at(card.image.bytes, card.image);
    const auto put = [&](u32 cluster) {
        const u32 at = static_cast<u32>(card.image.cluster_lba(cluster));
        out.insert({at, at + 1});
    };
    for (u32 i = 0; i < 2 * card.image.fat_sectors; ++i) out.insert(kVolumeAt + card.image.reserved + i);
    for (u32 cluster = 2; cluster < kClusters + 2; ++cluster)
        if (before.used.count(cluster) == 0) put(cluster);
    for (const u32 cluster : {kSaves, kPack, 24u, 400u, 402u, 404u}) put(cluster);
    out.insert(card.log_sector);
    return out;
}
bool only_there(const Bytes& before, const Bytes& after, const std::set<u32>& places) {
    for (u32 sector = 0; sector < before.size() / 512; ++sector) {
        const auto at = static_cast<std::ptrdiff_t>(std::size_t{sector} * 512);
        if (!std::equal(before.begin() + at, before.begin() + at + 512, after.begin() + at) && places.count(sector) == 0) {
            std::cerr << "sector " << sector << " changed" << std::endl;
            return false;
        }
    }
    return true;
}

// --- the game ------------------------------------------------------------------------

// What the runtime has of its own, as beside a game.
struct Room {
    alignas(32) u8 log[512];
    alignas(32) u8 game[0x10000];
    alignas(32) char paths[256];
    alignas(32) u8 out[64];
    rtfs_iovec vectors[4];
    rtfs_attr_block attributes;
    rt_context context;
    alignas(32) rt_fs_state state;
    alignas(32) rt_restart_block restart;
    alignas(32) u8 staged[0x400];
};
u32 low(const void* p) { return static_cast<u32>(HighAddress(p)); }

// Where the piece may write on such a card, as the loader works it out.
PieceWritePlaces write_places(const Card& card, const std::vector<Fragment>& read_only) {
    Fat32Volume volume;
    PieceWritePlaces out;
    std::string error;
    const BlockReader reader = [&card](std::uint64_t first, u32 count, u8* to) {
        if ((first + count) * 512 > card.image.bytes.size()) return false;
        std::copy_n(card.image.bytes.begin() + static_cast<std::ptrdiff_t>(first * 512), count * 512, to);
        return true;
    };
    EXPECT_TRUE(Fat32Volume::mount(reader, volume, error));
    EXPECT_TRUE(piece_write_places(volume.geometry(), read_only, {}, out, error));
    EXPECT_EQ(error, "");
    return out;
}

struct Playing;
Playing* g_playing = nullptr;
std::int32_t transfer_for_hook(u32 sector, u32 count, u32 buffer, u32 write);

struct Playing : Game {
    Card& card;
    Room& room;
    std::vector<int> answers;
    static constexpr u32 kFrom = 0x00700000;

    Playing(Card& on, const std::vector<Fragment>& read_only)
        : card(on), room(*reinterpret_cast<Room*>(HighAddress::base + kHighMemoryAt)) {
        slot.takes_writes = true;
        slot.image = &card.image.bytes;
        EXPECT_EQ(now(IOSRT_CARD_START), 0u);
        EXPECT_EQ(set_disc(*this, disc_list(card.disc)), 0u);
        const PieceWritePlaces places = write_places(card, read_only);
        EXPECT_EQ(allow(*this, write_list(places.first, places.count, places.keep_out)), 0u);

        std::memset(static_cast<void*>(&room), 0, sizeof(room));
        rtfat_volume volume{};
        volume.sectors_per_cluster = 2;
        volume.fat_lba = kVolumeAt + card.image.reserved;
        volume.fat_count = 2;
        volume.fat_sectors = card.image.fat_sectors;
        volume.data_lba = static_cast<u32>(card.image.cluster_lba(2));
        volume.cluster_count = kClusters;
        volume.dir_cluster = kSaves;
        volume.alloc_hint = 98;  // right before the game's file
        volume.root_cluster = kRoot;
        EXPECT_EQ(rtfs_init(&room.state.fs, &volume, kPrefix, 3), RTFAT_OK);
        EXPECT_EQ(rtfs_enable_file_device(&room.state.fs), RTFAT_OK);
        room.context.magic = RT_CONTEXT_MAGIC;
        room.context.flags = RT_FLAG_FS;
        room.context.fs_state = low(&room.state);
        room.context.sdio_sdhc = RT_SD_D2X;
        rt_host_fs_transfer = transfer_for_hook;
        g_playing = this;
    }

    // As rt_hook.c sends the log's sector, and again while it fails.
    int transfer(u32 sector, u32 count, bool write, u32 buffer) {
        for (u32 tries = 0; tries < kTries; ++tries)
            if ((write ? send(sector, count, buffer) : fetch(sector, count, buffer)) == 0) return 0;
        return -1;
    }
    // One request, with the runtime's buffer.
    std::int32_t send(u32 sector, u32 count, u32 buffer) {
        const u8* const at = ready(count, buffer);
        for (u32 i = 0; i < count * 512; i += 4) arm.memory[kFrom + i] = be32(at + i);
        const u32 answer = shared_write(sector, count, kFrom);
        arm.written.clear();
        return static_cast<std::int32_t>(answer);
    }
    std::int32_t fetch(u32 sector, u32 count, u32 buffer) {
        u8* const at = ready(count, buffer);
        const u32 answer = shared_read(sector, count, kFrom, count * 512);
        if (answer == 0)
            for (u32 i = 0; i < count * 512; i += 4) put_be32(at + i, arm.memory[kFrom + i]);
        arm.written.clear();
        return static_cast<std::int32_t>(answer);
    }
    u8* ready(u32 count, u32 buffer) {
        EXPECT_TRUE(buffer % 32 == 0);
        for (u32 i = 0; i < count * 512; i += 32) arm.seen(kFrom + i);  // what was there before
        return static_cast<u8*>(HighAddress(buffer));
    }
    // One call of the game's, through the runtime's hook, which waits for its end and sends
    // again what failed.
    int call(const rtfs_ipc& ipc) {
        g_playing = this;
        HighAddress args[8];
        for (HighAddress& arg : args) arg = 0u;
        args[0] = static_cast<u32>(ipc.fd);
        switch (ipc.command) {
        case RTFS_CMD_OPEN: args[0] = ipc.args.open.path, args[1] = ipc.args.open.mode; break;
        case RTFS_CMD_READ:
        case RTFS_CMD_WRITE: args[1] = ipc.args.readwrite.data, args[2] = ipc.args.readwrite.length; break;
        case RTFS_CMD_SEEK: args[1] = static_cast<u32>(ipc.args.seek.where), args[2] = ipc.args.seek.whence; break;
        case RTFS_CMD_IOCTL:
            args[1] = ipc.args.ioctl.request;
            args[2] = ipc.args.ioctl.in;
            args[3] = ipc.args.ioctl.in_len;
            args[4] = ipc.args.ioctl.out;
            args[5] = ipc.args.ioctl.out_len;
            break;
        default: EXPECT_EQ(ipc.command, static_cast<u32>(RTFS_CMD_CLOSE));
        }
        u32 result = 0xDEAD;
        EXPECT_EQ(rt_on_ipc(&room.context, RT_IPC_SYNC(ipc.command), args, &result), 1);
        return static_cast<int>(result);
    }
    static rtfs_ipc ipc(u32 command, int fd = -1) {
        rtfs_ipc out{};
        out.command = command;
        out.fd = fd;
        return out;
    }
    u32 path(u32 which, const std::string& text) {
        char* const at = room.paths + which * 64;
        std::memset(at, 0, 64);
        std::memcpy(at, text.c_str(), std::min<std::size_t>(text.size(), 63));
        return low(at);
    }
    static std::string in_save(const std::string& name) { return std::string(kPrefix) + "/" + name; }

    int create(const std::string& name) {
        std::memset(&room.attributes, 0, sizeof(room.attributes));
        std::memcpy(room.attributes.filepath, in_save(name).c_str(), in_save(name).size());
        rtfs_ipc i = ipc(RTFS_CMD_IOCTL, 3);
        i.args.ioctl = {RTFS_IOCTL_CREATEFILE, low(&room.attributes), sizeof(room.attributes), 0, 0};
        return call(i);
    }
    int open_path(const std::string& whole, u32 mode) {
        rtfs_ipc i = ipc(RTFS_CMD_OPEN);
        i.args.open = {path(0, whole), mode};
        return call(i);
    }
    int open(const std::string& name) { return open_path(in_save(name), 3); }
    // A game whose open failed has nothing to write to.
    int close(int fd) { return fd < 0 ? fd : call(ipc(RTFS_CMD_CLOSE, fd)); }
    int seek(int fd, int where, u32 whence = 0) {
        if (fd < 0) return fd;
        rtfs_ipc i = ipc(RTFS_CMD_SEEK, fd);
        i.args.seek = {where, whence};
        return call(i);
    }
    // `off`: how far off a cache line the game has it.
    int write(int fd, u32 bytes, u32 seed, u32 off = 0) {
        if (fd < 0) return fd;
        const Bytes data = numbered(bytes, seed);
        std::memcpy(room.game + off, data.data(), bytes);
        rtfs_ipc i = ipc(RTFS_CMD_WRITE, fd);
        i.args.readwrite = {low(room.game + off), bytes};
        const int answer = call(i);
        EXPECT_TRUE(answer < 0 || answer == static_cast<int>(bytes));
        return answer;
    }
    int read(int fd, Bytes& out, u32 bytes) {
        std::memset(room.game, 0xEE, bytes);
        rtfs_ipc i = ipc(RTFS_CMD_READ, fd);
        i.args.readwrite = {low(room.game), bytes};
        const int answer = call(i);
        out.assign(room.game, room.game + (answer > 0 ? answer : 0));
        return answer;
    }
    int remove(const std::string& name) {
        rtfs_ipc i = ipc(RTFS_CMD_IOCTL, 3);
        i.args.ioctl = {RTFS_IOCTL_DELETE, path(0, in_save(name)), 64, 0, 0};
        return call(i);
    }
    int rename(const std::string& from, const std::string& to) {
        rtfs_ipc i = ipc(RTFS_CMD_IOCTL, 3);
        i.args.ioctl = {RTFS_IOCTL_RENAME, path(0, in_save(from)), 128, 0, 0};
        path(1, in_save(to));
        return call(i);
    }
    int device(u32 code, const std::string& whole) {
        rtfs_ipc i = ipc(RTFS_CMD_IOCTL, RTFS_RIIVO_FD);
        i.args.ioctl = {code, path(0, whole), 64, low(room.out), sizeof(room.out)};
        return call(i);
    }
    // rt_cardlog_flush: one sector of RiftWii's own, whose failure the game never hears of.
    int write_log(u32 seed) {
        const Bytes data = numbered(512, seed);
        std::memcpy(room.log, data.data(), 512);
        return transfer(card.log_sector, 1, true, low(room.log));
    }
};

std::int32_t transfer_for_hook(u32 sector, u32 count, u32 buffer, u32 write) {
    return write != 0 ? g_playing->send(sector, count, buffer) : g_playing->fetch(sector, count, buffer);
}

// --- a session with saves --------------------------------------------------------------

enum class Kind { Reads, Create, Write, Rename, Replace, Delete, Empty, Folder, Log };
struct Step {
    Kind kind;
    std::string file, to;  // the paths on the card it is about
    std::function<int(Playing&, int&)> go;
};

// As games do: a new save written beside the old one that then takes its place, one changed
// where it is, and names that make the folder grow; then a pack's code with the "file" device.
const std::vector<Step>& session() {
    static const std::string kSave = "/SAVES/";
    static const std::vector<Step> steps = {
        {Kind::Log, "/RIFTWII/CARDLOG.BIN", "", [](Playing& p, int&) { return p.write_log(70); }},
        {Kind::Create, kSave + "TMP.BIN", "", [](Playing& p, int&) { return p.create("tmp.bin"); }},
        {Kind::Reads, "", "", [](Playing& p, int& fd) { return fd = p.open("tmp.bin"); }},
        {Kind::Write, kSave + "TMP.BIN", "", [](Playing& p, int& fd) { return p.write(fd, 3000, 100); }},
        {Kind::Write, kSave + "TMP.BIN", "", [](Playing& p, int& fd) { return p.write(fd, 2500, 101, 4); }},
        {Kind::Write, kSave + "TMP.BIN", "", [](Playing& p, int& fd) { return p.write(fd, 7, 102, 1); }},
        {Kind::Reads, "", "", [](Playing& p, int& fd) { return p.close(fd); }},
        {Kind::Replace, kSave + "TMP.BIN", kSave + "SAVE.BIN",
         [](Playing& p, int&) { return p.rename("tmp.bin", "save.bin"); }},
        {Kind::Reads, "", "", [](Playing& p, int& fd) { return fd = p.open("save.bin"); }},
        {Kind::Reads, "", "", [](Playing& p, int& fd) { return p.seek(fd, 700); }},
        {Kind::Write, kSave + "SAVE.BIN", "", [](Playing& p, int& fd) { return p.write(fd, 2700, 103, 0); }},
        {Kind::Reads, "", "", [](Playing& p, int& fd) { return p.seek(fd, 0, 2); }},
        {Kind::Write, kSave + "SAVE.BIN", "", [](Playing& p, int& fd) { return p.write(fd, 1500, 104, 0); }},
        {Kind::Reads, "", "", [](Playing& p, int& fd) { return p.close(fd); }},
        {Kind::Rename, kSave + "BANNER.BIN", kSave + "OLD.BIN",
         [](Playing& p, int&) { return p.rename("banner.bin", "old.bin"); }},
        {Kind::Create, kSave + "PLAYERONE.DATA", "", [](Playing& p, int&) { return p.create("playerone.data"); }},
        {Kind::Create, kSave + "ALONGERNAMEFORTWO.DAT", "",
         [](Playing& p, int&) { return p.create("alongernamefortwo.dat"); }},  // the folder grows
        {Kind::Reads, "", "", [](Playing& p, int& fd) { return fd = p.open("alongernamefortwo.dat"); }},
        {Kind::Write, kSave + "ALONGERNAMEFORTWO.DAT", "",
         [](Playing& p, int& fd) { return p.write(fd, 0x9000, 105); }},  // around the game's file
        {Kind::Reads, "", "", [](Playing& p, int& fd) { return p.close(fd); }},
        {Kind::Delete, kSave + "PLAYERONE.DATA", "", [](Playing& p, int&) { return p.remove("playerone.data"); }},
        {Kind::Delete, kSave + "ALONGERNAMEFORTWO.DAT", "",
         [](Playing& p, int&) { return p.remove("alongernamefortwo.dat"); }},
        {Kind::Log, "/RIFTWII/CARDLOG.BIN", "", [](Playing& p, int&) { return p.write_log(71); }},
        // The pack.
        {Kind::Folder, "/PACK/GHOSTS", "",
         [](Playing& p, int&) { return p.device(RTFS_RIIVO_CREATEDIR, "/pack/ghosts"); }},
        {Kind::Create, "/PACK/GHOSTS/ONE.RKG", "",
         [](Playing& p, int& fd) { return fd = p.open_path("file/pack/ghosts/one.rkg", 1 | RTFS_RIIVO_CREAT); }},
        {Kind::Write, "/PACK/GHOSTS/ONE.RKG", "",
         [](Playing& p, int& fd) { return p.write(fd, 5000, 106, 8); }},
        {Kind::Reads, "", "", [](Playing& p, int& fd) { return p.close(fd); }},
        {Kind::Empty, "/PACK/ONCE.BIN", "",
         [](Playing& p, int& fd) {
             return fd = p.open_path("file/pack/once.bin", 1 | RTFS_RIIVO_CREAT | RTFS_RIIVO_TRUNC);
         }},
        {Kind::Write, "/PACK/ONCE.BIN", "", [](Playing& p, int& fd) { return p.write(fd, 1200, 107); }},
        {Kind::Reads, "", "", [](Playing& p, int& fd) { return p.close(fd); }},
        {Kind::Delete, "/PACK/GHOSTS/ONE.RKG", "",
         [](Playing& p, int&) { return p.device(RTFS_RIIVO_DELETE, "/pack/ghosts/one.rkg"); }},
    };
    return steps;
}
bool mutates(const Step& step) { return step.kind != Kind::Reads; }

// The session without a fault: the card's files after each step, and how many writes that took.
struct Reference {
    std::vector<Tree> after;       // [0]: before the first step
    std::vector<u32> writes;       // so many before each step, and in all
    Bytes card;
};

Reference play_well(bool in_cache) {
    Slot::usual_answers_in_cache = in_cache;
    Card card;
    const Bytes before = card.image.bytes;
    Reference out;
    Playing p(card, card.read_only);
    out.after.push_back(look_at(card.image.bytes, card.image).tree);
    int fd = -1;
    for (const Step& step : session()) {
        out.writes.push_back(static_cast<u32>(p.slot.writes.size()));
        const int answer = step.go(p, fd);
        if (answer < 0) std::cerr << "step " << out.writes.size() - 1 << " answered " << answer << std::endl;
        EXPECT_TRUE(answer >= 0);
        const Look look = look_at(card.image.bytes, card.image);
        EXPECT_EQ(look.wrong, "");
        EXPECT_TRUE(look.lost == 0 && look.loose_names == 0 && look.long_chains == 0 && look.twice.empty());
        EXPECT_EQ(fats_differ(card.image.bytes, card.image), 0u);
        out.after.push_back(look.tree);
    }
    out.writes.push_back(static_cast<u32>(p.slot.writes.size()));
    EXPECT_TRUE(only_there(before, card.image.bytes, may_change()));
    const iosrt_state state = p.state();
    EXPECT_EQ(state.shared.written, p.slot.writes.size());
    EXPECT_TRUE(state.shared.writes == 0 && state.shared.failed_writes == 0 && state.shared.bad_requests == 0);
    EXPECT_TRUE(state.card.writes_stopped == 0 && state.card.write_errors == 0);
    out.card = card.image.bytes;
    return out;
}

void test_session() {
    const Reference reference = play_well(true);
    EXPECT_TRUE(play_well(false).card == reference.card);
    const Tree& end = reference.after.back();
    Bytes save = numbered(3000, 100);
    for (const Bytes& more : {numbered(2500, 101), numbered(7, 102)}) save.insert(save.end(), more.begin(), more.end());
    const Bytes patch = numbered(2700, 103), tail = numbered(1500, 104);
    std::copy(patch.begin(), patch.end(), save.begin() + 700);
    save.insert(save.end(), tail.begin(), tail.end());
    EXPECT_TRUE(end.count("/SAVES/SAVE.BIN") == 1 && end.at("/SAVES/SAVE.BIN").data == save);
    EXPECT_TRUE(end.count("/SAVES/OLD.BIN") == 1 && end.at("/SAVES/OLD.BIN").data == numbered(700, 6));
    EXPECT_TRUE(end.count("/PACK/ONCE.BIN") == 1 && end.at("/PACK/ONCE.BIN").data == numbered(1200, 107));
    EXPECT_TRUE(end.count("/SAVES/TMP.BIN") == 0 && end.count("/SAVES/PLAYERONE.DATA") == 0);
    EXPECT_TRUE(end.at("/GAMES/GAME.ISO") == reference.after.front().at("/GAMES/GAME.ISO"));

    // The next start of the game: what it reads back is what it saved.
    Card card;
    card.image.bytes = reference.card;
    Playing p(card, card.read_only);
    const int fd = p.open("save.bin");
    Bytes back;
    EXPECT_EQ(p.read(fd, back, 0x8000), static_cast<int>(save.size()));
    EXPECT_TRUE(back == save && p.slot.writes.empty());
    std::cout << "the session takes " << reference.writes.back() << " writes" << std::endl;
}

// The files that are only read: no way to them, whoever asks.
void test_read_only_files() {
    Card card;
    const Bytes before = card.image.bytes;
    Playing p(card, card.read_only);
    // A pack's code that writes into the pack's own file, which the game reads as part of the disc.
    int fd = p.open_path("file/pack/read.szs", 3);
    EXPECT_TRUE(fd >= 0);
    EXPECT_TRUE(p.write(fd, 2048, 1) < 0);
    EXPECT_TRUE(p.write(fd, 1, 1) < 0);
    p.close(fd);
    fd = p.open_path("file/games/game.iso", 3);
    EXPECT_TRUE(p.write(fd, 512, 1) < 0);
    EXPECT_TRUE(p.slot.writes.empty() && card.image.bytes == before);
    const iosrt_state state = p.state();
    EXPECT_TRUE(state.shared.writes == 3 * kTries && state.card.writes_stopped == 0);
    // It is no fault of the card's: a save beside it still works.
    EXPECT_EQ(p.create("new.bin"), 0);
    // The card's first sector, the volume's, its reserved ones but FSInfo's, and what is behind it.
    p.arm.memory[Playing::kFrom] = 1;
    for (const u32 sector : {0u, kVolumeAt - 1, kVolumeAt, kVolumeAt + 2, kVolumeAt + card.image.reserved - 1,
                             kVolumeAt + card.image.total_sectors})
        EXPECT_EQ(p.shared_write(sector, 1, Playing::kFrom), kReadOnly);
    EXPECT_EQ(look_at(card.image.bytes, card.image).wrong, "");

    EXPECT_EQ(p.shared_write(kVolumeAt + 1, 1, Playing::kFrom), 0u);

    // What a pack's compiled entries say of the card: its files' sectors, whole ones.
    const std::vector<rt_entry> entries = {{0, 5000, 100, 500, RT_KIND_SD, 0},  {100, 7000, 512, 0, RT_KIND_SD, 0},
                                           {700, 5002, 1024, 0, RT_KIND_SD, 0}, {5000, 9, 99, 0, RT_KIND_USB, 0},
                                           {6000, 9, 99, 0, RT_KIND_ZERO, 0},   {7000, 8, 99, 0, RT_KIND_DISC, 0}};
    const std::vector<Fragment> places = card_places(entries);
    EXPECT_EQ(places.size(), 2u);
    EXPECT_TRUE(places[0].sector == 5000 && places[0].sector_count == 4);
    EXPECT_TRUE(places[1].sector == 7000 && places[1].sector_count == 1);
    EXPECT_TRUE(card_places({}).empty());
}

// Only the volume's last cluster is free: a save takes it, to its last sector, and the next has no room.
void test_full_card() {
    Card card;
    const Look before = look_at(card.image.bytes, card.image);
    for (u32 cluster = 2; cluster < kClusters + 1; ++cluster) {
        if (before.used.count(cluster) != 0) continue;
        for (u32 copy = 0; copy < 2; ++copy)
            for (u32 i = 0; i < 4; ++i)
                card.image.bytes[(kVolumeAt + card.image.reserved + copy * card.image.fat_sectors) * 512 + cluster * 4 + i] =
                    i == 3 ? 0x0F : i == 0 ? 0xF7 : 0xFF;  // bad ones, which nobody takes
    }
    Playing p(card, card.read_only);
    const int fd = p.open("banner.bin");
    EXPECT_EQ(p.seek(fd, 0, 2), 700);
    EXPECT_EQ(p.write(fd, 1300, 8), 1300);
    EXPECT_TRUE(p.write(fd, 512, 9) < 0);
    const iosrt_state state = p.state();
    EXPECT_TRUE(state.shared.writes == 0 && state.shared.failed_writes == 0);
    Bytes wanted = numbered(700, 6);
    for (const u8 byte : numbered(1300, 8)) wanted.push_back(byte);
    const std::size_t last = card.image.cluster_lba(kClusters + 1) * 512;
    EXPECT_TRUE(std::equal(wanted.begin() + 1024, wanted.end(), card.image.bytes.begin() + static_cast<std::ptrdiff_t>(last)));
    EXPECT_EQ((last + 1024) / 512, std::size_t{kVolumeAt} + card.image.total_sectors);
}

// --- through the runtime's own hooks -------------------------------------------------------

std::string g_said;  // what IOS was asked, in order

// The game's own Reset (rt_reset_on_os_restart) writes its request with the game's IOS_Ioctlv.
constexpr u32 kRequestCluster = 640;
constexpr u32 kCardSerial = 0x0718ABCD;
struct ResetTest {
    Card card;
    Playing play;
    std::vector<std::string> args;
    Bytes armed, idle, before;
    u32 sector;

    ResetTest() : play(card, card.read_only), sector(static_cast<u32>(card.image.cluster_lba(kRequestCluster))) {
        HeadlessLaunch launch;
        launch.game = "SMNP01";
        launch.path = "sd:/wbfs/a game.rvz";
        launch.from = "sd";
        launch.reset = true;
        args = headless_launch_arguments(launch);
        EXPECT_TRUE(add_piece_request(args, kCardSerial));
        EXPECT_TRUE(add_piece_request(args, kCardSerial));  // a second start of the same game asks once as well
        RestartCios cios;
        std::string why;
        EXPECT_TRUE(restart_request_sectors(args, 58, 512, armed, idle, cios, why));
        EXPECT_TRUE(cios == RestartCios::Unchanged);
        card.image.write_data({kRequestCluster}, idle);
        before = card.image.bytes;

        Room& room = play.room;
        room.context.sdio_fd = 5;
        room.context.restart.block = low(&room.restart);
        room.context.restart.lba = sector;
        room.context.restart.open_sync = room.context.restart.close_sync = room.context.restart.ioctlv_sync = 1;
        std::copy(armed.begin(), armed.end(), room.restart.armed);
        std::copy(idle.begin(), idle.end(), room.restart.idle);
        rt_host_restart_block = &room.restart;
        rt_host_fs_open_sync = [](const char*, u32) -> std::int32_t { return g_said += 'O', 9; };
        rt_host_fs_close_sync = [](std::int32_t) -> std::int32_t { return g_said += 'C', 0; };
        rt_host_fs_ioctlv_sync = [](std::int32_t fd, u32 request, u32 in, u32 out, rt_ioctlv* vec) -> std::int32_t {
            if (request != RT_SDHC_WRITE) return g_said += 'L', -1;  // the channel's start: no channel
            g_said += 'W';
            EXPECT_TRUE(fd == 5 && in == 3 && out == 0);
            u32 where, count;
            std::memcpy(&where, static_cast<const u8*>(HighAddress(vec[0].data)), 4);
            std::memcpy(&count, static_cast<const u8*>(HighAddress(vec[1].data)), 4);
            EXPECT_EQ(vec[2].len, count * 512);
            return g_playing->send(where, count, vec[2].data);
        };
        g_playing = &play;
        g_said.clear();
    }
    ~ResetTest() {
        rt_host_restart_block = nullptr;
        rt_host_fs_open_sync = nullptr;
        rt_host_fs_close_sync = nullptr;
        rt_host_fs_ioctlv_sync = nullptr;
        g_playing = nullptr;
    }
    u32 reset() { return rt_reset_on_os_restart(&play.room.context); }
    Bytes request() const {
        const auto at = card.image.bytes.begin() + static_cast<std::ptrdiff_t>(std::size_t{sector} * 512);
        return Bytes(at, at + 512);
    }
};

void test_reset(bool in_cache) {
    Slot::usual_answers_in_cache = in_cache;
    {  // Out by the game's own way to the Wii Menu, which RiftWii's channel is in the place of.
        ResetTest t;
        t.play.room.context.restart.return_to_menu = 0x80271000;
        EXPECT_EQ(t.reset(), 0x80271000u);
        EXPECT_EQ(g_said, "W");
        EXPECT_TRUE(t.request() == t.armed && t.armed != t.idle);
        EXPECT_TRUE(only_there(t.before, t.card.image.bytes, {t.sector}));
        // What the next start finds there: a RiftWii without the piece takes none of it.
        std::vector<std::string> args;
        const Bytes text = t.request();
        EXPECT_TRUE(launch_lines_from_text(std::string(text.begin(), text.end()), args));
        HeadlessLaunch launch;
        std::string error;
        EXPECT_FALSE(parse_headless_launch(args, launch, error));
        PieceRequest request;
        EXPECT_FALSE(take_piece_request(args, kCardSerial + 1, request, error) || request.card != 0);
        EXPECT_TRUE(has_piece_request(args) && take_piece_request(args, kCardSerial, request, error));
        EXPECT_TRUE(request.game == "SMNP01" && request.card == kCardSerial);
        EXPECT_FALSE(has_piece_request(args) || take_piece_request(args, kCardSerial, request, error));
        EXPECT_TRUE(parse_headless_launch(args, launch, error));
        EXPECT_TRUE(launch.reset && launch.game == "SMNP01" && launch.from == "sd" && launch.path == "sd:/wbfs/a game.rvz");
        args.clear();
        EXPECT_FALSE(launch_lines_from_text(std::string(t.idle.begin(), t.idle.end()), args));
    }
    {  // The channel does not start: the request is taken back, unless the test switch keeps it.
        ResetTest t;
        EXPECT_EQ(t.reset(), 0u);
        EXPECT_EQ(g_said, "OWLCW");
        EXPECT_TRUE(t.request() == t.idle);
    }
    {
        ResetTest t;
        t.play.room.context.restart.keep = 1;
        EXPECT_EQ(t.reset(), 0u);
        EXPECT_TRUE(t.request() == t.armed);
    }
    // The write goes wrong: the channel is never started, and nothing is written after it.
    for (const After after : {After::Refused, After::Silent, After::Gone}) {
        for (const u32 done : {0u, 1u}) {
            if (after == After::Refused && done != 0) continue;
            ResetTest t;
            t.play.room.context.restart.return_to_menu = 0x80271000;
            t.play.slot.on_write = [&](u32, u32) -> Slot::Outcome { return {done, after}; };
            EXPECT_EQ(t.reset(), 0u);
            EXPECT_EQ(g_said, "WW");  // the second one takes it back, which the piece refuses
            EXPECT_EQ(t.play.slot.writes.size(), after == After::Refused ? 3u : 1u);
            EXPECT_TRUE(t.request() == (done != 0 ? t.armed : t.idle));
            EXPECT_TRUE(only_there(t.before, t.card.image.bytes, {t.sector}));
            t.play.slot.gone = false;
            EXPECT_EQ(t.play.state().card.writes_stopped, 1u);
        }
    }
}

// A pack's downloadable content: the runtime answers the game's requests to /dev/es from the card.
void test_dlc(bool in_cache) {
    Slot::usual_answers_in_cache = in_cache;
    Card card;
    const Bytes content = numbered(5 * 1024 + 77, 60);
    Bytes pack = folder_start(kPack);
    add(pack, fatimg::short_entry("PRIVATE    ", 0x10, 650, 0));
    card.image.write_dir({kPack}, pack);
    const auto folder = [&](u32 self, const char* name, u32 inside) {
        Bytes out = folder_start(self);
        add(out, fatimg::short_entry(name, 0x10, inside, 0));
        card.image.write_dir({self}, out);
    };
    folder(650, "WII        ", 651);
    folder(651, "DATA       ", 652);
    folder(652, "SZJE       ", 653);
    Bytes songs = folder_start(653);
    add(songs, card.file("007     BIN", clusters(660, 6), static_cast<u32>(content.size()), 60));
    card.image.write_dir({653}, songs);
    std::vector<Fragment> read_only = card.read_only;
    read_only.push_back({card.image.cluster_lba(660), 12});
    const Bytes before = card.image.bytes;
    Playing p(card, read_only);
    Room& room = p.room;

    // The title's list of one content, twice, as the loader stages it, and its file's name.
    Bytes tmd(0x1E4 + 36, 0);
    put32(tmd, 0, 0x00010001);
    put32(tmd, 0x18C, 0x00010005);
    put32(tmd, 0x190, 0x735A4A45);
    tmd[0x1DF] = 1;
    put32(tmd, 0x1E4, 0x107);
    tmd[0x1E9] = 7;
    put32(tmd, 0x1E4 + 12, static_cast<u32>(content.size()));
    std::copy(tmd.begin(), tmd.end(), room.staged);
    std::copy(tmd.begin(), tmd.end(), room.staged + tmd.size());
    std::memcpy(room.staged + 2 * tmd.size(), "007.bin", 7);
    rtdlc_title title{};
    title.title = 0x735A4A45;
    title.count = 1;
    title.tmd_size = title.card_size = title.card_offset = static_cast<u32>(tmd.size());

    rt_fs_state& state = room.state;
    // On the console the table is in the runtime's block too: any address will do for a pointer.
    rtdlc_init(&state.dlc, "/pack", &title, 1, room.staged);
    rt_host_fs_open_sync = [](const char*, u32) -> std::int32_t { return 5; };
    rt_host_fs_close_sync = [](std::int32_t) -> std::int32_t { return 0; };

    HighAddress args[8];
    u32 result = 0;
    args[0] = p.path(0, "/dev/es");
    args[1] = 1u;
    EXPECT_EQ(rt_on_ipc(&room.context, RT_IPC_SYNC(1), args, &result), 1);
    EXPECT_EQ(result, 5u);
    const auto es = [&](u32 request, const std::vector<Bytes>& ins, u32 out_bytes) {
        u8* at = room.game;
        u32 count = 0;
        for (const Bytes& in : ins) {
            std::copy(in.begin(), in.end(), at);
            room.vectors[count++] = {low(at), static_cast<u32>(in.size())};
            at += 0x100;
        }
        if (out_bytes != 0) room.vectors[count] = {low(room.game + 0x1000), out_bytes};
        args[0] = 5u;
        args[1] = request;
        args[2] = static_cast<u32>(ins.size());
        args[3] = out_bytes != 0 ? 1u : 0u;
        args[4] = low(room.vectors);
        result = 0xDEAD;
        EXPECT_EQ(rt_on_ipc(&room.context, RT_IPC_SYNC(7), args, &result), 1);
        return static_cast<std::int32_t>(result);
    };
    const Bytes id = {0, 1, 0, 5, 0x73, 0x5A, 0x4A, 0x45}, handle = {0x50, 0, 0, 0};
    EXPECT_EQ(es(0x24, {id, Bytes(0xD8, 0), {0, 0, 0, 7}}, 0), 0x50000000);
    const u32 all = static_cast<u32>(content.size());
    EXPECT_EQ(es(0x0A, {handle}, 0x3000), static_cast<int>(all));
    EXPECT_TRUE(std::equal(content.begin(), content.end(), room.game + 0x1000));
    EXPECT_EQ(es(0x23, {handle, {0, 0, 2, 1}, {0, 0, 0, 0}}, 0), 0x201);
    EXPECT_EQ(es(0x0A, {handle}, 700), 700);
    EXPECT_TRUE(std::equal(content.begin() + 0x201, content.begin() + 0x201 + 700, room.game + 0x1000));
    EXPECT_TRUE(p.slot.writes.empty() && card.image.bytes == before && state.failures == 0);

    // A pack's code can't write into it, and the game's save beside it works.
    const int fd = p.open_path("file/pack/private/wii/data/szje/007.bin", 3);
    EXPECT_TRUE(fd >= 0 && p.write(fd, 512, 1) < 0);
    EXPECT_TRUE(p.slot.writes.empty() && card.image.bytes == before);
    p.close(fd);
    EXPECT_EQ(p.create("new.bin"), 0);

    // The card is out: the read fails, and no stale bytes pass for the song.
    p.slot.gone = true;
    EXPECT_EQ(es(0x23, {handle, {0, 0, 0, 0}, {0, 0, 0, 0}}, 0), 0);
    EXPECT_TRUE(es(0x0A, {handle}, 0x1000) < 0);
    p.slot.gone = false;
    rt_host_fs_open_sync = nullptr;
    rt_host_fs_close_sync = nullptr;
    g_playing = nullptr;
}

// --- one write goes wrong ----------------------------------------------------------------

enum class Way {
    Once,    // the card refuses it once: the piece sends it again
    Refused, // and every time
    Lost,    // it is on the card, whole, but nobody hears so, and the card says nothing more but what it is asked to read
    Torn,    // the same with only the first half of it
    Pulled,  // the card is out of its slot, with nothing of the write
    PulledTorn
};

bool sector_mix(const Bytes& now, const Bytes& old, const Bytes& fresh) {
    for (std::size_t at = 0; at < now.size(); at += 512) {
        const std::size_t end = std::min(at + 512, now.size());
        const auto same = [&](const Bytes& other) {
            for (std::size_t i = at; i < end; ++i)
                if (i < other.size() && now[i] != other[i]) return false;
            return at < other.size();
        };
        if (!same(old) && !same(fresh)) return false;
    }
    return true;
}

// What the FAT code promises of the files when a step was cut: all others are as they were,
// and those of the step are as described. Empty when it holds.
std::string broken_promise(const Step& step, const Tree& old, const Tree& fresh, const Look& now) {
    Tree left = now.tree, before = old;
    const auto take = [&](Tree& from, const std::string& name) {
        const auto it = from.find(name);
        if (it == from.end()) return std::pair<bool, Found>(false, {});
        std::pair<bool, Found> out(true, it->second);
        from.erase(it);
        return out;
    };
    const auto a = take(left, step.file), was = take(before, step.file);
    const auto b = take(left, step.to), to_was = take(before, step.to);
    if (!(left == before)) return "another file changed";
    const auto wanted = [&](const std::string& name) {
        const auto it = fresh.find(name);
        return it == fresh.end() ? Found{} : it->second;
    };
    const bool twice = !now.twice.empty();
    if (twice && step.kind != Kind::Rename && step.kind != Kind::Replace) return "one file under two names";
    switch (step.kind) {
    case Kind::Create: return !a.first || a.second == wanted(step.file) ? "" : "a new file that is not empty";
    case Kind::Folder: return !a.first || a.second == wanted(step.file) ? "" : "a new folder that is wrong";
    case Kind::Write: {
        if (!a.first) return "the file is gone";
        const Found is = wanted(step.file);
        if (a.second.size != was.second.size && a.second.size != is.size) return "a size of its own";
        return sector_mix(a.second.data, was.second.data, is.data) ? "" : "bytes that nobody wrote";
    }
    case Kind::Log: return a.first && sector_mix(a.second.data, was.second.data, wanted(step.file).data) ? "" : "the log";
    case Kind::Delete: return !a.first || a.second == was.second ? "" : "a deleted file that changed";
    case Kind::Empty:
        // Deleted and made again: old, gone, or empty.
        return !a.first || a.second == was.second || a.second.size == 0 ? "" : "neither old nor empty";
    case Kind::Rename:
        if (a.first && !(a.second == was.second)) return "the old name's file changed";
        if (b.first && !(b.second == was.second)) return "the new name's file is not it";
        return a.first || b.first ? "" : "gone under both names";
    case Kind::Replace:
        // The old save is deleted first. The new one is whole under one name or the other all the time.
        if (a.first && !(a.second == was.second)) return "the new save changed";
        if (b.first && !(b.second == was.second) && !(b.second == to_was.second)) return "neither of the saves";
        return a.first || (b.first && b.second == was.second) ? "" : "the new save is gone";
    case Kind::Reads: break;
    }
    return "a step that writes nothing";
}

struct Count {
    u32 cuts = 0, lost = 0, twice = 0, loose = 0, long_chains = 0, fats = 0;
};

void cut_at(const Reference& reference, u32 at, Way way, bool in_cache, Count& count) {
    Slot::usual_answers_in_cache = in_cache;
    Card card;
    const Bytes before = card.image.bytes;
    Playing p(card, card.read_only);
    const bool pulled = way == Way::Pulled || way == Way::PulledTorn;
    p.slot.on_write = [&](u32, u32 blocks) -> Slot::Outcome {
        const u32 number = static_cast<u32>(p.slot.writes.size()) - 1;
        switch (way) {
        case Way::Once: return number == at ? Slot::Outcome{0, After::Refused} : Slot::Outcome{blocks, After::Fine};
        case Way::Refused: return number >= at ? Slot::Outcome{0, After::Refused} : Slot::Outcome{blocks, After::Fine};
        case Way::Lost: return number == at ? Slot::Outcome{blocks, After::Silent} : Slot::Outcome{blocks, After::Fine};
        case Way::Torn: return number == at ? Slot::Outcome{blocks / 2, After::Silent} : Slot::Outcome{blocks, After::Fine};
        case Way::Pulled: return number == at ? Slot::Outcome{0, After::Gone} : Slot::Outcome{blocks, After::Fine};
        case Way::PulledTorn: return number == at ? Slot::Outcome{blocks / 2, After::Gone} : Slot::Outcome{blocks, After::Fine};
        }
        return {0, After::Refused};
    };
    const std::vector<Step>& steps = session();
    int fd = -1;
    std::size_t cut = steps.size();
    std::size_t sent = 0;
    Bytes then;
    const std::string where = "write " + std::to_string(at) + ", way " + std::to_string(static_cast<int>(way));
    const auto expect = [&](bool good, const std::string& what) {
        if (good) return;
        std::cerr << "FAILED: " << where << ": " << what << std::endl;
        ++g_failures;
    };
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const int answer = steps[i].go(p, fd);
        if (way == Way::Once) {
            expect(answer >= 0, "step " + std::to_string(i) + " failed");
            continue;
        }
        if (cut == steps.size() && p.slot.writes.size() > at) {
            cut = i;
            sent = p.slot.writes.size();
            then = card.image.bytes;
        }
        // From the write that failed on nothing that needs one may look done.
        if (cut != steps.size() && mutates(steps[i])) expect(answer < 0, "step " + std::to_string(i) + " looked good");
    }
    ++count.cuts;
    if (way == Way::Once) {
        p.slot.on_write = nullptr;
        expect(card.image.bytes == reference.card, "the card is not as without the fault");
        expect(p.slot.writes.size() == reference.writes.back() + 1, "more than one more write");
        const iosrt_state state = p.state();
        expect(state.card.write_errors == 1 && state.card.writes_stopped == 0, "the piece's counts");
        return;
    }
    expect(cut != steps.size() && at >= reference.writes[cut] && at < reference.writes[cut + 1], "another step was cut");
    if (cut == steps.size()) return;
    // The game went on, and so did the runtime: not one more write, and not one more byte.
    expect(sent == at + (way == Way::Refused ? 3 : 1), "tries " + std::to_string(sent - at));
    expect(p.slot.writes.size() == sent && card.image.bytes == then, "a later write");
    p.slot.gone = false;
    const iosrt_state state = p.state();
    expect(state.card.writes_stopped == 1 && state.shared.written == at, "the piece's counts");
    expect(state.shared.writes == 0, "a write was refused");

    expect(only_there(before, then, may_change()), "a place that no write may go to");
    count.fats += fats_differ(then, card.image);
    expect(fats_differ(then, card.image) <= 1, "the FATs differ in more than a sector");
    for (u32 copy = 0; copy < 2; ++copy) {
        const Look look = look_at(then, card.image, copy);
        const std::string start = "FAT " + std::to_string(copy) + ", step " + std::to_string(cut) + ": ";
        expect(look.wrong.empty(), start + look.wrong);
        const std::string broken = broken_promise(steps[cut], reference.after[cut], reference.after[cut + 1], look);
        expect(broken.empty(), start + broken);
        if (copy != 0) continue;
        count.lost += look.lost != 0;
        count.twice += !look.twice.empty();
        count.loose += look.loose_names != 0;
        count.long_chains += look.long_chains != 0;
    }
    if (pulled) return;
    // Its game can still be read, and a card started anew is written again.
    EXPECT_EQ(p.shared_read(static_cast<u32>(card.image.cluster_lba(100)), 2, 0x00900000, 1024), 0u);
}

// Known, and not the piece's: where a folder has old names behind its end (no FAT code makes
// such a one, but BUG-17 was one), a new name that takes the last place before the next sector
// moves that end with a second write. Cut in between, the old names are back.
void test_old_names() {
    for (const bool pulled : {false, true}) {
        Card card;
        const std::size_t folder = card.image.cluster_lba(kSaves) * 512;
        for (u32 i = 15; i < 28; ++i) std::memset(&card.image.bytes[folder + i * 32], 0, 32);
        const Bytes old = fatimg::short_entry("OLDNAME BIN", 0x20, 0, 0);
        std::copy(old.begin(), old.end(), card.image.bytes.begin() + static_cast<std::ptrdiff_t>(folder + 512));
        Playing p(card, card.read_only);
        p.slot.on_write = [&](u32, u32 blocks) -> Slot::Outcome {
            if (pulled && p.slot.writes.size() == 2) return {0, After::Gone};
            return {blocks, After::Fine};
        };
        EXPECT_EQ(p.create("new.bin"), pulled ? RTFAT_EIO : RTFAT_OK);
        const Look look = look_at(card.image.bytes, card.image);
        EXPECT_EQ(look.wrong, "");
        EXPECT_EQ(look.tree.count("/SAVES/NEW.BIN"), 1u);
        EXPECT_EQ(look.tree.count("/SAVES/OLDNAME.BIN"), pulled ? 1u : 0u);
    }
}

void test_cuts(Way way, u32 part, u32 parts) {
    const Reference reference = play_well(true);
    Count count;
    for (u32 at = part; at < reference.writes.back(); at += parts) {
        cut_at(reference, at, way, true, count);
        cut_at(reference, at, way, false, count);
    }
    std::cout << count.cuts << " cuts, of which the FATs differ after " << count.fats << ", clusters are lost after "
              << count.lost << ", a chain is longer than its file after " << count.long_chains
              << ", a file has two names after " << count.twice << ", a long name has no file after " << count.loose
              << std::endl;
}

}  // namespace

int main(int argc, char** argv) {
    if (!TakeHighMemory(sizeof(Room) + 0x1000)) {
        std::cout << "no memory for the addresses that stand for those below 4 GiB; skipping" << std::endl;
        return 77;
    }
    if (argc == 5 && std::string(argv[1]) == "cuts") {
        const std::map<std::string, Way> ways = {{"once", Way::Once},     {"refused", Way::Refused},
                                                 {"lost", Way::Lost},     {"torn", Way::Torn},
                                                 {"pulled", Way::Pulled}, {"pulledtorn", Way::PulledTorn}};
        const auto way = ways.find(argv[2]);
        const u32 parts = static_cast<u32>(std::atoi(argv[4]));
        if (way == ways.end() || parts == 0) return 2;
        test_cuts(way->second, static_cast<u32>(std::atoi(argv[3])), parts);
    } else {
        test_session();
        test_read_only_files();
        test_full_card();
        test_old_names();
        for (const bool in_cache : {true, false}) {
            test_reset(in_cache);
            test_dlc(in_cache);
        }
    }
    if (g_failures == 0) std::cout << "All iospiecesaves tests passed." << std::endl;
    return g_failures == 0 ? 0 : 1;
}
