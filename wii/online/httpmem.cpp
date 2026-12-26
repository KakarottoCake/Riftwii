// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "httpmem.hpp"

#include <ogc/lwp_watchdog.h>

#include <malloc.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string_view>

#include "netsock.hpp"
#include "tls.hpp"
#include "riftwii/http.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/textlines.hpp"

namespace riftwii::wii {
namespace {

constexpr int kRedirectHops = 3;
constexpr std::size_t kMaxHeaderBytes = 64u << 10;
constexpr std::size_t kMaxLocationBytes = 4096;

// What the headers said, found in place in the buffer.
struct Headers {
    bool whole = false;          // the blank line that ends them was seen
    std::size_t body_at = 0;
    int status = 0;
    bool has_length = false;
    std::uint64_t length = 0;
    bool chunked = false;
    std::string location;
};

bool NameIs(const char* line, std::size_t line_size, const char* name) {
    const std::size_t n = std::strlen(name);
    if (line_size <= n || line[n] != ':') return false;
    for (std::size_t i = 0; i < n; ++i) {
        const char c = line[i] >= 'A' && line[i] <= 'Z' ? static_cast<char>(line[i] + 32) : line[i];
        if (c != name[i]) return false;
    }
    return true;
}

// Reads the status line and the headers of the answer in buffer[0, used).
bool ReadHeaders(const std::uint8_t* buffer, std::size_t used, Headers& h, std::string& error) {
    const char* text = reinterpret_cast<const char*>(buffer);
    std::size_t end = 0;
    for (; end + 4 <= used; ++end) {
        if (std::memcmp(text + end, "\r\n\r\n", 4) == 0) {
            h.whole = true;
            break;
        }
    }
    if ((!h.whole && used > kMaxHeaderBytes) || (h.whole && end + 4 > kMaxHeaderBytes)) {
        error = "the server sent HTTP headers longer than 64 KiB";
        return false;
    }
    if (!h.whole) return true;
    h.body_at = end + 4;
    // "HTTP/1.1 200 OK"
    const char* space = static_cast<const char*>(std::memchr(text, ' ', end));
    if (space != nullptr && text + end - space >= 4) {
        for (int i = 1; i <= 3; ++i) {
            if (space[i] < '0' || space[i] > '9') {
                h.status = 0;
                break;
            }
            h.status = h.status * 10 + space[i] - '0';
        }
        // "HTTP/1.1 2000" is not a 200: the digits end the status.
        const char after = text + end - space > 4 ? space[4] : '\r';
        if (after != ' ' && after != '\r') h.status = 0;
    }
    std::size_t at = 0;
    while (at < end) {
        const char* line = text + at;
        const char* stop = static_cast<const char*>(std::memchr(line, '\n', end - at));
        std::size_t size = stop ? static_cast<std::size_t>(stop - line) : end - at;
        at += stop ? size + 1 : size;
        if (size > 0 && line[size - 1] == '\r') --size;
        if (NameIs(line, size, "content-length")) {
            h.has_length = true;
            h.length = 0;
            std::string_view value(line + 15, size - 15);
            while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
            while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) value.remove_suffix(1);
            if (value.empty()) {
                error = "the server sent an empty HTTP Content-Length";
                return false;
            }
            for (char c : value) {
                if (c < '0' || c > '9' || h.length > (std::numeric_limits<std::uint64_t>::max() - (c - '0')) / 10) {
                    error = "the server sent an invalid HTTP Content-Length";
                    return false;
                }
                h.length = h.length * 10 + c - '0';
            }
        } else if (NameIs(line, size, "transfer-encoding")) {
            // Transfer codings are case-insensitive ("Chunked").
            const std::string coding = path_fold_case(std::string(line + 18, size - 18));
            h.chunked = coding.find("chunked") != std::string::npos;
        } else if (NameIs(line, size, "location")) {
            std::size_t from = 9;
            while (from < size && line[from] == ' ') ++from;
            if (size - from > kMaxLocationBytes) {
                error = "the server sent an HTTP redirect longer than 4096 bytes";
                return false;
            }
            if (!try_reserve(h.location, size - from)) {
                error = "not enough memory for the HTTP redirect";
                return false;
            }
            h.location.assign(line + from, size - from);
        }
    }
    return true;
}

struct DownloadConnection {
    const HttpUrl& url;
    std::string& error;
    std::uint64_t budget_ms;
    SocketTransport socket;
    TlsStream tls;
    u64 started = 0;

