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

// Only the network test worker enters here. IOS can still write after a
// timeout, so never lend it the caller's stack or recycle a pending buffer.
// Taken from the heap at the first test and then kept, so a probe that is
// off by default costs the release build no .bss.
constexpr unsigned kStagingBytes = 4096;
u8* staging = nullptr;
volatile bool pending = false;
volatile s32 completed = 0;

s32 Complete(s32 result, void*) {
    completed = result;
    __sync_synchronize();
    pending = false;
    return 0;
}

struct Session {
    bool (*cancelled)();
    u64 started;
    s32 control = -1;
    phone_interface layout{};

    bool stopped() const {
        return cancelled() || ticks_to_millisecs(gettime() - started) >= 5000;
    }

    ~Session() {
        if (control != -1) USB_CloseDevice(&control);
    }
};

int Transfer(void* context, unsigned endpoint, unsigned kind, unsigned request,
             unsigned value, unsigned index, u8* bytes, unsigned length) {
    auto& session = *static_cast<Session*>(context);
    if (staging == nullptr || pending || session.stopped() || length > kStagingBytes) return -1;
    const auto& layout = session.layout;
    // IOS already configured the composite device. Don't reset other functions.
    if (!endpoint && !kind && request == 9) return 0;
    const bool input = (endpoint ? endpoint : kind) & 0x80;
    if (length) {
        if (input) std::memset(staging, 0, length);
        else std::memcpy(staging, bytes, length);
        DCFlushRange(staging, length);
    }
    pending = true;
    s32 submitted;
    if (endpoint == 0x81) {
        submitted = USB_ReadIntrMsgAsync(session.control, layout.interrupt_in, length, staging, Complete, nullptr);
    } else if (endpoint == 0x82) {
        submitted = USB_ReadBlkMsgAsync(session.control, layout.bulk_in, length, staging, Complete, nullptr);
    } else if (endpoint == 3) {
        submitted = USB_WriteBlkMsgAsync(session.control, layout.bulk_out, length, staging, Complete, nullptr);
    } else {
        if (kind == 1 && request == 11) {
            index = layout.data;
        } else if (kind & 1) {
            index = layout.control;
        } else if (value == 0x303) {
            value = 0x300 | layout.mac_string;
        }
        auto submit = input ? USB_ReadCtrlMsgAsync : USB_WriteCtrlMsgAsync;
        submitted = submit(session.control, kind, request, value, index, length, length ? staging : nullptr, Complete, nullptr);
    }
    if (submitted < 0) {
        pending = false;
        return -1;
    }
    const u64 start = gettime();
    while (pending) {
        if (session.stopped() || ticks_to_millisecs(gettime() - start) >= 900) {
            logf("Phone: USB transfer on endpoint %02x stopped before a reply arrived.\n", endpoint);
            return -1;
        }
        usleep(1000);
    }
    __sync_synchronize();
    int count = completed;
    // Some USB services include the eight setup bytes in control results.
    if (!endpoint && count == static_cast<int>(length + 8)) count -= 8;
    if (count < 0 || static_cast<unsigned>(count) > length) return -1;
    if (input && count) {
        DCInvalidateRange(staging, length);
        std::memcpy(bytes, staging, count);
    }
    return count;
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
    if (staging == nullptr) staging = static_cast<u8*>(memalign(32, kStagingBytes));
    if (staging == nullptr) {
        logf("Phone: no memory was free for the phone test's 4 KiB transfer buffer.\n");
        return;
    }
    if (IOS_GetVersion() != 58 || pending || USB_Initialize() < 0) {
        logf("Phone: the test needs IOS58 and no outstanding phone transfer.\n");
        return;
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
        if (pending || session.stopped()) break;
        if (!entry.device_id || USB_OpenDevice(entry.device_id, entry.vid, entry.pid, &session.control) < 0) continue;
        if (!Describe(session)) continue;
        constexpr const char* names[] = {"RNDIS", "NCM", "ECM"};
        logf("Phone: found %s on interfaces %u and %u.\n", names[session.layout.protocol],
             session.layout.control, session.layout.data);
        // The network worker has a 32 KiB stack. Only staging, not this
        // per-test state, is passed to IOS or needed after a timeout.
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
