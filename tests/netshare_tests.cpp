// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netshare.hpp"
#include "riftwii/netshare_client.hpp"
#include "riftwii/byteorder.hpp"
#include "riftwii/sha1.hpp"
#include "riftwii/smbsign.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using namespace riftwii;
using namespace riftwii::netshare;

namespace {

int failures = 0;
#define EXPECT(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

void big32(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) bytes[at + i] = static_cast<std::uint8_t>(value >> (24 - i * 8));
}

void little(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint64_t value, unsigned count = 4) {
    for (unsigned i = 0; i < count; ++i) bytes[at + i] = static_cast<std::uint8_t>(value >> (i * 8));
}

std::uint32_t get_little(const std::uint8_t* bytes) {
    return std::uint32_t(bytes[0]) | (std::uint32_t(bytes[1]) << 8) |
           (std::uint32_t(bytes[2]) << 16) | (std::uint32_t(bytes[3]) << 24);
}

void append32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    const auto at = bytes.size();
    bytes.resize(at + 4);
    big32(bytes, at, value);
}

void append_attrs(std::vector<std::uint8_t>& bytes, std::uint32_t type = 1) {
    for (auto value : {2u, 0x12u, 0x200000u, 24u, type, 1u, 17u, 0u, 0u, 0u}) append32(bytes, value);
}

Address parsed(const std::string& text) {
    Address address;
    std::string error;
    EXPECT(parse_address(text, address, error));
    return address;
}

void addresses() {
    Address address;
    std::string error;
    EXPECT(parse_address("smb://192.168.1.20/Games", address, error));
    EXPECT(address.host == "192.168.1.20" && address.share == "Games" && address.user.empty());
    EXPECT(parse_address("smb://user@server/Games/Title", address, error));
    EXPECT(address.user == "user" && address.password.empty() && address.folder == "Title");
    EXPECT(parse_address("smb://u%40ser:p%40ss%3Aword@server/My%20Games/folder%20one/", address, error));
    EXPECT(address.user == "u@ser" && address.password == "p@ss:word");
    EXPECT(address.share == "My Games" && address.folder == "folder one");
    EXPECT(address.label() == "smb://u%40ser@server/My%20Games");
    EXPECT(address.label().find("p@ss") == std::string::npos);
    EXPECT(parse_address("smb://user:@server/Games", address, error));
    EXPECT(address.password.empty());
    EXPECT(parse_address("nfs://server/export/path/folder%20one", address, error));
    EXPECT(address.protocol == Protocol::Nfs4 && address.folder == "export/path/folder one");
    EXPECT(address.label() == "nfs://server");
    EXPECT(parse_address("smb://host/Games/%E6%97%A5.iso", address, error));
    EXPECT(address.folder == u8"日.iso");
    // A slash is a share separator only when written as one.
    EXPECT(parse_address("smb://host/Team/Games", address, error));
    EXPECT(address.share == "Team" && address.folder == "Games");
    for (const auto* bad : {"", "http://host/share", "smb://host", "smb://host/", "smb://host:445/share",
             "smb://999.1.1.1/share", "smb://1.2.3/share", "smb://host/a/../b", "smb://host/a/%2e%2e",
             "smb://host/a/%00", "smb://host/a/%0A", "smb://host/a/%xx", "smb://host/a/%2",
             "smb://host/a//b", "smb://host/a/%5cb", "smb://host/a/c:d", "smb://@host/share",
             "smb://u:p@ss@host/share", "nfs://user@host/export", "nfs://host/../export", "smb://[::1]/share",
             "smb://a.-host/share", "smb://a-.host/share", "smb://u:%C3%A9@host/share",
             "smb://host/Games/%FF.iso", "nfs://host/export/%ED%A0%80", "smb://host/Games/%C0%AF",
             "smb://host/Team%2FGames", "nfs://host/export%2fgames"}) {
        EXPECT(!parse_address(bad, address, error));
        EXPECT(address.host.empty() && address.password.empty());
    }
    EXPECT(!parse_address("smb://" + std::string(32, 'u') + "@host/share", address, error));
    EXPECT(!parse_address("smb://u:" + std::string(32, 'p') + "@host/share", address, error));
    EXPECT(!parse_address("smb://host/" + std::string(256, 'a'), address, error));
    EXPECT(!parse_address(std::string(kMaxAddress + 1, 'a'), address, error));
    EXPECT(!parse_address(std::string("smb://u:p\0secret@host/share", 27), address, error));

    std::vector<Address> shares;
    std::vector<ConfigError> errors;
    EXPECT(parse_config("# comment\r\n\n smb://u:private@host/a \r\ninvalid private\n\tnfs://host/export\n", shares, errors, error));
    EXPECT(shares.size() == 2 && errors.size() == 1 && errors[0].line == 4);
    EXPECT(errors[0].reason.find("private") == std::string::npos);
    std::string many;
    for (std::size_t i = 0; i <= kMaxShares; ++i) many += "smb://host/a\n";
    EXPECT(parse_config(many, shares, errors, error));
    EXPECT(shares.size() == kMaxShares && errors.size() == 1 && errors[0].line == kMaxShares + 1);
    EXPECT(!parse_config(std::string(kMaxConfigBytes + 1, '#'), shares, errors, error));
}

