// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "phoneprobe.hpp"

#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/usb.h>
#include <unistd.h>
#include <cstring>
#include <malloc.h>

#include "log.hpp"
#include "phonenet/phonenet.h"
#include "riftwii/dnsquery.hpp"

namespace riftwii::wii {
namespace {

// IOS can still write to a buffer after we stop waiting for it, so each
// kind of transfer has its own buffer, taken from the heap at the first test
// and then kept, never the caller's stack. Separate buffers also let a read
// the phone hasn't answered stay queued while a command goes out.
struct Slot {
    u8* buffer;
    unsigned capacity;
    volatile bool busy;
    volatile s32 result;
    // Bumped when a request is given up on, so its late completion is ignored.
    volatile u32 generation;
};

// Commands and bulk writes share a buffer: the probe never overlaps them.
enum : unsigned { kCommandSlot, kNotificationSlot, kBulkInSlot, kSlotCount };
constexpr unsigned kSlotBytes[kSlotCount] = {4096, 64, 4096};
Slot slots[kSlotCount]{};

constexpr unsigned kTagIndexBits = 2;
constexpr unsigned kInterruptIn = 0x81;
constexpr unsigned kBulkIn = 0x82;
constexpr unsigned kBulkOut = 3;
constexpr unsigned kSetConfiguration = 9;
constexpr unsigned kProbeMs = 5000;
constexpr unsigned kCommandMs = 900;
// How long one call waits for a queued read before reporting "nothing yet".
constexpr unsigned kReadWaitMs = 300;
constexpr unsigned kCloseWaitMs = 100;

void* Tag(unsigned index) {
    const uintptr_t generation = slots[index].generation;
    return reinterpret_cast<void*>((generation << kTagIndexBits) | index);
}

s32 Finished(s32 result, void* tag) {
    const uintptr_t value = reinterpret_cast<uintptr_t>(tag);
    Slot& slot = slots[value & ((1u << kTagIndexBits) - 1)];
    // A request given up on by an earlier test may still finish. Its buffer
    // is no longer ours to read, and its slot has moved on.
    if ((value >> kTagIndexBits) != slot.generation) return 0;
    slot.result = result;
    __sync_synchronize();
    slot.busy = false;
    return 0;
}

bool Prepare(unsigned index) {
    Slot& slot = slots[index];
    if (slot.buffer == nullptr) {
        slot.buffer = static_cast<u8*>(memalign(32, kSlotBytes[index]));
        slot.capacity = slot.buffer ? kSlotBytes[index] : 0;
    }
    return slot.buffer != nullptr;
}

// IOS still owns the buffer of a request that never finished. Leave the
// buffer to it for good and give the next request a new one, so one lost
// transfer can't block every later test until RiftWii restarts.
void Abandon(unsigned index) {
    Slot& slot = slots[index];
    slot.buffer = nullptr;
    slot.capacity = 0;
    ++slot.generation;
    __sync_synchronize();
    slot.busy = false;
}

struct Session {
    bool (*cancelled)();
    u64 started;
    s32 control = -1;
    phone_interface layout{};
    // Requests this session started and hasn't collected, and for reads the
    // length they asked for.
    bool outstanding[kSlotCount]{};
    unsigned asked[kSlotCount]{};

    bool stopped() const {
        return cancelled() || ticks_to_millisecs(gettime() - started) >= kProbeMs;
    }

