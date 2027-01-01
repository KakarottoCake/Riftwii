// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netshare.hpp"
#include "riftwii/netshare_client.hpp"
#include "riftwii/byteorder.hpp"
#include "riftwii/sha1.hpp"
#include "riftwii/smbsign.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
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

void append32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    const auto at = bytes.size();
    bytes.resize(at + 4);
    big32(bytes, at, value);
}

// TYPE, SIZE and TIME_MODIFY (`mtime` seconds, no nanoseconds).
void append_attrs(std::vector<std::uint8_t>& bytes, std::uint32_t type = 1, std::uint64_t mtime = 0) {
    const auto high = static_cast<std::uint32_t>(mtime >> 32);
    const auto low = static_cast<std::uint32_t>(mtime);
    for (auto value : {2u, 0x12u, 0x200000u, 24u, type, 1u, 17u, high, low, 0u}) append32(bytes, value);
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
    std::string signing_folder;  // listing it fails the way a bad signature does
    std::string signing_read;    // reading it fails the way a bad signature does
    bool signing = false;
    bool connect(const Address&, std::string&) override { return true; }
    void disconnect() override {}
    bool signing_failed() const override { return signing; }
    bool list(const std::string& folder, std::vector<Entry>& out, std::string& error) override {
        listed.push_back(folder);
        if (folder == signing_folder && !folder.empty()) {
            signing = true;
            error = "an SMB reply failed its signature check";
            return false;
        }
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
        if (path == signing_read) {
            signing = true;
            error = "an SMB reply failed its signature check";
            return false;
        }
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

// A subfolder that cannot be read is skipped, but one whose reply failed
// its signature closed the connection: the scan fails, not a partial list.
void discovery_signing() {
    const auto address = parsed("smb://u:secret@host/Games");
    for (const bool signing : {false, true}) {
        MemoryShare share;
        share.files["loose.ISO"] = disc();
        share.folders[""] = {{"loose.ISO", 0x100000011ull, false}, {"broken", 0, true}};
        if (signing) share.signing_folder = "broken";  // else the folder is just missing
        std::vector<Game> games;
        std::vector<std::string> logs;
        std::string error;
        const bool found = discover(share, address, games, error, collect_log, &logs);
        EXPECT(found == !signing);
        EXPECT(share.signing_failed() == signing);
        EXPECT(games.size() == (signing ? 0u : 1u));
        if (signing) EXPECT(error.find("signature") != std::string::npos);
    }
}

// A first game that reads fine, then one whose header READ fails its
// signature: the scan fails and returns no list at all, not the first game.
void discovery_header_signing() {
    const auto address = parsed("smb://u:secret@host/Games");
    for (const bool signing : {false, true}) {
        MemoryShare share;
        share.files["a.iso"] = disc();
        share.files["b.iso"] = disc();
        share.folders[""] = {{"a.iso", 0x100000011ull, false}, {"b.iso", 0x100000011ull, false}};
        if (signing) share.signing_read = "b.iso";
        std::vector<Game> games;
        std::string error;
        EXPECT(discover(share, address, games, error, nullptr, nullptr) == !signing);
        EXPECT(games.size() == (signing ? 0u : 2u));
        if (signing) EXPECT(error.find("signature") != std::string::npos);
    }
}

// The first RVZ header read failing its signature is reported as that, not
// as a file that is too short for RVZ.
void discovery_rvz_signing() {
    const auto address = parsed("smb://u:secret@host/Games");
    MemoryShare share;
    share.files["a.rvz"].resize(4096);
    share.folders[""] = {{"a.rvz", 4096, false}};
    share.signing_read = "a.rvz";
    std::vector<Game> games;
    std::string error;
    EXPECT(!discover(share, address, games, error, nullptr, nullptr));
    EXPECT(error.find("signature") != std::string::npos && error.find("too short") == std::string::npos);
    EXPECT(games.empty());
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

// The fake server's own NTLMv2 arithmetic ([MS-NLMP] 3.3.2), written here
// from RFC 1320 (MD4), RFC 1321 (MD5), RFC 2104 (HMAC) and the RC4 cipher,
// so that the client's login is checked against a second implementation
// and not against its own helpers.
using Bytes = std::vector<std::uint8_t>;

std::uint32_t rol32(std::uint32_t x, unsigned n) { return (x << n) | (x >> (32 - n)); }

Bytes md_pad(const Bytes& in) {
    Bytes m = in;
    m.push_back(0x80);
    while (m.size() % 64 != 56) m.push_back(0);
    const std::uint64_t bits = std::uint64_t{in.size()} * 8;
    for (unsigned i = 0; i < 8; ++i) m.push_back(static_cast<std::uint8_t>(bits >> (8 * i)));
    return m;
}

Bytes md_out(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
    Bytes out(16);
    const std::uint32_t words[4] = {a, b, c, d};
    for (unsigned i = 0; i < 16; ++i) out[i] = static_cast<std::uint8_t>(words[i / 4] >> (8 * (i % 4)));
    return out;
}

Bytes own_md4(const Bytes& in) {
    std::uint32_t a = 0x67452301, b = 0xefcdab89, c = 0x98badcfe, d = 0x10325476;
    const Bytes m = md_pad(in);
    for (std::size_t at = 0; at < m.size(); at += 64) {
        std::uint32_t x[16];
        for (unsigned i = 0; i < 16; ++i) x[i] = riftwii::le32(&m[at + 4 * i]);
        const std::uint32_t a0 = a, b0 = b, c0 = c, d0 = d;
        static const unsigned order2[16] = {0, 4, 8, 12, 1, 5, 9, 13, 2, 6, 10, 14, 3, 7, 11, 15};
        static const unsigned order3[16] = {0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15};
        static const unsigned shift1[4] = {3, 7, 11, 19};
        static const unsigned shift2[4] = {3, 5, 9, 13};
        static const unsigned shift3[4] = {3, 9, 11, 15};
        for (unsigned i = 0; i < 48; ++i) {
            const unsigned round = i / 16, step = i % 16;
            std::uint32_t f, k, word;
            unsigned shift;
            if (round == 0) {
                f = (b & c) | (~b & d); k = 0; word = x[step]; shift = shift1[step % 4];
            } else if (round == 1) {
                f = (b & c) | (b & d) | (c & d); k = 0x5a827999; word = x[order2[step]]; shift = shift2[step % 4];
            } else {
                f = b ^ c ^ d; k = 0x6ed9eba1; word = x[order3[step]]; shift = shift3[step % 4];
            }
            const std::uint32_t next = rol32(a + f + word + k, shift);
            const std::uint32_t na = d, nc = b, nd = c;
            a = na; b = next; c = nc; d = nd;
        }
        a += a0; b += b0; c += c0; d += d0;
    }
    return md_out(a, b, c, d);
}

Bytes own_md5(const Bytes& in) {
    static const unsigned shifts[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};
    std::uint32_t a = 0x67452301, b = 0xefcdab89, c = 0x98badcfe, d = 0x10325476;
    const Bytes m = md_pad(in);
    for (std::size_t at = 0; at < m.size(); at += 64) {
        std::uint32_t x[16];
        for (unsigned i = 0; i < 16; ++i) x[i] = riftwii::le32(&m[at + 4 * i]);
        const std::uint32_t a0 = a, b0 = b, c0 = c, d0 = d;
        for (unsigned i = 0; i < 64; ++i) {
            std::uint32_t f;
            unsigned g;
            if (i < 16) { f = (b & c) | (~b & d); g = i; }
            else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) % 16; }
            else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) % 16; }
            else { f = c ^ (b | ~d); g = (7 * i) % 16; }
            const auto k = static_cast<std::uint32_t>(std::floor(std::fabs(std::sin(double(i + 1))) * 4294967296.0));
            const std::uint32_t next = b + rol32(a + f + k + x[g], shifts[i / 16][i % 4]);
            a = d; d = c; c = b; b = next;
        }
        a += a0; b += b0; c += c0; d += d0;
    }
    return md_out(a, b, c, d);
}

