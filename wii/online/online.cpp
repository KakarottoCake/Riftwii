// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "online.hpp"
#include "riftwii/emulatorart.hpp"

#include <network.h>
#include <dirent.h>
#include <ogc/machine/processor.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <optional>

#include <gccore.h>
#include <ogc/lwp_watchdog.h>

#include "bearssl.h"
#include "loadersettings.hpp"
#include "fullfont.hpp"
#include "log.hpp"
#include "netsock.hpp"
#include "plugins.hpp"
#include "tls.hpp"
#include "textfile.hpp"
#include "usbcatalog.hpp"
#include "riftwii/loaderfiles.hpp"
#include "ghfallback.hpp"
#include "httpmem.hpp"
#include "memlimits.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/ghcheats.hpp"
#include "riftwii/nandchannel.hpp"
#include "riftwii/cheats.hpp"
#include "riftwii/dol.hpp"
#include "riftwii/gcbanner.hpp"
#include "riftwii/http.hpp"
#include "riftwii/pluginfile.hpp"
#include "riftwii/themepack.hpp"
#include "riftwii/update.hpp"

namespace riftwii::wii {
namespace {

// Over https, as the game details (wiitdb.zip) are: the names are shown and
// kept on the card, so nobody on the network may swap them.
constexpr const char* kTitlesUrl = "https://www.gametdb.com/wiitdb.txt?LANG=";
// Over https: a cheat's code runs inside the game, so nobody on the way
// may change it (SEC-02; rc24's chain is in tlsroots.c).
constexpr const char* kCheatsUrl = "https://codes.rc24.xyz/txt.php?txt=";
constexpr std::time_t kWeek = 7 * 24 * 60 * 60;
constexpr const char* kLatestApi = "https://api.github.com/repos/KakarottoCake/Riftwii/releases/latest";
constexpr const char* kUpdateNote = "sd:/riftwii/update.txt";
// The release's themes and channel installer, for the in-app update.
constexpr const char* kUpdatePackAsset = "riftwii-update.pack";
// The version whose themes are on the card (ApplyThemePack).
constexpr const char* kThemesDone = "sd:/riftwii/themes_updated.txt";
// The rest of the zip's sd:/apps (the channel installer), the same way.
constexpr const char* kAppsDone = "sd:/riftwii/apps_updated.txt";

// Hosts that could not be connected to this session: asked again, they
// fail at once, so a server the network cannot reach (GameTDB, for one
// tester) costs one timeout and not one per download.
std::vector<std::string> g_unreachable;

// `local_ok` false: a redirect from a server on the internet, which must
// not lead to the player's own network even by a name that resolves there
// (CAV-04). `resolved` gets the address the host's name came to.
bool exchange(const HttpUrl& url, const std::string& request, HttpResponse& response, std::string& error,
              std::size_t max_bytes, int timeout_ms, const HttpProgress& progress = nullptr, bool local_ok = true,
              std::uint32_t* resolved = nullptr, bool head = false) {
    NetServer server;
    if (!ResolveServer(url.host, url.port, server, error)) return false;
    if (resolved) *resolved = server.ip;
    if (!local_ok && http_local_ipv4(server.ip)) {
        error = "a redirect to " + url.host + " (" + server.label() +
                "), an address on this network, from a server on the internet; not followed";
        return false;
    }
    // By address: GameTDB's names and covers come from one server under
    // two names.
    const std::string where = server.label();
    // A network that came back may reach them now: the Wi-Fi may have been
    // what failed.
    static unsigned recoveries_seen = 0;
    if (NetRecoveries() != recoveries_seen) {
        recoveries_seen = NetRecoveries();
        g_unreachable.clear();
    }
    if (std::find(g_unreachable.begin(), g_unreachable.end(), where) != g_unreachable.end()) {
        error = url.host + " (" + where + ") could not be reached earlier; not tried again until the network reconnects";
        return false;
    }
    SocketTransport socket;
    if (!socket.connect(server, timeout_ms, error)) {
        // Not the server's fault when the connection itself was just found
        // lost (NetFailed during the pause before reconnecting).
        if (!NetFailed()) g_unreachable.push_back(where);
        return false;
    }
    // Each read waits at most the socket's timeout; the whole answer gets
    // four times this call's timeout, or longer for a large download at
    // 16 KiB/s, so a server sending a trickle cannot hold the menu forever.
    // The TLS handshake counts, sending the request (a problem report's is
    // long, so it adds its own time at 4 KiB/s) and each TLS record as it
    // arrives.
    const std::uint64_t budget_ms =
        std::max<std::uint64_t>(4ull * static_cast<std::uint64_t>(timeout_ms), max_bytes / 16u) + request.size() / 4u;
    const u64 started = gettime();
    const auto too_slow = [&] {
        error = url.host + " is answering too slowly; given up after " + std::to_string(budget_ms / 1000) + " s";
        return false;
    };
    TlsStream tls;
    tls.set_deadline(started + millisecs_to_ticks(budget_ms));
    socket.set_send_deadline(started + millisecs_to_ticks(budget_ms));
    if (url.tls && !tls.open(socket, url.host, error)) return tls.timed_out() ? too_slow() : false;
    const bool sent = url.tls ? tls.send(request.data(), request.size()) : socket.send(request.data(), request.size());
    if (!sent) {
        if (ticks_to_millisecs(diff_ticks(started, gettime())) >= budget_ms) return too_slow();
        error = "cannot send the request to " + url.host;
        return false;
    }
    std::vector<std::uint8_t> raw;
    std::uint8_t chunk[4096];
    HttpReadState reading;
    reading.head = head;
    // Read until the response is whole or the server closes.
    while (!http_response_complete(raw, reading)) {
        if (ticks_to_millisecs(diff_ticks(started, gettime())) > budget_ms) return too_slow();
        std::size_t got = 0;
        const bool ok = url.tls ? tls.receive_some(chunk, sizeof(chunk), got) : socket.receive_some(chunk, sizeof(chunk), got);
        if (!ok) {
            if (url.tls && tls.timed_out()) return too_slow();
            error = "no answer from " + url.host;
            if (url.tls && tls.last_error() != 0) error += " (TLS error " + std::to_string(tls.last_error()) + ")";
            return false;
        }
        if (got == 0) break;  // closed
        if (!try_append(raw, chunk, chunk + got)) {
            error = "not enough memory for what " + url.host + " sent";
            return false;
        }
        if (progress) progress(raw.size());
        if (raw.size() > max_bytes + 4096) {
            error = url.host + " sent more than " + std::to_string(max_bytes) + " bytes";
            return false;
        }
    }
    return parse_http_response(raw, response, error, head);
}

bool write_file(const std::string& path, const std::uint8_t* bytes, std::size_t size, std::string& error) {
    const std::string temp = path + ".part";
    FILE* f = std::fopen(temp.c_str(), "wb");
    if (!f) {
        error = "cannot write " + temp;
        return false;
    }
    const bool ok = std::fwrite(bytes, 1, size, f) == size;
    std::fclose(f);
    if (!ok) {
        std::remove(temp.c_str());
        error = "cannot write " + temp + " (card full?)";
        return false;
    }
    std::remove(path.c_str());
    if (std::rename(temp.c_str(), path.c_str()) != 0) {
        error = "cannot rename " + temp;
        return false;
    }
    return true;
}

bool write_file(const std::string& path, const std::vector<std::uint8_t>& bytes, std::string& error) {
    return write_file(path, bytes.data(), bytes.size(), error);
}

#ifdef RIFTWII_TEST_BUILD
// Test build only: sd:/riftwii/test_slow_net.txt makes HttpGet as slow as a
// real Wii's Wi-Fi can be, which Dolphin (on the PC's network) never is.
// One "name value" per line:
//   rate_kbps 32       each answer takes its size at this many KiB a second
//   latency_ms 1500    and this long on top, for the round trips
//   stall_every 5      every 5th download gets no answer: it times out
//   outage_after 8     after the 8th download, the next ...
//   outage_count 4     ... 4 get no answer (the Wi-Fi drops for a while)
// Applied after the real download, on the network's own thread, so the menu
// keeps drawing as it does while a real slow download runs.
struct SlowNet {
    bool on = false;
    unsigned rate_kbps = 0;
    unsigned latency_ms = 0;
    unsigned stall_every = 0;
    unsigned outage_after = 0;
    unsigned outage_count = 0;
    unsigned downloads = 0;
};

SlowNet& TestSlowNet() {
    static SlowNet slow;
    static bool read = false;
    if (read) return slow;
    read = true;
    FILE* f = std::fopen("sd:/riftwii/test_slow_net.txt", "r");
    if (!f) return slow;
    // "name value" pairs, read a character at a time without fscanf: the
    // scan engine and the locale tables it brings take about 25 KiB of
    // MEM1, which the release build doesn't have either
    // (wii/core/notimezone.c). No line buffer, so no line is too long.
    const auto is_blank = [](int c) { return c == ' ' || c == '\t'; };
    const auto is_line_end = [](int c) { return c == '\r' || c == '\n'; };
    int c = std::fgetc(f);
    for (;;) {
        while (is_blank(c) || is_line_end(c)) c = std::fgetc(f);
        if (c == EOF) break;
        std::string key;
        while (c != EOF && !is_blank(c) && !is_line_end(c)) {
            if (key.size() < 32) key += static_cast<char>(c);
            c = std::fgetc(f);
        }
        while (is_blank(c)) c = std::fgetc(f);
        // As fscanf did: a name without a number ends the file.
        if (c < '0' || c > '9') break;
        unsigned long long parsed = 0;
        while (c >= '0' && c <= '9') {
            if (parsed <= 0xFFFFFFFFull) parsed = parsed * 10 + static_cast<unsigned>(c - '0');
            c = std::fgetc(f);
        }
        while (c != EOF && !is_line_end(c)) c = std::fgetc(f);  // the rest of the line
        const unsigned value = parsed > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<unsigned>(parsed);
        if (key == "rate_kbps") slow.rate_kbps = value;
        else if (key == "latency_ms") slow.latency_ms = value;
        else if (key == "stall_every") slow.stall_every = value;
        else if (key == "outage_after") slow.outage_after = value;
        else if (key == "outage_count") slow.outage_count = value;
    }
    std::fclose(f);
    slow.on = true;
    logf("Test: slow network: %u KiB/s, %u ms a download, every %u%s download gets no answer, %u get none after the %u%s\n",
         slow.rate_kbps, slow.latency_ms, slow.stall_every, slow.stall_every ? "th" : " (never)", slow.outage_count,
         slow.outage_after, slow.outage_after ? "th" : " (never)");
    return slow;
}

// False (with the error a real timeout gives) when this download is one
// that gets no answer, or when the whole of it takes longer than exchange()
// allows a whole answer (the timeout is for each read, not the download);
// otherwise waits as long as the slow network would.
bool TestSlowDownload(bool got, const std::string& host, std::size_t bytes, std::size_t max_bytes, int timeout_ms,
                      std::string& error) {
    SlowNet& slow = TestSlowNet();
    if (!slow.on) return got;
    // Every download counts, one that really failed too, as the file says.
    const unsigned number = ++slow.downloads;
    if (!got) return false;
    const bool stalled = slow.stall_every != 0 && number % slow.stall_every == 0;
    const bool outage = slow.outage_after != 0 && number > slow.outage_after &&
                        number <= slow.outage_after + slow.outage_count;
    std::uint64_t wait_ms = slow.latency_ms;
    if (slow.rate_kbps != 0) wait_ms += static_cast<std::uint64_t>(bytes) * 1000u / (slow.rate_kbps * 1024u);
    if (stalled || outage) {
        usleep(static_cast<useconds_t>(std::max(timeout_ms, 0)) * 1000u);
        error = host + " timed out (test: slow network, download " + std::to_string(number) + ")";
        return false;
    }
    // exchange()'s budget for a whole answer, worded as its own error.
    const std::uint64_t budget_ms =
        std::max<std::uint64_t>(4ull * static_cast<std::uint64_t>(std::max(timeout_ms, 0)), max_bytes / 16u);
    if (wait_ms > budget_ms) {
        usleep(static_cast<useconds_t>(budget_ms) * 1000u);
        error = host + " is answering too slowly; given up after " + std::to_string(budget_ms / 1000) +
                " s (test: slow network, download " + std::to_string(number) + ")";
        return false;
    }
    usleep(static_cast<useconds_t>(wait_ms) * 1000u);
    return true;
}
#endif

}  // namespace

#ifdef RIFTWII_TEST_BUILD
bool HttpGetUnshaped(const std::string& url, std::vector<std::uint8_t>& body, std::string& error, std::size_t max_bytes,
                     int timeout_ms, const HttpProgress& progress, HttpRedirects redirects);
#endif

bool HttpGet(const std::string& url, std::vector<std::uint8_t>& body, std::string& error, std::size_t max_bytes,
             int timeout_ms, const HttpProgress& progress, HttpRedirects redirects) {
#ifdef RIFTWII_TEST_BUILD
    const bool got = HttpGetUnshaped(url, body, error, max_bytes, timeout_ms, progress, redirects);
    if (TestSlowDownload(got, url.substr(0, url.find('/', 8)), body.size(), max_bytes, timeout_ms, error)) return true;
    body.clear();
    return false;
}

bool HttpGetUnshaped(const std::string& url, std::vector<std::uint8_t>& body, std::string& error, std::size_t max_bytes,
                     int timeout_ms, const HttpProgress& progress, HttpRedirects redirects) {
#endif
    if (!NetStart(error)) return false;
    HttpUrl parsed;
    if (!parse_http_url(url, parsed, error)) return false;
    // Whether the server that sent this hop is itself on this network: one
    // there may send the download on to another there, one out on the
    // internet not. Asked again at every hop, so a local server that sends
    // it out to the internet cannot have that one send it back in
    // (CodeRabbit on #169).
    bool local_ok = true;
    for (int hop = 0; hop < 4; ++hop) {
        HttpResponse response;
        std::uint32_t resolved = 0;
        if (!exchange(parsed, http_get_request(parsed), response, error, max_bytes, timeout_ms, progress, local_ok,
                      &resolved))
            return false;
        local_ok = http_local_ipv4(resolved);
        if (response.status >= 300 && response.status < 400 && response.headers.count("location")) {
            // A redirect this download does not take is the server's
            // answer, worded as any other ("answered"), so the caller
            // takes it as "not here" rather than as a network failure.
            const std::string not_followed = parsed.host + " answered " + std::to_string(response.status) +
                                             " (a redirect, not followed for this download)";
            if (redirects == HttpRedirects::Never) {
                error = not_followed;
                return false;
            }
            // Never from https to plain http: an update's DOL or update
            // pack would then come over a connection anyone can change.
            HttpUrl next;
            if (!http_redirect(parsed, response.headers["location"], next, error)) return false;
            if (!http_redirect_allowed(redirects, parsed, next)) {
                error = not_followed;
                return false;
            }
            parsed = next;
            continue;
        }
        if (response.status != 200) {
            error = parsed.host + " answered " + std::to_string(response.status);
            return false;
        }
        body = std::move(response.body);
        return true;
    }
    error = "too many redirects for " + http_url_for_messages(url);
    return false;
}

bool HttpExists(const std::string& url, std::string& error, int timeout_ms) {
    if (!NetStart(error)) return false;
    HttpUrl parsed;
    if (!parse_http_url(url, parsed, error)) return false;
    HttpResponse response;
    if (!exchange(parsed, http_head_request(parsed), response, error, 16u << 10, timeout_ms, nullptr, true, nullptr,
                  true))
        return false;
    if (response.status == 200) return true;
    error = parsed.host + " answered " + std::to_string(response.status);
    return false;
}

bool HttpSteamGridGet(const std::string& path, const std::string& key,
                      std::vector<std::uint8_t>& body, std::string& error) {
    body.clear();
    if (!steamgrid_key_valid(key) || path.size() > 1024 || path.rfind("/api/v2/", 0) != 0 ||
        path.find_first_of("\r\n\0", 0, 3) != std::string::npos) {
        error = "The SteamGridDB request is invalid.";
        return false;
    }
    if (!NetStart(error)) return false;
    HttpUrl url;
    if (!parse_http_url("https://www.steamgriddb.com" + path, url, error)) return false;
    std::string request = http_get_request(url);
    request.insert(request.size() - 2, "Authorization: Bearer " + key + "\r\n");
    HttpResponse response;
    if (!exchange(url, request, response, error, kSteamGridJsonMax, 10000, nullptr, false)) return false;
    if (response.status != 200) {
        error = "SteamGridDB answered " + std::to_string(response.status);
        return false;
    }
    body = std::move(response.body);
    return true;
}

namespace {

NetworkTest g_network_test;
bool g_network_test_pending = false;

void RunNetworkTest() {
    NetworkTest result;
    const u64 started = gettime();
    std::string why;
    if (!NetStart(why, true)) {
        result.error = "The network could not start. Check the Wii's Internet settings.";
    } else {
        NetServer server;
        if (ResolveServer("example.com", 80, server, why)) {
            // A diagnostic retries a previously unreachable endpoint too.
            const std::string where = server.label();
            g_unreachable.erase(std::remove(g_unreachable.begin(), g_unreachable.end(), where), g_unreachable.end());
            HttpUrl url;
            HttpResponse response;
            if (parse_http_url("http://example.com/", url, why)) {
                // Any complete HTTP response proves connectivity, including an
                // error status. ICMP alone does not test the download path.
                result.online = exchange(url, http_get_request(url), response, why, 16u << 10, 8000);
            }
        }
        if (!result.online) result.error = "No HTTP response. Check the connection and try again.";
    }
    result.ms = static_cast<unsigned>(ticks_to_millisecs(gettime() - started));
    logf("Network test: %s after %u ms (%s).\n", result.online ? "online" : "offline", result.ms,
         result.online ? "example.com answered over HTTP" : why.c_str());
    g_network_test = std::move(result);
}

}  // namespace

bool StartNetworkTest() {
    // The player asked: the menu's own retry gives way; other downloads
    // still make the test wait.
    NetStopMenuRetry();
    if (NetBackgroundBusy()) return false;
    g_network_test_pending = true;
    // A test that never started has no result to hand out later.
    if (!NetRunInBackground(RunNetworkTest)) {
        g_network_test_pending = false;
        return false;
    }
    return true;
}

bool TakeNetworkTest(NetworkTest& result) {
    if (!g_network_test_pending || NetBackgroundBusy()) return false;
    NetWaitForBackground();
    g_network_test_pending = false;
    result = g_network_test;
    return true;
}

bool HttpPost(const std::string& url, const std::string& content_type, const std::string& body, int& status,
              std::string& answer, std::string& error, int timeout_ms) {
    status = 0;
    if (!NetStart(error)) return false;
    HttpUrl parsed;
    if (!parse_http_url(url, parsed, error)) return false;
    HttpResponse response;
    if (!exchange(parsed, http_post_request(parsed, content_type, body), response, error, 64u << 10, timeout_ms))
        return false;
    status = response.status;
    answer.assign(response.body.begin(), response.body.end());
    return true;
}

std::string TitlesPath(const std::string& lang) { return "sd:/riftwii/titles-" + lang + ".txt"; }

bool UpdateTitles(const std::string& lang, bool force, std::string& error) {
    const std::string path = TitlesPath(lang);
    struct stat st;
    if (!force && stat(path.c_str(), &st) == 0 && st.st_size > 1024 && std::time(nullptr) - st.st_mtime < kWeek) {
        return true;
    }
    std::vector<std::uint8_t> body;
    const std::string gametdb_lang = lang == "ja" ? "JA" : lang == "es" ? "ES" : lang == "pt" ? "PT" : lang == "it" ? "IT" : lang == "fr" ? "FR" : lang == "ko" ? "KO" : "EN";
    if (!HttpGet(kTitlesUrl + gametdb_lang, body, error)) return false;
    const std::string head(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(body.size(), 64)));
    if (body.size() < 1024 || head.find(" = ") == std::string::npos) {
        error = "GameTDB sent something that is not a title list";
        return false;
    }
    mkdir("sd:/riftwii", 0777);
    if (!write_file(path, body, error)) return false;
    logf("Titles: %u bytes of game names (%s) from GameTDB\n", static_cast<unsigned>(body.size()), gametdb_lang.c_str());
    return true;
}