void saved_addresses() {
    const Address smb = parsed("smb://u%40ser:private@host/My%20Games/wbfs/one");
    EXPECT(smb.menu_label() == "smb://u%40ser@host/My%20Games/wbfs/one");
    EXPECT(smb.label() == "smb://u%40ser@host/My%20Games");
    EXPECT(smb.menu_label().find("private") == std::string::npos);
    EXPECT(parsed("smb://host/Games").menu_label() == "smb://host/Games");
    EXPECT(parsed("nfs://host/export/one").menu_label() == "nfs://host/export/one");
    EXPECT(parsed("nfs://host/export/two").menu_label() == "nfs://host/export/two");
    EXPECT(parsed("nfs://host/export/a%40b").menu_label() == "nfs://host/export/a%40b");

    std::string encoded, error;
    for (const char* text : {"smb://u%40ser:p%25%3A%40%20@host/My%20Games/a%23b/c%25d",
                             "smb://host/Public", "smb://user:@host/Games",
                             "nfs://host/export/games%20here", "smb://host/Games/%E6%97%A5.iso"}) {
        const Address original = parsed(text);
        EXPECT(encode_address(original, encoded, error));
        Address restored;
        EXPECT(parse_address(encoded, restored, error));
        EXPECT(restored.protocol == original.protocol && restored.host == original.host);
        EXPECT(restored.user == original.user && restored.password == original.password);
        EXPECT(restored.share == original.share && restored.folder == original.folder);
    }
    Address address = parsed("smb://host/Games");
    address.user = "user";
    // Every printable credential character, including delimiters and a space.
    for (int value = 32; value < 127; ++value) {
        address.password.assign(1, static_cast<char>(value));
        EXPECT(encode_address(address, encoded, error));
        EXPECT(parsed(encoded).password == address.password);
    }
    for (const std::string& bad : {std::string(32, 'p'), std::string("bad\npassword"),
                                   std::string("bad\0password", 12), std::string("\xc3\xa9")}) {
        address.password = bad;
        EXPECT(!encode_address(address, encoded, error));
        EXPECT(encoded.empty() && error.find(bad) == std::string::npos);
    }
    address.password.clear();
    address.user.clear();
    address.password = "private";
    EXPECT(!encode_address(address, encoded, error));
    address.password.clear();
    address.host = "host:445";
    EXPECT(!encode_address(address, encoded, error));
    address.host = "host";
    address.folder = "../escape";
    EXPECT(!encode_address(address, encoded, error));
    address.folder = std::string(256, 'a');
    EXPECT(!encode_address(address, encoded, error));
    address.share = std::string(255, 'a');
    address.folder = std::string(255, 'b') + "/" + std::string(253, 'c') + "/dd";
    EXPECT(address.share.size() + 1 + address.folder.size() == kMaxPath);
    EXPECT(encode_address(address, encoded, error));
    EXPECT(parsed(encoded).folder == address.folder);
    address.folder += 'e';
    EXPECT(!encode_address(address, encoded, error));
    address.share = "Games";
    address.folder = std::string(230, ' ') + "/" + std::string(230, ' ') + "/" + std::string(230, ' ');
    EXPECT(!encode_address(address, encoded, error));
    address.folder = "a";
    for (std::size_t index = 1; index < kMaxDepth; ++index) address.folder += "/a";
    EXPECT(!encode_address(address, encoded, error));
    address.folder.clear();
    address.share.clear();
    address.protocol = Protocol::Nfs4;
    EXPECT(!encode_address(address, encoded, error));
}

void config_changes() {
    const std::string original = "# keep this\r\n\r\n  smb://u:secret@host/Games \t\r\ninvalid private line\n"
                                 "smb://host/Games";
    Address address = parsed("smb://player:new%40password@server/New%20Games/wbfs");
    std::string changed, error, encoded;
    EXPECT(encode_address(address, encoded, error));
    EXPECT(change_config(original, 3, &address, changed, error));
    EXPECT(changed == "# keep this\r\n\r\n  " + encoded + " \t\r\ninvalid private line\nsmb://host/Games");
    EXPECT(change_config(original, 3, nullptr, changed, error));
    EXPECT(changed == "# keep this\r\n\r\ninvalid private line\nsmb://host/Games");
    EXPECT(change_config(original, 5, nullptr, changed, error));
    EXPECT(changed == "# keep this\r\n\r\n  smb://u:secret@host/Games \t\r\ninvalid private line\n");
    EXPECT(change_config(original, 0, &address, changed, error));
    EXPECT(changed == original + "\r\n" + encoded + "\r\n");
    EXPECT(change_config("", 0, &address, changed, error));
    EXPECT(changed == encoded + "\n");
    EXPECT(!change_config(original, 4, &address, changed, error));
    EXPECT(!change_config(original, 99, nullptr, changed, error));
    EXPECT(!change_config(original, 0, nullptr, changed, error));
    std::vector<Address> addresses;
    std::vector<ConfigError> errors;
    std::vector<std::size_t> lines;
    EXPECT(parse_config(original, addresses, errors, error, &lines));
    EXPECT(lines == std::vector<std::size_t>({3, 5}));
    std::string full;
    for (std::size_t index = 0; index < kMaxShares; ++index) full += "smb://host/Games\n";
    EXPECT(!change_config(full, 0, &address, changed, error));
    EXPECT(change_config(full, 1, &address, changed, error));
    EXPECT(change_config(full, 1, nullptr, changed, error));
    const std::string large = "#" + std::string(kMaxConfigBytes - 2, 'a') + "\n";
    EXPECT(!change_config(large, 0, &address, changed, error));
    EXPECT(!change_config(large + "x", 0, &address, changed, error));
}

void names_and_limits() {
    EXPECT(valid_name("Title [RMCE01].iso"));
    EXPECT(valid_name(std::string(255, 'a')));
    for (const std::string& name : {std::string(), std::string("."), std::string(".."), std::string("a/b"),
             std::string("a\\b"), std::string("a:b"), std::string("a\0b", 3), std::string(256, 'a'), std::string("a\nb")}) {
        EXPECT(!valid_name(name));
    }
    EXPECT(valid_path("") && valid_path("a/b/c"));
    EXPECT(!valid_path("/a") && !valid_path("a/") && !valid_path("a//b") && !valid_path("a/../b"));
    std::string deep = "a";
    for (std::size_t i = 1; i < kMaxDepth; ++i) deep += "/a";
    EXPECT(valid_path(deep));
    EXPECT(!valid_path(deep + "/a"));
    std::vector<Entry> entries;
    for (std::size_t i = 0; i < kMaxEntries; ++i) entries.push_back({std::to_string(i), 0, false});
    std::string error;
    EXPECT(validate_listing(entries, error));
    entries.push_back({"overflow", 0, false});
    EXPECT(!validate_listing(entries, error));
    entries = {{"repeat", 0, false}, {"repeat", 0, true}};
    EXPECT(!validate_listing(entries, error));
    entries = {{"../escape.iso", 0, false}};
    EXPECT(!validate_listing(entries, error));
}

std::vector<std::uint8_t> disc(bool wii = true) {
    std::vector<std::uint8_t> bytes(0x100);
    std::memcpy(bytes.data(), "RMCE01", 6);
    std::memcpy(bytes.data() + 0x20, "A Wii game", 10);
    big32(bytes, wii ? 0x18 : 0x1c, wii ? kWiiMagic : kGameCubeMagic);
    return bytes;
}