    DownloadConnection(const HttpUrl& target, std::string& message, int timeout_ms)
        : url(target), error(message), budget_ms(4ull * static_cast<std::uint64_t>(timeout_ms)) {}

    bool too_slow() {
        error = url.host + " is answering too slowly; given up after " + std::to_string(budget_ms / 1000) + " s";
        return false;
    }

    // `can_stop`: MemoryGet has it.
    bool start(int timeout_ms, void* tls_block, std::size_t tls_bytes, const char* agent, bool can_stop = false) {
        NetServer server;
        if (!ResolveServer(url.host, url.port, server, error, can_stop)) return false;
        if (http_local_ipv4(server.ip)) {
            error = url.host + " (" + server.label() + ") is an address on this network, not the internet; not used";
            return false;
        }
        if (!socket.connect(server, timeout_ms, error)) return false;
        started = gettime();
        tls.use_memory(tls_block, tls_bytes);
        tls.set_deadline(started + millisecs_to_ticks(budget_ms));
        socket.set_send_deadline(started + millisecs_to_ticks(budget_ms));
        tls.set_can_stop(can_stop);
        if (url.tls && !tls.open(socket, url.host, error)) return tls.timed_out() ? too_slow() : false;
        const std::string request = agent && *agent ? http_get_request(url, agent) : http_get_request(url);
        const bool sent = url.tls ? tls.send(request.data(), request.size()) : socket.send(request.data(), request.size());
        if (sent) return true;
        if (ticks_to_millisecs(diff_ticks(started, gettime())) >= budget_ms) return too_slow();
        error = "cannot send the request to " + url.host;
        return false;
    }