namespace {

// sd:/riftwii/update.txt: what the last check found, and what was
// installed since.
struct UpdateNote {
    std::time_t checked = 0;
    std::string latest;
    ReleaseAsset dol;
    // The release's riftwii-update.pack: the in-app update writes its
    // plugins before the DOL (WriteUpdatePlugins).
    ReleaseAsset pack;
    std::string installed;
};

UpdateNote ReadUpdateNote() {
    UpdateNote note;
    if (FILE* f = std::fopen(kUpdateNote, "rb")) {
        char line[1024];
        while (std::fgets(line, sizeof(line), f)) {
            std::string text(line);
            while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
            if (text.rfind("checked ", 0) == 0) note.checked = static_cast<std::time_t>(std::strtoll(text.c_str() + 8, nullptr, 10));
            if (text.rfind("latest ", 0) == 0) note.latest = text.substr(7);
            if (text.rfind("dol ", 0) == 0) note.dol.url = text.substr(4);
            if (text.rfind("sha256 ", 0) == 0) note.dol.sha256 = text.substr(7);
            if (text.rfind("size ", 0) == 0) note.dol.size = std::strtoull(text.c_str() + 5, nullptr, 10);
            if (text.rfind("pack ", 0) == 0) note.pack.url = text.substr(5);
            if (text.rfind("pack_sha256 ", 0) == 0) note.pack.sha256 = text.substr(12);
            if (text.rfind("pack_size ", 0) == 0) note.pack.size = std::strtoull(text.c_str() + 10, nullptr, 10);
            if (text.rfind("installed ", 0) == 0) note.installed = text.substr(10);
        }
        std::fclose(f);
    }
    return note;
}

void WriteUpdateNote(const UpdateNote& note) {
    if (FILE* f = std::fopen(kUpdateNote, "wb")) {
        std::fprintf(f, "checked %lld\nlatest %s\n", static_cast<long long>(note.checked), note.latest.c_str());
        if (!note.dol.url.empty()) {
            std::fprintf(f, "dol %s\nsha256 %s\nsize %llu\n", note.dol.url.c_str(), note.dol.sha256.c_str(),
                         note.dol.size);
        }
        if (!note.pack.url.empty()) {
            std::fprintf(f, "pack %s\npack_sha256 %s\npack_size %llu\n", note.pack.url.c_str(),
                         note.pack.sha256.c_str(), note.pack.size);
        }
        if (!note.installed.empty()) std::fprintf(f, "installed %s\n", note.installed.c_str());
        std::fclose(f);
    }
}

// The boot.dol this run came from (running_dol_path, src/net/update.cpp): the
// Homebrew Channel passes its path as argv[0]. Empty when it is not a file on
// the SD card, including a start from the USB drive.
std::string RunningDolPath() {
    const char* launch_path = nullptr;
    if (__system_argv != nullptr && __system_argv->argvMagic == ARGV_MAGIC && __system_argv->argc > 0 &&
        __system_argv->argv != nullptr)
        launch_path = __system_argv->argv[0];
    return running_dol_path(launch_path, [](const std::string& path) {
        struct stat st;
        return stat(path.c_str(), &st) == 0;
    });
}

bool Sha256Matches(const std::uint8_t* bytes, std::size_t size, const std::string& expected) {
    if (expected.size() != 64) return false;
    br_sha256_context ctx;
    br_sha256_init(&ctx);
    br_sha256_update(&ctx, bytes, size);
    unsigned char digest[32];
    br_sha256_out(&ctx, digest);
    static const char hex[] = "0123456789abcdef";
    for (std::size_t i = 0; i < sizeof(digest); ++i) {
        if (expected[2 * i] != hex[digest[i] >> 4] || expected[2 * i + 1] != hex[digest[i] & 15]) return false;
    }
    return true;
}

// <ahb_access/> before </app> when meta.xml lacks it: the Homebrew
// Channel then starts RiftWii with hardware access, which a pack's
// Homebrew Channel app (CTGP-R 1.03's) gets passed on. False when the
// text already has it or has no </app>.
bool AddAhbAccess(std::string& text) {
    if (text.find("<ahb_access") != std::string::npos) return false;
    const std::size_t end = text.rfind("</app>");
    if (end == std::string::npos) return false;
    const bool crlf = text.find("\r\n") != std::string::npos;
    text.insert(end, std::string("  <ahb_access/>") + (crlf ? "\r\n" : "\n"));
    return true;
}

// meta.xml's <version> next to the DOL, so the Homebrew Channel shows the
// new one. Best effort: the DOL is what counts.
void UpdateMetaVersion(const std::string& dol_path, const std::string& latest) {
    const std::string meta = dol_path.substr(0, dol_path.rfind('/') + 1) + "meta.xml";
    std::string text;
    if (!ReadTextFile(meta, text, 64u << 10)) return;
    const std::size_t open = text.find("<version>");
    const std::size_t close = text.find("</version>");
    if (open == std::string::npos || close == std::string::npos || close < open) return;
    // The releases' own spelling: "v2610-123" becomes "2610-123" (and an
    // older "v2.0.3-beta", "2.0.3 Beta").
    std::string version = !latest.empty() && (latest[0] == 'v' || latest[0] == 'V') ? latest.substr(1) : latest;
    const std::size_t dash = version.find('-');
    if (dash != std::string::npos && dash + 1 < version.size() &&
        !std::isdigit(static_cast<unsigned char>(version[dash + 1]))) {
        version[dash] = ' ';
        version[dash + 1] = static_cast<char>(std::toupper(static_cast<unsigned char>(version[dash + 1])));
    }
    text.replace(open + 9, close - open - 9, version);
    AddAhbAccess(text);
    std::string error;
    if (!write_file(meta, std::vector<std::uint8_t>(text.begin(), text.end()), error)) logf("Update: meta.xml: %s\n", error.c_str());
}

// Every RiftWii follows GitHub's latest release. There used to be a
// Stable and a Beta channel; players left on an old stable build waited
// for fixes that were out, so every release is now for everyone.
bool CheckLatestRelease(bool force, std::string& latest, bool& newer, std::string& error) {
    newer = false;
    UpdateNote note = ReadUpdateNote();
    latest = note.latest;
    // Asked at every start: releases can come hours apart, and a day-old
    // answer hid them until the next day (testers had to look in Settings).
    std::vector<std::uint8_t> body;
    std::string tag;
    bool asked = HttpGet(kLatestApi, body, error, 512u << 10) &&
                 release_tag_from_json(std::string(body.begin(), body.end()), tag);
    if (!asked && error.find("answered 404") != std::string::npos) {
        // GitHub has no latest release while every release is a
        // pre-release: nothing to offer.
        logf("Update check: GitHub has no latest release, this is %s\n", RIFTWII_VERSION);
        error.clear();
        latest.clear();
        return true;
    }
    if (!asked) {
        if (error.empty()) error = "GitHub's answer names no release";
        if (force || latest.empty() || note.dol.url.empty()) return false;
        logf("Update check: %s; using the last answer (%s)\n", error.c_str(), latest.c_str());
    } else {
        const std::string json(body.begin(), body.end());
        latest = tag;
        note.checked = std::time(nullptr);
        note.latest = tag;
        note.dol = ReleaseAsset{};
        release_asset_from_json(json, "riftwii.dol", note.dol);
        note.pack = ReleaseAsset{};
        release_asset_from_json(json, kUpdatePackAsset, note.pack);
        WriteUpdateNote(note);
        logf("Update check: newest release %s, this is %s%s\n", latest.c_str(), RIFTWII_VERSION,
             note.dol.url.empty() ? " (it has no riftwii.dol)" : "");
    }
    newer = compare_versions(latest, RIFTWII_VERSION) > 0;
    return true;
}

struct StartCheck {
    bool ok = false;
    std::string latest, error;
    bool newer = false;
    bool taken = true;
};
StartCheck g_start_check;

// The themes this release comes with and the rest of its sd:/apps (the
// channel installer), for a RiftWii the in-app update installed (a zip
// brings its own): riftwii-update.pack, fetched and written by a job of
// its own once Home has taken the start's check (RunUpdatePacks), once per
// version, with the screen drawing on. A game launch stops the download.
// Owns the response and TLS state together. Unlike a raw arena reservation,
// this returns memory to the heap even after banners and art have loaded.
class PackDownload {
public:
    ~PackDownload() { Release(); }
    PackDownload() = default;
    PackDownload(const PackDownload&) = delete;
    PackDownload& operator=(const PackDownload&) = delete;