class MemoryShare final : public Share {
public:
    struct Read {
        std::string path;
        std::uint64_t offset;
        std::size_t length;
    };
    std::map<std::string, std::vector<Entry>> folders;
    std::map<std::string, std::vector<std::uint8_t>> files;
    std::vector<std::string> listed;
    std::vector<Read> reads;
    bool connect(const Address&, std::string&) override { return true; }
    void disconnect() override {}
    bool list(const std::string& folder, std::vector<Entry>& out, std::string& error) override {
        listed.push_back(folder);
        const auto found = folders.find(folder);
        if (found == folders.end()) {
            error = "missing folder";
            return false;
        }
        out = found->second;
        return true;
    }
    bool stat(const std::string& path, Entry& out, std::string&) override {
        const auto found = files.find(path);
        if (found == files.end()) return false;
        out = {path, found->second.size(), false};
        return true;
    }
    bool read(const std::string& path, std::uint64_t offset, void* buffer,
              std::size_t length, std::string& error) override {
        reads.push_back({path, offset, length});
        const auto found = files.find(path);
        if (found == files.end() || offset > found->second.size() || length > found->second.size() - offset) {
            error = "short fake read";
            return false;
        }
        std::memcpy(buffer, found->second.data() + offset, length);
        return true;
    }
};

void collect_log(const std::string& message, void* context) {
    static_cast<std::vector<std::string>*>(context)->push_back(message);
}

bool stop_scan() { return true; }

void discovery() {
    MemoryShare share;
    share.files["loose.ISO"] = disc();
    share.files["folder/game.wbfs"].resize(1024);
    auto& wbfs = share.files["folder/game.wbfs"];
    std::memcpy(wbfs.data(), "WBFS", 4);
    big32(wbfs, 4, 200000);
    wbfs[8] = 9;
    wbfs[9] = 21;
    wbfs[12] = 1;
    const auto header = disc();
    std::copy(header.begin(), header.end(), wbfs.begin() + 512);
    share.files["gc.iso"] = disc(false);
    share.files["bad.iso"] = std::vector<std::uint8_t>(256);
    share.files["short.iso"] = std::vector<std::uint8_t>(12);
    share.files["split.wbfs"] = wbfs;
    share.folders[""] = {{"loose.ISO", 0x100000011ull, false}, {"folder", 0, true},
        {"gc.iso", 256, false}, {"bad.iso", 256, false}, {"short.iso", 12, false},
        {"split.wbfs", 1024, false}, {"split.WBF1", 8, false}, {"ignore.rvz", 128, false}};
    share.folders["folder"] = {{"game.wbfs", 1024, false}, {"nested", 0, true}};
    std::vector<Game> games;
    std::vector<std::string> logs;
    std::string error;
    const auto address = parsed("smb://u:secret@host/Games");
    EXPECT(discover(share, address, games, error, collect_log, &logs));
    EXPECT(games.size() == 2);
    if (games.size() == 2) {
        EXPECT(games[0].path == "loose.ISO" && games[0].size == 0x100000011ull);
        EXPECT(games[0].id == "RMCE01" && games[0].title == "A Wii game");
        EXPECT(games[1].path == "folder/game.wbfs" && games[1].format == Format::Wbfs);
        EXPECT(games[1].share.label() == "smb://u@host/Games");
    }
    EXPECT(share.listed == std::vector<std::string>({"", "folder"}));
    EXPECT(logs.size() == 6);
    for (const auto& message : logs) EXPECT(message.find("secret") == std::string::npos);
    EXPECT(!discover(share, address, games, error, nullptr, nullptr, stop_scan));
    EXPECT(games.empty());
    share.folders[""] = {{"../bad.iso", 100, false}};
    EXPECT(!discover(share, address, games, error));
    EXPECT(games.empty());
    share.folders[""] = {};
    for (std::size_t i = 0; i < 5; ++i) {
        const auto folder = std::to_string(i);
        share.folders[""].push_back({folder, 0, true});
        for (std::size_t j = 0; j < kMaxEntries; ++j) share.folders[folder].push_back({std::to_string(j), 0, false});
    }
    EXPECT(!discover(share, address, games, error));
    EXPECT(error.find("16384") != std::string::npos);
}

// Only the uncompressed file/disc headers and one partition entry are
// needed for discovery. These are independently sealed like RVZ files.
std::vector<std::uint8_t> rvz_header(std::uint32_t chunk = kRvzTestedChunk,
                                     RvzMethod method = RvzMethod::Zstd, bool gamecube = false) {
    constexpr std::size_t disc_at = 0x48;
    constexpr std::size_t parts_at = disc_at + 0xdc;
    std::vector<std::uint8_t> bytes(parts_at + (gamecube ? 0 : 0x30));
    std::memcpy(bytes.data(), "RVZ\x01", 4);
    big32(bytes, 4, kRvzVersion);
    big32(bytes, 8, kRvzVersion);
    big32(bytes, 0x0c, 0xdc);
    big32(bytes, 0x28, 0x200000);
    big32(bytes, 0x30, static_cast<std::uint32_t>(bytes.size()));
    big32(bytes, disc_at, gamecube ? 1 : 2);
    big32(bytes, disc_at + 4, static_cast<std::uint32_t>(method));
    big32(bytes, disc_at + 8, 5);
    big32(bytes, disc_at + 12, chunk);
    const auto header = disc(!gamecube);
    std::copy_n(header.begin(), kDiscHeaderBytes, bytes.begin() + disc_at + 0x10);
    if (!gamecube) {
        big32(bytes, disc_at + 0x90, 1);
        big32(bytes, disc_at + 0x94, 0x30);
        big32(bytes, disc_at + 0x9c, parts_at);
        const auto parts_hash = sha1(bytes.data() + parts_at, 0x30);
        std::copy(parts_hash.begin(), parts_hash.end(), bytes.begin() + disc_at + 0xa0);
    }
    const auto disc_hash = sha1(bytes.data() + disc_at, 0xdc);
    std::copy(disc_hash.begin(), disc_hash.end(), bytes.begin() + 0x10);
    const auto file_hash = sha1(bytes.data(), 0x34);
    std::copy(file_hash.begin(), file_hash.end(), bytes.begin() + 0x34);
    return bytes;
}

