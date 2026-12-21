// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/ftp.hpp"

#include <algorithm>
#include <cctype>

#include "riftwii/parental.hpp"

namespace riftwii::ftp {
namespace {

std::string lower(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    }
    return text;
}

bool allowed(const Options& options, const std::string& path) {
    if (path == "/") return true;
    const std::size_t slash = path.find('/', 1);
    const std::string device = path.substr(1, slash - 1);
    if (device == "nand") {
        // Only existing Wii game save trees, never system titles, tickets or keys.
        if (!options.nand || !options.protect || !options.ready()) return false;
        if (slash == std::string::npos) return true;
        const auto end = path.find('/', slash + 1);
        const std::string id = path.substr(slash + 1, end - (slash + 1));
        // Replacing /nand with /title/00010000 and adding /data uses 15 more bytes.
        constexpr std::size_t native_prefix_extra = 15;
        return id.size() == 8 && id.find_first_not_of("0123456789abcdef") == std::string::npos &&
               path.size() + native_prefix_extra < 64;
    }
    if (device != "sd" && device != "usb") return false;
    if (device == "sd" ? !options.sd : !options.usb) return false;
    if (slash == std::string::npos) return true;

    if (is_log_path(path)) return options.share_logs;

    // Keep settings, network credentials, other logs, launch requests and the
    // running app private. FAT also accepts DOS aliases for long names.
    const std::string rest = lower(path.substr(slash + 1)) + "/";
    if (rest == "riftwii/" || rest == "apps/") return true;
    // The official app, the channel installer and side-by-side test builds
    // each have their own executable and may have different plugins.
    if (rest.rfind("apps/riftwii/", 0) == 0 || rest.rfind("apps/riftwii-", 0) == 0 ||
        rest.rfind("apps/riftwii_", 0) == 0) return false;
    if (rest.rfind("riftwii/", 0) != 0) return true;
    for (const char* folder : {"themes", "covers", "covers3d", "cheats", "music", "screenshots", "lang", "packs"}) {
        if (rest.rfind(std::string("riftwii/") + folder + "/", 0) == 0) return true;
    }
    return false;
}

Request reply(const std::string& message) {
    return {Op::Reply, message};
}

// Some file managers listen for the data connection. Only call back the
// signed-in device itself, never a supplied third-party address or service.
Request active_request(const std::string& arg, bool extended, std::uint32_t peer) {
    const auto invalid = reply("501 Use this client's IPv4 address and a non-privileged port");
    if (!peer || arg.empty()) return invalid;
    const char delimiter = extended ? arg.front() : ',';
    std::size_t start = 0;
    if (extended) {
        if (delimiter < 33 || delimiter > 126 || arg.size() < 4 || arg[1] != '1' ||
            arg[2] != delimiter || arg.back() != delimiter) return invalid;
        start = 3;
    }
    std::uint32_t address = 0;
    unsigned port = 0;
    const unsigned fields = extended ? 5 : 6;
    for (unsigned i = 0; i < fields; ++i) {
        const char separator = extended && i < 3 ? '.' : delimiter;
        const auto end = arg.find(separator, start);
        const bool last = i + 1 == fields;
        if (last && extended && end != arg.size() - 1) return invalid;
        if ((end == std::string::npos) != (last && !extended)) return invalid;
        const auto field = arg.substr(start, end - start);
        const bool full_port = last && extended;
        if (field.empty() || field.size() > (full_port ? 5u : 3u)) return invalid;
        unsigned value = 0;
        for (char c : field) {
            if (c < '0' || c > '9') return invalid;
            value = value * 10 + (c - '0');
        }
        if (value > (full_port ? 65535u : 255u)) return invalid;
        if (i < 4) address = (address << 8) | value;
        else port = (port << 8) | value;
        if (!last) start = end + 1;
    }
    if (address != peer || port < 1024) return invalid;
    return {Op::Active, {}, static_cast<std::uint16_t>(port)};
}

}  // namespace

bool valid_user(const std::string& name) {
    return !name.empty() && name.size() <= 32 && lower(name) != "anonymous" && lower(name) != "ftp" &&
           name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-") == std::string::npos;
}

bool parse_port(const std::string& text, std::uint16_t& port) {
    if (text.empty() || text.size() > 5 || text.find_first_not_of("0123456789") != std::string::npos) return false;
    unsigned value = 0;
    for (char c : text) value = value * 10 + (c - '0');
    if (value == 0 || value > 65535) return false;
    port = static_cast<std::uint16_t>(value);
    return true;
}

