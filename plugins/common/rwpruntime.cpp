// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A C++ plugin's runtime (rwpruntime.hpp): every name the C library and
// libstdc++ would give its link, on RiftWii's table. Linked into each C++
// plugin (Makefile.plugin), so the plugin has no undefined symbol and calls
// RiftWii only through rwp_host (docs/PLUGINS.md, "Stage (b)").
#include "rwpruntime.hpp"
#include "rwptrack.hpp"

#include <sys/stat.h>

#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>

// std::string's members in the plugin itself, built here without
// exceptions: libstdc++ declares them extern (its own copy was built with
// exceptions and would bring its unwinding tables, which a plugin may not
// have).
template class std::basic_string<char>;

namespace riftwii::plugin {
namespace {

const rwp_host* g_host = nullptr;
// escape()'s way back: __builtin_setjmp's five words, and whether a launch
// is inside the window where it may be used.
void* g_escape_buffer[5];
BlockTracker g_tracker;
bool g_escape_armed = false;
Escape g_escape;
// An escape a guard caught, waiting for raise_pending (run_guarded).
bool g_pending = false;

// A trap: a program exception, which RiftWii's crash screen reports with
// the plugin's name and offset (wii/core/crash.cpp).
[[noreturn]] void stop() {
    for (;;) __builtin_trap();
}

}  // namespace

bool start_runtime(const rwp_host* table) {
    if (table == nullptr || table->api_version != RWP_API_VERSION || !RWP_HOST_HAS(table, zstd_error_name)) return false;
    g_host = table;
    return true;
}

const rwp_host& host() { return *g_host; }

void** escape_buffer() { return g_escape_buffer; }

void track_blocks(void** slots, std::uint32_t count) { g_tracker.start(slots, count); }

void untrack_blocks() { g_tracker.stop(); }

std::uint32_t tracked_peak() { return g_tracker.peak(); }

std::uint32_t free_tracked_blocks() {
    return g_tracker.sweep([](void* block) { g_host->mem1_free(block); });
}

// The runtime's own allocations and frees, noted while a launch tracks them.
bool note_allocated(void* block) { return g_tracker.add(block); }
void note_freed(void* block) { g_tracker.remove(block); }

void arm_escape() {
    g_escape = Escape{};
    g_escape_armed = true;
    g_pending = false;
}

void disarm_escape() { g_escape_armed = false; }

Escape escape_taken() { return g_escape; }

void escape(std::int32_t result, const char* why) {
    if (g_escape_armed) {
        g_escape_armed = false;
        g_escape.result = result;
        g_escape.why = why;
        __builtin_longjmp(g_escape_buffer, 1);
    }
    if (g_host != nullptr) g_host->log("stopping: %s (outside a launch, nothing can be given back)", why);
    stop();
}

// The guard's own escape point, and whether an escape is waiting for
// raise_pending (rwpruntime.hpp).
namespace {
__attribute__((noinline)) bool run_with_buffer(bool (*fn)(void*), void* context) {
    if (__builtin_setjmp(g_escape_buffer) != 0) return false;
    g_escape_armed = true;
    return fn(context);
}
}  // namespace

bool run_guarded(bool (*fn)(void* context), void* context) {
    if (g_pending) return false;  // an escape is already waiting: nothing more runs
    void* outer[5];
    std::memcpy(outer, g_escape_buffer, sizeof outer);
    const bool outer_armed = g_escape_armed;
    g_escape = Escape{};
    const bool ok = run_with_buffer(fn, context);
    // escape() disarms and fills g_escape before it jumps.
    if (!ok && g_escape.why != nullptr) g_pending = true;
    std::memcpy(g_escape_buffer, outer, sizeof outer);
    g_escape_armed = outer_armed;
    return ok;
}

void raise_pending() {
    if (!g_pending) return;
    g_pending = false;
    escape(g_escape.result, g_escape.why);
}

FILE* g_open_streams[16];

std::uint32_t close_open_streams() {
    std::uint32_t closed = 0;
    for (FILE*& stream : g_open_streams) {
        if (stream == nullptr) continue;
        g_host->stream_close(stream);
        stream = nullptr;
        ++closed;
    }
    return closed;
}

}  // namespace riftwii::plugin

