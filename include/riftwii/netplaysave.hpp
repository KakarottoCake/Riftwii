// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// A Wii game's save, packed into one bundle for Wii netplay
// (docs/WIINETPLAY.md, section 6). Two consoles with different saves split
// as soon as the game reads them (New Super Mario Bros. Wii goes to the
// world map on one and to a new game's opening on the other), so the host
// sends the save its own game is about to use, and every guest plays on a
// throwaway copy of it, as GameCube netplay does with the host's memory
// card. A guest's own save is never written.
//
// The bundle holds one game's data folder (`/title/<type>/<id>/data` on
// the Wii): its subfolders and files, with paths relative to that folder.
// Its fingerprint (net_save_print) lets a console that already has the same
// save skip the transfer.
//
// Only the format lives here, so the host tests cover it: reading the save
// from the Wii or the SD card, sending it and writing it out are the
// launcher's (wii/hooks/wiinethook.cpp). A guest writes what a bundle names
// onto its SD card, so net_save_check refuses anything but plain names
// inside the save folder before a single file is written.
namespace riftwii {

// "RWSV", a version byte, flags (none yet), two bytes kept at zero, the
// entry count (4 bytes), then the entries in save order (net_save_before).
// An entry is its kind (a byte), its path (a length byte and the path), and
// for a file its size (4 bytes) and bytes. Words are most significant byte
// first.
constexpr std::uint32_t kNetSaveMagic = 0x52575356u;  // "RWSV"
constexpr std::uint8_t kNetSaveVersion = 1;
constexpr std::size_t kNetSaveHeaderBytes = 12;

enum class NetSaveKind : std::uint8_t {
    Folder = 1,
    File = 2,
};

// A name in a path: at most 12 bytes, the NAND's own limit. A path: at
// most 64 bytes, names joined by '/'.
constexpr std::size_t kNetSaveNameBytes = 12;
constexpr std::size_t kNetSavePathBytes = 64;
// Far beyond any game's save (Mario Kart Wii's is about 2.8 MB in one
// file), and small enough for the launcher to hold in MEM2.
constexpr std::size_t kNetSaveMaxEntries = 1024;
constexpr std::size_t kNetSaveMaxBytes = 16u * 1024 * 1024;

// True for a name the NAND could hold and an SD card can take: 1 to 12
// bytes, not "." or "..", printable ASCII without '/', '\\', ':', '*', '?',
// '"', '<', '>' or '|'.
bool net_save_name_ok(std::string_view name);
// True for a path of such names joined by single '/', with no '/' at
// either end, at most kNetSavePathBytes.
bool net_save_path_ok(std::string_view path);
// The save order: name by name, each compared by its bytes, a folder
// before what it holds ("a" < "a/b" < "a.x"). It is the order of a walk
// that lists each folder's names sorted, so both consoles pack the same
// save alike and get the same fingerprint.
bool net_save_before(std::string_view a, std::string_view b);

// Builds a bundle. Entries must come in save order; add() is false (and
// the bundle unchanged) for one that doesn't, for a bad path, for a file
// whose folder was not added first, or past the limits; `error` says why
// in plain words.
class NetSaveWriter {
public:
    NetSaveWriter();
    bool add_folder(std::string_view path, std::string& error);
    bool add_file(std::string_view path, const void* bytes, std::size_t size, std::string& error);
    std::size_t entries() const { return entries_; }
    // The finished bundle; the writer can't be added to afterwards.
    std::vector<std::uint8_t> finish();

private:
    bool add(NetSaveKind kind, std::string_view path, std::size_t size, std::string& error);