    bool receive(std::uint8_t* at, std::size_t room, std::size_t& got) {
        if (url.tls ? tls.receive_some(at, room, got) : socket.receive_some(at, room, got)) return true;
        if (url.tls && tls.timed_out()) return too_slow();
        error = "no answer from " + url.host;
        if (url.tls && tls.last_error() != 0) error += " (TLS error " + std::to_string(tls.last_error()) + ")";
        return false;
    }
};

// One exchange with `url`: the answer into get.buffer.
bool Exchange(const HttpUrl& url, MemoryGet& get, Headers& headers, std::string& error, int timeout_ms,
              const HttpProgress& progress) {
    DownloadConnection connection(url, error, timeout_ms);
    // Allow at least 16 KiB/s for the whole buffer.
    connection.budget_ms = std::max<std::uint64_t>(connection.budget_ms, get.capacity / 16u);
    if (!connection.start(timeout_ms, get.tls_block, get.tls_bytes, get.user_agent, get.can_stop)) return false;
    std::size_t used = 0;
    headers = Headers{};
    HttpChunkDecoder chunks(get.max_body ? get.max_body : std::numeric_limits<std::uint64_t>::max());
    std::size_t decoded = 0;
    std::size_t written = 0;
    bool complete = false;
    const auto too_big = [&] {
        error = url.host + " sent more than the " + std::to_string(get.max_body) + " bytes RiftWii takes";
        return false;
    };
    for (;;) {
        if (ticks_to_millisecs(diff_ticks(connection.started, gettime())) > connection.budget_ms)
            return connection.too_slow();
        if (used == get.capacity) {
            error = url.host + " sent more than the " + std::to_string(get.capacity) + " bytes RiftWii has room for";
            return false;
        }
        std::size_t got = 0;
        const std::size_t room = std::min<std::size_t>(get.capacity - used, 4096);
        if (!connection.receive(get.buffer + used, room, got)) return false;
        if (got == 0) break;  // the server closed: the answer is whole
        used += got;
        if (progress) progress(used);
        if (!headers.whole && !ReadHeaders(get.buffer, used, headers, error)) return false;
        if (!headers.whole) continue;
        // Transfer-Encoding takes precedence over Content-Length. Keep counting
        // wire bytes for progress and capacity; compact only behind the reader.
        if (headers.chunked) {
            if (!decoded) decoded = headers.body_at;
            std::size_t taken = 0;
            const auto append = [&](const std::uint8_t* data, std::size_t size) {
                std::memmove(get.buffer + headers.body_at + written, data, size);
                written += size;
                return true;
            };
            const auto result = chunks.feed(get.buffer + decoded, used - decoded, taken, append);
            decoded += taken;
            if (chunks.too_large()) return too_big();
            complete = result == HttpChunkDecoder::Result::Done;
            if (result != HttpChunkDecoder::Result::More) break;
        } else if (headers.has_length) {
            if (get.max_body && headers.length > get.max_body) return too_big();
            if (used - headers.body_at >= headers.length) break;
        } else if (get.max_body && used - headers.body_at > get.max_body) {
            return too_big();
        }
    }
    if (!headers.whole && !ReadHeaders(get.buffer, used, headers, error)) return false;
    if (!headers.whole) {
        error = url.host + " sent an answer that is not HTTP";
        return false;
    }
    if (headers.chunked) {
        if (!complete) {
            error = url.host + " sent a body that did not arrive whole";
            return false;
        }
        get.body_length = written;
    } else if (headers.has_length) {
        if (used - headers.body_at < headers.length) {
            error = url.host + " closed the connection before the download was whole";
            return false;
        }
        get.body_length = static_cast<std::size_t>(headers.length);
    } else {
        get.body_length = used - headers.body_at;
    }
    if (get.max_body && get.body_length > get.max_body) return too_big();
    get.body_offset = headers.body_at;
    return true;
}

// One GET of a streamed download. Only a 200's body goes to the sink; a
// redirect or an error answer is left unread once its headers are here.
bool StreamExchange(const HttpUrl& url, StreamGet& get, Headers& headers, std::string& error, int timeout_ms,
                    const HttpProgress& progress) {
    DownloadConnection connection(url, error, timeout_ms);
    // Extend the header deadline once the size of the body is known.
    if (!connection.start(timeout_ms, get.tls_block, get.tls_bytes, get.user_agent)) return false;
    const auto too_big = [&] {
        error = url.host + " sent more than the " + std::to_string(get.max_body) + " bytes RiftWii takes";
        return false;
    };
    const auto sink_stopped = [&] {
        if (error.empty()) error = "the download from " + url.host + " could not be saved";
        return false;
    };
    headers = Headers{};
    HttpChunkDecoder chunks(get.max_body);
    std::size_t used = 0;          // bytes held in the window
    std::uint64_t body_seen = 0;   // of a body that is not chunked
    bool closed = false;
    // A trickle is cut off: under 32 KiB in 30 s, the download has stalled
    // (the time budget alone would let 128 MB take two hours).
    constexpr std::uint64_t kStallMs = 30000;
    constexpr std::uint64_t kStallBytes = 32u << 10;
    u64 stall_since = gettime();
    std::uint64_t stall_bytes = 0;
    for (;;) {
        if (ticks_to_millisecs(diff_ticks(connection.started, gettime())) > connection.budget_ms)
            return connection.too_slow();
        if (used == get.capacity) {
            error = url.host + " sent HTTP headers too long for RiftWii's download window";
            return false;
        }
        std::size_t got = 0;
        const std::size_t room = std::min<std::size_t>(get.capacity - used, 4096);
        if (!connection.receive(get.buffer + used, room, got)) return false;
        if (got == 0) closed = true;
        used += got;

        if (!headers.whole) {
            if (!ReadHeaders(get.buffer, used, headers, error)) return false;
            if (!headers.whole) {
                if (closed) {
                    error = url.host + " sent an answer that is not HTTP";
                    return false;
                }
                continue;
            }
            // Only a 200's body is wanted: HttpGetStream follows a redirect
            // or reports the status without it.
            if (headers.status != 200) return true;
            if (!headers.chunked && headers.has_length && headers.length > get.max_body) return too_big();
            const std::uint64_t expected = headers.has_length && !headers.chunked ? headers.length : get.max_body;
            connection.budget_ms = std::max(connection.budget_ms, expected / 16u);
            connection.tls.set_deadline(connection.started + millisecs_to_ticks(connection.budget_ms));
            // The body's first bytes came with the headers: move them to the
            // window's start, so `used` counts body bytes only from here on.
            std::memmove(get.buffer, get.buffer + headers.body_at, used - headers.body_at);
            used -= headers.body_at;
        }

        bool done = false;
        if (headers.chunked) {
            // Transfer-Encoding takes precedence over Content-Length.
            std::size_t taken = 0;
            const auto result = chunks.feed(get.buffer, used, taken, [&](const std::uint8_t* data, std::size_t size) {
                return get.sink(data, size);
            });
            if (chunks.stopped()) return sink_stopped();
            if (result == HttpChunkDecoder::Result::Bad) {
                if (chunks.body() >= get.max_body) return too_big();
                error = url.host + " sent a body that did not arrive whole";
                return false;
            }
            std::memmove(get.buffer, get.buffer + taken, used - taken);
            used -= taken;
            get.body_length = chunks.body();
            done = result == HttpChunkDecoder::Result::Done;
        } else {
            std::size_t take = used;
            if (headers.has_length) take = static_cast<std::size_t>(std::min<std::uint64_t>(take, headers.length - body_seen));
            if (!headers.has_length && take > get.max_body - body_seen) return too_big();
            if (take > 0 && !get.sink(get.buffer, take)) return sink_stopped();
            body_seen += take;
            used = 0;  // anything past Content-Length is not part of the answer
            get.body_length = body_seen;
            done = headers.has_length && body_seen == headers.length;
        }
        if (progress && got > 0) progress(static_cast<std::size_t>(get.body_length));
        if (headers.whole && ticks_to_millisecs(diff_ticks(stall_since, gettime())) >= kStallMs) {
            if (get.body_length - stall_bytes < kStallBytes) {
                error = url.host + " stopped sending (under 32 KB in 30 s); given up";
                return false;
            }
            stall_since = gettime();
            stall_bytes = get.body_length;
        }
        if (done) return true;
        if (closed) {
            if (!headers.chunked && !headers.has_length) return true;  // ends with the connection
            error = url.host + " closed the connection before the download was whole";
            return false;
        }
    }
}

// Only name the host in errors: a RiiTag path can hold a player's ID.
bool FollowRedirect(HttpUrl& parsed, const Headers& headers, HttpRedirects redirects, std::string& error) {
    if (headers.status >= 300 && headers.status < 400 && !headers.location.empty()) {
        // The theme browser stays on its server; release assets may
        // follow only the HTTPS GitHub download hosts.
        HttpUrl next;
        if (!http_redirect(parsed, headers.location, next, error)) {
            error = parsed.host + " answered " + std::to_string(headers.status) +
                    " (a redirect that cannot be followed)";
            return false;
        }
        if (!http_redirect_allowed(redirects, parsed, next)) {
            error = parsed.host + " answered " + std::to_string(headers.status) +
                    " (a redirect not allowed for this download)";
            return false;
        }
        parsed = next;
        return true;
    }
    error = parsed.host + " answered " + std::to_string(headers.status);
    return false;
}

}  // namespace

