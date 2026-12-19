// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "phonenet.h"

enum { BLOCK = 4096, FRAME = 1514, FILTER = 0x1010e, MEDIA = 0x10114 };

typedef struct {
    phone_usb usb;
    void *user;
    unsigned protocol, serial, elapsed, sequence;
    unsigned sent, received, queued, cursor;
    uint16_t phy[32], medium, receive;
    uint8_t address[6], station[6], multicast[8], spacing[3];
    uint8_t monitor, gpio, internal, software, configured, link, ready;
    uint8_t command[128], outgoing[FRAME + 44], incoming[BLOCK], queue[BLOCK + 8];
} Phone;

static unsigned get16(const uint8_t *bytes) {
    return bytes[0] | (unsigned)bytes[1] << 8;
}

static unsigned get32(const uint8_t *bytes) {
    return get16(bytes) | get16(bytes + 2) << 16;
}

static void put16(uint8_t *bytes, unsigned value) {
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

static void put32(uint8_t *bytes, unsigned value) {
    put16(bytes, value);
    put16(bytes + 2, value >> 16);
}

static void clear(uint8_t *bytes, unsigned count) {
    while (count--) *bytes++ = 0;
}

static int copy(uint8_t *target, const uint8_t *source, unsigned count) {
    for (unsigned pos = 0; pos < count; ++pos) target[pos] = source[pos];
    return (int)count;
}

static unsigned smaller(unsigned first, unsigned second) {
    return first < second ? first : second;
}

static void flush(Phone *phone) {
    phone->sent = 0;
    phone->received = 0;
    phone->queued = 0;
    phone->cursor = 0;
}

static void link_state(Phone *phone, int connected) {
    phone->link = connected != 0;
    phone->phy[1] = connected ? 0x782d : 0x7809;
    if (!connected) flush(phone);
}

static void reset_phy(Phone *phone) {
    static const uint16_t initial[] = {0x3100, 0, 0x003b, 0x1861, 0x05e1, 0x45e1, 1};
    clear((uint8_t *)phone->phy, sizeof(phone->phy));
    copy((uint8_t *)phone->phy, (const uint8_t *)initial, sizeof(initial));
    link_state(phone, phone->link);
}

static int control(Phone *phone, unsigned kind, unsigned request, unsigned value,
                   unsigned index, unsigned length) {
    return phone->usb(phone->user, 0, kind, request, value, index, phone->command, length);
}

static int notification(Phone *phone) {
    uint8_t event[16];
    int count = phone->usb(phone->user, 0x81, 0, 0, 0, 0, event, sizeof(event));
    if (count <= 0) return count;
    if (count < 8 || count > 16) return -1;
    if (phone->protocol == PHONE_NCM) {
        if (event[0] == 0xa1 && event[1] == 0) link_state(phone, get16(event + 2) == 1);
        return 0;
    }
    return get32(event) == 1 || (event[0] == 0xa1 && event[1] == 1);
}

static int rndis_reply(Phone *phone) {
    uint8_t *reply = phone->command;
    int count = control(phone, 0xa1, 1, 0, 0, sizeof(phone->command));
    if (count < 16 || count > (int)sizeof(phone->command)) return -1;
    unsigned size = get32(reply + 4);
    if (size < 16 || size > (unsigned)count) return -1;
    if (get32(reply) != 7) return (int)size;
    unsigned status = get32(reply + 8);
    if (status == 0x4001000b || status == 0x4001000c) link_state(phone, status == 0x4001000b);
    return 0;
}

static int rndis(Phone *phone, unsigned type, unsigned oid, unsigned expected) {
    uint8_t *message = phone->command;
    unsigned length = 12;
    clear(message, sizeof(phone->command));
    put32(message, type);
    put32(message + 8, ++phone->serial);
    if (type == 2) {
        length = 24;
        put32(message + 12, 1);
        put32(message + 20, BLOCK);
    } else if (type == 4 || type == 5) {
        length = type == 5 ? 32 : 28;
        put32(message + 12, oid);
        if (type == 5) {
            put32(message + 16, 4);
            put32(message + 20, 20);
            put32(message + 28, 0x0d); // Directed, all multicast and broadcast.
        }
    }
    put32(message + 4, length);
    if (control(phone, 0x21, 0, 0, 0, length) != (int)length) return 0;
    // Ignore stale completions, but never wait indefinitely for the right ID.
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        int available = notification(phone);
        if (available < 0) return 0;
        if (!available) continue;
        int size = rndis_reply(phone);
        if (size < 0) return 0;
        if (!size || get32(message + 8) != phone->serial) continue;
        if (get32(message) != (type | 0x80000000u) || get32(message + 12)) return 0;
        if (type == 2) return size >= 52 && get32(message + 36) >= FRAME + 44;
        if (type != 4) return 1;
        if (size < 24 || get32(message + 16) != expected) return 0;
        unsigned offset = get32(message + 20);
        if (offset < 16 || offset > (unsigned)size - 8 - expected) return 0;
        copy(message, message + 8 + offset, expected);
        return 1;
    }
    return 0;
}

