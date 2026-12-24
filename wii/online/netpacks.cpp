// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netpacks.hpp"

#include <dirent.h>
#include <fat.h>
#include <ogc/es.h>
#include <ogc/lwp_watchdog.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

#include "d2xsd.hpp"
#include "frontend.hpp"
#include "i18n.hpp"
#include "log.hpp"
#include "loadersettings.hpp"
#include "netsock.hpp"
#include "padlayoutstore.hpp"
#include "textfile.hpp"
#include "riftwii/patch.hpp"
#include "riftwii/riifs_plan.hpp"
#include "riftwii/riifs_sync.hpp"
#include "riftwii/imagevolume.hpp"

namespace riftwii::wii {
namespace {

constexpr const char* kSettingPath = "sd:/riftwii/network.txt";
constexpr int kConnectMs = 4000;
constexpr int kDiscoverMs = 1500;
// One server's pack list, at every look at the drives: as many XMLs as the
// menu lists from one folder, and the time they may take to come.
constexpr std::uint32_t kMaxServerPacks = 256;
constexpr int kPackListMs = 30000;
bool g_force = false;
std::string g_synced;  // the selection the last successful copy was for

// The card through libfat, for the copy.
class CardStore final : public riifs::LocalStore {
public:
    ~CardStore() override {
        if (file_) std::fclose(file_);
    }
    // Asked of libfat once and then counted down as files are written: its
    // statvfs can walk the whole FAT, and a sync asks before every file.
    // Asked again when the count runs low or files were removed, so a card
    // with room is never refused on an old count.
    std::uint64_t free_bytes() override {
        if (!free_known_ || free_ < kRecheckBelow) {
            struct statvfs vfs;
            if (statvfs("sd:/", &vfs) != 0) return UINT64_MAX;
            free_ = static_cast<std::uint64_t>(vfs.f_bavail) * vfs.f_frsize;
            free_known_ = true;
        }
        return free_;
    }
    // Only "not there" is absent; a card that can't be read is an error
    // (CodeRabbit on GitHub, 17 Dec).
    bool file_size(const std::string& path, std::uint64_t& size, bool& exists) override {
        struct stat st;
        errno = 0;
        const bool found = stat(path.c_str(), &st) == 0;
        if (!found && errno != ENOENT && errno != ENOTDIR) return false;
        exists = found && S_ISREG(st.st_mode);
        size = exists ? static_cast<std::uint64_t>(st.st_size) : 0;
        return true;
    }
    bool list(const std::string& dir, std::vector<riifs::LocalEntry>& out, bool& exists) override {
        out.clear();
        errno = 0;
        DIR* d = opendir(dir.c_str());
        exists = d != nullptr;
        // Only a folder that isn't there is no folder; one the card can't
        // open is an error (CodeRabbit on GitHub, 17 Dec).
        if (!d) return errno == ENOENT || errno == ENOTDIR;
        while (const dirent* e = readdir(d)) {
            if (std::strcmp(e->d_name, ".") == 0 || std::strcmp(e->d_name, "..") == 0) continue;
            riifs::LocalEntry x;
            x.name = e->d_name;
            if (e->d_type == DT_UNKNOWN) {
                struct stat st;
                x.is_directory = stat((dir + "/" + x.name).c_str(), &st) == 0 && S_ISDIR(st.st_mode);
            } else {
                x.is_directory = e->d_type == DT_DIR;
            }
            out.push_back(std::move(x));
        }
        closedir(d);
        return true;
    }
    bool make_dirs(const std::string& dir) override {
        std::string::size_type pos = dir.find(":/");
        if (pos == std::string::npos) return false;
        pos += 2;
        for (;;) {
            pos = dir.find('/', pos);
            const std::string part = pos == std::string::npos ? dir : dir.substr(0, pos);
            struct stat st;
            if (stat(part.c_str(), &st) != 0 && mkdir(part.c_str(), 0777) != 0) return false;
            if (pos == std::string::npos) return true;
            ++pos;
        }
    }
    bool begin_file(const std::string& path) override {
        // A file replaced gives its space back: counted again when asked.
        struct stat st;
        if (stat(path.c_str(), &st) == 0) free_known_ = false;
        if (file_) std::fclose(file_);
        path_ = path;
        file_ = std::fopen(path.c_str(), "wb");
        if (file_) std::setvbuf(file_, nullptr, _IOFBF, 0x10000);
        return file_ != nullptr;
    }
    bool write(const std::uint8_t* data, std::size_t length) override {
        free_ -= std::min<std::uint64_t>(free_, length);
        return file_ && std::fwrite(data, 1, length, file_) == length;
    }
    bool end_file(bool keep) override {
        if (!file_) return false;
        const bool closed = std::fclose(file_) == 0;
        file_ = nullptr;
        if (!keep || !closed) {
            unlink(path_.c_str());
            free_known_ = false;  // its space is back
        }
        return closed;
    }
    bool read_file(const std::string& path, std::size_t cap, std::string& out, bool& exists) override {
        std::uint64_t size = 0;
        out.clear();
        if (!file_size(path, size, exists)) return false;
        return !exists || ReadTextFile(path, out, cap);
    }
    bool append_file(const std::string& path, const std::string& text) override {
        FILE* f = std::fopen(path.c_str(), "ab");
        if (!f) return false;
        const bool written = std::fwrite(text.data(), 1, text.size(), f) == text.size();
        return std::fclose(f) == 0 && written;
    }
    bool remove(const std::string& path) override {
        free_known_ = false;
        struct stat st;
        errno = 0;
        if (stat(path.c_str(), &st) != 0) return errno == ENOENT || errno == ENOTDIR;
        if (!S_ISDIR(st.st_mode)) return unlink(path.c_str()) == 0;
        std::vector<riifs::LocalEntry> entries;
        bool exists = false;
        if (!list(path, entries, exists)) return false;
        for (const riifs::LocalEntry& e : entries) {
            if (!remove(path + "/" + e.name)) return false;
        }
        return rmdir(path.c_str()) == 0;
    }

private:
    FILE* file_ = nullptr;
    std::string path_;
    static constexpr std::uint64_t kRecheckBelow = std::uint64_t(64) << 20;
    std::uint64_t free_ = 0;
    bool free_known_ = false;
};

std::string read_text(const std::string& path) {
    if (riftwii::is_usb_path(path)) {
        std::string text;
        read_usb_text(path, text);
        return text;
    }
    // No more than a pack may be (riftwii/patch.hpp), as on USB: a larger
    // file is left alone with a log line instead of read whole.
    std::string text;
    ReadTextFile(path, text, kMaxPackageXml);
    return text;
}

// The .xml files directly in `dir`, sorted, hidden ones (macOS "._x.xml")
// and folders left out. `read_all`: whether the folder was opened and
// read to its end (a missing one is not, nor one whose read failed).
std::vector<std::string> xml_names(const std::string& dir, std::size_t limit, bool& limited,
                                   bool* read_all = nullptr) {
    std::vector<std::string> names;
    if (read_all) *read_all = false;
    DIR* d = opendir(dir.c_str());
    if (!d) return names;
    // readdir returns null at the end and on a read error alike; only errno
    // tells them apart. libfat leaves ENOENT (or nothing) at a normal end.
    // Cleared before each call, so a value left by an earlier one counts
    // for nothing.
    for (;;) {
        errno = 0;
        const dirent* e = readdir(d);
        if (!e) break;
        if (e->d_name[0] == '.' || e->d_type == DT_DIR) continue;
        const char* dot = std::strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, ".xml") != 0) continue;
        if (names.size() >= limit) {
            limited = true;
            break;
        }
        names.push_back(e->d_name);
    }
    if (read_all) *read_all = !limited && (errno == 0 || errno == ENOENT);
    closedir(d);
    std::sort(names.begin(), names.end());
    return names;
}