    std::vector<std::uint8_t> out_;
    // The last path added, kept in place: a valid path is at most
    // kNetSavePathBytes, so recording it never asks for memory.
    char last_[kNetSavePathBytes] = {};
    std::size_t last_size_ = 0;
    NetSaveKind last_kind_ = NetSaveKind::Folder;
    std::size_t entries_ = 0;
};

// A save folder to pack, read through the console's own calls: the SD
// card or the Wii's NAND (wii/storage/netsavepack.cpp), or a test's files.
// Paths are relative to the save folder, "" for the folder itself.
class NetSaveSource {
public:
    virtual ~NetSaveSource() = default;
    struct Name {
        std::string name;
        bool folder = false;
    };
    // What `path` holds, in any order. A source leaves out what the game
    // can't see (FAT's hidden entries). False with `why` when it can't be
    // listed.
    virtual bool list(const std::string& path, std::vector<Name>& names, std::string& why) = 0;
    // A file's bytes. False with `why` when it can't be read.
    virtual bool read(const std::string& path, std::vector<std::uint8_t>& bytes, std::string& why) = 0;
};

// The whole save folder of `source`, packed in save order: each folder's
// names sorted by their bytes, a folder before what it holds. False with
// `why` when the folder can't be read, doesn't fit a bundle, or fails the
// check the other consoles run on arrival (net_save_check: a name netplay
// can't send, or two that differ only in case). Nothing is left out: the
// runtime shows a long SD name to the game by its short alias, so a skipped
// name could give the host's game a file the others' copies lack.
bool net_save_pack(NetSaveSource& source, std::vector<std::uint8_t>& bundle, std::string& why);

// One entry, read back from a bundle; it points into the bundle.
struct NetSaveEntry {
    NetSaveKind kind = NetSaveKind::Folder;
    std::string_view path;
    const std::uint8_t* data = nullptr;  // a file's bytes
    std::uint32_t size = 0;
};

// The whole bundle checked before any of it is used: header, entry count,
// every path (net_save_path_ok), save order with no path twice, every file
// inside a folder listed before it, sizes within the bundle, and nothing
// after the last entry. False with `error` in plain words.
bool net_save_check(const std::uint8_t* bytes, std::size_t size, std::string& error);

// Walks a bundle that passed net_save_check: `at` starts at
// net_save_first(bytes) and moves past each entry read. False at `end`.
const std::uint8_t* net_save_first(const std::uint8_t* bytes);
bool net_save_read(const std::uint8_t*& at, const std::uint8_t* end, NetSaveEntry& entry);

// The room a checked bundle takes once written to a card whose clusters
// are `cluster` bytes: each file rounded up to whole clusters, and a cluster
// for each folder.
std::uint64_t net_save_disk_bytes(const std::uint8_t* bytes, std::size_t size, std::uint32_t cluster);

// The bundle's fingerprint (FNV-1a over all of its bytes, as the pack
// check's net_pack_hash).
std::uint32_t net_save_print(const std::uint8_t* bytes, std::size_t size);
inline std::uint32_t net_save_print(const std::vector<std::uint8_t>& bundle) {
    return net_save_print(bundle.data(), bundle.size());
}

// What the host sends: its Miis (riftwii/miidb.hpp's list) in front of the
// save, so both go in one transfer: "RWMI", the list's length (4 bytes),
// the list, then the save's bundle.
constexpr std::uint32_t kNetSharedMagic = 0x52574D49u;  // "RWMI"
std::vector<std::uint8_t> net_shared_join(const std::vector<std::uint8_t>& miis, const std::vector<std::uint8_t>& save);
// The two parts, pointing into `bytes`. A bundle with no Miis in front is
// all save (miis stays null). False when the Miis run past the end.
struct NetShared {
    const std::uint8_t* miis = nullptr;
    std::size_t miis_size = 0;
    const std::uint8_t* save = nullptr;
    std::size_t save_size = 0;
};
bool net_shared_split(const std::uint8_t* bytes, std::size_t size, NetShared& out);

// The transfer, run after the setup and before the game loads
// (wii/hooks/wiinethook.cpp). The host offers its bundle's fingerprint and
// size; a guest or watcher that already has that bundle (last session's
// copy) answers at once that it has all of it, and the others are sent it
// in chunks. A receiver keeps only the next chunk it needs, so its status
// (how many bytes it has) is all the host needs to go on; the host sends a
// window of chunks past that and starts again from it when no status
// comes. When every console has it, the host says Done.
//
// A message: "RWSX", its kind, a byte kept at zero, the data's length (2
// bytes), the bundle's fingerprint, its size and an offset (4 bytes each),
// then a chunk's bytes (Data only). Words are most significant byte first.
constexpr std::uint32_t kNetSaveXferMagic = 0x52575358u;  // "RWSX"
constexpr std::size_t kNetSaveXferHeaderBytes = 20;
// Kept with the header under the pack check's 1400 bytes, so a message is
// never cut into IP fragments.
constexpr std::size_t kNetSaveChunkBytes = 1200;
constexpr std::size_t kNetSaveXferMaxBytes = kNetSaveXferHeaderBytes + kNetSaveChunkBytes;

enum class NetSaveMsg : std::uint8_t {
    Offer = 1,   // host: print, size
    Status = 2,  // receiver: print, size, offset = the bytes it has
    Data = 3,    // host: print, size, offset, the chunk
    Done = 4,    // host: print, size; every console has the save
};

struct NetSaveXfer {
    NetSaveMsg kind = NetSaveMsg::Offer;
    std::uint32_t print = 0;
    std::uint32_t size = 0;
    std::uint32_t offset = 0;
    const std::uint8_t* data = nullptr;
    std::uint16_t length = 0;
};

// Into `out` (at least kNetSaveXferMaxBytes); returns the message's size.
std::size_t encode_net_save_xfer(const NetSaveXfer& message, std::uint8_t* out);
// False for anything that isn't a whole, well-formed message.
bool decode_net_save_xfer(const void* bytes, std::size_t size, NetSaveXfer& out);

// The chunk of `bundle` at `offset` (at most kNetSaveChunkBytes), as a
// Data message.
NetSaveXfer net_save_chunk(const std::vector<std::uint8_t>& bundle, std::uint32_t print, std::uint32_t offset);

// A guest's or watcher's side.
class NetSaveReceiver {
public:
    enum class Step {
        Nothing,  // not for this transfer, or a chunk it already has or doesn't need yet
        Offered,  // a new offer: the caller may now try last session's copy (use_copy)
        Took,     // a chunk added
        Complete, // the whole bundle is in, checked
        Failed,   // `why` says why (no room, or a bundle that failed its check twice)
    };
    // Any message from the host.
    Step take(const NetSaveXfer& message, std::string& why);
    // Last session's copy (a bundle packed from the netplay folder): used
    // instead of a transfer when it is the offered one. True when it was.
    bool use_copy(std::vector<std::uint8_t>&& copy);
    bool offered() const { return offered_; }
    bool complete() const { return complete_; }
    bool done() const { return done_; }  // the host's Done came
    // The status to send: how far this console has got.
    NetSaveXfer status() const;
    std::uint32_t received() const { return static_cast<std::uint32_t>(bundle_.size()); }
    std::uint32_t size() const { return size_; }
    std::vector<std::uint8_t>& bundle() { return bundle_; }

private:
    void restart();