void rvz_discovery() {
    MemoryShare share;
    share.files["good.RVZ"] = rvz_header();
    share.files["folder/risk.rvz"] = rvz_header(256 * 1024);
    share.files["refused.rvz"] = rvz_header(kRvzTestedChunk, RvzMethod::Bzip2);
    share.files["gc.rvz"] = rvz_header(kRvzTestedChunk, RvzMethod::None, true);
    share.files["damaged.rvz"] = rvz_header();
    share.files["damaged.rvz"][0x60] ^= 1;
    share.files["short.rvz"] = std::vector<std::uint8_t>(12);
    share.files["incomplete.rvz"] = rvz_header();
    share.files["extra.rvz"] = rvz_header();
    share.folders[""] = {{"folder", 0, true}};
    for (const auto& file : share.files) {
        if (file.first.find('/') != std::string::npos) continue;
        auto size = file.second.size();
        if (file.first == "incomplete.rvz") --size;
        if (file.first == "extra.rvz") ++size;
        share.folders[""].push_back({file.first, size, false});
    }
    share.folders["folder"] = {{"risk.rvz", share.files["folder/risk.rvz"].size(), false}};
    std::vector<Game> games;
    std::vector<std::string> logs;
    std::string error;
    EXPECT(discover(share, parsed("nfs://host/export"), games, error, collect_log, &logs));
    EXPECT(games.size() == 5);
    std::map<std::string, Game> by_path;
    for (const auto& game : games) by_path[game.path] = game;
    EXPECT(by_path.count("good.RVZ") == 1);
    EXPECT(by_path["good.RVZ"].format == Format::Rvz);
    EXPECT(by_path["good.RVZ"].id == "RMCE01" && by_path["good.RVZ"].title == "A Wii game");
    EXPECT(by_path["good.RVZ"].rvz_support == RvzSupport::Supported);
    EXPECT(by_path["good.RVZ"].rvz_reasons.empty() && !by_path["good.RVZ"].gamecube);
    EXPECT(by_path["folder/risk.rvz"].rvz_support == RvzSupport::AtOwnRisk);
    EXPECT(!by_path["folder/risk.rvz"].rvz_reasons.empty());
    EXPECT(by_path["refused.rvz"].rvz_support == RvzSupport::Unsupported);
    EXPECT(!by_path["refused.rvz"].rvz_reasons.empty());
    EXPECT(by_path["gc.rvz"].gamecube);
    EXPECT(by_path["extra.rvz"].rvz_support == RvzSupport::Unsupported);
    EXPECT(!by_path["extra.rvz"].rvz_reasons.empty());
    EXPECT(by_path.count("damaged.rvz") == 0 && by_path.count("short.rvz") == 0);
    EXPECT(by_path.count("incomplete.rvz") == 0);
    EXPECT(logs.size() == 3);
    std::vector<MemoryShare::Read> good_reads;
    for (const auto& read : share.reads) {
        EXPECT(read.length <= 0x1000);
        if (read.path == "good.RVZ") good_reads.push_back(read);
    }
    EXPECT(good_reads.size() == 3);
    if (good_reads.size() == 3) {
        EXPECT(good_reads[0].offset == 0 && good_reads[0].length == 0x48);
        EXPECT(good_reads[1].offset == 0x48 && good_reads[1].length == 0xdc);
        EXPECT(good_reads[2].offset == 0x124 && good_reads[2].length == 0x30);
    }

    Game game = by_path["good.RVZ"];
    const auto key = game_key(game);
    EXPECT(key.size() == 68 && key.find("net-") == 0);
    game.share.password = "private";
    EXPECT(game_key(game) == key);
    game.path = "other.rvz";
    EXPECT(game_key(game) != key);
    game = by_path["good.RVZ"];
    game.share.folder = "other";
    EXPECT(game_key(game) != key);
    game.share.host = "other-host";
    EXPECT(game_key(game) != key);
    game = by_path["good.RVZ"];
    game.share.host = "other-host";
    EXPECT(game_key(game) != key);
    game = by_path["good.RVZ"];
    game.share.protocol = Protocol::Smb2;
    game.share.share = "Games";
    EXPECT(game_key(game) != key);
}

// A socket-shaped fake. Replies are canned protocol structures; request
// IDs and offsets are read from the real upstream clients' requests.
class Server final : public Transport {
public:
    Protocol protocol = Protocol::Smb2;
    bool connected = false;
    bool broken = false;
    bool timeout = false;
    bool oversized = false;
    bool challenge = false;
    bool bad_challenge = false;
    bool bad_directory = false;
    bool bad_attributes = false;
    bool long_challenge = false;
    bool saw_auth = false;
    bool saw_high_offset = false;
    bool fail_send = false;
    bool unicode_name = false;
    std::uint16_t refused_command = 0xffff;
    std::uint32_t refused_status = 0;
    std::uint32_t nfs_status = 0;
    ConnectFailure connection_failure = ConnectFailure::None;
    std::vector<std::uint8_t> reply;
    std::size_t position = 0;
    std::uint64_t clock = 0;
    unsigned directories = 0;
    std::int32_t socket = -1;  // What release_socket gives, once.
    std::uint32_t smb_max_read = 0x800000;  // NEGOTIATE's MaxReadSize (Samba's 8 MiB)
    bool released = false;
    std::uint64_t last_smb_message = 0;
    std::uint32_t last_xid = 0;
    // SMB signing (#715): the server works the session key out of the
    // AUTHENTICATE message as a real one does ([MS-NLMP] 3.2.5.1.2).
    bool require_signing = false;
    bool key_exchange = false;
    bool guest = false;
    bool corrupt_signature = false;  // replies after the login
    bool unsigned_replies = false;   // replies after the login
    bool has_random = true;
    bool lenient_guest = false;  // Samba: a guest may go on unsigned
    std::string password = "p";
    bool have_key = false;
    SmbKey signing_key{};
    std::uint32_t auth_flags = 0;
    unsigned signed_requests = 0;
    unsigned unsigned_requests = 0;  // after the login, while it has a key