Bytes own_hmac_md5(Bytes key, const Bytes& data) {
    if (key.size() > 64) key = own_md5(key);
    key.resize(64, 0);
    Bytes inner(64), outer(64);
    for (unsigned i = 0; i < 64; ++i) {
        inner[i] = key[i] ^ 0x36;
        outer[i] = key[i] ^ 0x5c;
    }
    inner.insert(inner.end(), data.begin(), data.end());
    const Bytes digest = own_md5(inner);
    outer.insert(outer.end(), digest.begin(), digest.end());
    return own_md5(outer);
}

Bytes own_rc4(const Bytes& key, Bytes data) {
    std::uint8_t state[256];
    for (unsigned i = 0; i < 256; ++i) state[i] = static_cast<std::uint8_t>(i);
    for (unsigned i = 0, j = 0; i < 256; ++i) {
        j = (j + state[i] + key[i % key.size()]) & 255;
        std::swap(state[i], state[j]);
    }
    for (unsigned n = 0, i = 0, j = 0; n < data.size(); ++n) {
        i = (i + 1) & 255;
        j = (j + state[i]) & 255;
        std::swap(state[i], state[j]);
        data[n] ^= state[(state[i] + state[j]) & 255];
    }
    return data;
}

Bytes utf16le(const std::string& ascii, bool upper = false) {
    Bytes out;
    for (const char c : ascii) {
        out.push_back(static_cast<std::uint8_t>(upper ? std::toupper(static_cast<unsigned char>(c)) : c));
        out.push_back(0);
    }
    return out;
}

// NTOWFv2 (MS-NLMP 3.3.2): HMAC-MD5 keyed with MD4 of the UTF-16LE
// password, over the upper case user name and the domain.
Bytes own_ntowfv2(const std::string& user, const std::string& password, const Bytes& domain) {
    Bytes data = utf16le(user, true);
    data.insert(data.end(), domain.begin(), domain.end());
    return own_hmac_md5(own_md4(utf16le(password)), data);
}