    bool offered_ = false;
    bool complete_ = false;
    bool done_ = false;
    std::uint32_t print_ = 0;
    std::uint32_t size_ = 0;
    unsigned failures_ = 0;
    std::vector<std::uint8_t> bundle_;
};

// The host's side for one guest or watcher: which chunks to send next.
class NetSaveSender {
public:
    // How many chunks may be on their way at once.
    static constexpr std::uint32_t kWindow = 32;
    NetSaveSender(std::uint32_t size) : size_(size) {}
    // A status from the receiver: true when it is news (the first one, more
    // than it ever had, or once a start from the beginning).
    bool status(std::uint32_t offset);
    // When no status came for a while: send again from what it has.
    void resend() { sent_ = acked_; }
    // The next offset to send, false when the window is full or all sent.
    bool next(std::uint32_t& offset);
    bool heard() const { return heard_; }
    bool complete() const { return heard_ && acked_ >= size_; }
    std::uint32_t acked() const { return acked_; }

private:
    std::uint32_t size_;
    std::uint32_t acked_ = 0;
    std::uint32_t furthest_ = 0;  // the highest status since the start, or since the one restart
    bool restarted_ = false;
    std::uint32_t sent_ = 0;
    bool heard_ = false;
};

// The transfer's timing, apart from the socket, so the host tests can run
// it on a made-up clock (tests/netplaysave_tests.cpp). The hook
// (wii/hooks/wiinethook.cpp) reads the socket, feeds in the clock and what
// came, and sends what these ask for. Times are in ticks of the console's
// clock, `ticks_per_sec` to the second; differences wrap like the clock.

// How long a console may go with no progress before it's given up on: as
// long as the netplay setup's own wait.
constexpr std::uint32_t kNetSaveStallSeconds = 30;
// The whole transfer, whatever arrives: a console that keeps the others
// waiting with messages that lead nowhere ends it too. The largest save at 27
// KB a second takes this long. A guest gives the host a minute more.
constexpr std::uint32_t kNetSaveLimitSeconds = 600;
// Seconds since the start, on a tick counter that starts over about every 70.
class NetSaveClock {
public:
    explicit NetSaveClock(std::uint32_t now) : last_(now) {}
    // Called often: at least once while the counter goes round.
    std::uint32_t seconds(std::uint32_t now, std::uint32_t ticks_per_sec) {
        ticks_ += static_cast<std::uint32_t>(now - last_);
        last_ = now;
        return static_cast<std::uint32_t>(ticks_ / ticks_per_sec);
    }

private:
    std::uint32_t last_;
    std::uint64_t ticks_ = 0;
};
// Up to three playing guests and two watchers.
constexpr unsigned kNetSaveMaxPeers = 5;

// Playing guests come first. Only watchers may be left behind.
class NetSaveHostRun {
public:
    // What step() asks the hook to send.
    class Outbox {
    public:
        virtual void offer(unsigned peer) = 0;
        virtual void chunk(unsigned peer, std::uint32_t offset) = 0;
        // A watcher that stopped answering, left out from here on.
        virtual void dropped(unsigned peer) { (void)peer; }