    bool random_bytes(std::uint8_t* out, std::size_t length) override {
        if (!has_random) return false;
        for (std::size_t i = 0; i < length; ++i) out[i] = static_cast<std::uint8_t>(0x40 + i);
        return true;
    }

    // The server's half of the key: NTOWFv2 from its own copy of the
    // password, NTProofStr from the NT response, and the exported key
    // decrypted from EncryptedRandomSessionKey when it was exchanged.
    void learn_key(const std::uint8_t* request, std::size_t length) {
        const auto* blob = request + 4 + 0x58;
        EXPECT(length >= 4 + 0x58 + 72 && std::memcmp(blob, "NTLMSSP\0", 8) == 0 && blob[8] == 3);
        const auto field = [&](std::size_t at, std::uint32_t& offset) {
            offset = get_little(blob + at + 4);
            return static_cast<std::uint32_t>(blob[at] | (blob[at + 1] << 8));
        };
        std::uint32_t nt_at, domain_at, user_at, key_at;
        const auto nt_length = field(20, nt_at);
        const auto domain_length = field(28, domain_at);
        const auto user_length = field(36, user_at);
        const auto key_length = field(52, key_at);
        auth_flags = get_little(blob + 60);
        EXPECT(nt_length >= 16);
        std::string user;
        for (std::uint32_t i = 0; i < user_length; i += 2) user += static_cast<char>(blob[user_at + i]);
        std::uint8_t ntowfv2[16];
        std::uint8_t session_key[16];
        rift_ntlm_ntowfv2(user.c_str(), password.c_str(), blob + domain_at, static_cast<int>(domain_length), ntowfv2);
        rift_ntlm_session_base_key(ntowfv2, blob + nt_at, session_key);
        if (auth_flags & 0x40000000) {
            EXPECT(key_length == 16);
            std::uint8_t exported[16];
            std::memcpy(exported, blob + key_at, 16);
            rift_ntlm_rc4(session_key, 16, exported, 16);
            std::memcpy(session_key, exported, 16);
        } else {
            EXPECT(key_length == 0);
        }
        signing_key = smb30_signing_key(session_key);
        have_key = !guest;
    }

    bool connect(const std::string&, std::uint16_t port, int, std::string& error) override {
        if (connection_failure != ConnectFailure::None) {
            // Deliberately contains "user": classification must not read it.
            error = "cannot find the address of user-nas";
            return false;
        }
        protocol = port == 445 ? Protocol::Smb2 : Protocol::Nfs4;
        connected = true;
        directories = 0;
        return true;
    }
    ConnectFailure connect_failure() const override { return connection_failure; }
    // A given-up socket is someone else's: closing the transport leaves it.
    void close() override {
        if (!released) connected = false;
    }
    std::uint64_t now_ms() const override { return clock; }
    std::int32_t release_socket() override {
        const auto given = socket;
        released = given >= 0;
        socket = -1;
        return given;
    }

    bool receive(void* data, std::size_t length, int wait) override {
        EXPECT(wait > 0 && wait <= 10000);
        if (timeout) {
            clock += wait;
            return false;
        }
        if (!connected || position > reply.size() || length > reply.size() - position) return false;
        std::memcpy(data, reply.data() + position, length);
        position += length;
        return true;
    }

    bool send(const void* data, std::size_t length, int wait) override {
        EXPECT(wait > 0 && wait <= 10000);
        if (!connected || fail_send) return false;
        const auto* request = static_cast<const std::uint8_t*>(data);
        if (protocol == Protocol::Smb2 && length >= 68) smb(request, length);
        if (protocol == Protocol::Nfs4 && length >= 76) nfs(request, length);
        position = 0;
        return true;
    }

    void smb(const std::uint8_t* request, std::size_t length) {
        const auto command = request[16];
        const bool request_signed = (request[20] & 8) != 0;
        if (have_key && command != 0 && command != 1) {
            if (request_signed) {
                EXPECT(smb2_signature_valid(request + 4, length - 4, signing_key));
                ++signed_requests;
            } else {
                ++unsigned_requests;
            }
        }
        const bool final_setup = command == 1 && (!challenge || saw_auth);
        last_smb_message = get_little(request + 28) | (std::uint64_t{get_little(request + 32)} << 32);
        std::size_t body_size = 8;
        if (command == 0) body_size = 64;
        if (command == 3) body_size = 16;
        if (command == 5) body_size = 88;
        if (command == 6) body_size = 60;
        if (command == 8) body_size = 20;
        if (command == 14 && directories++ == 0) body_size = 8 + 64 + 16;
        if (command == 1 && challenge && !saw_auth) body_size = 8 + (long_challenge ? 700 : 56);
        reply.assign(68 + body_size, 0);
        big32(reply, 0, static_cast<std::uint32_t>(reply.size() - 4));
        std::memcpy(reply.data() + 4, "\xfeSMB", 4);
        little(reply, 8, 64, 2);
        little(reply, 16, command, 2);
        little(reply, 20, 1);
        std::memcpy(reply.data() + 28, request + 28, 8);
        little(reply, 40, 0x12345678);
        little(reply, 44, 0x123456789abcdef0ull, 8);
        const auto body = std::size_t(68);
        if (command == 1 && challenge) {
            if (!saw_auth) {
                saw_auth = true;
                little(reply, 12, 0xc0000016);
                little(reply, body + 4, 72, 2);
                little(reply, body + 6, long_challenge ? 700 : 56, 2);
                std::memcpy(reply.data() + body + 8, "NTLMSSP\0", 8);
                little(reply, body + 16, 2);
                little(reply, body + 24, 48);
                little(reply, body + 48, bad_challenge ? 65000 : (long_challenge ? 600 : 4), 2);
                little(reply, body + 52, 48);
                little(reply, body + 8 + 20, key_exchange ? 0x60088215 : 0x20088215);  // NegotiateFlags
                if (long_challenge) {
                    little(reply, body + 8 + 48, 2, 2);
                    little(reply, body + 8 + 50, 592, 2);
                    std::fill(reply.begin() + body + 8 + 52, reply.begin() + body + 8 + 644, 0x61);
                }
            }
        }
        // NEGOTIATE: MaxTransactSize (28) bigger than MaxReadSize (32), so
        // reading the wrong word shows.
        if (command == 0) {
            reply[body + 2] = require_signing ? 3 : 1;  // SecurityMode
            little(reply, body + 28, 0x800000);
            little(reply, body + 32, smb_max_read);
        }
        if (command == 5) {
            little(reply, body + 48, 0x100000011ull, 8);
            std::fill(reply.begin() + body + 64, reply.begin() + body + 80, 7);
        }
        if (command == 8) {
            EXPECT(length >= 84 && get_little(request + 72) >= 4);
            saw_high_offset = get_little(request + 80) != 0;
            reply[body + 2] = 80;
            little(reply, body + 4, 4);
            std::memcpy(reply.data() + body + 16, "data", 4);
        }
        if (command == 14) {
            if (directories == 1) {
                little(reply, body + 2, 72, 2);
                little(reply, body + 4, 80);
                little(reply, body + 8 + 40, 0x100000011ull, 8);
                little(reply, body + 8 + 60, bad_directory ? 10000 : 16);
                const char* name = "game.iso";
                for (unsigned i = 0; i < 8; ++i) reply[body + 8 + 64 + i * 2] = name[i];
                if (unicode_name) {
                    little(reply, body + 8 + 60, 10);
                    const std::uint16_t units[] = {0x65e5, '.', 'i', 's', 'o'};
                    for (unsigned i = 0; i < 5; ++i) little(reply, body + 8 + 64 + i * 2, units[i], 2);
                }
            } else {
                little(reply, 12, 0x80000006);
            }
        }
        if (command == refused_command) little(reply, 12, refused_status);
        // Windows refuses an unsigned TREE_CONNECT when it requires signing.
        if (command == 3 && require_signing && !request_signed && !lenient_guest) little(reply, 12, 0xc0000022);
        if (final_setup) {
            if (challenge) learn_key(request, length);
            if (guest) reply[body + 2] = 1;  // SessionFlags: IS_GUEST
        }
        const bool after_login = command != 0 && command != 1;
        if (have_key && (require_signing || request_signed) && !(after_login && unsigned_replies)) {
            smb2_sign(reply.data() + 4, reply.size() - 4, signing_key);
            if (after_login && corrupt_signature) reply[4 + kSmb2SignatureAt] ^= 1;
        }
        if (broken) reply[4] = 0;
        if (oversized) big32(reply, 0, 0xffffffff);
    }