Bytes hex_bytes(const char* text) {
    Bytes out;
    for (; text[0] && text[1]; text += 2) out.push_back(static_cast<std::uint8_t>(std::strtoul(std::string(text, 2).c_str(), nullptr, 16)));
    return out;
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
    // Length of the time the CHALLENGE's TargetInfo gives: 0 for none, 8 for
    // a real one, anything else for one the login has to leave alone.
    unsigned server_time_length = 0;
    bool named_challenge = false;  // The TargetInfo names the server, too.
    std::uint32_t server_flags = 0;  // The CHALLENGE's NegotiateFlags, when named.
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
    bool sign_unasked = false;       // replies after the login, to unsigned requests too
    bool unsigned_replies = false;   // replies after the login
    bool has_random = true;
    std::uint32_t negotiate_flags = 0;  // the NTLM NEGOTIATE's flags, as offered
    bool lenient_guest = false;  // Samba: a guest may go on unsigned
    bool corrupt_final = false;    // the last SESSION_SETUP reply is signed, wrongly
    unsigned tree_connects = 0;
    bool unsigned_final = false;   // the last SESSION_SETUP reply carries no signature
    bool unsigned_errors = false;  // error replies after the login carry no signature
    bool encrypt_data = false;     // SessionFlags ENCRYPT_DATA in the last SESSION_SETUP reply
    std::uint16_t dialect = 0x0300;  // NEGOTIATE reply's DialectRevision
    std::uint16_t pending_command = 0xffff;  // gets an interim STATUS_PENDING reply first
    std::uint16_t corrupt_command = 0xffff;  // with corrupt_signature: only this command's replies
    std::size_t info_length = 592;  // long_challenge's TargetInfo pair length
    unsigned creates = 0;           // CREATE requests seen
    // The file's version: the CREATE reply's LastWriteTime and ChangeTime,
    // and NFS GETATTR's time_modify seconds.
    std::uint64_t write_time = 0x01DB5A1F2C3D4E5Full;
    std::uint64_t change_time = 0x01DB5A1F2C3D4E60ull;
    std::uint64_t nfs_mtime = 1765000000ull;
    unsigned pending_sent = 0;
    // Another file takes the path at the Nth CREATE (SMB) or GETATTR (NFS)
    // from now: its reply is the new file's.
    unsigned replace_at_create = 0;
    unsigned replace_at_getattr = 0;
    unsigned getattrs = 0;
    bool proof_ok = true;           // the AUTHENTICATE's NTProofStr was right
    std::uint32_t challenge_flags = 0;  // NegotiateFlags in the CHALLENGE; 0: the usual ones
    std::string target_name;        // the CHALLENGE's TargetName (the domain), ASCII
    bool async_final = false;       // the final reply after an interim one has an async header
    std::uint32_t auth_buffer = 0;  // the AUTHENTICATE's SecurityBufferLength
    Bytes auth_message;             // the last AUTHENTICATE message, as sent
    Bytes server_challenge = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};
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

    // The server's half of the key, from its own copy of the password and
    // its own arithmetic: NTOWFv2, NTProofStr over the server challenge and
    // the client's blob (which must match what the client sent), the
    // session base key, and the exported key decrypted from
    // EncryptedRandomSessionKey when it was exchanged.
    void learn_key(const std::uint8_t* request, std::size_t length) {
        // Only the security buffer the SESSION_SETUP declares is read: the
        // AUTHENTICATE must fit in it, its encrypted key included.
        EXPECT(length >= 4 + 64 + 24);
        if (length < 4 + 64 + 24) return;
        auth_buffer = static_cast<std::uint32_t>(request[4 + 64 + 14] | (request[4 + 64 + 15] << 8));
        EXPECT(static_cast<std::uint32_t>(request[4 + 64 + 12] | (request[4 + 64 + 13] << 8)) == 0x58);
        EXPECT(4 + 0x58 + std::size_t{auth_buffer} <= length && auth_buffer >= 72);
        if (4 + 0x58 + std::size_t{auth_buffer} > length || auth_buffer < 72) return;
        const auto* blob = request + 4 + 0x58;
        const auto* end = blob + auth_buffer;
        EXPECT(std::memcmp(blob, "NTLMSSP\0", 8) == 0 && blob[8] == 3);
        auth_message.assign(blob, end);
        // Every field must lie inside the buffer; parsing stops at the
        // first that doesn't.
        bool fields_ok = true;
        const auto field = [&](std::size_t at, std::uint32_t& offset) {
            offset = riftwii::le32(blob + at + 4);
            const auto field_length = static_cast<std::uint32_t>(blob[at] | (blob[at + 1] << 8));
            if (offset > auth_buffer || field_length > auth_buffer - offset) fields_ok = false;
            return field_length;
        };
        std::uint32_t nt_at, domain_at, user_at, key_at;
        const auto nt_length = field(20, nt_at);
        const auto domain_length = field(28, domain_at);
        const auto user_length = field(36, user_at);
        const auto key_length = field(52, key_at);
        auth_flags = riftwii::le32(blob + 60);
        EXPECT(fields_ok && nt_length >= 16);
        if (!fields_ok || nt_length < 16) {
            proof_ok = false;
            return;
        }
        std::string user;
        for (std::uint32_t i = 0; i < user_length; i += 2) user += static_cast<char>(blob[user_at + i]);
        const Bytes domain(blob + domain_at, blob + domain_at + domain_length);
        EXPECT(domain == utf16le(target_name));
        const Bytes ntowfv2 = own_ntowfv2(user, password, domain);
        // NTProofStr = HMAC_MD5(NTOWFv2, ServerChallenge + the response's temp blob).
        Bytes proof_input = server_challenge;
        proof_input.insert(proof_input.end(), blob + nt_at + 16, blob + nt_at + nt_length);
        const Bytes proof = own_hmac_md5(ntowfv2, proof_input);
        proof_ok = std::equal(proof.begin(), proof.end(), blob + nt_at);
        EXPECT(proof_ok);
        Bytes session_key = own_hmac_md5(ntowfv2, proof);
        // [MS-NLMP] 3.1.5.1.2: a random key only with KEY_EXCH and SIGN or SEAL.
        if ((auth_flags & 0x40000000) != 0 && (auth_flags & 0x30) != 0) {
            EXPECT(key_length == 16);
            if (key_length != 16) return;
            session_key = own_rc4(session_key, Bytes(blob + key_at, blob + key_at + 16));
        } else {
            EXPECT(key_length == 0);
        }
        std::uint8_t key[16];
        std::copy(session_key.begin(), session_key.end(), key);
        signing_key = smb30_signing_key(key);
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
        if (command == 3) ++tree_connects;
        if (command == 1 && challenge && !saw_auth && length >= 4 + 0x58 + 16 &&
            std::memcmp(request + 4 + 0x58, "NTLMSSP\0", 8) == 0) {
            negotiate_flags = riftwii::le32(request + 4 + 0x58 + 12);
        }
        last_smb_message = riftwii::le32(request + 28) | (std::uint64_t{riftwii::le32(request + 32)} << 32);
        std::size_t body_size = 8;
        if (command == 0) body_size = 64;
        if (command == 3) body_size = 16;
        if (command == 5) body_size = 88;
        if (command == 6) body_size = 60;
        if (command == 8) body_size = 20;
        if (command == 14 && directories++ == 0) body_size = 8 + 64 + 16;
        const std::size_t name_bytes = long_challenge ? 0 : 2 * target_name.size();
        if (command == 1 && challenge && !saw_auth) body_size = 8 + (long_challenge ? 108 + info_length : 56 + name_bytes);
        const std::size_t name_pair = 4 + 6;  // "MAC" in UTF-16
        const std::size_t time_pair = server_time_length == 0 ? 0 : 4 + server_time_length;
        const std::size_t named_info = name_pair + time_pair + 4;
        if (command == 1 && challenge && !saw_auth && named_challenge) body_size = 8 + 48 + named_info;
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
                little(reply, body + 6, static_cast<std::uint32_t>(long_challenge ? 108 + info_length : 56 + name_bytes), 2);
                std::memcpy(reply.data() + body + 8, "NTLMSSP\0", 8);
                little(reply, body + 16, 2);
                little(reply, body + 24, 48);
                little(reply, body + 48, bad_challenge ? 65000 : (long_challenge ? info_length + 8 : 4), 2);
                little(reply, body + 52, 48);
                little(reply, body + 8 + 20,
                       challenge_flags != 0 ? challenge_flags : (key_exchange ? 0x60088215 : 0x20088215));  // NegotiateFlags
                if (name_bytes != 0) {
                    // TargetName after the TargetInfo's EndOfList.
                    little(reply, body + 8 + 12, static_cast<std::uint32_t>(name_bytes), 2);
                    little(reply, body + 8 + 14, static_cast<std::uint32_t>(name_bytes), 2);
                    little(reply, body + 8 + 16, 56);
                    const Bytes name = utf16le(target_name);
                    std::copy(name.begin(), name.end(), reply.begin() + body + 8 + 56);
                }
                std::copy(server_challenge.begin(), server_challenge.end(), reply.begin() + body + 8 + 24);
                if (long_challenge) {
                    little(reply, body + 8 + 48, 2, 2);
                    little(reply, body + 8 + 50, static_cast<std::uint32_t>(info_length), 2);
                    std::fill(reply.begin() + body + 8 + 52, reply.begin() + body + 8 + 52 + info_length, 0x61);
                }
                if (named_challenge) {
                    const auto info = body + 8 + 48;
                    little(reply, body + 8 + 20, server_flags);
                    little(reply, body + 6, 48 + named_info, 2);
                    little(reply, body + 8 + 40, named_info, 2);
                    little(reply, info, 2, 2);  // MsvAvNbDomainName
                    little(reply, info + 2, 6, 2);
                    reply[info + 4] = 'M';
                    reply[info + 6] = 'A';
                    reply[info + 8] = 'C';
                    if (time_pair != 0) {
                        little(reply, info + name_pair, 7, 2);  // MsvAvTimestamp
                        little(reply, info + name_pair + 2, server_time_length, 2);
                        for (unsigned i = 0; i < server_time_length; ++i) {
                            reply[info + name_pair + 4 + i] = static_cast<std::uint8_t>(0xa1 + i);
                        }
                    }
                }
            }
        }
        // NEGOTIATE: MaxTransactSize (28) bigger than MaxReadSize (32), so
        // reading the wrong word shows.
        if (command == 0) {
            reply[body + 2] = require_signing ? 3 : 1;  // SecurityMode
            little(reply, body + 4, dialect, 2);
            little(reply, body + 28, 0x800000);
            little(reply, body + 32, smb_max_read);
        }
        if (command == 5) {
            ++creates;
            if (replace_at_create != 0 && creates == replace_at_create) write_time += 10000000ull;
            little(reply, body + 24, write_time, 8);
            little(reply, body + 32, change_time, 8);
            little(reply, body + 48, 0x100000011ull, 8);
            std::fill(reply.begin() + body + 64, reply.begin() + body + 80, 7);
        }
        if (command == 8) {
            EXPECT(length >= 84 && riftwii::le32(request + 72) >= 4);
            saw_high_offset = riftwii::le32(request + 80) != 0;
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
        if (command == 3 && require_signing && !request_signed && !lenient_guest && command != refused_command) {
            little(reply, 12, 0xc0000022);
        }
        if (final_setup) {
            if (challenge) learn_key(request, length);
            if (guest) reply[body + 2] = 1;  // SessionFlags: IS_GUEST
            if (encrypt_data) reply[body + 2] |= 4;  // SessionFlags: ENCRYPT_DATA
        }
        const bool after_login = command != 0 && command != 1;
        const bool is_error = riftwii::le32(reply.data() + 12) != 0;
        const bool leave_unsigned = (after_login && (unsigned_replies || (unsigned_errors && is_error))) ||
                                    (final_setup && unsigned_final);
        if (command == pending_command && async_final && (command != 1 || final_setup)) {
            // Windows may send the final reply with the async header too:
            // SMB2_FLAGS_ASYNC_COMMAND and the interim reply's AsyncId where
            // the Reserved and TreeId words were ([MS-SMB2] 2.2.1.1).
            little(reply, 20, 1 | 2);
            little(reply, 36, 0x0000000500000007ull, 8);
        }
        if (have_key && (require_signing || request_signed || (sign_unasked && after_login)) && !leave_unsigned) {
            smb2_sign(reply.data() + 4, reply.size() - 4, signing_key);
            if (final_setup && corrupt_final) reply[4 + kSmb2SignatureAt] ^= 1;
            if (after_login && corrupt_signature && (corrupt_command == 0xffff || corrupt_command == command)) reply[4 + kSmb2SignatureAt] ^= 1;
        }
        if (command == pending_command && (command != 1 || final_setup)) {
            // An interim reply ([MS-SMB2] 3.3.4.2) comes first: unsigned,
            // the same message id, then the real one.
            Bytes interim(68 + 9, 0);
            big32(interim, 0, static_cast<std::uint32_t>(interim.size() - 4));
            std::memcpy(interim.data() + 4, "\xfeSMB", 4);
            little(interim, 8, 64, 2);
            little(interim, 12, 0x103);
            little(interim, 16, command, 2);
            little(interim, 20, 1 | 2);  // a response, async
            std::memcpy(interim.data() + 28, request + 28, 8);
            if (async_final) little(interim, 36, 0x0000000500000007ull, 8);  // AsyncId
            little(interim, 68, 9, 2);
            reply.insert(reply.begin(), interim.begin(), interim.end());
            ++pending_sent;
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
                ++getattrs;
                if (replace_at_getattr != 0 && getattrs == replace_at_getattr) nfs_mtime += 1;
                append_attrs(reply, 1, nfs_mtime);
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

// The file's version (#752 review): the loader's stat and the game's
// hand-off open must find the same size and times, or the hand-off is for
// another file put at the same path since (same_file).
void file_versions() {
    for (const auto protocol : {Protocol::Smb2, Protocol::Nfs4}) {
        const bool smb = protocol == Protocol::Smb2;
        const Address address = parsed(smb ? "smb://u:p@host/Games" : "nfs://host/export");
        Server server;
        Client loader(server);
        std::string error;
        EXPECT(loader.connect(address, error));
        Entry opened;
        EXPECT(loader.stat("game.iso", opened, error));
        if (smb) {
            EXPECT(opened.write_time == server.write_time && opened.change_time == server.change_time);
        } else {
            EXPECT(opened.write_time == server.nfs_mtime && opened.change_time == 0);
        }
        // Stat'ed again (the loader's reconnect): unchanged.
        Entry again;
        EXPECT(loader.stat("game.iso", again, error) && same_file(opened, again));
        // The game's own connection, the file untouched: the same file.
        {
            Client game(server);
            EXPECT(game.connect(address, error));
            server.socket = 7;
            StreamHandle handle;
            EXPECT(game.hand_off("game.iso", handle, error));
            EXPECT(handle.size == opened.size && same_file(opened, handle));
        }
        // The same size, written since: refused.
        {
            if (smb) {
                server.write_time += 10000000ull;  // one second later
            } else {
                server.nfs_mtime += 1;
            }
            Client game(server);
            EXPECT(game.connect(address, error));
            server.socket = 8;
            StreamHandle handle;
            EXPECT(game.hand_off("game.iso", handle, error));
            EXPECT(handle.size == opened.size && !same_file(opened, handle));
            Entry later;
            EXPECT(loader.stat("game.iso", later, error) && !same_file(opened, later));
        }
        // Replaced between the loader's stat and the open (same size): the
        // hand-off reports the file it opened, not the one it stat'ed.
        {
            Client game(server);
            EXPECT(game.connect(address, error));
            Entry before;
            EXPECT(game.stat("game.iso", before, error));  // the path-based look
            // The hand-off's own stat still sees the old file, the open
            // (SMB's second CREATE, NFS's handle GETATTR) the new one.
            server.replace_at_create = smb ? server.creates + 2 : 0;
            server.replace_at_getattr = smb ? 0 : server.getattrs + 2;
            server.socket = 9;
            StreamHandle handle;
            EXPECT(game.hand_off("game.iso", handle, error));
            server.replace_at_create = server.replace_at_getattr = 0;
            Entry now;
            EXPECT(loader.stat("game.iso", now, error));
            EXPECT(same_file(now, handle));  // the opened file is the one now at the path
            EXPECT(!same_file(before, handle));
        }
        // SMB: a file copied in with its old write time kept still has a
        // new ChangeTime.
        if (smb) {
            server.write_time = opened.write_time;
            server.change_time += 1;
            Entry copied;
            EXPECT(loader.stat("game.iso", copied, error) && !same_file(opened, copied));
        }
    }
}

// An SMB server whose MaxReadSize is under 64 KiB refuses a bigger READ:
// the runtime is told the server's size, in whole sectors, and a server
// that cannot take one sector is refused at the connect.
// SMB signing (#715): a server that requires it gets signed requests and
// has its replies checked; one that doesn't sees no change.
void own_crypto() {
    // The fake server's own arithmetic against published values (RFC 1320
    // and 1321's test suites, RFC 2202's HMAC-MD5 case 1, [MS-NLMP] 4.2.4's
    // NTOWFv2), before it judges the client.
    const Bytes abc = {'a', 'b', 'c'};
    EXPECT(own_md4({}) == hex_bytes("31d6cfe0d16ae931b73c59d7e0c089c0"));
    EXPECT(own_md4(abc) == hex_bytes("a448017aaf21d8525fc10ae87aa6729d"));
    EXPECT(own_md5({}) == hex_bytes("d41d8cd98f00b204e9800998ecf8427e"));
    EXPECT(own_md5(abc) == hex_bytes("900150983cd24fb0d6963f7d28e17f72"));
    EXPECT(own_hmac_md5(Bytes(16, 0x0b), Bytes{'H', 'i', ' ', 'T', 'h', 'e', 'r', 'e'}) ==
           hex_bytes("9294727a3638bb1c13f48ef8158bfc9d"));
    EXPECT(own_ntowfv2("User", "Password", utf16le("Domain")) == hex_bytes("0c868a403bfd7a93a3001ef22ef02e3f"));
    // RC4 (RFC 6229 style check): key "Key", plaintext "Plaintext".
    EXPECT(own_rc4(Bytes{'K', 'e', 'y'}, Bytes{'P', 'l', 'a', 'i', 'n', 't', 'e', 'x', 't'}) ==
           hex_bytes("bbf316e8d940af0ad3"));
}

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
        EXPECT(client.signing_active());  // the loader's session, which the launch follows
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
        EXPECT(!client.signing_active());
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
        // A login that reached SESSION_SETUP's end with no key and no guest
        // flag is not a guest: it cannot go on unsigned.
        {false, false, false, false, true, "gave no session key", ConnectFailure::Signing},
        // A guest that the server then denies the share (the fake does so
        // for an unsigned TREE_CONNECT): a share permission result, whose
        // text names both possible causes.
        {true, true, false, false, true, "or the server requires signing", ConnectFailure::ShareAccessDenied},
        {true, false, true, false, true, "signature check", ConnectFailure::Signing},
        {true, false, false, true, true, "without a signature", ConnectFailure::Signing},
        {true, false, false, false, false, "random numbers", ConnectFailure::RandomSource},
    };
    // A guest login on purpose has no user name; a login with one that the
    // server calls guest is another matter (below).
    const Address guest_address = parsed("smb://host/Games");
    for (const Case& test : cases) {
        Server server;
        server.require_signing = true;
        server.key_exchange = true;
        server.challenge = test.challenge;
        server.guest = test.guest;
        if (test.guest) server.password.clear();  // the login has no user name
        server.corrupt_signature = test.corrupt;
        server.unsigned_replies = test.unsigned_replies;
        server.has_random = test.random;
        Client client(server);
        std::string error;
        EXPECT(!client.connect(test.guest ? guest_address : address, error));
        EXPECT(error.find(test.explanation) != std::string::npos);
        EXPECT(client.connect_failure() == test.kind);
    }

    // Samba lets a guest on unsigned even when it requires signing.
    Server samba;
    samba.require_signing = true;
    samba.lenient_guest = true;
    samba.challenge = true;
    samba.guest = true;
    samba.password.clear();
    Client samba_client(samba);
    std::string samba_error;
    EXPECT(samba_client.connect(guest_address, samba_error));

    // A login with a user name and a session key, signing required, whose
    // final reply is flagged guest and unsigned: refused as signing's, with
    // no TREE_CONNECT, not taken as a reason to stop signing.
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.guest = true;
        server.lenient_guest = true;
        Client client(server);
        EXPECT(!client.connect(address, samba_error));
        EXPECT(client.connect_failure() == ConnectFailure::Signing);
        EXPECT(client.signing_failed() && server.tree_connects == 0);
        EXPECT(samba_error.find("marked a login with a user name as guest") != std::string::npos);
    }


    std::string error;

    // A reply the server leaves unsigned after the login is refused, the
    // last SESSION_SETUP reply's too (the session must be signed from there).
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.unsigned_final = true;
        Client client(server);
        EXPECT(!client.connect(address, error));
        EXPECT(error.find("without a signature") != std::string::npos);
        EXPECT(client.connect_failure() == ConnectFailure::Signing);
    }

    // The last SESSION_SETUP reply signed wrongly (the SIGNED flag set): the
    // login stops there, with no TREE_CONNECT, and the failure is still
    // known after connect() has disconnected.
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.corrupt_final = true;
        Client client(server);
        EXPECT(!client.connect(address, error));
        EXPECT(error.find("signature check") != std::string::npos);
        EXPECT(client.connect_failure() == ConnectFailure::Signing);
        EXPECT(server.tree_connects == 0);
        EXPECT(client.signing_failed());
        // A later attempt that fails on its settings is not a signing one.
        Address bad = address;
        bad.share = "a/b";
        EXPECT(!client.connect(bad, error) && error == "invalid share settings");
        EXPECT(!client.signing_failed());
    }
    // A login that signed, then a share the server denies: no signing
    // failure, but still known as a signed session after the disconnect, so
    // a Play's next connection may not go without (#751). Forgotten by the
    // next connect, which here meets a server that doesn't sign.
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.refused_command = 3;
        server.refused_status = 0xc0000022;
        Client client(server);
        EXPECT(!client.signed_session());
        EXPECT(!client.connect(address, error));
        EXPECT(client.connect_failure() == ConnectFailure::ShareAccessDenied);
        EXPECT(server.tree_connects == 1);
        EXPECT(!client.signing_active() && !client.signing_failed() && client.signed_session());
        EXPECT(client.next_must_sign());
        server.refused_command = 0xffff;
        server.require_signing = false;
        server.saw_auth = false;
        server.have_key = false;
        EXPECT(client.connect(address, error));
        EXPECT(!client.signing_active() && !client.signed_session());
    }
    // What a Play's next connection must do (Client::next_must_sign): a
    // server that only wants encryption doesn't make it sign; one that
    // requires signing does, with encryption or without, and so does a
    // reply signed wrongly. Forgotten by the next connect.
    {
        const auto after = [&](bool require, bool encrypt, bool corrupt) {
            Server server;
            server.challenge = true;
            server.require_signing = require;
            server.key_exchange = require;
            server.encrypt_data = encrypt;
            server.corrupt_final = corrupt;
            Client client(server);
            EXPECT(!client.next_must_sign());
            EXPECT(!client.connect(address, error) && client.signing_failed());
            const bool must = client.next_must_sign();
            Address bad = address;
            bad.share = "a/b";
            EXPECT(!client.connect(bad, error) && !client.next_must_sign());
            return must;
        };
        EXPECT(!after(false, true, false));
        EXPECT(after(true, true, false));
        EXPECT(after(true, false, true));
    }
    // And the unsigned final reply too.
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.unsigned_final = true;
        Client client(server);
        EXPECT(!client.connect(address, error));
        EXPECT(client.signing_failed() && server.tree_connects == 0);
        server.unsigned_final = false;
        server.saw_auth = false;
        EXPECT(client.connect(address, error) && !client.signing_failed());
    }

    // An interim STATUS_PENDING reply is never signed and needs no
    // signature; the signed final reply after it is accepted. Checked for
    // a READ and for the last SESSION_SETUP.
    for (const std::uint16_t command : {std::uint16_t{8}, std::uint16_t{1}}) {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.pending_command = command;
        Client client(server);
        EXPECT(client.connect(address, error));
        char data[4] = {};
        EXPECT(client.read("game.iso", 0, data, 4, error) && std::memcmp(data, "data", 4) == 0);
        EXPECT(server.pending_sent >= 1);
    }

    // The final reply may come with an async header ([MS-SMB2] 2.2.1.1:
    // the ASYNC flag and the interim reply's nonzero AsyncId), signed: it
    // is checked and accepted like a synchronous one.
    for (const std::uint16_t command : {std::uint16_t{8}, std::uint16_t{1}}) {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.pending_command = command;
        server.async_final = true;
        Client client(server);
        EXPECT(client.connect(address, error));
        char data[4] = {};
        EXPECT(client.read("game.iso", 0, data, 4, error) && std::memcmp(data, "data", 4) == 0);
        EXPECT(server.pending_sent >= 1 && server.signed_requests > 0 && server.unsigned_requests == 0);
    }
    // The same async final reply with a wrong signature is refused.
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.pending_command = 8;
        server.async_final = true;
        server.corrupt_signature = true;
        server.corrupt_command = 8;  // only the READ's final reply
        Client client(server);
        EXPECT(client.connect(address, error));
        char data[4] = {};
        EXPECT(!client.read("game.iso", 0, data, 4, error));
        EXPECT(server.pending_sent >= 1);
        EXPECT(error.find("signature check") != std::string::npos);
        EXPECT(client.next_must_sign());
    }
    // A server that only offers signing, whose reply to a file's CREATE or
    // READ is signed wrongly: the connection came up without signing, and
    // only after the failed stat or read must the next one sign.
    for (const std::uint16_t command : {std::uint16_t{5}, std::uint16_t{8}}) {
        Server server;
        server.challenge = true;
        server.sign_unasked = true;
        Client client(server);
        Entry entry;
        char data[4] = {};
        EXPECT(client.connect(address, error));
        EXPECT(client.stat("game.iso", entry, error) && client.read("game.iso", 0, data, 4, error));
        EXPECT(!client.signing_active() && !client.next_must_sign());
        server.corrupt_signature = true;
        server.corrupt_command = command;
        if (command == 5) {
            EXPECT(!client.stat("game.iso", entry, error));
        } else {
            EXPECT(!client.read("game.iso", 0, data, 4, error));
        }
        EXPECT(error.find("signature check") != std::string::npos);
        EXPECT(client.signing_failed() && client.next_must_sign());
    }

    // Only ISOs in the root, every header READ reply badly signed: the scan
    // fails as signing's, not "0 games found". With a valid signature, the same share
    // just skips the file.
    for (const bool corrupt : {true, false}) {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.corrupt_signature = corrupt;
        server.corrupt_command = 8;
        Client client(server);
        EXPECT(client.connect(address, error));
        std::vector<Game> games;
        EXPECT(discover(client, address, games, error, nullptr, nullptr) == !corrupt);
        EXPECT(client.signing_failed() == corrupt && games.empty());
        if (corrupt) EXPECT(error.find("signature") != std::string::npos);
    }

    // A CREATE reply with a wrong signature: the open's error says why.
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.corrupt_signature = true;
        server.corrupt_command = 5;
        Client client(server);
        EXPECT(client.connect(address, error));
        char data[4] = {};
        EXPECT(!client.read("game.iso", 0, data, 4, error));
        EXPECT(error.find("signature check") != std::string::npos);
    }

    // Optional signing and no random source: the login offers no key
    // exchange, so a server that would pick it cannot fail the login.
    {
        Server server;
        server.challenge = true;
        server.key_exchange = true;
        server.has_random = false;
        Client client(server);
        EXPECT(client.connect(address, error));
        EXPECT(server.proof_ok && (server.auth_flags & 0x40000000) == 0 && (server.auth_flags & 0x10) != 0);
        EXPECT((server.negotiate_flags & 0x40000000) == 0 && (server.negotiate_flags & 0x10) != 0);
        Entry entry;
        EXPECT(client.stat("game.iso", entry, error));
    }

    // Optional signing never offers key exchange, random numbers or not;
    // required signing with random numbers does.
    for (const bool required : {false, true}) {
        Server server;
        server.challenge = true;
        server.key_exchange = true;
        server.require_signing = required;
        Client client(server);
        EXPECT(client.connect(address, error));
        EXPECT(((server.negotiate_flags & 0x40000000) != 0) == required);
        EXPECT(((server.auth_flags & 0x40000000) != 0) == required);
    }

    // Optional signing with a TargetInfo that would not fit with the key:
    // no key is offered, so the login goes through.
    {
        Server server;
        server.challenge = true;
        server.key_exchange = true;
        server.long_challenge = true;
        server.info_length = 3840;
        Client client(server);
        EXPECT(client.connect(address, error));
    }

    // A message that fits without the exchanged key is not refused for
    // room the key would have needed (here, no key is exchanged).
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.long_challenge = true;
        server.info_length = 3840;
        Client client(server);
        EXPECT(client.connect(address, error));
        EXPECT(server.proof_ok && (server.auth_flags & 0x40000000) == 0);
        // The same message with the key exchange needs 16 more bytes, which
        // the buffer cannot take.
        Server tight;
        tight.challenge = true;
        tight.require_signing = true;
        tight.key_exchange = true;
        tight.long_challenge = true;
        tight.info_length = 3840;
        Client tight_client(tight);
        EXPECT(!tight_client.connect(address, error));
        EXPECT(tight_client.connect_failure() == ConnectFailure::Protocol);
        // The thresholds (TargetInfo lengths are even): with the key the
        // largest that fits is 3836 bytes, without it 3852, so 3840 is
        // between them (the message is 236 + that, + 16 with the key).
        for (const auto& test : {std::pair<std::size_t, bool>{3836, true}, {3838, false}}) {
            Server edge;
            edge.challenge = true;
            edge.require_signing = true;
            edge.key_exchange = true;
            edge.long_challenge = true;
            edge.info_length = test.first;
            Client edge_client(edge);
            EXPECT(edge_client.connect(address, error) == test.second);
        }
        for (const auto& test : {std::pair<std::size_t, bool>{3852, true}, {3854, false}}) {
            Server edge;
            edge.challenge = true;
            edge.require_signing = true;
            edge.long_challenge = true;
            edge.info_length = test.first;
            Client edge_client(edge);
            EXPECT(edge_client.connect(address, error) == test.second);
        }
    }

    // Play on a signing server is refused before any CREATE goes out.
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        Client client(server);
        EXPECT(client.connect(address, error));
        const unsigned before = server.creates;
        StreamHandle handle;
        EXPECT(!client.hand_off("game.iso", handle, error));
        EXPECT(server.creates == before && error.find("signing") != std::string::npos);
    }

    // A server with a domain name: the proof and the session key use the
    // domain where the AUTHENTICATE says it is, and the server reads only
    // the security buffer the SESSION_SETUP declares, which holds the
    // encrypted random key too.
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.target_name = "Domain";
        Client client(server);
        EXPECT(client.connect(address, error));
        EXPECT(server.proof_ok && server.have_key);
        EXPECT(server.auth_message.size() == server.auth_buffer);
        EXPECT(server.auth_message.size() >= 16 &&
               riftwii::le32(server.auth_message.data() + 56) + 16 == server.auth_buffer);  // the key is last
        char data[4] = {};
        EXPECT(client.read("game.iso", 0, data, 4, error) && server.signed_requests > 0);
    }

    // KEY_EXCH without SIGN or SEAL ([MS-NLMP] 3.1.5.1.2): no random key is
    // sent, and the session key is the key exchange key; the server works
    // it out the same way and the signed session goes on.
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.challenge_flags = 0x60088205;
        Client client(server);
        EXPECT(client.connect(address, error));
        EXPECT(server.proof_ok && (server.auth_flags & 0x40000030) == 0x40000000);
        char data[4] = {};
        EXPECT(client.read("game.iso", 0, data, 4, error) && server.signed_requests > 0 &&
               server.unsigned_requests == 0);
    }

    // A login that found no random numbers once: the same client logs in
    // once they are there.
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.has_random = false;
        Client client(server);
        EXPECT(!client.connect(address, error));
        EXPECT(client.connect_failure() == ConnectFailure::RandomSource);
        server.has_random = true;
        server.saw_auth = false;
        EXPECT(client.connect(address, error));
        char data[4] = {};
        EXPECT(client.read("game.iso", 0, data, 4, error) && server.signed_requests > 0);
    }

    // Errors after the login: a signed one is accepted and passed on as
    // the server's error (the connection goes on); an unsigned one on a
    // signed session is refused, and said to be an unsigned error reply.
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.refused_command = 5;  // CREATE
        server.refused_status = 0xc0000034;
        Client client(server);
        EXPECT(client.connect(address, error));
        Entry entry;
        EXPECT(!client.stat("game.iso", entry, error));
        EXPECT(error.find("signature") == std::string::npos && error.find("unsigned") == std::string::npos);
        server.refused_command = 0xffff;
        EXPECT(client.stat("game.iso", entry, error));
    }
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.refused_command = 5;
        server.refused_status = 0xc0000034;
        server.unsigned_errors = true;
        Client client(server);
        EXPECT(client.connect(address, error));
        Entry entry;
        EXPECT(!client.stat("game.iso", entry, error));
        EXPECT(error.find("unsigned error reply (status 0xc0000034)") != std::string::npos);
        EXPECT(error.find("without a signature") == std::string::npos);
    }

    // Signing only works with SMB 3.0 here (0x0302 is accepted defensively;
    // the client never offers it): another dialect is refused when the
    // server requires signing, and fine when it doesn't.
    for (const std::uint16_t dialect : {std::uint16_t{0x0210}, std::uint16_t{0x0311}, std::uint16_t{0x02ff}}) {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        server.dialect = dialect;
        Client client(server);
        EXPECT(!client.connect(address, error));
        EXPECT(error.find("SMB 3.0 or 3.0.2") != std::string::npos);
        EXPECT(client.connect_failure() == ConnectFailure::UnsupportedSecurity);
        Server relaxed;
        relaxed.challenge = true;
        relaxed.dialect = dialect;
        Client relaxed_client(relaxed);
        EXPECT(relaxed_client.connect(address, error));
    }
    // A session that asks for encryption is refused, signing or not.
    for (const bool signing : {true, false}) {
        Server server;
        server.challenge = true;
        server.require_signing = signing;
        server.key_exchange = true;
        server.encrypt_data = true;
        Client client(server);
        EXPECT(!client.connect(address, error));
        EXPECT(error.find("requires encryption, which RiftWii doesn't support") != std::string::npos);
        EXPECT(client.connect_failure() == ConnectFailure::UnsupportedSecurity);
    }

    // A guest login to a signing server that is then refused for another
    // reason (here a wrong share name) gets that reason, not the signing one.
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.guest = true;
        server.password.clear();
        server.refused_command = 3;
        server.refused_status = 0xc00000cc;
        Client client(server);
        EXPECT(!client.connect(parsed("smb://host/Games"), error));
        EXPECT(error.find("share name was not found") != std::string::npos);
        EXPECT(error.find("signing") == std::string::npos);
        EXPECT(client.connect_failure() == ConnectFailure::ShareNotFound);
    }

    // A fixed login, byte for byte. Server challenge 11 22 .. 88, client
    // challenge 8 x 01 (upstream's), user "u", password "p", no domain; the
    // random key is 40 41 .. 4f (the fake's source). The expected key field
    // is RC4(session base key, random key), the session base key worked out
    // outside the client (Python's hashlib and a hand-written MD4 over the
    // message the client sent), the flags the challenge's and ours.
    {
        Server server;
        server.challenge = true;
        server.require_signing = true;
        server.key_exchange = true;
        Client client(server);
        EXPECT(client.connect(address, error));
        EXPECT(server.proof_ok);
        const Bytes& message = server.auth_message;
        EXPECT(message.size() > 64 + 16);
        if (message.size() > 64 + 16) {
            // EncryptedRandomSessionKeyFields (offset 52): length 16, max
            // length 16, buffer offset 0x8c; the key sits there; then the
            // NegotiateFlags (offset 60).
            EXPECT(message.size() >= 0x8c + 16);
            EXPECT(Bytes(message.begin() + 52, message.begin() + 60) == hex_bytes("100010008c000000"));
            EXPECT(Bytes(message.begin() + 60, message.begin() + 64) == hex_bytes("15820860"));
            if (message.size() >= 0x8c + 16) {
                EXPECT(Bytes(message.begin() + 0x8c, message.begin() + 0x8c + 16) ==
                       hex_bytes("bc3ae911f50605ff629590e8e39c518c"));
            }
        }
        // The same login with no key exchange: an empty key field, flags
        // without NTLMSSP_NEGOTIATE_KEY_EXCH.
        Server plain;
        plain.challenge = true;
        plain.require_signing = true;
        Client plain_client(plain);
        EXPECT(plain_client.connect(address, error));
        EXPECT(plain.proof_ok && plain.auth_message.size() > 64);
        if (plain.auth_message.size() > 64) {
            EXPECT(Bytes(plain.auth_message.begin() + 52, plain.auth_message.begin() + 60) == Bytes(8, 0));
            EXPECT(Bytes(plain.auth_message.begin() + 60, plain.auth_message.begin() + 64) == hex_bytes("15820820"));
        }
    }

    // A guest login to a server that doesn't require signing works as before.
    Server open_server;
    open_server.challenge = true;
    open_server.guest = true;
    Client guest_client(open_server);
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