bool HttpGetInMemory(const std::string& url, MemoryGet& get, std::string& error, int timeout_ms,
                     const HttpProgress& progress, HttpRedirects redirects) {
    get.body_offset = 0;
    get.body_length = 0;
    if (!NetStart(error)) return false;
    HttpUrl parsed;
    if (!parse_http_url(url, parsed, error)) return false;
    for (int hop = 0; hop <= kRedirectHops; ++hop) {
        Headers headers;
        if (!Exchange(parsed, get, headers, error, timeout_ms, progress)) return false;
        if (headers.status == 200) return true;
        if (!FollowRedirect(parsed, headers, redirects, error)) return false;
    }
    // By host, as above: the path can hold a player's ID (RiiTag), and this
    // text reaches session.log.
    error = "too many redirects from " + parsed.host;
    return false;
}

bool HttpGetStream(const std::string& url, StreamGet& get, std::string& error, int timeout_ms,
                   const HttpProgress& progress, HttpRedirects redirects) {
    get.body_length = 0;
    if (!get.sink || get.buffer == nullptr || get.capacity < kMaxHeaderBytes + 4096 || get.max_body == 0) {
        error = "the download was not set up";
        return false;
    }
    if (!NetStart(error)) return false;
    HttpUrl parsed;
    if (!parse_http_url(url, parsed, error)) return false;
    for (int hop = 0; hop <= kRedirectHops; ++hop) {
        Headers headers;
        if (!StreamExchange(parsed, get, headers, error, timeout_ms, progress)) return false;
        if (headers.status == 200) return true;
        if (!FollowRedirect(parsed, headers, redirects, error)) return false;
    }
    error = "too many redirects from " + parsed.host;
    return false;
}

