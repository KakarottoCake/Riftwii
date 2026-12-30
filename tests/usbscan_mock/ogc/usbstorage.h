// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <gccore.h>

// What wii/storage/usbhold.cpp uses of libogc's USB and its storage driver.
#ifndef ATTRIBUTE_ALIGN
#define ATTRIBUTE_ALIGN(v) __attribute__((aligned(v)))
#endif
#define IPC_ENOENT -6
#define USBSTORAGE_ENOINTERFACE -10000

struct usb_device_entry {
    s32 device_id;
    u16 vid;
    u16 pid;
    u32 token;
};
struct usbstorage_handle {
    s32 device;
};

extern "C" {
s32 USB_Initialize();
s32 USB_GetDeviceList(usb_device_entry*, u8, u8, u8*);
s32 USBStorage_Initialize();
s32 USBStorage_Open(usbstorage_handle*, s32, u16, u16);
s32 USBStorage_Close(usbstorage_handle*);
s32 USBStorage_GetMaxLUN(usbstorage_handle*);
s32 USBStorage_MountLUN(usbstorage_handle*, u8);
s32 USBStorage_ReadCapacity(usbstorage_handle*, u8, u32*, u32*);
s32 USBStorage_Read(usbstorage_handle*, u8, u32, u16, u8*);
}