    protected:
        ~Outbox() = default;
    };
    enum class State {
        Sending,
        Done,    // every console left has the save: the hook sends Done
        Failed,  // a playing guest stopped answering
    };
    NetSaveHostRun(std::uint32_t size, unsigned peers, std::uint32_t now, std::uint32_t ticks_per_sec,
                   unsigned guests = 1);
    // A status from `peer`: true when that console has just got the whole
    // save. The hook feeds every status that came before calling step(),
    // so one that is waiting isn't taken for silence.
    bool status(unsigned peer, std::uint32_t offset, std::uint32_t now);
    State step(std::uint32_t now, Outbox& out);
    bool dropped(unsigned peer) const { return peer < count_ && peers_[peer].dropped; }
    unsigned peers() const { return count_; }

private:
    struct Peer {
        NetSaveSender sender{0};
        bool dropped = false;
        std::uint32_t offer_at = 0;     // the last offer (or, once it has the save, the last keep-alive)
        std::uint32_t resend_at = 0;    // the last resend
        std::uint32_t progress_at = 0;  // the last status that was news
    };
    bool passed(std::uint32_t now, std::uint32_t then, std::uint32_t ticks) const {
        return static_cast<std::uint32_t>(now - then) >= ticks;
    }

    NetSaveClock clock_;
    Peer peers_[kNetSaveMaxPeers];
    unsigned count_;
    unsigned guests_;
    std::uint32_t tps_;
};

// A guest's or watcher's side.
class NetSaveGuestRun {
public:
    enum class State {
        Waiting,
        Done,    // it has the save and may go on (end() says why)
        Failed,  // `why` says why
    };
    enum class End {
        None,
        Done,     // the host's Done came
        MovedOn,  // every Done was lost, but the host's setup check came
        Quiet,    // the host went quiet for longer than it waits for anyone
    };
    NetSaveGuestRun(std::uint32_t now, std::uint32_t ticks_per_sec);
    // A transfer message from the host.
    NetSaveReceiver::Step take(const NetSaveXfer& message, std::uint32_t now, std::string& why);
    // The host's setup check came: it sends that only once every console
    // has the save, so one that has it goes on.
    void host_moved_on() {
        if (receiver_.complete()) moved_on_ = true;
    }
    // Whether to send a status now (it then counts as sent): every 50 ms,
    // and at once every four chunks or at the end, so the host's window
    // keeps moving.
    bool status_due(std::uint32_t now);
    State check(std::uint32_t now, std::string& why);
    End end() const { return end_; }
    NetSaveReceiver& receiver() { return receiver_; }

private:
    bool passed(std::uint32_t now, std::uint32_t then, std::uint32_t ticks) const {
        return static_cast<std::uint32_t>(now - then) >= ticks;
    }

    NetSaveReceiver receiver_;
    NetSaveClock clock_;
    std::uint32_t tps_;
    std::uint32_t progress_at_;  // the offer, or the last chunk that was news
    std::uint32_t host_at_;      // the host's last transfer message
    std::uint32_t status_at_;
    std::uint32_t status_offset_ = 0;
    bool moved_on_ = false;
    End end_ = End::None;
};

}  // namespace riftwii