bool Options::ready() const {
    return port && (!protect || (valid_user(user) && parental_record_valid(record)));
}

Options load(const Fields& fields) {
    Options options;
    const auto read = [&](const char* key, const std::string& fallback) {
        const auto it = fields.find(key);
        return it == fields.end() ? fallback : it->second;
    };
    options.warned = read("ftp_warned", "") == "yes";
    options.sd = read("ftp_sd", "on") == "on";
    options.usb = read("ftp_usb", "on") == "on";
    options.protect = read("ftp_protect", "off") != "off";
    // A saved choice wins over the defaults. A damaged value must never
    // grant permission to change existing files.
    options.remove = read("ftp_delete", "on") == "on";
    options.replace = read("ftp_replace", "on") == "on";
    options.log = read("ftp_log", "") == "on";
    options.share_logs = read("ftp_share_logs", "") == "on";
    options.user = read("ftp_user", "riftwii");
    options.record = read("ftp_password", "");
    const auto port = fields.find("ftp_port");
    const bool valid_port = port == fields.end() || parse_port(port->second, options.port);
    options.automatic = valid_port && options.warned && options.ready() && read("ftp_auto", "") == "on";
    return options;
}

void Options::save(Fields& fields) const {
    fields["ftp_auto"] = automatic ? "on" : "off";
    fields["ftp_warned"] = warned ? "yes" : "no";
    fields["ftp_sd"] = sd ? "on" : "off";
    fields["ftp_usb"] = usb ? "on" : "off";
    fields["ftp_protect"] = protect ? "on" : "off";
    fields["ftp_delete"] = remove ? "on" : "off";
    fields["ftp_replace"] = replace ? "on" : "off";
    fields["ftp_log"] = log ? "on" : "off";
    fields["ftp_share_logs"] = share_logs ? "on" : "off";
    fields["ftp_user"] = user;
    fields["ftp_password"] = record;
    fields["ftp_port"] = std::to_string(port);
}

bool local_peer(std::uint32_t host, std::uint32_t mask, std::uint32_t peer) {
    return host && mask && peer && (host & mask) == (peer & mask);
}

std::string resolve(const Options& options, const std::string& cwd, const std::string& name) {
    if (name.size() > 480) return {};
    std::string path = name.empty() || name.front() != '/' ? cwd : "/";
    for (std::size_t start = 0; start < name.size();) {
        const auto end = name.find('/', start);
        const std::string part = name.substr(start, end - start);
        start = end == std::string::npos ? name.size() : end + 1;
        if (part.empty() || part == ".") continue;
        if (part == "..") {
            if (path == "/") return {};
            path.resize(std::max<std::size_t>(1, path.rfind('/')));
            continue;
        }
        if (part.size() > 255 || part.front() == ' ' || part.back() == ' ' || part.back() == '.' ||
            part.find_first_of("\\:\"<>|*?~") != std::string::npos || lower(part).rfind(".rwftp", 0) == 0)
            return {};
        for (unsigned char c : part) {
            if (c < 32 || c == 127) return {};
        }
        if (path.rfind("/nand/", 0) == 0 && part.size() > 12) return {};
        if (path != "/") path += '/';
        path += part;
        if (path.size() > 480 || !allowed(options, path)) return {};
    }
    return allowed(options, path) ? path : "";
}

bool is_log_path(const std::string& path) {
    // FAT ignores case. Only the FTP log and its previous copy may be
    // listed in this folder, which also holds private diagnostic files.
    if (path.rfind("/sd/", 0) != 0) return false;
    const auto name = lower(path);
    return name == "/sd/riftwii/logs" || name == "/sd/riftwii/logs/ftp.log" ||
           name == "/sd/riftwii/logs/ftp.old";
}

bool writable(const std::string& path) {
    if (is_log_path(path)) return false;
    const auto slash = path.find('/', 1);
    if (path.empty() || slash == std::string::npos) return false;
    if (path.rfind("/nand/", 0) == 0) return path.find('/', slash + 1) != std::string::npos;
    const auto rest = lower(path.substr(slash + 1));
    return rest != "riftwii" && rest != "apps";
}

bool Session::expired(std::uint32_t now) const {
    return now - last_command >= (logged_in ? 120000u : 15000u);
}