    bool Reserve(const ReleaseAsset& asset, std::string& error) {
        if (block_ != nullptr) {
            error = "the update pack already has reserved memory";
            return false;
        }
        if (!riftwii_release_asset_url(asset.url) || asset.sha256.empty()) {
            error = "the update pack has no release URL or SHA-256 to check";
            return false;
        }
        UpdatePackMemory layout;
        const std::size_t tls_bytes = TlsStream::memory_needed();
        if (!update_pack_memory_size(asset.size, tls_bytes, layout)) {
            error = "the update pack has no known size within the 16 MiB limit";
            return false;
        }
        bytes_ = layout.total_bytes;
        block_ = static_cast<std::uint8_t*>(mem::TryMem2Alloc(bytes_));
        if (block_ == nullptr) {
            error = "not enough memory for riftwii-update.pack (" + std::to_string(asset.size) + " bytes)";
            return false;
        }
        get_.buffer = block_;
        get_.capacity = layout.response_bytes;
        get_.max_body = static_cast<std::size_t>(asset.size);
        get_.tls_block = block_ + layout.tls_offset;
        get_.tls_bytes = tls_bytes;
        logf("Packs: reserved %u bytes in MEM2 for %s (%llu body bytes), its HTTP headers and TLS state.\n",
             static_cast<unsigned>(bytes_), kUpdatePackAsset, asset.size);
        return true;
    }