std::vector<NetServer> cached_servers() {
    std::vector<NetServer> out;
    DIR* d = opendir(kNetCacheDir);
    if (!d) return out;
    while (const dirent* e = readdir(d)) {
        NetServer s;
        if (ParseServerFolder(e->d_name, s)) out.push_back(s);
    }
    closedir(d);
    return out;
}

std::string megabytes(std::uint64_t bytes) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return buf;
}

// One line for each folder with files or folders whose names the card can't
// take (riifs::name_ok). How many, not which: the names are the PC's.
void log_left_out(const std::string& folder, std::size_t names) {
    logf("RiiFS: %u file(s) or folder(s) in %s on the PC left out: the SD card can't take their names\n",
         static_cast<unsigned>(names), folder.c_str());
}

// Libfat writes back lazily; the compile reads the card raw. Unmounting
// flushes everything, as prepare_savegame does for its folder.
bool remount_card() {
    LogClose();
    fatUnmount("sd:");
    const bool mounted = fatMountSimple("sd", sd_interface());
    LogReopen();
    return mounted;
}

bool connect_server(SocketTransport& transport, riifs::Client& client, const NetServer& server, std::string& error) {
    if (!transport.connect(server, kConnectMs, error)) return false;
    if (!client.handshake(error)) {
        transport.close();
        return false;
    }
    return true;
}

}  // namespace

