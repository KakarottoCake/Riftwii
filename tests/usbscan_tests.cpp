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
    std::uint16_t payload_length = 0;
    int abandoned_count = 0;
    int exhausted_count = 0;
    std::int32_t abandoned_device = -1;
    unsigned char* request_buffer = nullptr;
    UsbScanTransfer* completion = nullptr;

    std::uint64_t now_us() const override { return now; }
    void abandoned(std::int32_t device) override {
        ++abandoned_count;
        abandoned_device = device;
    }
    void exhausted() override { ++exhausted_count; }
    void sleep_us(std::uint32_t duration) override {
        now += duration;
        if (completion && now >= answer_at) finish();
    }
    int submit(const UsbScanRequest& request, void* buffer, UsbScanTransfer& receiver) override {
        ++submitted;
        if (queue_result < 0) return queue_result;
        request_buffer = static_cast<unsigned char*>(buffer);
        payload_length = request.length;
        completion = &receiver;
        answer_at = now + latency;
        if (latency == 0) finish();
        return 0;
    }
    void finish() {
        if (answer > 0) std::memset(request_buffer, 0x42, payload_length);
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
    bool replied = true;
    EXPECT(transfer.run(io, request, caller.data(), 10000, &replied) == -7);
    EXPECT(!replied);
    EXPECT(!transfer.pending());
    io.queue_result = 0;
    io.answer = -9;
    EXPECT(transfer.run(io, request, caller.data(), 10000, &replied) == -9);
    EXPECT(replied);
    for (auto byte : caller) EXPECT(byte == 0);
    io.answer = 4;
    io.latency = 0;  // IOS can answer before submit returns.
    EXPECT(transfer.run(io, request, caller.data(), 10000) == 4);
    EXPECT(caller[3] == 0x42);
    EXPECT(caller[4] == 0);
    io.answer = 9;
    EXPECT(transfer.run(io, request, caller.data(), 10000, &replied) == UsbScanTransfer::kInvalid);
    EXPECT(!replied);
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
    io.answer = 9;
    request.length = 1;
    EXPECT(transfer.run(io, request, caller.data(), 10000000) == 9);
    EXPECT(caller[0] == 0x42);
    EXPECT(caller[1] == 0xa5);
    request.length = 0;
    io.answer = 8;
    EXPECT(transfer.run(io, request, nullptr, 10000000) == 8);
    request.length = 1;
    io.answer = 10;
    EXPECT(transfer.run(io, request, caller.data(), 10000000) == UsbScanTransfer::kInvalid);
}

void test_stuck_slots_and_recovery() {
    constexpr std::size_t capacity = 32;
    std::array<unsigned char, UsbScanPool::kSlots * capacity> private_buffers{};
    std::array<unsigned char, 8> caller{};
    UsbScanPool pool(private_buffers.data(), capacity);
    std::array<FakeIo, UsbScanPool::kSlots> stuck;
    auto request = read_request();
    for (std::size_t i = 0; i < stuck.size(); ++i) {
        FakeIo& io = stuck[i];
        io.now = i * 10000000;
        io.latency = 70000000;
        request.device = static_cast<std::int32_t>(100 + i);
        const std::uint64_t deadline = io.now + 10000000;
        EXPECT(pool.run(io, request, caller.data(), deadline) == UsbScanTransfer::kTimeout);
        EXPECT(pool.pending());
        EXPECT(io.submitted == 1);
        EXPECT(io.abandoned_count == (i == 0 ? 0 : 1));
        if (i != 0) {
            EXPECT(io.abandoned_device == static_cast<std::int32_t>(99 + i));
            EXPECT(io.request_buffer != stuck[i - 1].request_buffer);
            EXPECT(io.completion != stuck[i - 1].completion);
        }
        // Retries inside the old deadline reserve no additional slots.
        EXPECT(pool.run(io, request, caller.data(), deadline) == UsbScanTransfer::kTimeout);
        EXPECT(io.submitted == 1);
    }
    FakeIo next;
    next.now = 40000000;
    EXPECT(pool.run(next, request, caller.data(), 50000000) == UsbScanPool::kExhausted);
    EXPECT(pool.exhausted());
    EXPECT(next.submitted == 0);
    EXPECT(next.abandoned_count == 1);
    EXPECT(next.exhausted_count == 1);
    EXPECT(pool.run(next, request, caller.data(), 50000000) == UsbScanPool::kExhausted);
    EXPECT(next.abandoned_count == 1);
    EXPECT(next.exhausted_count == 1);

    // A late reply touches only its reserved memory. Once it has completed,
    // even a previously exhausted pool can reuse that slot without a reboot.
    caller.fill(0xa5);
    stuck[0].finish();
    for (auto byte : caller) EXPECT(byte == 0xa5);
    pool.begin_scan();
    EXPECT(pool.run(next, request, caller.data(), 50000000) == 8);
    EXPECT(!pool.exhausted());
    EXPECT(next.request_buffer == stuck[0].request_buffer);
    EXPECT(next.submitted == 1);
    for (auto byte : caller) EXPECT(byte == 0x42);
    caller.fill(0xa5);
    for (std::size_t i = 1; i < stuck.size(); ++i) stuck[i].finish();
    for (auto byte : caller) EXPECT(byte == 0xa5);
}