static int start_rndis(Phone *phone) {
    if (!rndis(phone, 2, 0, 0) || !rndis(phone, 4, 0x01010102, 6)) return 0;
    copy(phone->address, phone->command, 6);
    if (!rndis(phone, 4, 0x10106, 4) || get32(phone->command) < 1500) return 0;
    if (!rndis(phone, 4, MEDIA, 4)) return 0;
    link_state(phone, get32(phone->command) == 0);
    return rndis(phone, 5, FILTER, 0);
}

static int start_ncm(Phone *phone) {
    uint8_t *params = phone->command;
    // Control 0, data 1, MAC string 3, NTB16 without CRC. Reject layouts
    // our fixed four-byte alignment cannot send.
    if (control(phone, 0x80, 6, 0x303, 0x409, 26) != 26 || params[0] != 26 || params[1] != 3) return 0;
    for (unsigned digit = 0; digit < 12; ++digit) {
        unsigned code = get16(params + 2 + digit * 2);
        if (code >= '0' && code <= '9') code -= '0';
        else if ((code | 32) >= 'a' && (code | 32) <= 'f') code = (code | 32) - 'a' + 10;
        else return 0;
        unsigned slot = digit / 2;
        phone->address[slot] = (uint8_t)(phone->address[slot] * 16 + code);
    }
    if (control(phone, 0xa1, 0x80, 0, 0, 28) != 28 || get16(params) != 28 ||
        !(get16(params + 2) & 1) || get32(params + 4) < BLOCK || get32(params + 16) < FRAME + 28 ||
        get16(params + 20) != 4 || get16(params + 22) != 0 || get16(params + 24) != 4) return 0;
    if (control(phone, 0x21, 0x84, 0, 0, 0) != 0) return 0;
    put32(params, BLOCK);
    return control(phone, 0x21, 0x86, 0, 0, 4) == 4 && control(phone, 1, 11, 1, 1, 0) == 0 &&
           control(phone, 0x21, 0x43, 0x0e, 0, 0) == 0 && notification(phone) >= 0;
}

unsigned phone_size(void) {
    return sizeof(Phone);
}

int phone_start(void *memory, unsigned protocol, phone_usb transfer, void *user) {
    Phone *phone = memory;
    clear(memory, sizeof(Phone));
    phone->usb = transfer;
    phone->user = user;
    phone->protocol = protocol;
    phone->internal = 1;
    reset_phy(phone);
    if (protocol > PHONE_NCM || !transfer || control(phone, 0, 9, 1, 0, 0) != 0) return -1;
    if (!(protocol == PHONE_NCM ? start_ncm(phone) : start_rndis(phone))) return -1;
    copy(phone->station, phone->address, 6);
    phone->ready = 1;
    return 0;
}

static int vendor_read(Phone *phone, unsigned request, unsigned value, unsigned index,
                       uint8_t *data, unsigned length) {
    unsigned word;
    switch (request) {
    case 7:
        if (index >= 32) return -1;
        word = value == 16 ? phone->phy[index] : 0xffff;
        break;
    case 9: return copy(data, &phone->software, smaller(length, 1));
    case 0x0b:
        word = value >= 4 && value <= 6 ? get16(phone->address + (value - 4) * 2) : 0xffff;
        break;
    case 0x0f: word = phone->receive; break;
    case 0x11: return copy(data, phone->spacing, smaller(length, 3));
    case 0x13: return copy(data, phone->station, smaller(length, 6));
    case 0x15: return copy(data, phone->multicast, smaller(length, 8));
    case 0x19: word = 0x1000; break;
    case 0x1a: word = phone->medium; break;
    case 0x1c: return copy(data, &phone->monitor, smaller(length, 1));
    case 0x1e: return copy(data, &phone->gpio, smaller(length, 1));
    case 0x21: return copy(data, &phone->internal, smaller(length, 1));
    default: return -1;
    }
    uint8_t bytes[2];
    put16(bytes, word);
    return copy(data, bytes, smaller(length, 2));
}