    bool Fetch(const ReleaseAsset& asset, std::string& error, const HttpProgress& progress = nullptr) {
        if (block_ == nullptr) return false;
        if (!HttpGetInMemory(asset.url, get_, error, 30000, progress, HttpRedirects::GitHubRelease)) return false;
        if (get_.body_length != asset.size) {
            error = "riftwii-update.pack did not arrive whole";
            return false;
        }
        return true;
    }

    bool Check(const ReleaseAsset& asset, std::string& error) const {
        if (!Sha256Matches(data(), size(), asset.sha256)) {
            error = "riftwii-update.pack does not match GitHub's SHA-256";
            return false;
        }
        return true;
    }

    void Release() {
        if (block_ == nullptr) return;
        std::free(block_);
        block_ = nullptr;
        get_ = MemoryGet{};
        logf("Packs: released %u bytes from %s to the menu's heap.\n",
             static_cast<unsigned>(bytes_), kUpdatePackAsset);
        bytes_ = 0;
    }

    bool ready() const { return block_ != nullptr; }
    const std::uint8_t* data() const { return get_.buffer + get_.body_offset; }
    std::size_t size() const { return get_.body_length; }

private:
    std::uint8_t* block_ = nullptr;
    std::size_t bytes_ = 0;
    MemoryGet get_;
};

PackDownload g_update;  // the whole pack, until both parts are written
ReleaseAsset g_update_asset;  // saved before the start-up check can replace update.txt
volatile bool g_packs_job = false;   // RunUpdatePacks is running
// Themes the pack retired, with what replaces each: the player's choice is
// moved off them on Home's thread (TakeUpdatePacks), which owns the
// settings.
std::vector<std::pair<std::string, std::string>> g_retired_themes;
volatile bool g_retired_ready = false;
struct PackKind {
    const char* header;
    const char* done;  // holds the version the card has
    const char* label;  // for the log
    std::size_t from = 0, to = 0;  // its part of g_update (empty: nothing to write)
};
PackKind g_themes{kThemePackHeader, kThemesDone, "Themes"};
PackKind g_apps{kAppsPackHeader, kAppsDone, "Apps"};

std::string FirstLine(const char* path) {
    std::string text;
    if (FILE* f = std::fopen(path, "rb")) {
        char line[128];
        if (std::fgets(line, sizeof(line), f)) text = line;
        std::fclose(f);
    }
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    return text;
}

void MarkDone(const char* path);

// Nothing will ever come for this version's packs (no pack in the release,
// none that can be checked, or one that doesn't read): marked done, so
// nothing waits for them (AppsPackPending holds the channel's update back).
void GiveUpPacks(const char* why) {
    logf("Packs: %s; this version's themes and apps are not waited for.\n", why);
    MarkDone(kThemesDone);
    MarkDone(kAppsDone);
}

void FetchPacks() {
    for (PackKind* k : {&g_themes, &g_apps}) {
        k->from = k->to = 0;
    }
    const UpdateNote note = ReadUpdateNote();
    if (!Settings().online || !g_update.ready() || note.installed.empty() ||
        compare_versions(note.installed, RIFTWII_VERSION) != 0) return;
    const bool themes = FirstLine(kThemesDone) != RIFTWII_VERSION;
    const bool apps = FirstLine(kAppsDone) != RIFTWII_VERSION;
    if (!themes && !apps) return;
    std::string error;
    // update.txt already names the installed release's asset, size and
    // digest. Use that snapshot instead of downloading another API answer
    // and growing two more buffers while the menu is using its memory.
    if (!g_update.Fetch(g_update_asset, error) || !g_update.Check(g_update_asset, error)) {
        logf("Packs: %s: %s\n", kUpdatePackAsset, error.c_str());
        return;
    }
    // The themes part ends where the apps part starts.
    ThemePack first;
    std::size_t split = 0;
    if (!parse_theme_pack(g_update.data(), g_update.size(), first, error, kThemePackHeader, &split)) {
        // Its SHA-256 matched, so the bytes are the release's: a failure here
        // is most likely memory for the file list. Tried at a later start.
        logf("Packs: %s: %s; it is tried at a later start.\n", kUpdatePackAsset, error.c_str());
        return;
    }
    if (themes) {
        g_themes.from = 0;
        g_themes.to = split;
    }
    if (apps) {
        g_apps.from = split;
        g_apps.to = g_update.size();
    }
}

// The in-app update's pack on the card (kUpdatePackPart), read a piece at
// a time: parse_theme_pack's reader, and its files copied or compared
// without ever holding one whole (the menu font is MB on its own).
constexpr const char* kUpdatePackPart = "sd:/riftwii/update-pack.part";

class PackFile {
public:
    explicit PackFile(const char* path) : path_(path) {}
    ~PackFile() {
        if (file_) std::fclose(file_);
    }
    PackFile(const PackFile&) = delete;
    PackFile& operator=(const PackFile&) = delete;

    bool open() {
        file_ = std::fopen(path_, "rb");
        return file_ != nullptr;
    }

    bool read(std::size_t at, std::uint8_t* out, std::size_t count) {
        if (!file_ || std::fseek(file_, static_cast<long>(at), SEEK_SET) != 0) return false;
        return std::fread(out, 1, count, file_) == count;
    }

    ThemePackReader reader() {
        return [this](std::size_t at, std::uint8_t* out, std::size_t count) { return read(at, out, count); };
    }

    // Whether `path` holds exactly the pack's bytes [offset, offset + size).
    bool same_as(const std::string& path, std::size_t offset, std::size_t size) {
        struct stat st;
        if (stat(path.c_str(), &st) != 0 || static_cast<std::size_t>(st.st_size) != size) return false;
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) return false;
        std::uint8_t theirs[4096];
        std::uint8_t ours[4096];
        bool same = true;
        for (std::size_t at = 0; same && at < size;) {
            const std::size_t want = std::min(sizeof(theirs), size - at);
            same = std::fread(theirs, 1, want, f) == want && read(offset + at, ours, want) &&
                   std::memcmp(theirs, ours, want) == 0;
            at += want;
        }
        std::fclose(f);
        return same;
    }

    // The pack's bytes [offset, offset + size) written to `path`, through a
    // ".part" file as write_file does, so a cut leaves the old file.
    bool copy_to(const std::string& path, std::size_t offset, std::size_t size, std::string& error) {
        const std::string temp = path + ".part";
        FILE* f = std::fopen(temp.c_str(), "wb");
        if (!f) {
            error = "cannot write " + temp;
            return false;
        }
        std::uint8_t chunk[4096];
        bool ok = true;
        for (std::size_t at = 0; ok && at < size;) {
            const std::size_t want = std::min(sizeof(chunk), size - at);
            ok = read(offset + at, chunk, want) && std::fwrite(chunk, 1, want, f) == want;
            at += want;
        }
        if (std::fclose(f) != 0) ok = false;
        if (!ok) {
            std::remove(temp.c_str());
            error = "cannot write " + temp + " (card full?)";
            return false;
        }
        std::remove(path.c_str());
        if (std::rename(temp.c_str(), path.c_str()) != 0) {
            error = "cannot rename " + temp;
            return false;
        }
        return true;
    }

private:
    const char* path_;
    FILE* file_ = nullptr;
};

// Whether `path` holds exactly these bytes.
bool SameFile(const std::string& path, const std::uint8_t* data, std::size_t size) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0 || static_cast<std::size_t>(st.st_size) != size) return false;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::uint8_t chunk[4096];
    std::size_t at = 0;
    bool same = true;
    while (same && at < size) {
        const std::size_t want = std::min(sizeof(chunk), size - at);
        same = std::fread(chunk, 1, want, f) == want && std::memcmp(chunk, data + at, want) == 0;
        at += want;
    }
    std::fclose(f);
    return same;
}

void MarkDone(const char* path) {
    if (FILE* f = std::fopen(path, "wb")) {
        std::fprintf(f, "%s\n", RIFTWII_VERSION);
        std::fclose(f);
    }
}