std::string ReadPackText(const std::string& path) { return read_text(path); }

std::vector<PackFile> ListPackFiles(std::size_t limit, bool& limited, bool keep_text,
                                    const std::vector<PackFile>* earlier, std::vector<NetworkXmlFolder>* network) {
    limited = false;
    std::vector<PackFile> out;
    std::size_t cached_bytes = 0;
    // The menu keys saved choices by `file`: a name already taken by the
    // first folder gets the second folder's name in front.
    const auto add = [&](const std::string& name, const std::string& path, const std::string& suffix) {
        std::string file = name + suffix;
        for (const PackFile& p : out) {
            if (p.file == file) {
                file = "apps/" + name + suffix;
                break;
            }
        }
        out.push_back({file, path, "", false});
    };
    for (const std::string& folder : pack_folders(Settings(), usb_volume_roots())) {
        const bool usb = is_usb_path(folder);
        const std::string device = usb ? usb_path_device(folder) : "sd:";
        const std::string drive_folder = usb ? image_volume_path(folder) : folder.substr(3);
        const bool standard = strcasecmp(drive_folder.c_str(), "/riivolution") == 0 ||
                              strcasecmp(drive_folder.c_str(), "/apps/riivolution") == 0;
        // A chosen folder's packs are kept by their whole path, so one named
        // like a pack in a usual folder does not take that pack's choices.
        const std::string suffix = !usb ? "" : device == "usb:" ? " @ USB" : " @ " + device;
        bool read_all = false;
        const auto names = usb ? usb_xml_names(folder)
                               : xml_names(folder, limit - std::min(limit, out.size()), limited, &read_all);
        NetworkXmlFolder servers;
        servers.folder = folder;
        // Kept for the network packs refresh only when this folder on the
        // card was read whole; otherwise the refresh reads it itself: a
        // folder that could not be opened (or is missing) or read to its
        // end, or an XML that read as nothing (it may have failed to read).
        bool read_whole = !usb && read_all;
        for (const std::string& name : names) {
            if (out.size() >= limit) {
                limited = true;
                break;
            }
            const std::string path = folder + "/" + name;
            // Read a moment ago, for the SD card's part of this look: the
            // text kept then is used, and the card is not read again. It
            // was a pack then (not an XML that only names a server).
            const PackFile* read_before = nullptr;
            if (earlier && !usb) {
                for (const PackFile& before : *earlier) {
                    if (before.text_cached && before.path == path) {
                        read_before = &before;
                        break;
                    }
                }
            }
            // An XML that only names a server (Riivolution's way of pointing
            // at one) is not a pack; with no <id> it would show for every game.
            std::string text = read_before ? read_before->text : read_text(path);
            if (text.empty()) read_whole = false;
            const bool names_server = text.find("<network") != std::string::npos;
            if (network && names_server) servers.names.push_back(name);
            if (!read_before && names_server) {
                Package package;
                std::string ignored;
                if (parse_package(text, package, ignored) && !package.networks.empty() && package.options.empty()) continue;
            }
            add(standard ? name : path, path, suffix);
            if (keep_text && text.size() <= kPackTextCacheBytes - cached_bytes) {
                cached_bytes += text.size();
                out.back().text.swap(text);
                out.back().text_cached = true;
            }
        }
        // Once the limit is reached, this folder and those after it were
        // not read whole.
        if (network && !limited && read_whole) network->push_back(std::move(servers));
    }
    for (const NetServer& server : cached_servers()) {
        for (const char* sub : {"/riivolution", "/apps/riivolution"}) {
            const std::string dir = std::string(kNetCacheDir) + "/" + server.folder() + sub;
            for (const std::string& name : xml_names(dir, limit - std::min(limit, out.size()), limited)) {
                add(name, dir + "/" + name, " @ " + server.label());
            }
        }
    }
    return out;
}