static int vendor_write(Phone *phone, unsigned request, unsigned value, unsigned index,
                        const uint8_t *data, unsigned length) {
    if (length) {
        if (request == 0x14 && length == 6) return copy(phone->station, data, 6);
        if (request == 0x16 && length == 8) return copy(phone->multicast, data, 8);
        if (request != 8 || value != 16 || index >= 32 || length != 2) return -1;
        unsigned word = get16(data);
        if (!index && (word & 0x8000)) reset_phy(phone);
        else if (!index) phone->phy[0] = word & ~0x0200u;
        else if (index == 4 || index > 6) phone->phy[index] = word;
        return 2;
    }
    switch (request) {
    case 6: phone->software = 1; break;
    case 10: phone->software = 0; break;
    case 0x10:
        phone->receive = value;
        if (!(value & 0x80)) flush(phone);
        break;
    case 0x12:
        put16(phone->spacing, value);
        phone->spacing[2] = index;
        break;
    case 0x1b: phone->medium = value; break;
    case 0x1d: phone->monitor = value; break;
    case 0x1f: phone->gpio = value; break;
    case 0x20:
        reset_phy(phone);
        flush(phone);
        break;
    case 0x22: phone->internal = value; break;
    default: return -1;
    }
    return 0;
}

int phone_control(void *memory, unsigned kind, unsigned request, unsigned value,
                  unsigned index, uint8_t *data, unsigned length) {
    static const uint8_t device[] = {18,1,0,2,255,255,0,64,0x95,11,0x20,0x77,1,0,0,0,0,1};
    static const uint8_t config[] = {
        9,2,39,0,1,1,0,0xa0,125, 9,4,0,0,3,255,255,0,0,
        7,5,0x81,3,8,0,11, 7,5,0x82,2,0,2,0, 7,5,3,2,0,2,0
    };
    Phone *phone = memory;
    if (kind == 0x80 && request == 6) {
        if (value == 0x100) return copy(data, device, smaller(length, sizeof(device)));
        if (value == 0x200) return copy(data, config, smaller(length, sizeof(config)));
    }
    // The USB controller commits the address after the status stage.
    if (!kind && request == 5 && value <= 127 && !length) return 0;
    if (!kind && request == 9 && value <= 1 && !length) {
        phone->configured = value;
        flush(phone);
        return 0;
    }
    if (kind == 0x80 && request == 8) return copy(data, &phone->configured, smaller(length, 1));
    if (kind == 0xc0) return vendor_read(phone, request, value, index, data, length);
    if (kind == 0x40) return vendor_write(phone, request, value, index, data, length);
    return -1;
}

int phone_status(void *memory, uint8_t *data, unsigned length) {
    Phone *phone = memory;
    uint8_t report[8] = {0xa1, 1, phone->ready && phone->link, 0, 0, 0, 0, 0};
    return phone->configured ? copy(data, report, smaller(length, 8)) : -1;
}

static int disconnected(Phone *phone) {
    phone->ready = 0;
    link_state(phone, 0);
    return -1;
}

static int transmit(Phone *phone, unsigned size) {
    uint8_t *packet = phone->outgoing;
    unsigned header = phone->protocol == PHONE_NCM ? 28 : 44;
    clear(packet, header);
    if (phone->protocol == PHONE_NCM) {
        put32(packet, 0x484d434e); // NCMH, followed by a single NCM0 table.
        put16(packet + 4, 12);
        put16(packet + 6, phone->sequence++);
        put16(packet + 8, header + size);
        put16(packet + 10, 12);
        put32(packet + 12, 0x304d434e);
        put16(packet + 16, 16);
        put16(packet + 20, header);
        put16(packet + 22, size);
    } else {
        put32(packet, 1);
        put32(packet + 4, header + size);
        put32(packet + 8, 36);
        put32(packet + 12, size);
    }
    return phone->usb(phone->user, 3, 0, 0, 0, 0, packet, header + size) == (int)(header + size);
}

int phone_send(void *memory, const uint8_t *data, unsigned length) {
    Phone *phone = memory;
    if (!phone->ready || !phone->configured || !phone->link || length > 20480) return -1;
    unsigned header = phone->protocol == PHONE_NCM ? 28 : 44;
    uint8_t *start = phone->outgoing + header - 4;
    unsigned pos = 0;
    while (pos < length) {
        if (phone->sent < 4) {
            unsigned part = smaller(length - pos, 4 - phone->sent);
            copy(start + phone->sent, data + pos, part);
            phone->sent += part;
            pos += part;
            if (phone->sent < 4) break;
        }
        unsigned size = get16(start);
        if (size > FRAME || (size && size < 14) || ((size ^ get16(start + 2)) & 2047) != 2047) {
            phone->sent = 0;
            return -1;
        }
        unsigned part = smaller(length - pos, size + 4 - phone->sent);
        copy(start + phone->sent, data + pos, part);
        pos += part;
        phone->sent += part;
        if (phone->sent < size + 4) break;
        // IOS omits the final pad on short transfers, but not between frames.
        if (size & 1) {
            if (pos < length) ++pos;
            else if (!(length % 512)) break;
        }
        phone->sent = 0;
        if (size && !transmit(phone, size)) return disconnected(phone);
    }
    return (int)length;
}