// What the apps pack may write: the channel installer's folder, RiftWii's
// icon, its full menu font (riftwii/font.ttf) and its plugins
// (riftwii/plugins/<name>.<version>.rwp, nothing else in that folder).
// RiftWii's boot.dol and meta.xml are the update's own, and a player's
// music.ogg stays.
constexpr char kPluginsPrefix[] = "riftwii/plugins/";

bool PluginFileAllowed(const std::string& path) {
    const std::size_t prefix = sizeof(kPluginsPrefix) - 1;
    if (path.compare(0, prefix, kPluginsPrefix) != 0) return false;
    const std::string file = path.substr(prefix);
    std::string name;
    std::string version;
    // A plugin file of some version: "<name>.<version>.rwp", no folders.
    return file.find('/') == std::string::npos && plugin_file_parse(file, name, version);
}

bool AppsFileAllowed(const std::string& path) {
    return path.compare(0, 16, "riftwii_channel/") == 0 || path == "riftwii/icon.png" || is_menu_font_file(path) ||
           PluginFileAllowed(path);
}

// The folder the plugins are written to: next to the boot.dol that is
// running (plugin::Directory), the folder it reads them from, even when
// RiftWii was renamed or moved; sd:/apps/riftwii/plugins/ when that is not
// on the SD card, which is all the packs write.
std::string PluginTargetDirectory() {
    const std::string directory = plugin::Directory();
    if (directory.compare(0, 4, "sd:/") != 0) return std::string("sd:/apps/") + kPluginsPrefix;
    return directory;
}

// Where an apps pack file goes: sd:/apps/<path>, except the plugins
// (PluginTargetDirectory) and the menu font, which go beside the running
// boot.dol when that is on the SD card.
std::string AppsFileTarget(const std::string& path) {
    if (is_menu_font_file(path)) {
        const std::string full = fullfont::FullFontPath();
        const std::string filename = path.substr(path.rfind('/') + 1);
        const std::string beside = full.substr(0, full.rfind('/') + 1) + filename;
        return beside.compare(0, 4, "sd:/") == 0 ? beside : "sd:/apps/" + path;
    }
    if (!PluginFileAllowed(path)) return "sd:/apps/" + path;
    return PluginTargetDirectory() + path.substr(sizeof(kPluginsPrefix) - 1);
}

// Each folder on the way to `path` ("sd:/apps/riftwii/plugins/x.rwp" is
// three deep below the card's root).
void MakeFoldersFor(const std::string& path) {
    for (std::size_t slash = path.find('/', 4); slash != std::string::npos; slash = path.find('/', slash + 1)) {
        mkdir(path.substr(0, slash).c_str(), 0777);
    }
}

// The card brought up to a pack: sd:/riftwii/themes (its themes' files
// written where they differ, a player's own themes are not touched,
// retired themes' files removed) or sd:/apps. On the packs job's thread.
void ApplyPack(PackKind& k) {
    const bool themes = &k == &g_themes;
    if (k.to <= k.from || k.to > g_update.size()) return;
    const std::uint8_t* const bytes = g_update.data() + k.from;
    const std::size_t size = k.to - k.from;
    k.from = k.to = 0;
    ThemePack pack;
    std::string error;
    if (!parse_theme_pack(bytes, size, pack, error, k.header)) {
        logf("%s: %s: %s; tried again at a later start\n", k.label, kUpdatePackAsset, error.c_str());
        return;
    }
    const std::string root = themes ? "sd:/riftwii/themes/" : "sd:/apps/";
    mkdir("sd:/riftwii", 0777);
    mkdir(themes ? "sd:/riftwii/themes" : "sd:/apps", 0777);
    unsigned written = 0, same = 0, failed = 0;
    // Loaded faces stay in MEM2; prevent first-time Korean reads during writes.
    std::optional<fullfont::ClosedHold> font_hold;
    if (!themes) font_hold.emplace("an update rewrites it");
    for (const ThemePackFile& f : pack.files) {
        if (!themes && !AppsFileAllowed(f.path)) {
            logf("%s: %s skipped\n", k.label, f.path.c_str());
            continue;
        }
        const std::string path = themes ? root + f.path : AppsFileTarget(f.path);
        MakeFoldersFor(path);
        if (SameFile(path, bytes + f.offset, f.size)) {
            ++same;
            continue;
        }
        if (write_file(path, bytes + f.offset, f.size, error)) {
            ++written;
        } else {
            ++failed;
            logf("%s: %s\n", k.label, error.c_str());
        }
    }
    if (themes) {
        for (const RetiredTheme& r : pack.retired) {
            // What replaces it is remembered first: once its files are gone,
            // a player's setting naming it must still be moved off it.
            struct stat st;
            const bool there = !r.replacement.empty() && stat((root + r.replacement).c_str(), &st) == 0;
            if (!try_push_back(g_retired_themes, std::make_pair(r.name, there ? r.replacement : std::string("default")))) {
                ++failed;
                logf("Themes: not enough memory to remember a retired theme; it is tried at a later start.\n");
                break;
            }
            const std::string dir = root + r.name;
            unsigned removed = 0;
            for (const std::string& name : r.files) removed += std::remove((dir + "/" + name).c_str()) == 0;
            rmdir(dir.c_str());  // only when nothing of the player's is left in it
            if (removed) logf("Themes: %s retired (%u file(s) removed)\n", r.name.c_str(), removed);
        }
    }
    logf("%s: %u file(s) brought up to %s's, %u already were%s\n", k.label, written, RIFTWII_VERSION, same,
         failed ? " (some could not be written; tried again next start)" : "");
    // This version's plugins are all there now: the ones from before the
    // update are never loaded again, so they go.
    if (!themes && !failed) plugin::RemoveOtherVersions();
    if (!failed) MarkDone(k.done);
}

void RunStartCheck() {
    StartCheck& c = g_start_check;
    c.ok = CheckLatestRelease(false, c.latest, c.newer, c.error);
}

void RunUpdatePacks() {
    g_retired_themes.clear();
    FetchPacks();
    ApplyPack(g_themes);
    ApplyPack(g_apps);
    g_update.Release();
    g_retired_ready = true;
    g_packs_job = false;
}

}  // namespace

void ReserveUpdatePacks() {
    if (!Settings().online) return;
    const UpdateNote note = ReadUpdateNote();
    if (note.installed.empty() || compare_versions(note.installed, RIFTWII_VERSION) != 0 ||
        (FirstLine(kThemesDone) == RIFTWII_VERSION && FirstLine(kAppsDone) == RIFTWII_VERSION)) return;
    // The start-up check will overwrite the latest release's asset. Save
    // only metadata that still belongs to the version installed here.
    if (compare_versions(note.latest, note.installed) != 0) {
        logf("Packs: the saved download describes another release; %s is tried at a later start.\n", kUpdatePackAsset);
        return;
    }
    if (note.pack.url.empty()) {
        GiveUpPacks((note.installed + " has no " + kUpdatePackAsset).c_str());
        return;
    }
    if (note.pack.size == 0) {
        // Noted by a RiftWii older than 2026-10-18: the block can't be sized.
        GiveUpPacks((std::string("update.txt gives no size for ") + kUpdatePackAsset).c_str());
        return;
    }
    if (note.pack.sha256.empty()) {
        // As for the DOL: a download that cannot be checked is not used.
        GiveUpPacks((std::string("GitHub gives no SHA-256 for ") + kUpdatePackAsset).c_str());
        return;
    }
    std::string error;
    if (!g_update.Reserve(note.pack, error)) {
        logf("Packs: %s on this start; it is tried at a later start.\n", error.c_str());
        return;
    }
    g_update_asset = note.pack;
}

void ReleaseUpdatePacks() {
    if (g_packs_job) return;
    g_update.Release();
    g_update_asset = ReleaseAsset{};
}

bool CheckForUpdate(bool force, std::string& latest, bool& newer, std::string& error) {
    // This answer replaces the start's, which is not asked about again.
    NetWaitForBackground();
    g_start_check.taken = true;
    ReleaseUpdatePacks();
    return CheckLatestRelease(force, latest, newer, error);
}

void StartUpdateCheck() {
    if (NetBackgroundBusy()) {
        ReleaseUpdatePacks();
        return;
    }
    g_start_check = StartCheck{};
    g_start_check.taken = false;
    if (!NetRunInBackground(RunStartCheck)) {
        g_start_check.taken = true;
        ReleaseUpdatePacks();
    }
}

bool TakeUpdateCheck(bool& ok, std::string& latest, bool& newer, std::string& error) {
    if (g_start_check.taken || NetBackgroundBusy()) return false;
    NetWaitForBackground();
    g_start_check.taken = true;
    ok = g_start_check.ok;
    latest = g_start_check.latest;
    newer = g_start_check.newer;
    error = g_start_check.error;
    // The themes and apps of the version just installed, unless a newer one
    // is offered now (its own update brings them).
    const UpdateNote note = ReadUpdateNote();
    if (Settings().online && g_update.ready() && !(ok && newer) && !note.installed.empty() &&
        compare_versions(note.installed, RIFTWII_VERSION) == 0 &&
        (FirstLine(kThemesDone) != RIFTWII_VERSION || FirstLine(kAppsDone) != RIFTWII_VERSION)) {
        g_packs_job = true;
        if (!NetRunInBackground(RunUpdatePacks, true)) {
            g_packs_job = false;
            ReleaseUpdatePacks();
        }
    } else {
        ReleaseUpdatePacks();
    }
    return true;
}

bool UpdatePacksBusy() { return g_packs_job; }