bool Session::passive_expired(std::uint32_t now) const {
    return now - passive_since >= 15000u;
}

int idle_slot(const Session (&sessions)[kSlots], std::uint32_t now, int transferring) {
    int oldest = -1;
    std::uint32_t longest = 5000;
    for (int i = 0; i < static_cast<int>(kSlots); ++i) {
        const std::uint32_t elapsed = now - sessions[i].last_command;
        if (i != transferring && !sessions[i].waiting_for_data && elapsed >= longest) {
            oldest = i;
            longest = elapsed;
        }
    }
    return oldest;
}

Request Session::command(const Options& options, const std::string& line, std::uint32_t peer) {
    if (line.empty() || line.size() > 512 || line.find_first_of("\r\n\0", 0, 3) != std::string::npos)
        return reply("500 Bad command");
    const auto space = line.find(' ');
    const auto verb = lower(line.substr(0, space));
    std::string arg = space == std::string::npos ? "" : line.substr(space + 1);
    if (verb == "quit") return {Op::Quit, "221 Goodbye"};
    if (verb == "syst") return reply("215 UNIX Type: L8");
    if (verb == "feat") return reply("211-Features\r\n EPRT\r\n EPSV\r\n MLST type*;size*;\r\n SIZE\r\n UTF8\r\n211 End");
    if (verb == "opts" && lower(arg) == "utf8 on") return reply("200 UTF8 enabled");
    if (verb == "opts" && (lower(arg) == "mlst" || lower(arg).rfind("mlst ", 0) == 0))
        return reply("200 MLST type;size;");
    if (verb == "auth") return reply("502 Plain FTP only");
    if (verb == "noop") return reply("200 OK");
    if (verb == "user") {
        logged_in = false;
        cwd = "/";
        user_sent = true;
        matched = options.protect ? options.user == arg : lower(arg) == "anonymous" || lower(arg) == "ftp";
        return reply("331 Send password");
    }
    if (verb == "pass" && user_sent) {
        user_sent = false;
        logged_in = matched && options.ready() && (!options.protect || password_matches(options.record, arg));
        if (logged_in) return reply("230 Logged in");
        if (++failures >= 3) return {Op::Quit, "530 Login failed"};
        return reply("530 Login failed");
    }
    if (!logged_in) return reply("530 Login required");
    if (verb == "pwd" || verb == "xpwd") return reply("257 \"" + cwd + "\"");
    if (verb == "pasv") return {Op::Passive, {}};
    if (verb == "epsv" && !arg.empty() && arg != "1") return reply("522 Use IPv4 (1)");
    if (verb == "epsv") return {Op::ExtendedPassive, {}};
    if (verb == "port" || verb == "eprt") return active_request(arg, verb == "eprt", peer);
    if (verb == "type" || verb == "mode" || verb == "stru") return reply("200 OK");
    if (verb == "abor") return reply("226 No transfer active");
    const bool listing = verb == "list" || verb == "nlst" || verb == "mlsd";
    if (listing) {
        while (!arg.empty() && arg[0] == '-') {
            const auto first = arg.find(' ');
            const auto next = arg.find_first_not_of(' ', first);
            arg = next == std::string::npos ? "" : arg.substr(next);
        }
        if (arg == "*" || (arg.size() >= 2 && arg.compare(arg.size() - 2, 2, "/*") == 0)) arg.pop_back();
    }
    if (verb == "cdup") arg = cwd == "/" ? "/" : "..";
    const std::string path = resolve(options, cwd, arg);
    if (path.empty()) return reply("550 Path unavailable");
    if (listing) return {verb == "list" ? Op::List : verb == "mlsd" ? Op::MachineList : Op::Names, path};
    if (verb == "mlst") return {Op::MachineInfo, path};
    if (verb == "cwd" || verb == "xcwd" || verb == "cdup") return {Op::Change, path};
    if (verb == "size") return {Op::Size, path};
    if (verb == "retr") return {Op::Download, path};
    if (verb == "stor" || verb == "mkd" || verb == "dele" || verb == "rmd") {
        if (arg.empty() || !writable(path)) return reply("550 Protected path");
        if (verb == "stor") return {Op::Upload, path};
        if (verb == "mkd") return {Op::Make, path};
        if (!options.remove) return reply("550 Deletion disabled");
        return {verb == "dele" ? Op::Delete : Op::RemoveDir, path};
    }
    return reply("502 Unsupported command");
}

}  // namespace riftwii::ftp