void test_rescan_without_old_reply() {
    std::array<unsigned char, UsbScanPool::kSlots * 32> private_buffers{};
    std::array<unsigned char, 8> old_caller{};
    std::array<unsigned char, 8> new_caller{};
    UsbScanPool pool(private_buffers.data(), 32);
    FakeIo old_io;
    old_io.latency = 70000000;
    auto request = read_request();
    EXPECT(pool.run(old_io, request, old_caller.data(), 10000000) == UsbScanTransfer::kTimeout);
    FakeIo new_io;
    new_io.now = 9999999;
    request.device = 456;
    EXPECT(pool.run(new_io, request, new_caller.data(), 20000000) == 8);
    EXPECT(new_io.submitted == 1);
    EXPECT(pool.pending(0x12345678));
    EXPECT(!pool.pending(456));
    EXPECT(old_io.completion != nullptr);
    EXPECT(new_io.request_buffer != old_io.request_buffer);
    old_caller.fill(0xa5);
    new_caller.fill(0x19);
    old_io.finish();
    for (auto byte : old_caller) EXPECT(byte == 0xa5);
    for (auto byte : new_caller) EXPECT(byte == 0x19);
}

void test_new_scan_state() {
    std::array<unsigned char, UsbScanPool::kSlots * 32> buffers{};
    std::array<unsigned char, 8> caller{};
    UsbScanPool pool(buffers.data(), 32);
    FakeIo io;
    io.latency = 70000000;
    const auto request = read_request();
    EXPECT(pool.run(io, request, caller.data(), 10000000) == UsbScanTransfer::kTimeout);
    EXPECT(pool.pending(request.device));
    pool.begin_scan();
    EXPECT(!pool.pending(request.device));
    EXPECT(io.completion != nullptr);
    io.finish();
}

void test_read_failure_messages() {
    UsbScanDiagnosis diagnosis;
    EXPECT(diagnosis.failure() == UsbReadFailure::Unspecified);
    diagnosis.listed_device(true);
    diagnosis.listed_device(true);
    EXPECT(diagnosis.failure() == UsbReadFailure::Interface);
    // One supported or unknown interface prevents blaming every drive's
    // interface just because another enclosure exposes only UASP.
    diagnosis.listed_device(false);
    EXPECT(diagnosis.failure() == UsbReadFailure::NotReady);
    diagnosis.unsupported_sector_size();
    EXPECT(diagnosis.failure() == UsbReadFailure::SectorSize);
    // A readable disk with an unsupported format keeps its formatting error,
    // including when another listed disk has incompatible sectors.
    diagnosis.readable_media();
    EXPECT(diagnosis.failure() == UsbReadFailure::Unspecified);
    EXPECT(usb_read_problem(diagnosis.failure(), true, false) == UsbReadFailure::Unspecified);
    for (const auto failure : {UsbReadFailure::NotReady, UsbReadFailure::Interface, UsbReadFailure::SectorSize}) {
        EXPECT(usb_read_problem(failure, true, false) == failure);
        EXPECT(usb_read_problem(failure, false, false) == UsbReadFailure::Unspecified);
        EXPECT(usb_read_problem(failure, true, true) == UsbReadFailure::Unspecified);
    }
    EXPECT(usb_read_problem(UsbReadFailure::Unspecified, true, false) == UsbReadFailure::Unspecified);
    for (const auto failure : {UsbReadFailure::RequestSlots, UsbReadFailure::Memory}) {
        EXPECT(usb_read_problem(failure, false, false) == failure);
        EXPECT(usb_read_problem(failure, true, true) == failure);
    }
}
void test_storage_start_after_failure() {
    // libogc 3.1.0: the first call notes where its heap goes before it finds
    // there is no room, so a second call "succeeds" in memory it never took.
    int calls = 0;
    bool kept_pointer = false;
    const auto initialize = [&] {
        ++calls;
        if (!kept_pointer) {
            kept_pointer = true;
            return -22;  // IPC_ENOMEM
        }
        return 0;
    };
    UsbStorageStart storage;
    EXPECT(!storage.asked());
    EXPECT(storage.start(initialize) == -22);
    EXPECT(storage.start(initialize) == -22);
    EXPECT(storage.asked());
    EXPECT(storage.result() == -22);
    EXPECT(calls == 1);
}

void test_storage_start_success() {
    int calls = 0;
    const auto initialize = [&] {
        ++calls;
        return 0;
    };
    UsbStorageStart storage;
    EXPECT(storage.start(initialize) == 0);
    EXPECT(storage.start(initialize) == 0);
    EXPECT(storage.asked());
    EXPECT(storage.result() == 0);
    EXPECT(calls == 1);
}
}  // namespace

int main() {
    test_shared_deadline();
    test_late_answer_and_rescan();
    test_transfer_errors_and_boundaries();
    test_control_and_output_buffers();
    test_stuck_slots_and_recovery();
    test_rescan_without_old_reply();
    test_new_scan_state();
    test_read_failure_messages();
    test_storage_start_after_failure();
    test_storage_start_success();
    return failures == 0 ? 0 : 1;
}