void TakeUpdatePacks() {
    if (!Settings().online && !g_packs_job) ReleaseUpdatePacks();
    if (!g_retired_ready || g_packs_job) return;
    g_retired_ready = false;
    for (const auto& r : g_retired_themes) {
        if (Settings().theme != r.first) continue;
        Settings().theme = r.second;
        SaveSettings();
        logf("Themes: the theme in use is now %s\n", Settings().theme.c_str());
    }
    g_retired_themes.clear();
}

bool AppsPackPending() {
    const UpdateNote note = ReadUpdateNote();
    return Settings().online && !note.installed.empty() &&
           compare_versions(note.installed, RIFTWII_VERSION) == 0 && FirstLine(kAppsDone) != RIFTWII_VERSION;
}

namespace {
std::string g_declined;
}  // namespace

void NoteUpdateDeclined(const std::string& latest) {
    g_declined = latest;
    logf("Update: the player chose \"Not now\" twice for %s (asked again, then declined on purpose); "
         "staying on %s\n", latest.c_str(), RIFTWII_VERSION);
}

void LogDeclinedUpdate() {
    if (g_declined.empty()) return;
    logf("Update: %s is out, but the player chose \"Not now\" twice at start; this is still %s\n",
         g_declined.c_str(), RIFTWII_VERSION);
}

bool UpdateInstalled(const std::string& latest) {
    const UpdateNote note = ReadUpdateNote();
    return !note.installed.empty() && note.installed == latest;
}

namespace {
volatile int g_card_writes = 0;
volatile bool g_card_writes_closed = false;
}  // namespace

// Holds are taken on the menu thread and the download threads: the count
// changes with interrupts off, so a thread switch between its load and
// store cannot lose one.
CardWriteHold::CardWriteHold() {
    u32 level;
    _CPU_ISR_Disable(level);
    ++g_card_writes;
    _CPU_ISR_Restore(level);
}
CardWriteHold::~CardWriteHold() {
    u32 level;
    _CPU_ISR_Disable(level);
    --g_card_writes;
    _CPU_ISR_Restore(level);
}
bool CardWritesBusy() { return g_card_writes > 0; }

// The count and the flag in one step, as above: no hold comes in between.
bool CloseCardWrites() {
    u32 level;
    _CPU_ISR_Disable(level);
    const bool idle = g_card_writes == 0;
    if (idle) g_card_writes_closed = true;
    _CPU_ISR_Restore(level);
    return idle;
}
bool CardWritesClosed() { return g_card_writes_closed; }

namespace {

// The release's plugins, written before its DOL (docs/PLUGINS.md, "Updates:
// plugins first"), so the new RiftWii's GameCube loader is on the card
// from its first start: riftwii-update.pack downloaded and checked as the
// DOL is, its apps part's plugin files (the new version's names, beside
// the old version's, which the old DOL keeps using until the swap) written
// next to the running DOL. False, with `error`, when one could not be: the
// update then stops before the DOL is touched. The rest of the pack (the
// themes, the channel installer) waits for the new DOL's first start.
//
// `report` is told each step as it starts, and again as the pack's bytes
// arrive.
bool WriteUpdatePlugins(const UpdateNote& note, const std::string& latest, const std::string& dol_path,
                        std::string& error, const std::function<void(UpdateStep, std::uint64_t, std::uint64_t)>& report) {
    if (note.pack.url.empty()) {
        logf("Update: %s has no %s, so no plugins are written before its DOL\n", latest.c_str(), kUpdatePackAsset);
        return true;
    }
    if (note.pack.sha256.empty()) {
        error = std::string("GitHub gives no SHA-256 for this release's ") + kUpdatePackAsset +
                ", so its plugins cannot be checked. Download it from " + kReleasesPage + " instead";
        return false;
    }
    if (!riftwii_release_asset_url(note.pack.url) || note.pack.size == 0 || note.pack.size > kMaxUpdatePackBytes) {
        error = std::string("the update pack has no release URL or no known size within the 16 MiB limit");
        return false;
    }
    // The pack is several MB, as long a download as the DOL: a tester's
    // Wii spent about six minutes here with the bar standing still. It goes
    // to the card as it comes, not into memory: a menu showing hundreds of
    // games' covers had no block of its size left (2611-198, 351 games).
    logf("Update: downloading %s (%u bytes) for the plugins, to %s\n", kUpdatePackAsset,
         static_cast<unsigned>(note.pack.size), kUpdatePackPart);
    report(UpdateStep::DownloadingPlugins, 0, note.pack.size);
    const std::uint64_t total = note.pack.size;
    const HttpProgress got = [&report, total](std::size_t received) {
        report(UpdateStep::DownloadingPlugins, std::min<std::uint64_t>(received, total), total);
    };
    FileDownload download;
    if (!HttpDownloadToFile(note.pack.url, kUpdatePackPart, note.pack.size, download, error, 30000, got,
                            HttpRedirects::GitHubRelease)) {
        error = std::string("the update's ") + kUpdatePackAsset + ": " + error;
        return false;
    }
    // Gone however this ends: the next update fetches it again.
    struct RemovePack {
        ~RemovePack() { std::remove(kUpdatePackPart); }
    } remove_pack;
    logf("Update: %s downloaded (%u bytes); checking it\n", kUpdatePackAsset, static_cast<unsigned>(download.length));
    report(UpdateStep::CheckingPlugins, download.length, download.length);
    if (download.length != note.pack.size) {
        error = std::string(kUpdatePackAsset) + " did not arrive whole";
        return false;
    }
    if (!DigestMatches(download.digest, note.pack.sha256)) {
        error = std::string(kUpdatePackAsset) + " does not match GitHub's SHA-256";
        return false;
    }
    PackFile pack(kUpdatePackPart);
    if (!pack.open()) {
        error = std::string("cannot read back ") + kUpdatePackPart;
        return false;
    }
    const std::size_t size = static_cast<std::size_t>(download.length);
    // The themes part ends where the apps part, with the plugins, starts.
    ThemePack themes;
    std::size_t split = 0;
    ThemePack apps;
    if (!parse_theme_pack(pack.reader(), size, 0, themes, error, kThemePackHeader, &split) ||
        !parse_theme_pack(pack.reader(), size, split, apps, error, kAppsPackHeader)) {
        error = std::string("the update's ") + kUpdatePackAsset + ": " + error;
        return false;
    }
    std::vector<UpdateWrite> writes;
    if (!plan_update_writes(apps, latest, PluginTargetDirectory(), dol_path, writes, error)) return false;
    logf("Update: writing the plugins and the menu font of %s to the SD card\n", latest.c_str());
    report(UpdateStep::WritingPlugins, 0, 0);
    // Loaded faces stay in MEM2; prevent first-time Korean reads during writes.
    const fullfont::ClosedHold font_hold("an update rewrites it");
    unsigned written = 0;
    unsigned same = 0;
    // A file half written is worse than none: the power button waits.
    const CardWriteHold hold;
    for (const UpdateWrite& w : writes) {
        if (w.dol) break;  // the caller's, last
        MakeFoldersFor(w.path);
        if (pack.same_as(w.path, w.offset, w.size)) {
            ++same;
            continue;
        }
        if (!pack.copy_to(w.path, w.offset, w.size, error)) {
            error = "the update's file " + w.path + " could not be written (" + error + "); RiftWii was not changed";
            return false;
        }
        ++written;
    }
    logf("Update: %u file(s) of %s (plugins in %s, the menu font next to the DOL) written before its DOL, "
         "%u already there\n", written, latest.c_str(), PluginTargetDirectory().c_str(), same);
    return true;
}

}  // namespace

