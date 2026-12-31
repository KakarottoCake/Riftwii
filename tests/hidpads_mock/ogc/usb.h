// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stdint.h>

#define USB_CLASS_HID 3

typedef struct _usb_device_entry {
    int32_t device_id;
    uint16_t vid;
    uint16_t pid;
} usb_device_entry;

// A device's descriptors, as the menu reads them before using a device
// (the storage check's way, libogc's shapes, only the fields it reads).
typedef struct _usb_interfacedesc {
    uint8_t bInterfaceClass;
    uint8_t bInterfaceSubClass;
    uint8_t bInterfaceProtocol;
} usb_interfacedesc;

typedef struct _usb_configurationdesc {
    uint8_t bNumInterfaces;
    usb_interfacedesc interfaces[4];
} usb_configurationdesc;

typedef struct _usb_devdesc {
    uint8_t bNumConfigurations;
    usb_configurationdesc configurations[4];
} usb_devdesc;

extern "C" {

int32_t USB_Initialize(void);
int32_t USB_OpenDevice(uint32_t device_id, uint16_t vid, uint16_t pid, int32_t* fd);
int32_t USB_GetDescriptors(int32_t fd, usb_devdesc* desc);
int32_t USB_FreeDescriptors(usb_devdesc* desc);
int32_t USB_CloseDevice(int32_t* fd);

}