using riftwii::plugin::escape;
using riftwii::plugin::host;
namespace riftwii::plugin {
bool note_allocated(void* block);
void note_freed(void* block);
}  // namespace riftwii::plugin
using riftwii::plugin::note_allocated;
using riftwii::plugin::note_freed;

// ---- Memory: RiftWii's heap (MEM1, then MEM2 when it is full) ----

namespace {

void* allocate(std::size_t bytes) {
    // The heap refuses 0 bytes; C++ wants a distinct block for them.
    void* block = host().mem1_alloc(bytes == 0 ? 1 : static_cast<std::uint32_t>(bytes));
    if (block == nullptr) escape(RWP_LAUNCH_NO_MEMORY, "RiftWii's memory is full");
    if (!note_allocated(block)) {
        // Untracked, it would stay taken after an escape: given back, and
        // the launch stops as out of memory.
        host().mem1_free(block);
        escape(RWP_LAUNCH_NO_MEMORY, "too many heap blocks at once to track");
    }
    return block;
}

void release(void* block) {
    if (block == nullptr) return;
    note_freed(block);
    host().mem1_free(block);
}

}  // namespace

void* operator new(std::size_t bytes) { return allocate(bytes); }
void* operator new[](std::size_t bytes) { return allocate(bytes); }
void operator delete(void* block) noexcept { release(block); }
void operator delete[](void* block) noexcept { release(block); }
void operator delete(void* block, std::size_t) noexcept { release(block); }
void operator delete[](void* block, std::size_t) noexcept { release(block); }
// The nothrow forms (std::stable_sort's buffer): null when the heap is
// full, as malloc, instead of an escape.
void* operator new(std::size_t bytes, const std::nothrow_t&) noexcept { return malloc(bytes); }
void* operator new[](std::size_t bytes, const std::nothrow_t&) noexcept { return malloc(bytes); }
void operator delete(void* block, const std::nothrow_t&) noexcept { release(block); }
void operator delete[](void* block, const std::nothrow_t&) noexcept { release(block); }

// ---- What libstdc++ would throw: nothing can be thrown here ----

namespace std {

void __throw_bad_alloc() { escape(RWP_LAUNCH_NO_MEMORY, "RiftWii's memory is full"); }
void __throw_bad_array_new_length() { escape(RWP_LAUNCH_NO_MEMORY, "an array larger than memory was asked for"); }
void __throw_length_error(const char* what) { escape(RWP_LAUNCH_FAILED, what); }
void __throw_logic_error(const char* what) { escape(RWP_LAUNCH_FAILED, what); }
void __throw_out_of_range(const char* what) { escape(RWP_LAUNCH_FAILED, what); }
void __throw_out_of_range_fmt(const char* what, ...) { escape(RWP_LAUNCH_FAILED, what); }
void __throw_invalid_argument(const char* what) { escape(RWP_LAUNCH_FAILED, what); }
void __throw_bad_function_call() { escape(RWP_LAUNCH_FAILED, "an empty std::function was called"); }

}  // namespace std