bool InstallUpdate(const std::string& latest, std::string& where, std::string& error,
                   const std::function<void(const UpdateProgress&)>& progress) {
    NetWaitForBackground();
    ReleaseUpdatePacks();
    UpdateNote note = ReadUpdateNote();
    if (note.latest != latest || note.dol.url.empty()) {
        error = "release " + latest + " has no riftwii.dol attached";
        return false;
    }
    // update.txt is a file on the card: what it names is checked again, as
    // the update pack's address is (PackDownload::Reserve), so an edited
    // note cannot point the download at another server.
    if (!riftwii_release_asset_url(note.dol.url)) {
        error = "sd:/riftwii/update.txt names a riftwii.dol that is not one of RiftWii's GitHub releases; "
                "check for updates again";
        return false;
    }
    where = RunningDolPath();
    if (where.empty()) {
        error = "RiftWii was not started from a boot.dol on the SD card, so there is nothing to replace";
        return false;
    }
    // The bar covers the whole update: the downloads by their bytes (the
    // DOL, then the update pack, both sizes known from the release) up to
    // kDownloadsShare, then a step each for the checks and the writes.
    const std::uint64_t dol_total = note.dol.size;
    const std::uint64_t pack_total = note.pack.url.empty() ? 0 : note.pack.size;
    const std::uint64_t all_bytes = dol_total + pack_total;
    constexpr double kDownloadsShare = 0.90;
    auto report = [&](UpdateStep step, std::uint64_t done, std::uint64_t total) {
        if (!progress) return;
        UpdateProgress p;
        p.step = step;
        p.received = done;
        p.total = total;
        // Bytes counted toward the downloads so far: the pack's come after the DOL's.
        std::uint64_t counted = all_bytes;
        if (step == UpdateStep::DownloadingDol || step == UpdateStep::CheckingDol) counted = done;
        else if (step == UpdateStep::DownloadingPlugins) counted = dol_total + done;
        p.share = all_bytes == 0 ? 0.0 : kDownloadsShare * std::min(1.0, static_cast<double>(counted) / static_cast<double>(all_bytes));
        if (step == UpdateStep::WritingPlugins) p.share = 0.93;
        if (step == UpdateStep::WritingDol) p.share = 0.96;
        progress(p);
    };
    // GitHub gives every asset a SHA-256; without one the download cannot
    // be told from a damaged or swapped one, so it is not installed.
    if (note.dol.sha256.empty()) {
        error = "GitHub gives no SHA-256 for this release's riftwii.dol, so it cannot be checked. Download it from " +
                std::string(kReleasesPage) + " instead";
        return false;
    }
    // Straight to the card beside the running DOL as it arrives, never
    // whole in memory: a menu with hundreds of games' covers had no room
    // for it and the copies a growing buffer makes (2611-198, 351 games,
    // out of memory at this download). It only replaces boot.dol once it
    // and the plugins are checked and written.
    const std::string fresh = where + ".new";
    const std::string old = where + ".old";
    logf("Update: downloading %s for %s (riftwii.dol, %u bytes) to %s\n", latest.c_str(), where.c_str(),
         static_cast<unsigned>(note.dol.size), fresh.c_str());
    report(UpdateStep::DownloadingDol, 0, dol_total);
    // GitHub's redirect answers are small; the DOL is the bulk (headers
    // make the count a hair early, so it is capped at the size).
    // Keep reporting bytes even when GitHub gave no DOL size (total 0).
    const HttpProgress got = [&report, dol_total](std::size_t received) {
        report(UpdateStep::DownloadingDol, dol_total != 0 ? std::min<std::uint64_t>(received, dol_total) : received,
               dol_total);
    };
    FileDownload dol;
    if (!HttpDownloadToFile(note.dol.url, fresh, 16u << 20, dol, error, 30000, got, HttpRedirects::GitHubRelease))
        return false;
    // Until the swap, a failure leaves no new DOL behind.
    struct RemoveUnlessKept {
        const std::string& path;
        bool keep = false;
        ~RemoveUnlessKept() {
            if (!keep) std::remove(path.c_str());
        }
    } remove_fresh{fresh};
    // A tester's Wii crashed half a minute into an update with nothing
    // after the line above: this one tells the DOL's download from the
    // update pack's and the writes that follow it.
    logf("Update: riftwii.dol downloaded (%u bytes); checking it and fetching the update pack next\n",
         static_cast<unsigned>(dol.length));
    report(UpdateStep::CheckingDol, dol.length, dol.length);
    if (note.dol.size != 0 && dol.length != note.dol.size) {
        error = "the download has " + std::to_string(dol.length) + " bytes, GitHub says " +
                std::to_string(note.dol.size);
        return false;
    }
    if (!DigestMatches(dol.digest, note.dol.sha256)) {
        error = "the download does not match GitHub's SHA-256";
        return false;
    }
    // The header is all parse_dol_header reads; the image's size is then
    // checked against the whole file's.
    std::uint8_t head[kDolHeaderBytes];
    FILE* dol_file = std::fopen(fresh.c_str(), "rb");
    const bool head_read = dol_file && std::fread(head, 1, sizeof(head), dol_file) == sizeof(head);
    if (dol_file) std::fclose(dol_file);
    DolHeader header;
    if (!head_read || !parse_dol_header(head, sizeof(head), header, error)) {
        error = "the download is not a DOL: " + (head_read ? error : std::string("it is too short"));
        return false;
    }
    if (header.image_size() > dol.length) {
        error = "the download is shorter than its DOL header says";
        return false;
    }
    // The plugins before anything of the DOL: a cut after them leaves the
    // old DOL, which still has its own plugins.
    if (!WriteUpdatePlugins(note, latest, where, error, report)) return false;
    logf("Update: putting riftwii.dol (%u bytes) in place on the SD card\n", static_cast<unsigned>(dol.length));
    report(UpdateStep::WritingDol, 0, dol.length);
    // The new file is there; then the swap, the old one kept as boot.dol.old.
    // Nothing may stop it half way (the power button waits for it).
    const CardWriteHold hold;
    struct stat st;
    if (stat(fresh.c_str(), &st) != 0 || static_cast<std::uint64_t>(st.st_size) != dol.length) {
        error = "the new DOL did not land whole on the card";
        return false;
    }
    std::remove(old.c_str());
    if (std::rename(where.c_str(), old.c_str()) != 0) {
        std::remove(fresh.c_str());
        error = "cannot move the old " + where + " aside";
        return false;
    }
    if (std::rename(fresh.c_str(), where.c_str()) != 0) {
        std::rename(old.c_str(), where.c_str());
        error = "cannot put the new DOL in place";
        return false;
    }
    remove_fresh.keep = true;
    UpdateMetaVersion(where, latest);
    note.installed = latest;
    WriteUpdateNote(note);
    logf("Update: %s installed in %s (%u bytes, SHA-256 checked)\n", latest.c_str(), where.c_str(),
         static_cast<unsigned>(dol.length));
    return true;
}

std::string CheatPath(const std::string& game_id) { return std::string(kCheatDir) + "/" + game_id + ".txt"; }

std::vector<std::string> GameCheatSources(const std::string& game_id) {
    std::vector<std::string> sources;
    if (!loader_file_id(game_id)) return sources;
    std::vector<std::string> roots{"sd:/"};
    const auto usb = usb_volume_roots();
    roots.insert(roots.end(), usb.begin(), usb.end());
    const auto add = [&](const std::string& path) {
        if (!try_reserve(sources, sources.size() + 1) || !can_allocate(path.size() + 1)) return;
        sources.push_back(path);
        sources = sort_cheat_sources(game_id, sources);
    };
    for (const std::string& root : roots) {
        for (const char* folder : {"riftwii/cheats/", "txtcodes/", "codes/"}) {
            const std::string directory = root + folder;
            constexpr std::size_t kMaxEntries = 4096;
            const std::string main = directory + game_id + ".txt";
            if (is_usb_path(directory)) {
                // Use the volume view: libfat's usb:/ alias may refer to
                // another partition, and numbered partitions have no alias.
                std::uint64_t bytes = 0;
                const bool have_main = read_usb_range(main, 0, nullptr, 0, bytes) ||
                    read_usb_range(main + ".bak", 0, nullptr, 0, bytes);
                if (have_main && bytes <= kMaxCheatText) add(main);
                std::vector<VolumeEntry> entries;
                if (list_usb_folder(directory, entries)) {
                    const std::size_t limit = std::min(entries.size(), kMaxEntries);
                    for (std::size_t i = 0; i < limit; ++i) {
                        const VolumeEntry& entry = entries[i];
                        if (entry.is_directory || entry.size > kMaxCheatText ||
                            entry.name.size() > kMaxCheatFileName + 4) continue;
                        std::string name = entry.name;
                        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".bak") == 0)
                            name.resize(name.size() - 4);
                        if (cheat_file_name(game_id, name)) add(directory + name);
                    }
                }
                continue;
            }
            // Probe the main name separately: a busy folder's entry limit
            // must never hide the file that unattended launches use.
            struct stat info {};
            if ((stat(main.c_str(), &info) == 0 || stat((main + ".bak").c_str(), &info) == 0) &&
                S_ISREG(info.st_mode) && info.st_size <= static_cast<off_t>(kMaxCheatText)) add(main);
            DIR* dir = opendir(directory.c_str());
            if (!dir) continue;
            for (std::size_t seen = 0; seen < kMaxEntries; ++seen) {
                const dirent* entry = readdir(dir);
                if (!entry) break;
                const std::size_t length = strnlen(entry->d_name, kMaxCheatFileName + 5);
                if (length > kMaxCheatFileName + 4) continue;
                std::string name(entry->d_name, length);
                // Recover a save interrupted between its two renames.
                if (name.size() > 4 && name.compare(name.size() - 4, 4, ".bak") == 0)
                    name.resize(name.size() - 4);
                if (!cheat_file_name(game_id, name)) continue;
                const std::string path = directory + name;
                if ((stat(path.c_str(), &info) == 0 || stat((path + ".bak").c_str(), &info) == 0) &&
                    S_ISREG(info.st_mode) && info.st_size <= static_cast<off_t>(kMaxCheatText)) add(path);
            }
            closedir(dir);
        }
    }
    return sources;
}

std::string GameCheatPath(const std::string& game_id, const std::string& saved, bool log) {
    bool missing = false;
    const std::string path = resolve_cheat_source(game_id, saved, GameCheatSources(game_id), missing);
    // RiftWii's own file before its first download is "missing" too, and
    // is still the file used: nothing to say then.
    if (log && missing && path != saved)
        logf("Cheats: the chosen file %s is gone; using %s instead.\n", saved.c_str(), path.c_str());
    return path;
}

bool ReadGameCheatText(const std::string& path, std::string& text) {
    if (!valid_cheat_source(path)) return false;
    if (is_usb_path(path)) return read_usb_text(path, text) || read_usb_text(path + ".bak", text);
    return ReadReplacedFile(path, text, kMaxCheatText);
}

bool SaveGameCheatText(const std::string& path, const std::string& text, std::string& error,
                       bool* written) {
    if (written) *written = false;
    if (!valid_cheat_source(path) || text.size() > kMaxCheatText ||
        (is_usb_path(path) && !usb_file_writable(path))) {
        error = "the cheat file cannot be written on this drive";
        return false;
    }
    const CardWriteHold hold;
    if (is_usb_path(path)) return replace_usb_file(path, text.data(), text.size(), error, written);
    if (!ReplaceWholeFile(path, text.data(), text.size())) {
        error = "cannot save " + path + "; check that the drive has room and can be written";
        return false;
    }
    error.clear();
    return true;
}

