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
#include "log.hpp"
#include "loadersettings.hpp"
#include "netsock.hpp"
#include "padlayoutstore.hpp"
#include "textfile.hpp"
#include "riftwii/patch.hpp"
#include "riftwii/riifs_sync.hpp"
#include "riftwii/imagevolume.hpp"

namespace riftwii::wii {
namespace {

constexpr const char* kSettingPath = "sd:/riftwii/network.txt";
constexpr int kConnectMs = 4000;
constexpr int kDiscoverMs = 1500;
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
    bool file_size(const std::string& path, std::uint64_t& size, bool& exists) override {
        struct stat st;
        exists = stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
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
    bool remove(const std::string& path) override {
        free_known_ = false;
        struct stat st;
        if (stat(path.c_str(), &st) != 0) return true;
        if (!S_ISDIR(st.st_mode)) return unlink(path.c_str()) == 0;
        std::vector<riifs::LocalEntry> entries;
        bool exists = false;
        list(path, entries, exists);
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
// and folders left out.
std::vector<std::string> xml_names(const std::string& dir, std::size_t limit, bool& limited) {
    std::vector<std::string> names;
    DIR* d = opendir(dir.c_str());
    if (!d) return names;
    while (const dirent* e = readdir(d)) {
        if (e->d_name[0] == '.' || e->d_type == DT_DIR) continue;
        const char* dot = std::strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, ".xml") != 0) continue;
        if (names.size() >= limit) {
            limited = true;
            break;
        }
        names.push_back(e->d_name);
    }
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
                                    const std::vector<PackFile>* earlier) {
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
        const auto names = usb ? usb_xml_names(folder)
                               : xml_names(folder, limit - std::min(limit, out.size()), limited);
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
            if (!read_before && text.find("<network") != std::string::npos) {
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

std::string RefreshNetworkPacks(const std::function<void(const char*)>& busy) {
    g_synced.clear();
    // Which servers: those the card's XMLs name, and any on the network
    // when the setting is on or an XML leaves the address out.
    bool discover = NetworkPacksEnabled();
    std::vector<std::pair<std::string, std::uint16_t>> named;
    bool limited = false;
    for (const std::string& folder : pack_folders(Settings(), usb_volume_roots())) {
        const auto names = is_usb_path(folder) ? usb_xml_names(folder) : xml_names(folder, 256, limited);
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
        riifs::SyncStats stats;
        const std::string root = std::string(kNetCacheDir) + "/" + server.folder();
        if (!riifs::sync(client, card, root, lists, options, stats, error)) {
            logf("Network packs: %s: %s\n", server.label().c_str(), error.c_str());
            last_error = error;
            continue;
        }
        client.goodbye();
        ++reached;
        packs += stats.checked;
        logf("Network packs: %s: %u pack(s)\n", server.label().c_str(), static_cast<unsigned>(stats.checked));
    }
    NetStop();
    if (servers.empty()) return "Network packs: no RiiFS server answered";
    if (reached == 0) return "Network packs: " + last_error;
    return "Network packs: " + std::to_string(packs) + " from " + std::to_string(reached) + " PC(s)";
}

namespace {
// The PC's latest answer for one server file: whether it has it, and the
// path as first spelled. Keyed by folded_path.
struct Answer {
    bool present = false;
    std::string path;
};
using Answers = std::map<std::string, Answer>;

// A server path with ASCII letters in lower case, as RiiFS compares them.
std::string folded_path(std::string path) {
    for (char& c : path)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return path;
}

// A network pack's chosen layout and the gestures folder beside it, as the
// server names them.
struct NetLayout {
    std::string file;
    std::string gestures;
};

// The gestures each copied layout names for any Wii controller form
// (PadLayoutGestureNames, with the player's own layout over it, as the launch
// reads them; the form may not be settled yet when the copy runs), each from
// the gestures folder beside it: only those, so a pack's other files stay on
// the PC. One the PC no longer has stays on the card (its path could be
// another pack's save) and goes in `answers` as missing; the caller marks it
// withdrawn, so the shared set's is used instead (SetWithdrawnPackFiles;
// CodeRabbit on GitHub, 17 Dec).
bool sync_layout_gestures(riifs::Client& client, riifs::LocalStore& card, const std::string& root,
                          const std::vector<NetLayout>& layouts, const std::string& game_id,
                          const riifs::SyncOptions& options, riifs::SyncStats& stats, Answers& answers,
                          std::string& error) {
    std::vector<riifs::SyncItem> items;
    std::set<std::string> named;
    for (const NetLayout& l : layouts) {
        for (const GcShape shape : {GcShape::Classic, GcShape::Nunchuk, GcShape::Sideways, GcShape::Pointing}) {
            for (const std::string& name : PadLayoutGestureNames(game_id, shape, "sd:" + root + l.file)) {
                riifs::SyncItem item;
                item.path = l.gestures + "/" + name + ".txt";
                item.keep_missing = true;
                // The card's folders ignore case: two spellings are one file.
                if (named.insert(folded_path(item.path)).second) items.push_back(item);
            }
        }
    }
    // One at a time, to know which the PC lacks.
    for (const riifs::SyncItem& item : items) {
        // One the copy before already found on the PC is on the card as the
        // PC has it; copying it again under another spelling could replace an
        // ordinary patch's file that shares its card name.
        const auto seen = answers.find(folded_path(item.path));
        if (seen != answers.end() && seen->second.present) continue;
        const std::uint32_t missing = stats.missing;
        if (!riifs::sync(client, card, "sd:" + root, {item}, options, stats, error)) return false;
        if (stats.missing != missing) answers[folded_path(item.path)] = {false, item.path};
    }
    return true;
}

// Brings the withdrawn marks under `root` in line with the PC's latest answer
// for each file: one it has (whichever pass checked it, an ordinary patch's
// included) loses its mark; one it lacks gains one. A file not asked about
// keeps its mark as it was. Case is ignored, as on the card.
void apply_answers(const std::string& root, const Answers& answers, std::vector<std::string>& withdrawn) {
    const std::string prefix = "sd:" + root;
    const auto answer_for = [&](const std::string& w) -> const Answer* {
        if (w.size() < prefix.size() || folded_path(w.substr(0, prefix.size())) != folded_path(prefix)) return nullptr;
        const auto it = answers.find(folded_path(w.substr(prefix.size())));
        return it == answers.end() ? nullptr : &it->second;
    };
    withdrawn.erase(std::remove_if(withdrawn.begin(), withdrawn.end(),
                                   [&](const std::string& w) {
                                       const Answer* a = answer_for(w);
                                       return a != nullptr && a->present;
                                   }),
                    withdrawn.end());
    for (const auto& a : answers) {
        if (a.second.present) continue;
        const bool marked = std::any_of(withdrawn.begin(), withdrawn.end(),
                                        [&](const std::string& w) { return answer_for(w) == &a.second; });
        if (!marked) withdrawn.push_back(prefix + a.second.path);
    }
}
}  // namespace

bool SyncNetworkPackages(const std::vector<PackageChoices>& packages, const DiscProbe& probe,
                         std::vector<std::string>& warnings, std::string& error) {
    // What each server must provide: the chosen options' files, as the
    // server names them. The save folders are the card's, never replaced.
    std::map<std::string, std::vector<riifs::SyncItem>> items;
    std::map<std::string, std::vector<std::string>> keep;
    std::map<std::string, std::vector<NetLayout>> layouts;
    const DiscIdentity disc = PackIdentity(probe);
    std::string signature = disc.id;
    for (const PackageChoices& selection : packages) {
        const std::string root = NetworkRootOf(selection.xml_sd_path);
        if (root.empty()) continue;
        signature += "\n" + selection.xml_sd_path;
        for (const auto& c : selection.choices) signature += "\t" + c.first + "=" + c.second;
        Package package;
        if (!parse_package(read_text(selection.xml_sd_path), package, error, PackFolderOf(selection.xml_sd_path))) {
            error = selection.xml_sd_path + ": " + error;
            return false;
        }
        for (const auto& c : selection.choices) {
            if (!select_choice(package, c.first, c.second, error)) {
                error = selection.xml_sd_path + ": " + error;
                return false;
            }
        }
        PlanOptions allowed;
        allowed.allow_filename_targets = true;
        allowed.allow_folders = true;
        allowed.allow_memory = true;
        allowed.allow_savegames = true;
        Plan plan;
        if (!plan_package(package, disc, allowed, plan, error)) return false;
        std::vector<riifs::SyncItem>& list = items[root];
        for (const FilePatch& f : plan.files) {
            if (f.external.empty()) continue;
            riifs::SyncItem item;
            item.path = f.external;
            list.push_back(item);
        }
        for (const FolderPatch& f : plan.folders) {
            if (f.external.empty()) continue;
            riifs::SyncItem item;
            item.path = f.external;
            item.folder = true;
            item.recursive = f.recursive;
            list.push_back(item);
        }
        for (const MemoryPatch& m : plan.memory) {
            if (m.valuefile.empty()) continue;
            riifs::SyncItem item;
            item.path = m.valuefile;
            list.push_back(item);
        }
        // A controls pack's chosen layout (ReloadNetworkPadLayout reads it
        // from this copy before the game starts): no patch names it. Then the
        // gestures it names, from the gestures folder beside it, once it's
        // here (sync_layout_gestures). Copied whatever the controller form:
        // a launch from the disc page copies before its form is settled
        // (CodeRabbit on GitHub, 17 Dec). The PC lacking the layout leaves
        // the card alone: its path is the pack's to name, and could be
        // another pack's save.
        std::string layout, gestures;
        if (chosen_gc_layout_files(package, PackFolderOf(selection.xml_sd_path), layout, gestures)) {
            riifs::SyncItem file;
            file.path = layout;
            file.keep_missing = true;
            list.push_back(file);
            layouts[root].push_back({layout, gestures});
        }
        for (const SavegamePatch& s : plan.savegames) {
            // Copied from the PC once, when the card has no save yet.
            keep[root].push_back(s.external);
            riifs::SyncItem item;
            item.path = s.external;
            item.folder = true;
            list.push_back(item);
        }
    }
    if (items.empty()) return true;
    if (!g_force && signature == g_synced) {
        logf("RiiFS: copied for this selection a moment ago; not again\n");
        return true;
    }
    g_synced.clear();

    const bool force = g_force;
    g_force = false;
    if (!NetStart(error)) {
        warnings.push_back("RiiFS: " + error + "; the files copied last time are used");
        logf("RiiFS: %s; the files copied last time are used\n", error.c_str());
        error.clear();
        return true;
    }
    CardStore card;
    bool ok = true;
    unsigned unreached = 0;
    std::vector<std::string> withdrawn = WithdrawnPackFiles();  // what's known; this copy's checks update it
    for (const auto& entry : items) {
        NetServer server;
        const std::string folder = entry.first.substr(entry.first.find_last_of('/') + 1);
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
        logf("RiiFS: %s: checking %u item(s)%s\n", server.label().c_str(), static_cast<unsigned>(entry.second.size()),
             force ? ", copying everything again" : "");
        riifs::SyncOptions options;
        options.force = force;
        options.keep = keep[entry.first];
        u64 last = gettime();
        Answers answers;  // the PC's latest answer per file, from every pass
        options.progress = [&](const riifs::SyncStats& s, const std::string& current) {
            answers[folded_path(current)] = {true, current};
            const u64 now = gettime();
            if (ticks_to_millisecs(diff_ticks(last, now)) >= 2000) {
                last = now;
                logf("RiiFS: %u checked, %u copied (%s)\n", s.checked, s.copied, megabytes(s.bytes).c_str());
            }
            return true;
        };
        riifs::SyncStats stats;
        const bool copied =
            riifs::sync(client, card, "sd:" + entry.first, entry.second, options, stats, error) &&
            sync_layout_gestures(client, card, entry.first, layouts[entry.first], disc.id, options, stats, answers,
                                 error);
        // What the PC answered stands even when a later file failed: a
        // gesture seeded inside a new save folder isn't checked again next
        // time (CodeRabbit on GitHub, 17 Dec).
        apply_answers(entry.first, answers, withdrawn);
        if (!copied) {
            ok = false;
            break;
        }
        client.goodbye();
        logf("RiiFS: %s: %u file(s) checked, %u copied (%s), %u removed, %u missing on the PC\n",
             server.label().c_str(), stats.checked, stats.copied, megabytes(stats.bytes).c_str(), stats.removed,
             stats.missing);
    }
    NetStop();
    SetWithdrawnPackFiles(std::move(withdrawn));
    if (!remount_card() && ok) {
        error = "cannot mount the SD card again after the RiiFS copy";
        return false;
    }
    // A PC that wasn't reached copied nothing: the next launch tries again.
    if (ok && unreached == 0) g_synced = signature;
    return ok;
}

}  // namespace riftwii::wii