namespace {

// The window HttpGetStream reads through: a receive's worth of headers
// and body at a time (the headers must fit, at least 64 KiB).
constexpr std::size_t kFileWindow = (64u << 10) + (8u << 10);

struct HeapBlock {
    void* data = nullptr;
    explicit HeapBlock(std::size_t bytes) : data(memalign(32, bytes)) {}
    ~HeapBlock() { std::free(data); }
    HeapBlock(const HeapBlock&) = delete;
    HeapBlock& operator=(const HeapBlock&) = delete;
};

}  // namespace

bool HttpDownloadToFile(const std::string& url, const std::string& path, std::uint64_t max_bytes, FileDownload& got,
                        std::string& error, int timeout_ms, const HttpProgress& progress, HttpRedirects redirects) {
    got = FileDownload{};
    HeapBlock tls(TlsStream::memory_needed());
    HeapBlock window(kFileWindow);
    if (tls.data == nullptr || window.data == nullptr) {
        error = "not enough memory for the download";
        return false;
    }
    FILE* file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) {
        error = "cannot write " + path;
        return false;
    }
    Sha256 hash;
    bool write_failed = false;
    StreamGet get;
    get.buffer = static_cast<std::uint8_t*>(window.data);
    get.capacity = kFileWindow;
    get.max_body = max_bytes;
    get.tls_block = tls.data;
    get.tls_bytes = TlsStream::memory_needed();
    get.sink = [&](const std::uint8_t* data, std::size_t size) {
        if (std::fwrite(data, 1, size, file) != size) {
            write_failed = true;
            return false;
        }
        hash.update(data, size);
        return true;
    };
    bool ok = HttpGetStream(url, get, error, timeout_ms, progress, redirects);
    if (write_failed) error = "the SD card could not be written (is it full?)";
    if (std::fclose(file) != 0 && ok) {
        ok = false;
        error = "the SD card could not be written (is it full?)";
    }
    if (!ok) {
        // Never half a file: whoever reads it next would take it for whole.
        std::remove(path.c_str());
        return false;
    }
    got.length = get.body_length;
    got.digest = hash.finish();
    return true;
}

bool DigestMatches(const Sha256Digest& digest, const std::string& expected) {
    return expected == hex_bytes(digest.data(), digest.size());
}

}  // namespace riftwii::wii