std::string PackFolderOf(const std::string& xml_sd_path) {
    std::string path = xml_sd_path.compare(0, 3, "sd:") == 0    ? xml_sd_path.substr(3)
                       : is_usb_path(xml_sd_path) ? image_volume_path(xml_sd_path)
                                                                 : xml_sd_path;
    const std::string net_root = NetworkRootOf(xml_sd_path);
    if (!net_root.empty() && path.compare(0, net_root.size(), net_root) == 0) path = path.substr(net_root.size());
    const std::size_t slash = path.rfind('/');
    if (slash == std::string::npos || slash == 0) return "/";
    return path.substr(0, slash);
}

DiscIdentity PackIdentity(const DiscProbe& probe) {
    DiscIdentity disc = probe.header.identity();
    u32 id = 0;
    if (ES_GetDeviceID(&id) >= 0) disc.console_id = id;
    return disc;
}

std::string NetworkRootOf(const std::string& xml_sd_path) {
    const std::string prefix = std::string(kNetCacheDir) + "/";
    if (xml_sd_path.compare(0, prefix.size(), prefix) != 0) return "";
    const std::size_t end = xml_sd_path.find('/', prefix.size());
    if (end == std::string::npos) return "";
    return xml_sd_path.substr(3, end - 3);  // without "sd:"
}

void RebasePlan(Plan& plan, const std::string& root) {
    const auto rebase = [&](std::string& path) {
        if (path.empty()) return;
        path = root + (path[0] == '/' ? "" : "/") + path;
    };
    for (FilePatch& f : plan.files) rebase(f.external);
    for (FolderPatch& f : plan.folders) rebase(f.external);
    for (MemoryPatch& m : plan.memory) rebase(m.valuefile);
    for (SavegamePatch& s : plan.savegames) rebase(s.external);
}

bool NetworkPacksEnabled() {
    std::string text = read_text(kSettingPath);
    return text.compare(0, 2, "on") == 0;
}

void SetNetworkPacksEnabled(bool on) {
    mkdir("sd:/riftwii", 0777);
    FILE* f = std::fopen(kSettingPath, "wb");
    if (!f) return;
    std::fputs(on ? "on\n" : "off\n", f);
    std::fclose(f);
}

void ForceNextSync() {
    g_force = true;
    g_synced.clear();
}

