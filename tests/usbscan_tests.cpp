// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/usbscan.hpp"

#include <array>
#include <cstring>
#include <iostream>

using namespace riftwii;

namespace {
int failures = 0;
#define EXPECT(condition) do { if (!(condition)) { \
    std::cerr << "Failed at line " << __LINE__ << ": " #condition "\n"; \
    ++failures; } } while (0)

class FakeIo final : public UsbScanIo {
public:
    std::uint64_t now = 0;
    std::uint64_t latency = 1000;
    std::uint64_t answer_at = 0;
    int submitted = 0;
    int queue_result = 0;
    int answer = 8;
    unsigned char* request_buffer = nullptr;
    UsbScanTransfer* completion = nullptr;

    std::uint64_t now_us() const override { return now; }
    void sleep_us(std::uint32_t duration) override {
        now += duration;
        if (completion && now >= answer_at) finish();
    }
    int submit(const UsbScanRequest&, void* buffer, UsbScanTransfer& receiver) override {
        ++submitted;
        if (queue_result < 0) return queue_result;
        request_buffer = static_cast<unsigned char*>(buffer);
        completion = &receiver;
        answer_at = now + latency;
        if (latency == 0) finish();
        return 0;
    }
    void finish() {
        if (answer > 0) std::memset(request_buffer, 0x42, static_cast<std::size_t>(answer));
        completion->complete(answer);
        completion = nullptr;
    }
};

UsbScanRequest read_request() {
    UsbScanRequest request;
    request.device = 0x12345678;
    request.endpoint = 0x81;
    request.length = 8;
    return request;
}

void test_shared_deadline() {
    std::array<unsigned char, 32> private_buffer{};
    std::array<unsigned char, 8> caller{};
    UsbScanTransfer transfer(private_buffer.data(), private_buffer.size());
    FakeIo io;
    io.latency = 1500000;
    const auto request = read_request();
    // Model repeated readiness checks across eight devices/LUNs. Neither
    // another check nor its sleep gets another ten seconds.
    for (int attempt = 0; attempt < 8; ++attempt) {
        const int result = transfer.run(io, request, caller.data(), 10000000);
        if (attempt < 6) EXPECT(result == 8);
        else EXPECT(result == UsbScanTransfer::kTimeout);
    }
    EXPECT(io.now == 10000000);
    EXPECT(io.submitted == 7);
}

void test_late_answer_and_rescan() {
    std::array<unsigned char, 32> private_buffer{};
    std::array<unsigned char, 8> caller{};
    UsbScanTransfer transfer(private_buffer.data(), private_buffer.size());
    FakeIo io;
    io.latency = 70000000;
    const auto request = read_request();
    EXPECT(transfer.run(io, request, caller.data(), 10000000) == UsbScanTransfer::kTimeout);
    EXPECT(io.now == 2000000);
    EXPECT(transfer.pending());
    EXPECT(io.request_buffer != caller.data());
    caller.fill(0xa5);
    // A rescan cannot reuse memory still owned by IOS.
    EXPECT(transfer.run(io, request, caller.data(), 12000000) == UsbScanTransfer::kTimeout);
    EXPECT(io.submitted == 1);
    io.now = 70000000;
    io.finish();
    for (auto byte : caller) EXPECT(byte == 0xa5);
    EXPECT(!transfer.pending());
    io.latency = 1000;
    EXPECT(transfer.run(io, request, caller.data(), 80000000) == 8);
    for (auto byte : caller) EXPECT(byte == 0x42);
}

void test_transfer_errors_and_boundaries() {
    std::array<unsigned char, 32> private_buffer{};
    std::array<unsigned char, 8> caller{};
    UsbScanTransfer transfer(private_buffer.data(), private_buffer.size());
    FakeIo io;
    auto request = read_request();
    EXPECT(transfer.run(io, request, caller.data(), 0) == UsbScanTransfer::kTimeout);
    EXPECT(io.submitted == 0);
    request.length = 33;
    EXPECT(transfer.run(io, request, caller.data(), 10000) == UsbScanTransfer::kInvalid);
    EXPECT(io.submitted == 0);
    request.length = 8;
    io.queue_result = -7;
    EXPECT(transfer.run(io, request, caller.data(), 10000) == -7);
    EXPECT(!transfer.pending());
    io.queue_result = 0;
    io.answer = -9;
    EXPECT(transfer.run(io, request, caller.data(), 10000) == -9);
    for (auto byte : caller) EXPECT(byte == 0);
    io.answer = 4;
    io.latency = 0;  // IOS can answer before submit returns.
    EXPECT(transfer.run(io, request, caller.data(), 10000) == 4);
    EXPECT(caller[3] == 0x42);
    EXPECT(caller[4] == 0);
    // A completed answer at the deadline does not turn a timeout into success.
    io.latency = 1000;
    EXPECT(transfer.run(io, request, caller.data(), io.now + 1000) == UsbScanTransfer::kTimeout);
}

void test_control_and_output_buffers() {
    std::array<unsigned char, 32> private_buffer{};
    std::array<unsigned char, 8> caller{};
    UsbScanTransfer transfer(private_buffer.data(), private_buffer.size());
    FakeIo io;
    io.latency = 70000000;
    auto request = read_request();
    request.control = true;
    request.request_type = 0x21;  // class/interface, host to device
    caller.fill(0x19);
    EXPECT(transfer.run(io, request, caller.data(), 10000000) == UsbScanTransfer::kTimeout);
    EXPECT(private_buffer[0] == 0x19);
    caller.fill(0xa5);
    EXPECT(private_buffer[0] == 0x19);
    io.finish();
    request.request_type = 0xa1;  // GET_MAX_LUN is device to host
    io.latency = 0;
    io.answer = 1;
    EXPECT(transfer.run(io, request, caller.data(), 10000000) == 1);
    EXPECT(caller[0] == 0x42);
    EXPECT(caller[1] == 0xa5);
}
}  // namespace

int main() {
    test_shared_deadline();
    test_late_answer_and_rescan();
    test_transfer_errors_and_boundaries();
    test_control_and_output_buffers();
    return failures == 0 ? 0 : 1;
}