static int enqueue(Phone *phone, const uint8_t *frame, unsigned size) {
    unsigned padded = (size + 1) & ~1u;
    if (size < 14 || size > FRAME || phone->queued + padded + 4 > BLOCK) return 0;
    uint8_t *next = phone->queue + phone->queued;
    put16(next, size);
    put16(next + 2, ~size);
    copy(next + 4, frame, size);
    if (size & 1) next[4 + size] = 0;
    phone->queued += padded + 4;
    return 1;
}

static int unpack(Phone *phone, const uint8_t *packet, unsigned size) {
    if (phone->protocol == PHONE_RNDIS) {
        unsigned offset = get32(packet + 8);
        unsigned length = get32(packet + 12);
        if (offset < 36 || offset > size - 8 || length > size - 8 - offset) return 0;
        return enqueue(phone, packet + 8 + offset, length);
    }
    // Only one NDP16 is supported. Reject chains (including cycles), missing
    // terminators and data pointing into either header or another datagram.
    unsigned table = get16(packet + 10);
    if (get16(packet + 4) != 12 || table < 12 || table > size - 16 || table % 4) return 0;
    const uint8_t *ndp = packet + table;
    unsigned bytes = get16(ndp + 4);
    if (get32(ndp) != 0x304d434e || get16(ndp + 6) || bytes < 16 || bytes % 4 || bytes > size - table) return 0;
    unsigned end = 12;
    for (unsigned pos = 8; pos < bytes && pos <= 8 + 32 * 4; pos += 4) {
        unsigned offset = get16(ndp + pos);
        unsigned length = get16(ndp + pos + 2);
        if (!offset && !length) return pos > 8;
        if (offset < end || offset % 4 || offset + length > size) return 0;
        end = offset + length;
        if (offset < table + bytes && end > table) return 0;
        if (!enqueue(phone, packet + offset, length)) return 0;
    }
    return 0;
}

static int decode(Phone *phone) {
    unsigned pos = 0;
    int ncm = phone->protocol == PHONE_NCM;
    while (phone->received - pos >= (ncm ? 12u : 8u)) {
        uint8_t *packet = phone->incoming + pos;
        unsigned size = ncm ? get16(packet + 8) : get32(packet + 4);
        if (get32(packet) != (ncm ? 0x484d434eu : 1u) || size < (ncm ? 28u : 44u) || size > BLOCK) return 0;
        if (size > phone->received - pos) break;
        if (!unpack(phone, packet, size)) return 0;
        pos += size;
    }
    phone->received -= pos;
    copy(phone->incoming, phone->incoming + pos, phone->received);
    if (phone->queued && !(phone->queued % 512)) {
        put32(phone->queue + phone->queued, 0xffff0000u);
        phone->queued += 4;
    }
    return 1;
}

int phone_poll(void *memory, unsigned elapsed_ms) {
    Phone *phone = memory;
    if (!phone->ready) return -1;
    int event = notification(phone);
    if (event < 0 || (event && rndis_reply(phone) < 0)) return disconnected(phone);
    if (phone->protocol == PHONE_RNDIS) {
        phone->elapsed += smaller(elapsed_ms, 1000);
        if (phone->elapsed >= 1000) {
            phone->elapsed -= 1000;
            if (!rndis(phone, 8, 0, 0)) return disconnected(phone);
        }
    }
    if (phone->queued) return (int)(phone->queued - phone->cursor);
    if (!phone->link || !phone->configured || !(phone->receive & 0x80)) return 0;
    unsigned room = BLOCK - phone->received;
    int count = phone->usb(phone->user, 0x82, 0, 0, 0, 0, phone->incoming + phone->received, room);
    if (count < 0 || (unsigned)count > room) return disconnected(phone);
    if (!count) return 0;
    phone->received += count;
    if (!decode(phone)) {
        phone->received = 0;
        phone->queued = 0;
        return -1;
    }
    return (int)phone->queued;
}

int phone_read(void *memory, uint8_t *data, unsigned capacity) {
    Phone *phone = memory;
    unsigned count = smaller(capacity, phone->queued - phone->cursor);
    copy(data, phone->queue + phone->cursor, count);
    phone->cursor += count;
    if (phone->cursor == phone->queued) {
        phone->cursor = 0;
        phone->queued = 0;
    }
    return (int)count;
}