std::string RefreshNetworkPacks(const std::function<void(const char*)>& busy,
                                const std::vector<NetworkXmlFolder>* known) {
    g_synced.clear();
    // Which servers: those the card's XMLs name, and any on the network
    // when the setting is on or an XML leaves the address out.
    bool discover = NetworkPacksEnabled();
    std::vector<std::pair<std::string, std::uint16_t>> named;
    bool limited = false;
    for (const std::string& folder : pack_folders(Settings(), usb_volume_roots())) {
        // A folder the pack list read whole a moment ago: only its XMLs that
        // named a server (on a vWii with 27 packs, reading them all again
        // took about a quarter of a second of every start).
        const NetworkXmlFolder* listed = nullptr;
        if (known) {
            for (const NetworkXmlFolder& f : *known) {
                if (f.folder == folder) listed = &f;
            }
        }
        const auto names = listed                ? listed->names
                           : is_usb_path(folder) ? usb_xml_names(folder)
                                                 : xml_names(folder, 256, limited);
        for (const std::string& name : names) {
            const std::string text = read_text(folder + "/" + name);
            if (text.find("<network") == std::string::npos) continue;
            Package package;
            std::string error;
            if (!parse_package(text, package, error)) continue;
            for (const NetworkServer& s : package.networks) {
                if (s.address.empty()) {
                    discover = true;
                } else {
                    named.push_back({s.address, s.port});
                }
            }
        }
    }
    if (named.empty() && !discover) return "";

    if (busy) busy("Looking for network packs...");
    std::string error;
    if (!NetStart(error)) {
        logf("Network packs: %s\n", error.c_str());
        return "Network packs: " + error;
    }
    std::vector<NetServer> servers;
    const auto add = [&](const NetServer& s) {
        for (const NetServer& x : servers) {
            if (x.ip == s.ip && x.port == s.port) return;
        }
        servers.push_back(s);
    };
    for (const auto& n : named) {
        NetServer s;
        if (ResolveServer(n.first, n.second, s, error)) {
            add(s);
        } else {
            logf("Network packs: %s\n", error.c_str());
        }
    }
    if (discover) {
        for (const NetServer& s : DiscoverServers(riifs::kDefaultPort, kDiscoverMs)) add(s);
    }
    std::size_t packs = 0, reached = 0;
    std::string last_error;
    CardStore card;
    for (const NetServer& server : servers) {
        SocketTransport transport;
        riifs::Client client(transport);
        if (!connect_server(transport, client, server, error)) {
            logf("Network packs: %s: %s\n", server.label().c_str(), error.c_str());
            last_error = error;
            continue;
        }
        transport.set_time_limit(kPackListMs);
        // Both folders Riivolution reads; a server without one is fine.
        std::vector<riifs::SyncItem> lists(2);
        lists[0].path = "/riivolution";
        lists[1].path = "/apps/riivolution";
        for (riifs::SyncItem& list : lists) {
            list.folder = true;
            list.recursive = false;
            list.suffix = ".xml";
        }
        riifs::SyncOptions options;
        options.force = true;  // small, and a pack list must never be stale
        options.max_file_bytes = kMaxPackageXml;  // a bigger one isn't read as a pack
        options.max_files = kMaxServerPacks;
        options.left_out = log_left_out;
        riifs::SyncStats stats;
        const std::string root = std::string(kNetCacheDir) + "/" + server.folder();
        if (!riifs::sync(client, card, root, lists, options, stats, error)) {
            if (transport.time_is_up()) {
                error = "the pack list took longer than " + std::to_string(kPackListMs / 1000) + " seconds";
            }
            logf("Network packs: %s: %s\n", server.label().c_str(), error.c_str());
            last_error = error;
            continue;
        }
        client.goodbye();
        ++reached;
        packs += stats.checked;
        if (stats.too_big != 0) {
            logf("Network packs: %s: %u XML(s) left out: bigger than the %u bytes a pack's may be\n",
                 server.label().c_str(), static_cast<unsigned>(stats.too_big), static_cast<unsigned>(kMaxPackageXml));
        }
        if (stats.too_many != 0) {
            logf("Network packs: %s: %u XML(s) left out: only the first %u are listed\n", server.label().c_str(),
                 static_cast<unsigned>(stats.too_many), static_cast<unsigned>(kMaxServerPacks));
        }
        logf("Network packs: %s: %u pack(s)\n", server.label().c_str(), static_cast<unsigned>(stats.checked));
    }
    NetStop();
    if (servers.empty()) return "Network packs: no RiiFS server answered";
    if (reached == 0) return "Network packs: " + last_error;
    return "Network packs: " + std::to_string(packs) + " from " + std::to_string(reached) + " PC(s)";
}

