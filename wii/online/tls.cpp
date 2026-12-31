// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "tls.hpp"

#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <ctime>

#include "bearssl.h"
#include "entropy.hpp"
#include "log.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/http.hpp"
#include "riftwii/timetext.hpp"

extern "C" {
extern const br_x509_trust_anchor kTlsRoots[];
extern const unsigned kTlsRootCount;
}

namespace riftwii::wii {

// Some servers send their certificates out of order: GameBanana's file
// servers send the root's cross-certificate before the intermediate that
// signed their own (leaf, root, intermediate). BearSSL's checker wants each
// certificate followed by its issuer and stops at the first name that does
// not match (BR_ERR_X509_DN_MISMATCH), where browsers put the chain in order
// first. This keeps the certificates the server sends and hands them to the
// checker as sent; only when it finds a name mismatch does it try the
// other orders of the ones after the server's own. Whatever the order, the
// checker still has to reach one of RiftWii's roots: nothing is trusted
// that the chain in its right order would not be.
struct ChainSorter {
    const br_x509_class* vtable;  // first: BearSSL passes &vtable as the context
    br_x509_minimal_context* inner;
    static constexpr std::size_t kMaxCerts = 8;
    static constexpr std::size_t kMaxBytes = 16384;
    char server_name[256];
    bool has_name;
    unsigned char der[kMaxBytes];
    std::size_t used;
    std::size_t offset[kMaxCerts], length[kMaxCerts];
    std::size_t count;
    bool too_big;
    std::time_t checked_at;  // the time the certificates' dates are held against
};

// The Wii's clock is set to the player's own time and knows no time zone,
// while certificates count in UTC. In the Americas a certificate that a
// server has just renewed seems to start hours from now, and every
// download from it would fail until then.
constexpr std::time_t kClockLeeway = 24 * 60 * 60;

struct TlsStream::State {
    br_ssl_client_context client;
    br_x509_minimal_context x509;
    ChainSorter sorter;
    br_sslio_context io;
    SocketTransport* socket = nullptr;
    // The time base at which reads and writes give up (0: none), and whether
    // one did.
    u64 deadline = 0;
    bool timed_out = false;
    unsigned char buffer[BR_SSL_BUFSIZE_MONO];
};

namespace {

// BearSSL reads until it has a whole record (up to 16 KB), however long
// that takes: past the deadline, a read fails instead, so a server sending
// a byte at a time cannot hold a handshake or a record for hours.
int LowRead(void* ctx, unsigned char* data, std::size_t length) {
    auto* s = static_cast<TlsStream::State*>(ctx);
    if (s->deadline != 0 && gettime() >= s->deadline) {
        s->timed_out = true;
        return -1;
    }
    std::size_t got = 0;
    if (!s->socket->receive_some(data, length, got) || got == 0) return -1;
    return static_cast<int>(got);
}

int LowWrite(void* ctx, const unsigned char* data, std::size_t length) {
    auto* s = static_cast<TlsStream::State*>(ctx);
    // The reads' deadline holds here too: a server that takes a few bytes at
    // a time cannot hold a request for hours either.
    s->socket->set_send_deadline(s->deadline);
    if (s->socket->send(data, length)) return static_cast<int>(length);
    if (s->deadline != 0 && gettime() >= s->deadline) s->timed_out = true;
    return -1;
}

// A Wii clock earlier than this release is certainly wrong: its clock
// battery went flat (it then says 2000) or it was never set. Certificates
// last about three months and GitHub's are renewed every few weeks, so no
// fixed date can stand in for it: the date is asked of a server instead
// (example.com, which the network test asks too, else GameTDB; github.com
// sends no date over plain HTTP), until one gives it or each had its turn,
// and kept as the difference from the Wii's clock. The answer comes over
// plain HTTP, so someone on the network could give a wrong one; accepted
// only when it is after this release came out, it can at most let a
// certificate count that expired after that, while the chain itself is
// still checked in full.
// With no answer, certificates are checked against the release's first
// day: a forged answer could set that date too, so it adds no new risk,
// and it still passes the certificates current when this release came out.
// Each host gets kDateSeconds once its name is found, so a slow one can't
// hold the lock the other downloads wait on. A job told to stop meanwhile
// leaves the host to be asked again, until such tries took kDateStopSeconds
// in all (its name's look-up counts too): a page that gives up after a few
// seconds would otherwise never get past a network that drops plain HTTP.
// Such a job's tries leave the other downloads' own untouched: it does
// without IOS's look-up, which may be the only one that finds the host.
constexpr const char* kDateHosts[] = {"example.com", "www.gametdb.com"};
constexpr unsigned kDateSeconds = 8;
constexpr unsigned kDateStopSeconds = 6;
mutex_t g_clock_lock = LWP_MUTEX_NULL;
struct DateTries {
    std::size_t hosts_asked = 0;  // of kDateHosts, in order
    u64 stopped_ticks = 0;        // spent on the next one, in tries that were stopped
};
DateTries g_date_tries;            // the downloads'
DateTries g_stoppable_date_tries;  // those of jobs that can be stopped
bool g_server_date_known = false;
std::time_t g_server_offset = 0;  // the server's date minus the Wii's clock

std::string DateText(std::time_t when) {
    std::tm parts = {};
    char text[32];
    if (::gmtime_r(&when, &parts) == nullptr || format_time(text, sizeof(text), "%Y-%m-%d %H:%M", parts) == 0)
        return "an unknown date";
    return text;
}

// The Date header of a HEAD request to `host` over plain HTTP.
bool AskServerDate(const char* host, std::time_t& date, std::string& error, bool can_stop) {
    HttpUrl url;
    if (!parse_http_url(std::string("http://") + host + "/", url, error)) return false;
    NetServer server;
    if (!ResolveServer(url.host, url.port, server, error, can_stop)) return false;
    const u64 give_up = gettime() + secs_to_ticks(kDateSeconds);
    SocketTransport socket;
    if (!socket.connect(server, kDateSeconds * 1000, error)) return false;
    // Each wait is cut to what is left of the host's time, so a read that
    // starts just before it ends cannot run on for the socket's usual 10 s.
    const auto wait_only_until_give_up = [&]() {
        const u64 now = gettime();
        const u64 left_ms = now < give_up ? ticks_to_millisecs(give_up - now) : 0;
        socket.set_receive_timeout(left_ms > 0 ? static_cast<int>(left_ms) : 1);
    };
    wait_only_until_give_up();
    const std::string request = http_head_request(url);
    socket.set_send_deadline(give_up);
    if (!socket.send(request.data(), request.size())) {
        error = "the request could not be sent";
        return false;
    }
    std::vector<std::uint8_t> raw;
    HttpReadState reading;
    reading.head = true;
    unsigned char chunk[1024];
    while (!http_response_complete(raw, reading) && raw.size() < 16384) {
        if (gettime() >= give_up) {
            error = "it answered too slowly";
            return false;
        }
        std::size_t got = 0;
        wait_only_until_give_up();
        if (!socket.receive_some(chunk, sizeof(chunk), got) || got == 0) break;
        if (!try_append(raw, chunk, chunk + got)) {
            error = "no memory for its answer";
            return false;
        }
    }
    HttpResponse response;
    if (!parse_http_response(raw, response, error, true)) return false;
    const auto found = response.headers.find("date");
    if (found == response.headers.end() || !http_date_parse(found->second, date)) {
        error = "its answer gave no date";
        return false;
    }
    return true;
}

// The time certificates are checked against (see kDateHosts above).
std::time_t CertificateTime(bool can_stop) {
    const std::time_t wii_now = std::time(nullptr);
    const std::time_t released = release_month_start(RIFTWII_VERSION);
    if (released == 0 || wii_now >= released) return wii_now;
    {
        // Made with interrupts off: two download threads may come here first.
        u32 level;
        _CPU_ISR_Disable(level);
        if (g_clock_lock == LWP_MUTEX_NULL && LWP_MutexInit(&g_clock_lock, false) != 0)
            g_clock_lock = LWP_MUTEX_NULL;
        _CPU_ISR_Restore(level);
    }
    // Without the lock, another download may be asking right now: the
    // release's first day is the safe answer, with no shared state read.
    if (g_clock_lock == LWP_MUTEX_NULL) return released;
    if (can_stop) {
        // Another download may hold it for as long as the servers take: a
        // job told to stop does not wait that out.
        while (LWP_MutexTryLock(g_clock_lock) != 0) {
            if (NetCancelRequested()) return released;
            usleep(20 * 1000);
        }
    } else if (LWP_MutexLock(g_clock_lock) != 0) {
        return released;
    }
    constexpr std::size_t kHosts = sizeof(kDateHosts) / sizeof(kDateHosts[0]);
    DateTries& tries = can_stop ? g_stoppable_date_tries : g_date_tries;
    // A host that gave the other downloads no date gives this one none.
    if (can_stop && tries.hosts_asked < g_date_tries.hosts_asked) tries = {g_date_tries.hosts_asked, 0};
    if (!g_server_date_known && tries.hosts_asked < kHosts) {
        while (tries.hosts_asked < kHosts) {
            const char* host = kDateHosts[tries.hosts_asked];
            std::time_t date = 0;
            std::string error;
            const u64 asked_at = gettime();
            const bool answered = AskServerDate(host, date, error, can_stop);
            // The connection itself was lost: that says nothing about the
            // host, and the next one could not be reached either.
            if (!answered && NetDown()) {
                logf("TLS: the network was lost while asking %s for the date; it is asked again next time\n", host);
                break;
            }
            if (!answered && NetCancelRequested()) {
                tries.stopped_ticks += gettime() - asked_at;
                const bool passed_over = tries.stopped_ticks >= secs_to_ticks(kDateStopSeconds);
                if (passed_over) {
                    ++tries.hosts_asked;
                    tries.stopped_ticks = 0;
                }
                logf("TLS: stopped while asking %s for the date; %s\n", host,
                     passed_over ? "that took too long, so the next such try passes it over" : "it is asked again next time");
                break;
            }
            ++tries.hosts_asked;
            tries.stopped_ticks = 0;
            if (!answered) {
                logf("TLS: the Wii's clock says %s, before this RiftWii came out, and %s gave no date (%s)\n",
                     DateText(wii_now).c_str(), host, error.c_str());
                continue;
            }
            if (date < released) {
                logf("TLS: the Wii's clock says %s and %s says %s, both before this RiftWii came out; "
                     "that date is not used\n", DateText(wii_now).c_str(), host, DateText(date).c_str());
                continue;
            }
            g_server_offset = date - std::time(nullptr);  // now: the answer took a while
            g_server_date_known = true;
            logf("TLS: the Wii's clock says %s, before this RiftWii came out, so certificates are checked against "
                 "%s's date, %s (set the clock in Wii Settings to stop this)\n",
                 DateText(wii_now).c_str(), host, DateText(date).c_str());
            break;
        }
        if (!g_server_date_known && tries.hosts_asked == kHosts)
            logf("TLS: no server gave the date, so certificates are checked against the first day of the month "
                 "this RiftWii came out; a newer certificate will fail until %sthe clock is set in Wii Settings\n",
                 can_stop ? "a download gets the date or " : "");
    }
    const std::time_t checked = g_server_date_known ? std::time(nullptr) + g_server_offset : released;
    LWP_MutexUnlock(g_clock_lock);
    return checked;
}

// Seeds BearSSL's generator from the session's pool (entropy.hpp): the
// card's secret seed file, the console's ID and the jitter gathered since
// the start. The clock alone was guessable from the handshake's first
// message, and with it the session's keys (SEC-01).
void Seed(br_ssl_engine_context& engine) {
    unsigned char seed[64];
    EntropyTake(seed, sizeof(seed));
    br_ssl_engine_inject_entropy(&engine, seed, sizeof(seed));
    std::memset(seed, 0, sizeof(seed));
}

ChainSorter& Sorter(const br_x509_class** ctx) { return *reinterpret_cast<ChainSorter*>(ctx); }

void SorterStartChain(const br_x509_class** ctx, const char* server_name) {
    ChainSorter& c = Sorter(ctx);
    c.has_name = server_name != nullptr;
    if (c.has_name) {
        std::strncpy(c.server_name, server_name, sizeof(c.server_name) - 1);
        c.server_name[sizeof(c.server_name) - 1] = '\0';
    }
    c.used = 0;
    c.count = 0;
    c.too_big = false;
}

void SorterStartCert(const br_x509_class** ctx, std::uint32_t length) {
    ChainSorter& c = Sorter(ctx);
    if (c.count >= ChainSorter::kMaxCerts || length > ChainSorter::kMaxBytes - c.used) {
        c.too_big = true;
        return;
    }
    c.offset[c.count] = c.used;
    c.length[c.count] = 0;
}

void SorterAppend(const br_x509_class** ctx, const unsigned char* buf, std::size_t len) {
    ChainSorter& c = Sorter(ctx);
    if (c.too_big || len > ChainSorter::kMaxBytes - c.used) {
        c.too_big = true;
        return;
    }
    std::memcpy(c.der + c.used, buf, len);
    c.used += len;
    c.length[c.count] += len;
}

void SorterEndCert(const br_x509_class** ctx) {
    ChainSorter& c = Sorter(ctx);
    if (!c.too_big) ++c.count;
}

// The certificates to the checker in the order `order`; its verdict.
unsigned CheckInOrder(ChainSorter& c, const std::size_t* order) {
    const br_x509_class** inner = &c.inner->vtable;
    (*inner)->start_chain(inner, c.has_name ? c.server_name : nullptr);
    for (std::size_t i = 0; i < c.count; ++i) {
        const std::size_t k = order[i];
        (*inner)->start_cert(inner, static_cast<std::uint32_t>(c.length[k]));
        (*inner)->append(inner, c.der + c.offset[k], c.length[k]);
        (*inner)->end_cert(inner);
    }
    return (*inner)->end_chain(inner);
}

void SetCheckedTime(br_x509_minimal_context& checker, std::time_t when) {
    constexpr std::uint32_t kDaysFromYearZeroTo1970 = 719528;
    br_x509_minimal_set_time(&checker, static_cast<std::uint32_t>(when / 86400) + kDaysFromYearZeroTo1970,
                             static_cast<std::uint32_t>(when % 86400));
}

// The checker's verdict on the chain, in whichever order it fits together.
unsigned CheckChain(ChainSorter& c) {
    std::size_t order[ChainSorter::kMaxCerts];
    for (std::size_t i = 0; i < c.count; ++i) order[i] = i;
    const unsigned as_sent = CheckInOrder(c, order);
    if (as_sent != BR_ERR_X509_DN_MISMATCH || c.count < 3) return as_sent;
    // The server's own certificate stays first; the rest are tried in
    // their other orders, a few dozen at most (servers send 2 to 4).
    int tries = 0;
    while (std::next_permutation(order + 1, order + c.count) && ++tries <= 40) {
        if (CheckInOrder(c, order) == 0) {
            logf("TLS: %s sent its certificates out of order; they check out in the right one\n",
                 c.has_name ? c.server_name : "a server");
            return 0;
        }
    }
    // Back to the order sent, so the error and the key are its.
    for (std::size_t i = 0; i < c.count; ++i) order[i] = i;
    return CheckInOrder(c, order);
}

unsigned SorterEndChain(const br_x509_class** ctx) {
    ChainSorter& c = Sorter(ctx);
    if (c.too_big) {
        logf("TLS: %s sent more certificates than RiftWii keeps (%u, at most %u KB)\n",
             c.has_name ? c.server_name : "a server", static_cast<unsigned>(ChainSorter::kMaxCerts),
             static_cast<unsigned>(ChainSorter::kMaxBytes / 1024));
        return BR_ERR_X509_LIMIT_EXCEEDED;
    }
    if (c.count == 0) return BR_ERR_X509_EMPTY_CHAIN;
    const unsigned verdict = CheckChain(c);
    // BearSSL gives BR_ERR_X509_EXPIRED for a certificate that has ended and
    // for one that hasn't begun. In a chain sent out of order, either is
    // hidden behind the name mismatch of the order sent. A later time can
    // only help a certificate that hasn't begun, so whatever passes now
    // begins within kClockLeeway.
    if (verdict != BR_ERR_X509_EXPIRED && verdict != BR_ERR_X509_DN_MISMATCH) return verdict;
    SetCheckedTime(*c.inner, c.checked_at + kClockLeeway);
    const unsigned verdict_ahead = CheckChain(c);
    SetCheckedTime(*c.inner, c.checked_at);
    if (verdict_ahead != 0) return verdict;
    logf("TLS: the certificate of %s begins less than a day after the time on the Wii's clock, which knows no time "
         "zone; it is accepted\n", c.has_name ? c.server_name : "a server");
    return 0;
}

const br_x509_pkey* SorterGetPkey(const br_x509_class* const* ctx, unsigned* usages) {
    const ChainSorter& c = *reinterpret_cast<const ChainSorter*>(ctx);
    const br_x509_class* const* inner = &c.inner->vtable;
    return (*inner)->get_pkey(inner, usages);
}

const br_x509_class kSorterVtable = {
    sizeof(ChainSorter), SorterStartChain, SorterStartCert, SorterAppend, SorterEndCert, SorterEndChain, SorterGetPkey,
};

// Keep the DOL small with TLS 1.2, ECDHE with AES-GCM, P-256/P-384
// (BearSSL's compact i15 code), SHA-256/384 and RSA signatures.
void Configure(br_ssl_client_context& cc, br_x509_minimal_context& xc, ChainSorter& sorter) {
    static const std::uint16_t kSuites[] = {
        BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384, BR_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384,
    };
    br_ssl_client_zero(&cc);
    br_ssl_engine_set_versions(&cc.eng, BR_TLS12, BR_TLS12);
    br_ssl_engine_set_suites(&cc.eng, kSuites, sizeof(kSuites) / sizeof(kSuites[0]));
    br_x509_minimal_init(&xc, &br_sha256_vtable, kTlsRoots, kTlsRootCount);
    br_ssl_engine_set_hash(&cc.eng, br_sha256_ID, &br_sha256_vtable);
    br_ssl_engine_set_hash(&cc.eng, br_sha384_ID, &br_sha384_vtable);
    br_x509_minimal_set_hash(&xc, br_sha256_ID, &br_sha256_vtable);
    br_x509_minimal_set_hash(&xc, br_sha384_ID, &br_sha384_vtable);
    br_x509_minimal_set_rsa(&xc, br_rsa_i15_pkcs1_vrfy);
    br_x509_minimal_set_ecdsa(&xc, &br_ec_prime_i15, br_ecdsa_i15_vrfy_asn1);
    br_ssl_engine_set_ec(&cc.eng, &br_ec_prime_i15);
    br_ssl_engine_set_rsavrfy(&cc.eng, br_rsa_i15_pkcs1_vrfy);
    br_ssl_engine_set_ecdsa(&cc.eng, br_ecdsa_i15_vrfy_asn1);
    br_ssl_engine_set_prf_sha256(&cc.eng, br_tls12_sha256_prf);
    br_ssl_engine_set_prf_sha384(&cc.eng, br_tls12_sha384_prf);
    br_ssl_engine_set_aes_ctr(&cc.eng, &br_aes_ct_ctr_vtable);
    br_ssl_engine_set_ghash(&cc.eng, br_ghash_ctmul32);
    br_ssl_engine_set_gcm(&cc.eng, &br_sslrec_in_gcm_vtable, &br_sslrec_out_gcm_vtable);
    // The server's chain goes through the sorter, which hands it to xc.
    sorter.vtable = &kSorterVtable;
    sorter.inner = &xc;
    br_ssl_engine_set_x509(&cc.eng, &sorter.vtable);
}

}  // namespace

TlsStream::TlsStream() = default;
TlsStream::~TlsStream() = default;

void TlsStream::StateRelease::operator()(State* state) const {
    if (!state) return;
    state->~State();
    if (!placed) ::operator delete(state);
}

std::size_t TlsStream::memory_needed() { return sizeof(State) + 32; }

void TlsStream::use_memory(void* block, std::size_t bytes) {
    memory_ = block;
    memory_bytes_ = bytes;
}

void TlsStream::set_deadline(std::uint64_t deadline) {
    deadline_ = deadline;
    if (state_) state_->deadline = deadline;
}

bool TlsStream::timed_out() const { return state_ && state_->timed_out; }

bool TlsStream::open(SocketTransport& socket, const std::string& host, std::string& error) {
    if (memory_ && memory_bytes_ >= memory_needed()) {
        const std::uintptr_t aligned = (reinterpret_cast<std::uintptr_t>(memory_) + 31) & ~std::uintptr_t(31);
        state_ = StatePtr(new (reinterpret_cast<void*>(aligned)) State(), StateRelease{true});
    } else {
        state_ = StatePtr(new (std::nothrow) State(), StateRelease{false});
    }
    if (!state_) {
        error = "no memory for TLS";
        return false;
    }
    State& s = *state_;
    s.socket = &socket;
    s.deadline = deadline_;
    Configure(s.client, s.x509, s.sorter);
    // Certificates are checked against the Wii's clock, or a server's date
    // when the clock is before this release (CertificateTime). The failure
    // text still shows the Wii's own clock, the one the player can fix.
    const std::time_t now = std::time(nullptr);
    const u64 asking_from = gettime();
    const std::time_t checked = CertificateTime(can_stop_);
    // Asking a server for the date isn't part of the handshake's time.
    if (s.deadline != 0) s.deadline += gettime() - asking_from;
    SetCheckedTime(s.x509, checked);
    s.sorter.checked_at = checked;
    br_ssl_engine_set_buffer(&s.client.eng, s.buffer, sizeof(s.buffer), 0);
    Seed(s.client.eng);
    if (!br_ssl_client_reset(&s.client, host.c_str(), 0)) {
        error = "TLS setup failed (" + std::to_string(br_ssl_engine_last_error(&s.client.eng)) + ")";
        return false;
    }
    br_sslio_init(&s.io, &s.client.eng, LowRead, &s, LowWrite, &s);
    // The handshake runs with the first write; flushing an empty one
    // forces it now, so a failure is reported as a TLS one.
    if (br_sslio_flush(&s.io) != 0) {
        if (s.timed_out) {
            error = host + " is answering too slowly (TLS handshake)";
            return false;
        }
        const int code = br_ssl_engine_last_error(&s.client.eng);
        const std::string reason = ::riftwii::tls_failure_reason(code, now);
        error = "TLS handshake with " + host + " failed (BearSSL error " + std::to_string(code) +
                (reason.empty() ? ")" : ": " + reason + ")");
        return false;
    }
    return true;
}

bool TlsStream::send(const void* data, std::size_t length) {
    if (!state_) return false;
    return br_sslio_write_all(&state_->io, data, length) == 0 && br_sslio_flush(&state_->io) == 0;
}

bool TlsStream::receive_some(void* data, std::size_t max, std::size_t& got) {
    got = 0;
    if (!state_) return false;
    const int n = br_sslio_read(&state_->io, data, max);
    if (n > 0) {
        got = static_cast<std::size_t>(n);
        return true;
    }
    // A clean close (close_notify, or the socket closing after it).
    return br_ssl_engine_last_error(&state_->client.eng) == BR_ERR_OK;
}

int TlsStream::last_error() const { return state_ ? br_ssl_engine_last_error(&state_->client.eng) : 0; }

}  // namespace riftwii::wii