extern "C" {

void __cxa_pure_virtual() { escape(RWP_LAUNCH_FAILED, "a pure virtual function was called"); }

void abort() { escape(RWP_LAUNCH_FAILED, "abort() was called"); }

// ---- The C library's memory and string functions ----

void* memcpy(void* to, const void* from, size_t bytes) {
    return host().move_bytes(to, from, static_cast<std::uint32_t>(bytes));
}

void* memmove(void* to, const void* from, size_t bytes) {
    return host().move_bytes(to, from, static_cast<std::uint32_t>(bytes));
}

void* memset(void* to, int value, size_t bytes) {
    return host().fill_bytes(to, value, static_cast<std::uint32_t>(bytes));
}

int memcmp(const void* a, const void* b, size_t bytes) {
    const auto* left = static_cast<const unsigned char*>(a);
    const auto* right = static_cast<const unsigned char*>(b);
    for (size_t i = 0; i < bytes; ++i) {
        if (left[i] != right[i]) return left[i] < right[i] ? -1 : 1;
    }
    return 0;
}

void* memchr(const void* where, int value, size_t bytes) {
    const auto* bytes_at = static_cast<const unsigned char*>(where);
    for (size_t i = 0; i < bytes; ++i) {
        if (bytes_at[i] == static_cast<unsigned char>(value)) return const_cast<unsigned char*>(bytes_at + i);
    }
    return nullptr;
}

size_t strlen(const char* text) {
    size_t length = 0;
    while (text[length] != '\0') ++length;
    return length;
}

size_t strnlen(const char* text, size_t most) {
    size_t length = 0;
    while (length < most && text[length] != '\0') ++length;
    return length;
}

int tolower(int c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c; }

int strcmp(const char* a, const char* b) {
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return static_cast<unsigned char>(*a) - static_cast<unsigned char>(*b);
}

int strcasecmp(const char* a, const char* b) {
    while (*a != '\0' && tolower(static_cast<unsigned char>(*a)) == tolower(static_cast<unsigned char>(*b))) {
        ++a;
        ++b;
    }
    return tolower(static_cast<unsigned char>(*a)) - tolower(static_cast<unsigned char>(*b));
}

char* strcpy(char* to, const char* from) {
    char* out = to;
    while ((*out++ = *from++) != '\0') {
    }
    return to;
}

// The C library's strtol: leading spaces, a sign, base 0 (0x, 0 or
// decimal), 2 to 36, clamped to LONG_MIN/LONG_MAX on overflow. No errno: a
// plugin has none.
long strtol(const char* text, char** end, int base) {
    const char* p = text;
    while (*p == ' ' || (*p >= '\t' && *p <= '\r')) ++p;
    bool negative = false;
    if (*p == '+' || *p == '-') negative = *p++ == '-';
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        const char d = p[2];
        if ((d >= '0' && d <= '9') || (d >= 'a' && d <= 'f') || (d >= 'A' && d <= 'F')) {
            p += 2;
            base = 16;
        }
    }
    if (base == 0) base = *p == '0' ? 8 : 10;
    const unsigned long limit = negative ? 0x80000000ul : 0x7FFFFFFFul;
    unsigned long value = 0;
    bool any = false, over = false;
    for (;; ++p) {
        int digit;
        if (*p >= '0' && *p <= '9') digit = *p - '0';
        else if (*p >= 'a' && *p <= 'z') digit = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'Z') digit = *p - 'A' + 10;
        else break;
        if (base < 2 || digit >= base) break;
        any = true;
        if (value > (limit - static_cast<unsigned long>(digit)) / static_cast<unsigned long>(base)) over = true;
        else value = value * static_cast<unsigned long>(base) + static_cast<unsigned long>(digit);
    }
    if (end != nullptr) *end = const_cast<char*>(any ? p : text);
    if (over) value = limit;
    return negative ? static_cast<long>(0ul - value) : static_cast<long>(value);
}

// libstdc++'s hash tables size their buckets with it.
double floor(double x) {
    if (!(x == x) || x >= 4503599627370496.0 || x <= -4503599627370496.0) return x;  // NaN, or no fraction
    const double whole = static_cast<double>(static_cast<long long>(x));
    return whole > x ? whole - 1.0 : whole;
}

double trunc(double x) {
    if (!(x == x) || x >= 4503599627370496.0 || x <= -4503599627370496.0) return x;  // NaN, or no fraction
    return static_cast<double>(static_cast<long long>(x));
}