namespace {
// Where a launch's layout comes from, when a network pack gives it: its
// server's cache folder ("/riftwii/riifs/<server>") and the layout and
// gestures folder as the PC names them.
struct NetControls {
    std::string root;
    std::string layout;
    std::string gestures;
};

// The gestures a layout of `text` names for any Wii controller form (the
// form may not be settled when the copy runs: a launch from the disc page
// copies first): the pack's own, and those with the player's own layout over
// it, as the launch reads them. The pack's own are kept whatever the
// player's layout does, so changing or dropping it offline still finds them
// (CodeRabbit on GitHub, 17 Dec).
std::vector<std::string> controls_gesture_names(const std::string& game_id, const std::string& text) {
    std::vector<std::string> names;
    std::set<std::string> seen;
    for (const std::string& id : {std::string(), game_id}) {  // no ID: no player's layout
        for (const GcShape shape : {GcShape::Classic, GcShape::Nunchuk, GcShape::Sideways, GcShape::Pointing}) {
            for (const std::string& name : PadLayoutGestureNames(id, shape, text))
                if (seen.insert(name).second) names.push_back(name);
        }
    }
    return names;
}

// Brings the launch's layout and the gestures it names from the PC into the
// controls cache (riifs::copy_controls). A failure is a warning: the game
// starts with whatever controls the card has.
bool copy_network_controls(riifs::Client& client, riifs::LocalStore& card, const std::string& folder,
                           const NetControls& controls, const std::string& game_id,
                           std::vector<std::string>& warnings) {
    riifs::ControlsRequest request;
    request.layout = controls.layout;
    request.gestures = controls.gestures;
    request.layout_cap = kPadLayoutCap;
    request.gesture_cap = kGestureFileCap;
    request.max_gestures = 8 * kGcLayoutGestures;  // each Wii form's, the pack's and the player's, at most
    request.names = [&](const std::string& text) { return controls_gesture_names(game_id, text); };
    riifs::ControlsResult result;
    std::string error;
    const std::string local = std::string(kNetworkControlsCache) + "/" + folder;
    if (!riifs::copy_controls(client, card, local, request, result, error)) {
        const std::string note = error + "; the game starts with the controls on the SD card, if any";
        warnings.push_back(note);
        logf("%s\n", note.c_str());
        return false;
    }
    if (result.layout_missing) {
        logf("RiiFS: the PC no longer has %s: the built-in layout is used\n", controls.layout.c_str());
        return true;
    }
    logf("RiiFS: controls: %s and %u gesture(s), %s\n", controls.layout.c_str(), result.gestures,
         megabytes(result.bytes).c_str());
    for (const std::string& name : result.skipped)
        logf("RiiFS: controls: gesture \"%s\" not copied (the PC lacks %s/%s.txt, it's past %u bytes, or the name "
             "can't be a file): the shared one is used\n",
             name.c_str(), controls.gestures.c_str(), name.c_str(), static_cast<unsigned>(kGestureFileCap));
    return true;
}
}  // namespace