    ~Session() {
        if (control != -1) USB_CloseDevice(&control);
        // Closing the device ends its requests. Give IOS a moment to report
        // that, then give up on any it still holds.
        const u64 closed = gettime();
        for (unsigned index = 0; index < kSlotCount; ++index) {
            if (!outstanding[index]) continue;
            while (slots[index].busy && ticks_to_millisecs(gettime() - closed) < kCloseWaitMs) usleep(1000);
            if (slots[index].busy) Abandon(index);
        }
    }
};

// True once the slot's request finished, false if the wait ran out first.
bool WaitFor(const Session& session, const Slot& slot, unsigned limit_ms) {
    const u64 start = gettime();
    while (slot.busy) {
        if (session.stopped() || ticks_to_millisecs(gettime() - start) >= limit_ms) return false;
        usleep(1000);
    }
    __sync_synchronize();
    return true;
}

// A phone answers an IN request only when it has something to send, and IOS
// holds the request until then. So a read still waiting stays queued for the
// next call and counts as idle (0), which phonenet takes as "nothing yet";
// only a failed request or a stopped test is a lost link (-1).
int Read(Session& session, unsigned index, u8* bytes, unsigned length) {
    Slot& slot = slots[index];
    if (!session.outstanding[index]) {
        if (slot.busy || !length || !Prepare(index) || length > slot.capacity) return -1;
        DCInvalidateRange(slot.buffer, length);
        slot.busy = true;
        const auto& layout = session.layout;
        const s32 submitted = index == kNotificationSlot
            ? USB_ReadIntrMsgAsync(session.control, layout.interrupt_in, length, slot.buffer, Finished, Tag(index))
            : USB_ReadBlkMsgAsync(session.control, layout.bulk_in, length, slot.buffer, Finished, Tag(index));
        if (submitted < 0) {
            slot.busy = false;
            return -1;
        }
        session.outstanding[index] = true;
        session.asked[index] = length;
    }
    if (!WaitFor(session, slot, kReadWaitMs)) return session.stopped() ? -1 : 0;
    session.outstanding[index] = false;
    const unsigned asked = session.asked[index];
    const int count = slot.result;
    // A queued read keeps the length it was started with. The caller asks for
    // the same room again until it is collected, so a longer answer is an error.
    if (count < 0 || static_cast<unsigned>(count) > asked || static_cast<unsigned>(count) > length) return -1;
    DCInvalidateRange(slot.buffer, asked);
    std::memcpy(bytes, slot.buffer, count);
    return count;
}

int Command(Session& session, unsigned endpoint, unsigned kind, unsigned request,
            unsigned value, unsigned index, u8* bytes, unsigned length) {
    Slot& slot = slots[kCommandSlot];
    if (slot.busy || !Prepare(kCommandSlot) || length > slot.capacity) return -1;
    const auto& layout = session.layout;
    const bool input = (endpoint ? endpoint : kind) & 0x80;
    if (length) {
        if (input) std::memset(slot.buffer, 0, length);
        else std::memcpy(slot.buffer, bytes, length);
        DCFlushRange(slot.buffer, length);
    }
    slot.busy = true;
    s32 submitted;
    if (endpoint == kBulkOut) {
        submitted = USB_WriteBlkMsgAsync(session.control, layout.bulk_out, length, slot.buffer, Finished, Tag(kCommandSlot));
    } else {
        if (kind == 1 && request == 11) {
            index = layout.data;
        } else if (kind & 1) {
            index = layout.control;
        } else if (value == 0x303) {
            value = 0x300 | layout.mac_string;
        }
        auto submit = input ? USB_ReadCtrlMsgAsync : USB_WriteCtrlMsgAsync;
        submitted = submit(session.control, kind, request, value, index, length, length ? slot.buffer : nullptr,
                           Finished, Tag(kCommandSlot));
    }
    if (submitted < 0) {
        slot.busy = false;
        return -1;
    }
    session.outstanding[kCommandSlot] = true;
    if (!WaitFor(session, slot, kCommandMs)) {
        logf("Phone: USB transfer on endpoint %02x stopped before a reply arrived.\n", endpoint);
        return -1;
    }
    session.outstanding[kCommandSlot] = false;
    int count = slot.result;
    // Some USB services include the eight setup bytes in control results.
    if (!endpoint && count == static_cast<int>(length + 8)) count -= 8;
    if (count < 0 || static_cast<unsigned>(count) > length) return -1;
    if (input && count) {
        DCInvalidateRange(slot.buffer, length);
        std::memcpy(bytes, slot.buffer, count);
    }
    return count;
}

int Transfer(void* context, unsigned endpoint, unsigned kind, unsigned request,
             unsigned value, unsigned index, u8* bytes, unsigned length) {
    auto& session = *static_cast<Session*>(context);
    if (session.stopped()) return -1;
    if (endpoint == kInterruptIn) return Read(session, kNotificationSlot, bytes, length);
    if (endpoint == kBulkIn) return Read(session, kBulkInSlot, bytes, length);
    // IOS already configured the composite device. Don't reset other functions.
    if (!endpoint && !kind && request == kSetConfiguration) return 0;
    return Command(session, endpoint, kind, request, value, index, bytes, length);
}

bool Describe(Session& session) {
    u8 config[1024];
    if (Transfer(&session, 0, 0x80, 6, 0x200, 0, config, 9) != 9) return false;
    const unsigned length = config[2] | (config[3] << 8);
    if (length < 9 || length > sizeof(config)) return false;
    if (Transfer(&session, 0, 0x80, 6, 0x200, 0, config, length) != static_cast<int>(length)) return false;
    return phone_detect(config, length, &session.layout);
}

void CheckResolver(void* memory) {
    const std::string host = "example.com";
    const u16 id = static_cast<u16>(gettime());
    u8 message[kDnsMaxMessage];
    const auto length = build_dns_query(host, id, message, sizeof(message));
    const int received = phone_dns(memory, message, length, sizeof(message));
    std::uint32_t address = 0;
    if (received > 0 && parse_dns_reply(message, received, host, id, address) == DnsReply::Address) {
        logf("Phone: the phone's DNS server answered for example.com.\n");
    } else {
        logf("Phone: no usable DNS answer arrived through the phone.\n");
    }
}

} // namespace

void ProbePhone(bool (*cancelled)()) {
    const s32 ios = IOS_GetVersion();
    if (ios != 58) {
        logf("Phone: the test needs IOS58, but the menu is running IOS%d.\n", ios);
        return;
    }
    for (const Slot& slot : slots) {
        if (slot.busy) {
            logf("Phone: an earlier phone transfer hasn't finished, so the test was skipped.\n");
            return;
        }
    }
    const s32 usb = USB_Initialize();
    if (usb < 0) {
        logf("Phone: IOS58's USB service didn't start (error %d).\n", usb);
        return;
    }
    for (unsigned index = 0; index < kSlotCount; ++index) {
        if (!Prepare(index)) {
            logf("Phone: no memory was free for the phone test's 8 KiB of transfer buffers.\n");
            return;
        }
    }
    alignas(32) usb_device_entry entries[8]{};
    u8 count = 0;
    // On IOS58 non-HID class requests share the VEN list. Inspect the
    // configuration itself rather than trusting the requested class.
    if (USB_GetDeviceList(entries, 8, 0xe0, &count) < 0 || count > 8) {
        logf("Phone: IOS58 could not list the USB devices.\n");
        return;
    }
    const u64 started = gettime();
    for (unsigned pos = 0; pos < count; ++pos) {
        const auto& entry = entries[pos];
        Session session{cancelled, started};
        if (session.stopped()) break;
        if (!entry.device_id || USB_OpenDevice(entry.device_id, entry.vid, entry.pid, &session.control) < 0) continue;
        if (!Describe(session)) continue;
        constexpr const char* names[] = {"RNDIS", "NCM", "ECM"};
        logf("Phone: found %s on interfaces %u and %u.\n", names[session.layout.protocol],
             session.layout.control, session.layout.data);
        // The network worker has a 32 KiB stack. Only the slot buffers, not
        // this per-test state, are passed to IOS or needed after a timeout.
        alignas(32) u8 memory[10240];
        if (phone_size() > sizeof(memory) || phone_start(memory, session.layout.protocol, Transfer, &session) < 0) {
            logf("Phone: the phone did not finish USB setup.\n");
            return;
        }
        u8 address[4];
        const int result = phone_lease(memory, static_cast<u32>(gettime()), address);
        if (result == 1) {
            logf("Phone: the phone assigned %u.%u.x.x for this test only.\n", address[0], address[1]);
            CheckResolver(memory);
        } else {
            logf("Phone: USB setup finished but no address was confirmed (%d).\n", result);
        }
        phone_stop(memory);
        return;
    }
    logf("Phone: no supported tethering interface was found among %u USB entries.\n", count);
}

} // namespace riftwii::wii