    void nfs(const std::uint8_t* request, std::size_t length) {
        reply.assign(40, 0);
        std::memcpy(reply.data() + 4, request + 4, 4);
        last_xid = be32(request + 4);
        big32(reply, 8, 1);
        const auto count = be32(request + 72);
        big32(reply, 36, count);
        std::size_t at = 76;
        if (nfs_status != 0) {
            big32(reply, 28, nfs_status);
            big32(reply, 36, 1);
            append32(reply, be32(request + at));
            append32(reply, nfs_status);
            big32(reply, 0, 0x80000000u | static_cast<std::uint32_t>(reply.size() - 4));
            return;
        }
        for (std::uint32_t i = 0; i < count; ++i) {
            EXPECT(at + 4 <= length);
            if (at + 4 > length) return;
            const auto operation = be32(request + at);
            at += 4;
            append32(reply, operation);
            append32(reply, 0);
            switch (operation) {
            case 15:
            case 22: {
                const auto bytes = be32(request + at);
                at += 4 + ((bytes + 3) & ~3u);
                break;
            }
            case 24:
                break;
            case 10:
                append32(reply, 4);
                append32(reply, 0x12345678);
                break;
            case 9:
                at += 12;
                append_attrs(reply);
                if (bad_attributes) big32(reply, reply.size() - 28, 20);
                break;
            case 25:
                saw_high_offset = be32(request + at + 16) != 0;
                at += 28;
                append32(reply, 1);
                append32(reply, 4);
                reply.insert(reply.end(), {'d', 'a', 't', 'a'});
                break;
            case 26:
                at += 36;
                append32(reply, 0);
                append32(reply, 0);
                append32(reply, 1);
                append32(reply, 0);
                append32(reply, 1);
                append32(reply, bad_directory ? 10000 : (unicode_name ? 7 : 8));
                if (unicode_name) {
                    const std::string name = u8"日.iso";
                    reply.insert(reply.end(), name.begin(), name.end());
                    reply.push_back(0);
                } else {
                    reply.insert(reply.end(), {'g', 'a', 'm', 'e', '.', 'i', 's', 'o'});
                }
                append_attrs(reply);
                append32(reply, 0);
                append32(reply, 1);
                break;
            default:
                EXPECT(false);
            }
        }
        big32(reply, 0, 0x80000000u | static_cast<std::uint32_t>(reply.size() - 4));
        if (broken) big32(reply, 4, 0xffffffff);
        if (oversized) big32(reply, 0, 0xffffffff);
    }
};

// The runtime goes on from the client's own state: the next request's IDs,
// the open file's handle and the socket, which must stay open.
void hand_offs() {
    for (const auto protocol : {Protocol::Smb2, Protocol::Nfs4}) {
        const bool smb = protocol == Protocol::Smb2;
        Server server;
        Client client(server);
        std::string error;
        EXPECT(client.connect(parsed(smb ? "smb://u:p@host/Games" : "nfs://host/export"), error));
        StreamHandle handle;
        // A transport with no socket to give leaves the client connected.
        EXPECT(!client.hand_off("game.iso", handle, error));
        EXPECT(handle.socket == -1 && server.connected);
        Entry entry;
        EXPECT(client.stat("game.iso", entry, error));
        // With a socket to give, a path outside the share is still refused
        // and leaves the socket where it was.
        server.socket = 7;
        EXPECT(!client.hand_off("../escape", handle, error));
        EXPECT(handle.socket == -1 && server.socket == 7 && !server.released);
        EXPECT(client.hand_off("game.iso", handle, error));
        EXPECT(handle.socket == 7 && handle.protocol == protocol);
        EXPECT(handle.size == 0x100000011ull);
        EXPECT(handle.max_read == 0x10000);  // Samba's 8 MiB, capped at the runtime's 64 KiB
        EXPECT(server.connected);  // Given up, not closed.
        if (smb) {
            EXPECT(handle.session_id == 0x123456789abcdef0ull);
            EXPECT(handle.tree_id == 0x12345678u);
            EXPECT(handle.next_message_id == server.last_smb_message + 1);
            for (const auto byte : handle.file_id) EXPECT(byte == 7);
        } else {
            EXPECT(handle.next_xid == server.last_xid + 1);
            EXPECT(handle.uid == 65534 && handle.gid == 65534);
            EXPECT(handle.file_handle == std::vector<std::uint8_t>({0x12, 0x34, 0x56, 0x78}));
        }
        EXPECT(!client.stat("game.iso", entry, error));  // The client let go.
    }
}