// pow for the PNG reader's gamma tables (riftwii/pngdecode.hpp): x^y as
// 2^(y * log2 x), each by its series, good to about 1e-9 of the result,
// far finer than the 8 and 16 bits it fills. Positive x only, as gamma
// takes; x <= 0 gives 0 (and x^0 is 1).
double pow(double x, double y) {
    if (y == 0.0) return 1.0;
    if (!(x > 0.0)) return 0.0;
    // x = m * 2^e with m in [1, 2).
    std::uint64_t bits;
    std::memcpy(&bits, &x, sizeof(bits));
    int exponent = static_cast<int>((bits >> 52) & 0x7FF) - 1023;
    if (exponent == -1023) return 0.0;  // subnormal: nothing a gamma table meets
    bits = (bits & 0x000FFFFFFFFFFFFFull) | (std::uint64_t(1023) << 52);
    double mantissa;
    std::memcpy(&mantissa, &bits, sizeof(mantissa));
    // ln m = 2 (t + t^3/3 + t^5/5 + ...), t = (m - 1) / (m + 1) <= 1/3.
    const double t = (mantissa - 1.0) / (mantissa + 1.0), t2 = t * t;
    double term = t, ln_m = 0.0;
    for (int k = 1; k < 40; k += 2) {
        ln_m += term / k;
        term *= t2;
    }
    ln_m *= 2.0;
    constexpr double kLn2 = 0.69314718055994530942;
    const double power = y * (exponent + ln_m / kLn2);  // log2 of the result
    if (power > 1023.0) return 1.0e308;
    if (power < -1022.0) return 0.0;
    const double whole = floor(power);
    // 2^f = e^(f ln 2) for f in [0, 1): its Taylor series.
    const double z = (power - whole) * kLn2;
    double sum = 1.0, part = 1.0;
    for (int k = 1; k < 20; ++k) {
        part *= z / k;
        sum += part;
    }
    // Times 2^whole, by the exponent's bits.
    const std::uint64_t scale_bits = std::uint64_t(static_cast<int>(whole) + 1023) << 52;
    double scale;
    std::memcpy(&scale, &scale_bits, sizeof(scale));
    return sum * scale;
}

// The C library's heap: RiftWii's, as operator new's.
void* malloc(size_t bytes) {
    void* block = host().mem1_alloc(bytes == 0 ? 1 : static_cast<std::uint32_t>(bytes));
    if (block != nullptr && !note_allocated(block)) {
        // As operator new's: an untracked block is never handed out. A C
        // caller is told as for a full heap.
        host().mem1_free(block);
        return nullptr;
    }
    return block;
}

void free(void* block) { release(block); }

int vsnprintf(char* out, size_t bytes, const char* format, va_list args) {
    return host().format(out, static_cast<std::uint32_t>(bytes), format, args);
}

int snprintf(char* out, size_t bytes, const char* format, ...) {
    va_list args;
    va_start(args, format);
    const int written = vsnprintf(out, bytes, format, args);
    va_end(args);
    return written;
}

// ---- Files: the C library's calls on rwp_host's streams ----
// A FILE* here is the loader's own FILE, which the plugin only passes back.

FILE* fopen(const char* path, const char* mode) {
    FILE* const file = static_cast<FILE*>(host().stream_open(path, mode));
    if (file != nullptr) {
        bool kept = false;
        for (FILE*& slot : riftwii::plugin::g_open_streams) {
            if (slot == nullptr) {
                slot = file;
                kept = true;
                break;
            }
        }
        if (!kept) host().log("more than 16 files open at once: %s is not closed after an escape", path);
    }
    return file;
}

int fclose(FILE* file) {
    for (FILE*& slot : riftwii::plugin::g_open_streams) {
        if (slot == file) slot = nullptr;
    }
    return host().stream_close(file) == 0 ? 0 : EOF;
}

size_t fread(void* buffer, size_t size, size_t count, FILE* file) {
    if (size == 0 || count == 0) return 0;
    return host().stream_read(file, buffer, static_cast<std::uint32_t>(size * count)) / size;
}

size_t fwrite(const void* buffer, size_t size, size_t count, FILE* file) {
    if (size == 0 || count == 0) return 0;
    return host().stream_write(file, buffer, static_cast<std::uint32_t>(size * count)) / size;
}

int fseek(FILE* file, long offset, int whence) { return host().stream_seek(file, offset, whence); }

long ftell(FILE* file) { return static_cast<long>(host().stream_tell(file)); }

int fseeko(FILE* file, off_t offset, int whence) { return host().stream_seek(file, offset, whence); }

off_t ftello(FILE* file) { return static_cast<off_t>(host().stream_tell(file)); }

int stat(const char* path, struct stat* out) {
    rwp_path_info info;
    if (host().path_info(path, &info) != 0) return -1;
    std::memset(out, 0, sizeof(*out));
    out->st_mode = info.is_directory ? (S_IFDIR | 0777) : (S_IFREG | 0666);
    out->st_size = static_cast<off_t>(info.size);
    return 0;
}

int mkdir(const char* path, mode_t) { return host().make_directory(path); }

}  // extern "C"