// The login message as macOS needs it: its fields where [MS-NLMP] puts them,
// and the time the server sent, as one more than two hours off is refused
// whatever the password.
void login_message() {
    struct Case {
        unsigned time_length;
        std::array<std::uint8_t, 8> sent_time;
        // NTProofStr, worked out apart from RiftWii's code from [MS-NLMP]
        // 3.3.2 for "user", "password" and challenge 1122334455667788.
        std::array<std::uint8_t, 16> proof;
    };
    const Case cases[] = {
        {8, {0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8},
         {0xd1, 0x51, 0xb0, 0xdf, 0xee, 0x21, 0x58, 0x00,
          0x1e, 0x74, 0x9c, 0xba, 0x73, 0x70, 0x66, 0xe8}},
        // Without a time from the server the login is what it always was.
        {0, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
         {0xe1, 0x03, 0x90, 0x03, 0xf6, 0xdf, 0x40, 0xec,
          0x61, 0xbb, 0xf7, 0x2a, 0x39, 0xfa, 0x0c, 0x6c}},
        // A time of the wrong size is passed back but not used.
        {4, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
         {0x61, 0xa4, 0x22, 0xad, 0x81, 0x6a, 0xd0, 0x34,
          0xf3, 0x67, 0x17, 0xe6, 0x34, 0x31, 0x41, 0xc8}},
    };
    for (const Case& test : cases) {
        Server server;
        server.challenge = true;
        server.named_challenge = true;
        server.password = "password";
        server.server_time_length = test.time_length;
        server.server_flags = 0xe28a8235;  // As a server that offers much sends them.
        Client client(server);
        std::string error;
        EXPECT(client.connect(parsed("smb://user:password@host/Games"), error));
        const auto& auth = server.auth_message;
        EXPECT(auth.size() >= 72);
        if (auth.size() < 72) continue;
        // [MS-NLMP] 2.2.1.3: no workstation (44) and no session key (52),
        // the flags both sides know (60) and an empty version (64). macOS
        // refuses a session key offset outside the message, even for no key.
        EXPECT(std::all_of(auth.begin() + 44, auth.begin() + 60, [](std::uint8_t byte) { return byte == 0; }));
        EXPECT(riftwii::le32(auth.data() + 60) == 0x20088235);
        EXPECT(std::all_of(auth.begin() + 64, auth.begin() + 72, [](std::uint8_t byte) { return byte == 0; }));
        const std::size_t count = riftwii::le16(auth.data() + 20);
        const std::size_t at = riftwii::le32(auth.data() + 24);
        EXPECT(at <= auth.size() && count >= 44 && count <= auth.size() - at);
        if (at > auth.size() || count < 44 || count > auth.size() - at) continue;
        const auto* response = auth.data() + at;
        EXPECT(std::equal(test.proof.begin(), test.proof.end(), response));
        EXPECT(std::equal(test.sent_time.begin(), test.sent_time.end(), response + 24));
    }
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
        // A refused login names the server's code for session.log.
        if (refusal.kind == ConnectFailure::LoginRefused) {
            const char* code = refusal.status == 0xc000006d ? "0xC000006D" : "0xC0000022";
            EXPECT(error.find(code) != std::string::npos);
        }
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
        server.password = "password";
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
        large.challenge_flags = 0x00800000;  // No flags in common with the client.
        large.password = "password";
        Client client(large);
        std::string error;
        EXPECT(client.connect(parsed("smb://user:password@host/Game%25Share"), error));
        // This challenge reaches past the login's header, so what the login
        // leaves unset would show. It agrees to no flags: UNICODE is still
        // sent, because the names always are UTF-16.
        EXPECT(large.auth_message.size() >= 72);
        if (large.auth_message.size() >= 72) {
            const auto header = large.auth_message.begin();
            EXPECT(std::all_of(header + 44, header + 60, [](std::uint8_t byte) { return byte == 0; }));
            EXPECT(riftwii::le32(large.auth_message.data() + 60) == 1);
            EXPECT(std::all_of(header + 64, header + 72, [](std::uint8_t byte) { return byte == 0; }));
        }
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
    login_message();
    hand_offs();
    file_versions();
    own_crypto();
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
    discovery_signing();
    discovery_header_signing();
    discovery_rvz_signing();
    rvz_discovery();
    connection_errors();
    clients();
    if (failures) std::cerr << failures << " netshare checks failed\n";
    return failures ? 1 : 0;
}