// An SMB server whose MaxReadSize is under 64 KiB refuses a bigger READ:
// the runtime is told the server's size, in whole sectors, and a server
// that cannot take one sector is refused at the connect.
// SMB signing (#715): a server that requires it gets signed requests and
// has its replies checked; one that doesn't sees no change.
void smb_signing() {
    const Address address = parsed("smb://u:p@host/Games");
    for (const bool exchange : {true, false}) {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = exchange;
        Client client(server);
        std::string error;
        EXPECT(client.connect(address, error));
        EXPECT(((server.auth_flags & 0x40000000) != 0) == exchange);
        EXPECT((server.auth_flags & 0x10) != 0);  // NTLMSSP_NEGOTIATE_SIGN
        std::vector<Entry> entries;
        EXPECT(client.list("", entries, error) && entries.size() == 1);
        char data[4] = {};
        EXPECT(client.read("game.iso", 0, data, 4, error) && std::memcmp(data, "data", 4) == 0);
        EXPECT(server.signed_requests >= 6 && server.unsigned_requests == 0);
        // The game can't sign its reads yet: Play is refused, clearly.
        server.socket = 7;
        StreamHandle handle;
        EXPECT(!client.hand_off("game.iso", handle, error));
        EXPECT(error.find("signing") != std::string::npos);
        EXPECT(!handle.signing && handle.socket == -1 && server.socket == 7);
    }

    // Not required: nothing is signed, and the game may play.
    {
        Server server;
        server.challenge = true;
        server.key_exchange = true;
        Client client(server);
        std::string error;
        EXPECT(client.connect(address, error));
        Entry entry;
        EXPECT(client.stat("game.iso", entry, error));
        EXPECT(server.signed_requests == 0 && server.unsigned_requests > 0);
        server.socket = 7;
        StreamHandle handle;
        EXPECT(client.hand_off("game.iso", handle, error));
        EXPECT(!handle.signing && handle.socket == 7);
    }

    // Each refusal names its reason.
    struct Case {
        bool challenge, guest, corrupt, unsigned_replies, random;
        const char* explanation;
        ConnectFailure kind;
    };
    const Case cases[] = {
        {false, false, false, false, true, "requires signing, which a guest", ConnectFailure::UnsupportedSecurity},
        {true, true, false, false, true, "requires signing, which a guest", ConnectFailure::UnsupportedSecurity},
        {true, false, true, false, true, "signature check", ConnectFailure::Protocol},
        {true, false, false, true, true, "without a signature", ConnectFailure::Protocol},
        {true, false, false, false, false, "random numbers", ConnectFailure::Protocol},
    };
    for (const Case& test : cases) {
        Server server;
        server.require_signing = true;
        server.key_exchange = true;
        server.challenge = test.challenge;
        server.guest = test.guest;
        server.corrupt_signature = test.corrupt;
        server.unsigned_replies = test.unsigned_replies;
        server.has_random = test.random;
        Client client(server);
        std::string error;
        EXPECT(!client.connect(address, error));
        EXPECT(error.find(test.explanation) != std::string::npos);
        EXPECT(client.connect_failure() == test.kind);
    }

    // Samba lets a guest on unsigned even when it requires signing.
    Server samba;
    samba.require_signing = true;
    samba.lenient_guest = true;
    samba.challenge = true;
    samba.guest = true;
    Client samba_client(samba);
    std::string samba_error;
    EXPECT(samba_client.connect(address, samba_error));

    // A guest login to a server that doesn't require signing works as before.
    Server open_server;
    open_server.challenge = true;
    open_server.guest = true;
    Client guest_client(open_server);
    std::string error;
    EXPECT(guest_client.connect(address, error));
    Entry entry;
    EXPECT(guest_client.stat("game.iso", entry, error));
}

void smb_max_read() {
    Server server;
    server.smb_max_read = 0x5100;  // 20 KiB and 256 bytes
    Client client(server);
    std::string error;
    EXPECT(client.connect(parsed("smb://u:p@host/Games"), error));
    server.socket = 7;
    StreamHandle handle;
    EXPECT(client.hand_off("game.iso", handle, error));
    EXPECT(handle.max_read == 0x5000);

    Server tiny;
    tiny.smb_max_read = 511;
    Client refused(tiny);
    EXPECT(!refused.connect(parsed("smb://u:p@host/Games"), error));
    EXPECT(refused.connect_failure() == ConnectFailure::Protocol);
    // The refused SMB share's cap does not carry over to the next share.
    EXPECT(refused.connect(parsed("nfs://host/export"), error));
    std::vector<Entry> entries;
    EXPECT(refused.list("", entries, error) && entries.size() == 1);
    tiny.socket = 9;
    EXPECT(refused.hand_off("game.iso", handle, error));
    EXPECT(handle.max_read == 0x10000);
}