std::string CheatSourcePath(const std::string& game_id) { return std::string(kCheatDir) + "/" + game_id + ".source"; }

bool CheatsFromGameHacking(const std::string& game_id, const std::string& path) {
    std::string text, zip;
    return path == CheatPath(game_id) &&
           ReadTextFile(CheatSourcePath(game_id), text, 1024) && gamehacking_source_parse(text, zip);
}

std::vector<CheatField> CheatFields(const std::string& path, const std::string& name, int revision) {
    std::string text;
    if (!ReadGameCheatText(path, text)) return {};
    return cheat_fields(text, name, revision);
}

bool FillCheatValues(const std::string& path, const std::string& name, const std::vector<CheatField>& fields,
                     int revision, std::string& error) {
    std::string text;
    if (!ReadGameCheatText(path, text)) {
        error = "cannot read " + path;
        return false;
    }
    if (!fill_cheat_values(text, name, fields, error, revision) || !SaveGameCheatText(path, text, error)) return false;
    logf("Cheats: saved the values of \"%s\" in %s.\n", name.c_str(), path.c_str());
    return true;
}

bool DownloadCheats(const std::string& game_id, std::string& error, const std::set<std::string>& enabled,
                    CheatSource* source) {
    std::vector<std::uint8_t> body;
    // A WiiWare or Virtual Console game is in the archive under its
    // four-letter code (riftwii/nandchannel.hpp's channel_cheat_code).
    const std::string channel_code = channel_cheat_code(game_id);
    const std::string archive_id = channel_code.empty() ? game_id : channel_code;
    CheatFile file;
    std::string why;
    CheatSource found_in = CheatSource::Archive;
    std::string from_zip;
    bool have = false;
    bool archive_none = false;  // the archive answered 404: it has nothing for this game
    if (HttpGet(kCheatsUrl + url_encode(archive_id), body, error, 1u << 20)) {
        have = parse_cheat_text(std::string(body.begin(), body.end()), file, why);
        if (!have) {
            // An answer that is not a cheat file says nothing about whether
            // the archive has cheats for this game.
            error = "the cheat archive's answer for " + game_id + " could not be read";
            logf("Cheats: the cheat archive's answer for %s cannot be read: %s\n", game_id.c_str(), why.c_str());
        }
    } else if (error.size() >= 12 && error.compare(error.size() - 12, 12, "answered 404") == 0) {
        // The archive answers 404 for a game it has no cheats for.
        archive_none = true;
        error = "the cheat archive has no cheats for " + game_id;
    }
    if (!have) {
        // codes.rc24.xyz has none or did not answer: GameHacking.org's copy
        // on the card stands in. It is fetched or refreshed only when the
        // network has not failed; a copy already on the card is used either way.
        logf("Cheats: %s (%s); trying %s\n", error.c_str(), game_id.c_str(), kGameHackingName);
        std::string text, from_error;
        const GameHackingResult result = GameHackingCheats(archive_id, text, from_error, &from_zip, !NetFailed());
        bool game_hacking_unreadable = false;
        if (result == GameHackingResult::Found) {
            if (parse_cheat_text(text, file, why)) {
                body.assign(text.begin(), text.end());
                found_in = CheatSource::GameHacking;
                have = true;
            } else {
                game_hacking_unreadable = true;
                logf("Cheats: %s's file for %s cannot be read: %s\n", kGameHackingName, game_id.c_str(),
                     why.c_str());
            }
        }
        if (!have) {
            if (game_hacking_unreadable) {
                error = std::string(kGameHackingName) + " has a file for " + game_id + " but it could not be read";
            } else if (result == GameHackingResult::NoCheats) {
                // Only what was established is said: an answer that was
                // unreadable or missing is not "no cheats".
                if (archive_none)
                    error = std::string("neither the cheat archive nor ") + kGameHackingName + " has cheats for " +
                            game_id;
                else
                    error = std::string("the cheat archive gave no usable answer, and ") + kGameHackingName +
                            " has no cheats for " + game_id;
            } else {
                logf("Cheats: %s: %s\n", kGameHackingName, from_error.c_str());
            }
        }
    }
    if (!have) return false;
    mkdir("sd:/riftwii", 0777);
    mkdir(kCheatDir, 0777);
    // Cheats added by hand and values filled in survive the download (a
    // tester lost theirs to one).
    std::string old;
    if (!ReadGameCheatText(CheatPath(game_id), old)) {
        struct stat info {};
        if (stat(CheatPath(game_id).c_str(), &info) == 0 ||
            stat((CheatPath(game_id) + ".bak").c_str(), &info) == 0) {
            error = "cannot read " + CheatPath(game_id);
            return false;
        }
    }
    std::size_t kept = 0;
    std::size_t held = 0;
    bool kept_old = false;
    bool too_big = false;
    if (!old.empty()) {
        const std::string merged =
            merge_cheat_text(std::string(body.begin(), body.end()), old, kept, enabled, &held, &kept_old,
                             &too_big);
        body.assign(merged.begin(), merged.end());
    }
    if (kept_old) {
        // The player's file stays as it was; the menu shows why (in 90
        // characters) and the log says it whole.
        error = too_big ? "the download and your own cheats are too much for one file; your file was kept"
                        : "a new cheat would take the name of one you turned on; turn it off first";
        return false;
    }
    if (held != 0)
        logf("Cheats: %u turned-on cheat(s) of %s kept their own code; the archive has a different one now\n",
             static_cast<unsigned>(held), game_id.c_str());
    const CardWriteHold hold;
    if (!ReplaceWholeFile(CheatPath(game_id), body.data(), body.size())) {
        error = "cannot save " + CheatPath(game_id);
        return false;
    }
    logf("Cheats: %u for %s from %s, %u of the player's own kept\n", static_cast<unsigned>(file.cheats.size()),
         game_id.c_str(),
         found_in == CheatSource::GameHacking ? "GameHacking.org (the RiiConnect24 archive had none or could not be reached)"
                                              : "the GeckoCodes archive",
         static_cast<unsigned>(kept));
    // Where the codes came from is kept beside the file, for the cheats page.
    const std::string source_path = CheatSourcePath(game_id);
    if (found_in == CheatSource::GameHacking) {
        const std::string note = gamehacking_source_text(from_zip);
        std::string note_error;
        if (!write_file(source_path, std::vector<std::uint8_t>(note.begin(), note.end()), note_error))
            logf("Cheats: cannot note the source of %s: %s\n", game_id.c_str(), note_error.c_str());
    } else {
        std::remove(source_path.c_str());
    }
    if (source) *source = found_in;
    return true;
}

BannerDownload DownloadGameCubeBanner(const std::string& game_id, bool regional_fallback,
                                      std::vector<std::uint8_t>& bytes, std::string& error) {
    const std::vector<std::string> urls = gc_banner_urls(game_id, regional_fallback);
    if (urls.empty()) {
        error = "no game ID to ask the banner server for";
        return BannerDownload::None;
    }
    error.clear();
    for (const std::string& url : urls) {
        std::vector<std::uint8_t> body;
        std::string why;
        // A banner is around a megabyte: the timeout leaves room for a slow
        // link. Only from the address asked: the server answers each banner
        // directly, and a redirect (to another host, or to another game's
        // banner) is taken as a miss.
        if (!HttpGet(url, body, why, kGcBannerDownloadMax, 30000, nullptr, HttpRedirects::Never)) {
            // An HTTP answer (404 for a game it has no banner for, or a
            // redirect) or a file over the size bound: this address has
            // nothing to use. No
            // answer at all: the network is down, and the next game's
            // download would only wait as long again.
            const bool answered = why.find(" answered ") != std::string::npos;
            const bool too_large = why.find(" sent more than ") != std::string::npos;
            if (!answered && !too_large) {
                error = why;
                return BannerDownload::Failed;
            }
            error = why;
            continue;
        }
        if (!check_gc_banner_download(body.data(), body.size(), why)) {
            logf("Banners: what the banner server sent for %s is not a banner we can play (%s)\n",
                 http_url_for_messages(url).c_str(), why.c_str());
            error = "the banner server sent a broken banner: " + why;
            continue;
        }
        logf("Banners: %u bytes for %s from %s\n", static_cast<unsigned>(body.size()), game_id.c_str(),
             http_url_for_messages(url).c_str());
        bytes.swap(body);
        return BannerDownload::Found;
    }
    return BannerDownload::None;
}

std::string SelfDolPath() { return RunningDolPath(); }

void EnsureMetaAhbAccess() {
    const std::string dol = RunningDolPath();
    if (dol.empty()) return;
    const std::string meta = dol.substr(0, dol.rfind('/') + 1) + "meta.xml";
    std::string text;
    if (!ReadTextFile(meta, text, 64u << 10)) return;
    bool changed = AddAhbAccess(text);
    if (changed) logf("meta.xml: hardware access asked of the Homebrew Channel from the next start (%s)\n", meta.c_str());
    // The Homebrew Channel shows <version>: this build's (an older RiftWii's
    // update wrote "2610 123" for 2610-123).
    const std::size_t open = text.find("<version>"), close = text.find("</version>");
    if (open != std::string::npos && close != std::string::npos && close > open &&
        text.compare(open + 9, close - open - 9, RIFTWII_VERSION) != 0) {
        text.replace(open + 9, close - open - 9, RIFTWII_VERSION);
        changed = true;
    }
    if (!changed) return;
    std::string error;
    if (!write_file(meta, std::vector<std::uint8_t>(text.begin(), text.end()), error)) logf("meta.xml: %s\n", error.c_str());
}

}  // namespace riftwii::wii