bool RefuseNetworkPack(const PackageChoices& pack, const std::string& xml, std::string& error) {
    error.clear();
    const NetworkPackAnswer answer = network_pack_answer(pack, xml);
    if (answer == NetworkPackAnswer::Allowed) return false;
    const bool changed = answer == NetworkPackAnswer::HasChanged;
    logf("Mods: %s: this mod comes from a PC and %s; start the game from its page in RiftWii to be asked\n",
         pack.xml_sd_path.c_str(), changed ? "has changed since it was allowed" : "was not allowed yet");
    const std::string name = pack.xml_sd_path.substr(pack.xml_sd_path.find_last_of('/') + 1);
    error = changed ? tr("{1} has changed on the PC since you last allowed it. Start the game from its page in RiftWii to be asked again.", {name})
                    : tr("{1} comes from a PC and you haven't allowed it yet. Start the game from its page in RiftWii to be asked.", {name});
    return true;
}

bool SyncNetworkPackages(const std::vector<PackageChoices>& packages, const DiscProbe& probe,
                         std::vector<std::string>& warnings, std::string& error) {
    // What each server must provide: the chosen options' files, as the
    // server names them. The save folders are the card's, never replaced.
    std::map<std::string, std::vector<riifs::SyncItem>> items;
    std::map<std::string, std::vector<std::string>> keep;
    const DiscIdentity disc = PackIdentity(probe);
    std::string signature = disc.id;
    // The launch's layout: the first pack that applies and names one, as
    // LaunchModel::pack_gc_layout picks it. Only a network pack's is copied,
    // into a folder of its own (kNetworkControlsCache), where no patch or
    // save can share its files (CodeRabbit on GitHub, 17 Dec).
    bool layout_found = false;
    NetControls controls;
    for (const PackageChoices& selection : packages) {
        const std::string root = NetworkRootOf(selection.xml_sd_path);
        if (root.empty() && layout_found) continue;
        Package package;
        std::string why;
        const std::string text = read_text(selection.xml_sd_path);
        // Before anything is copied for it. (One that can't be read is
        // reported as that, below.)
        if (!text.empty() && RefuseNetworkPack(selection, text, error)) return false;
        bool read = parse_package(text, package, why, PackFolderOf(selection.xml_sd_path));
        for (const auto& c : selection.choices) {
            if (read && !select_choice(package, c.first, c.second, why)) read = false;
        }
        if (!read) {
            // A pack on the card or USB that can't be read is the compile's
            // to report; a network pack's stops the copy.
            if (root.empty()) continue;
            error = selection.xml_sd_path + ": " + why;
            return false;
        }
        if (!layout_found) {
            bool applies = package.options.empty();
            for (const Option& o : package.options)
                if (o.selected != 0 && o.selected <= o.choices.size()) applies = true;
            std::string layout, gestures, set_folder;
            // A network layout the copy can't keep is skipped, as
            // LaunchModel::pack_gc_layout skips it.
            if (applies && chosen_gc_layout_files(package, PackFolderOf(selection.xml_sd_path), layout, gestures) &&
                (root.empty() || riifs::controls_set_folder(layout, set_folder))) {
                layout_found = true;
                if (!root.empty()) controls = {root, layout, gestures};
            }
        }
        if (root.empty()) continue;
        signature += "\n" + selection.xml_sd_path;
        for (const auto& c : selection.choices) signature += "\t" + c.first + "=" + c.second;
        riifs::PackCopy copy;
        if (!riifs::plan_pack_copy(package, disc, copy, error)) return false;
        std::vector<riifs::SyncItem>& list = items[root];
        list.insert(list.end(), copy.items.begin(), copy.items.end());
        // Copied from the PC once, when the card has no save yet.
        std::vector<std::string>& saves = keep[root];
        saves.insert(saves.end(), copy.saves.begin(), copy.saves.end());
        if (copy.with_console_id != 0) {
            logf("RiiFS: %s: %u path(s) with this Wii's own number ({$__ngid}) are not asked of the PC; the card's are used\n",
                 selection.xml_sd_path.c_str(), static_cast<unsigned>(copy.with_console_id));
        }
    }
    if (!controls.root.empty()) signature += "\ncontrols\t" + controls.root + controls.layout;
    if (items.empty() && controls.root.empty()) return true;
    if (!g_force && signature == g_synced) {
        logf("RiiFS: copied for this selection a moment ago; not again\n");
        return true;
    }
    g_synced.clear();

    const bool force = g_force;
    g_force = false;
    CardStore card;
    // Before the network: a game started without the PC saves here too.
    for (const auto& saves : keep) {
        std::string why;
        if (riifs::remember_saves(card, "sd:" + saves.first, saves.second, why)) continue;
        const std::string note = why + "; another pack's copy could replace this pack's saves";
        warnings.push_back(note);
        logf("%s\n", note.c_str());
    }
    if (!NetStart(error)) {
        warnings.push_back("RiiFS: " + error + "; the files copied last time are used");
        logf("RiiFS: %s; the files copied last time are used\n", error.c_str());
        error.clear();
        return true;
    }
    bool ok = true;
    unsigned unreached = 0;
    bool controls_failed = false;
    std::set<std::string> roots;  // each server once: its patches, then the launch's controls
    for (const auto& entry : items) roots.insert(entry.first);
    if (!controls.root.empty()) roots.insert(controls.root);
    for (const std::string& root : roots) {
        NetServer server;
        const std::string folder = root.substr(root.find_last_of('/') + 1);
        if (!ParseServerFolder(folder, server)) continue;
        SocketTransport transport;
        riifs::Client client(transport);
        if (!connect_server(transport, client, server, error)) {
            const std::string note = "RiiFS: " + server.label() + " not reachable (" + error +
                                     "); the files copied last time are used";
            warnings.push_back(note);
            logf("%s\n", note.c_str());
            error.clear();
            ++unreached;
            continue;
        }
        const std::vector<riifs::SyncItem>& list = items[root];
        logf("RiiFS: %s: checking %u item(s)%s\n", server.label().c_str(), static_cast<unsigned>(list.size()),
             force ? ", copying everything again" : "");
        riifs::SyncOptions options;
        options.force = force;
        options.keep = keep[root];
        options.left_out = log_left_out;
        u64 last = gettime();
        options.progress = [&](const riifs::SyncStats& s, const std::string&) {
            const u64 now = gettime();
            if (ticks_to_millisecs(diff_ticks(last, now)) >= 2000) {
                last = now;
                logf("RiiFS: %u checked, %u copied (%s)\n", s.checked, s.copied, megabytes(s.bytes).c_str());
            }
            return true;
        };
        riifs::SyncStats stats;
        if (!riifs::sync(client, card, "sd:" + root, list, options, stats, error)) {
            ok = false;
            break;
        }
        if (root == controls.root && !copy_network_controls(client, card, folder, controls, disc.id, warnings))
            controls_failed = true;
        client.goodbye();
        logf("RiiFS: %s: %u file(s) checked, %u copied (%s), %u removed, %u missing on the PC\n",
             server.label().c_str(), stats.checked, stats.copied, megabytes(stats.bytes).c_str(), stats.removed,
             stats.missing);
        if (stats.kept != 0) {
            logf("RiiFS: %u file(s) or folder(s) left as they are on the card: save folders (listed in %s)\n",
                 stats.kept, riifs::saves_list_path("sd:" + root).c_str());
        }
    }
    NetStop();
    if (!remount_card() && ok) {
        error = "cannot mount the SD card again after the RiiFS copy";
        return false;
    }
    // A PC that wasn't reached copied nothing, and controls that didn't come
    // down are tried again: the next launch copies again.
    if (ok && unreached == 0 && !controls_failed) g_synced = signature;
    return ok;
}

}  // namespace riftwii::wii