void connection_errors() {
    const Address address = parsed("smb://user:private@host/Games");
    struct Refusal {
        std::uint16_t command;
        std::uint32_t status;
        const char* explanation;
        ConnectFailure kind;
    };
    const Refusal refusals[] = {
        {1, 0xc000006d, "user name or password", ConnectFailure::LoginRefused},
        {1, 0xc0000022, "user name or password", ConnectFailure::LoginRefused},
        {3, 0xc00000cc, "share name was not found", ConnectFailure::ShareNotFound},
        {3, 0xc0000022, "access to the share", ConnectFailure::ShareAccessDenied},
        {0, 0xc00000bb, "unsupported security", ConnectFailure::UnsupportedSecurity},
    };
    for (const Refusal& refusal : refusals) {
        Server server;
        server.refused_command = refusal.command;
        server.refused_status = refusal.status;
        Client client(server);
        std::string error;
        EXPECT(!client.connect(address, error));
        EXPECT(client.connect_failure() == refusal.kind);
        client.disconnect();
        EXPECT(client.connect_failure() == refusal.kind);
        EXPECT(error.find(refusal.explanation) != std::string::npos);
        EXPECT(error.find("private") == std::string::npos);
        // Reusing the client must forget the old refusal status.
        server.refused_command = 0xffff;
        EXPECT(client.connect(address, error));
        EXPECT(client.connect_failure() == ConnectFailure::None);
    }
    Server server;
    server.timeout = true;
    Client client(server);
    std::string error;
    EXPECT(!client.connect(address, error));
    EXPECT(error.find("stopped answering") != std::string::npos);
    EXPECT(client.connect_failure() == ConnectFailure::Connection);

    for (const auto kind : {ConnectFailure::AddressNotFound, ConnectFailure::Connection}) {
        server.timeout = false;
        server.connection_failure = kind;
        EXPECT(!client.connect(parsed("smb://user-nas/Games"), error));
        EXPECT(client.connect_failure() == kind);
        EXPECT(error.find("user-nas") != std::string::npos);
    }
    server.connection_failure = ConnectFailure::None;
    server.broken = true;
    EXPECT(!client.connect(address, error));
    EXPECT(client.connect_failure() == ConnectFailure::Protocol);
    server.broken = false;

    const Address nfs = parsed("nfs://user-nas/export");
    server.nfs_status = 13;  // The server refused access to the export.
    EXPECT(!client.connect(nfs, error));
    EXPECT(client.connect_failure() == ConnectFailure::NfsPath);
    server.nfs_status = 2;  // The export/path does not exist.
    EXPECT(!client.connect(nfs, error));
    EXPECT(client.connect_failure() == ConnectFailure::NfsPath);
    server.nfs_status = 0;
    server.broken = true;
    EXPECT(!client.connect(nfs, error));
    EXPECT(client.connect_failure() == ConnectFailure::Protocol);
    server.broken = false;
    server.timeout = true;
    EXPECT(!client.connect(nfs, error));
    EXPECT(client.connect_failure() == ConnectFailure::Connection);
    server.timeout = false;
    EXPECT(client.connect(nfs, error));
    EXPECT(client.connect_failure() == ConnectFailure::None);
    for (const auto& target : {address, nfs}) {
        server.fail_send = true;
        EXPECT(!client.connect(target, error));
        EXPECT(client.connect_failure() == ConnectFailure::Connection);
        server.fail_send = false;
    }
}

void clients() {
    for (const auto protocol : {Protocol::Smb2, Protocol::Nfs4}) {
        Server server;
        Client client(server);
        std::string error;
        const auto address = parsed(protocol == Protocol::Smb2 ? "smb://u:p@host/Games" : "nfs://host/export");
        EXPECT(client.connect(address, error));
        std::vector<Entry> entries;
        EXPECT(client.list("", entries, error));
        EXPECT(entries.size() == 1);
        if (!entries.empty()) EXPECT(entries[0].name == "game.iso" && entries[0].size == 0x100000011ull);
        server.unicode_name = true;
        server.directories = 0;
        EXPECT(client.list("", entries, error));
        EXPECT(entries.size() == 1 && entries[0].name == u8"日.iso");
        Entry entry;
        EXPECT(client.stat("game.iso", entry, error));
        EXPECT(entry.size == 0x100000011ull && !entry.is_folder);
        char data[4] = {};
        EXPECT(client.read("game.iso", 0x100000001ull, data, sizeof(data), error));
        EXPECT(std::memcmp(data, "data", 4) == 0 && server.saw_high_offset);
        EXPECT(!client.read("../escape", 0, data, sizeof(data), error));
        EXPECT(!client.read("game.iso", UINT64_MAX, data, sizeof(data), error));
        EXPECT(!client.read("game.iso", 0, nullptr, 4, error));
        EXPECT(client.read("game.iso", UINT64_MAX, nullptr, 0, error));
        client.disconnect();
        EXPECT(!server.connected && !client.stat("game.iso", entry, error));

        for (unsigned mode = 0; mode < 4; ++mode) {
            Server failed;
            failed.broken = mode == 0;
            failed.timeout = mode == 1;
            failed.oversized = mode == 2;
            failed.fail_send = mode == 3;
            Client other(failed);
            EXPECT(!other.connect(address, error));
            EXPECT(!failed.connected);
        }
        Server bad;
        Client other(bad);
        EXPECT(other.connect(address, error));
        bad.bad_directory = true;
        EXPECT(!other.list("", entries, error));
        EXPECT(entries.empty());
    }
    for (bool bad : {false, true}) {
        Server server;
        server.challenge = true;
        server.bad_challenge = bad;
        Client client(server);
        std::string error;
        const bool connected = client.connect(parsed("smb://user:password@host/Games"), error);
        EXPECT(connected == !bad);
        EXPECT(server.saw_auth);
    }
    {
        Server large;
        large.challenge = true;
        large.long_challenge = true;
        Client client(large);
        std::string error;
        EXPECT(client.connect(parsed("smb://user:password@host/Game%25Share"), error));
        Entry entry;
        EXPECT(client.stat(std::string(255, 'a') + ".iso", entry, error) == false);
        EXPECT(client.stat(std::string(251, 'a') + ".iso", entry, error));
    }
    {
        std::array<Server, 5> servers;
        std::array<std::unique_ptr<Client>, 5> clients;
        std::string error;
        const auto address = parsed("smb://host/Games");
        for (std::size_t i = 0; i < clients.size(); ++i) {
            clients[i] = std::make_unique<Client>(servers[i]);
            EXPECT(clients[i]->connect(address, error) == (i < 4));
        }
        clients[0]->disconnect();
        EXPECT(clients[4]->connect(address, error));
    }
    hand_offs();
    smb_signing();
    smb_max_read();
    Server server;
    Client client(server);
    std::string error;
    EXPECT(client.connect(parsed("nfs://host/export"), error));
    server.bad_attributes = true;
    Entry entry;
    EXPECT(!client.stat("game.iso", entry, error));
}

}  // namespace

int main() {
    addresses();
    saved_addresses();
    config_changes();
    names_and_limits();
    discovery();
    rvz_discovery();
    connection_errors();
    clients();
    if (failures) std::cerr << failures << " netshare checks failed\n";
    return failures ? 1 : 0;
}
