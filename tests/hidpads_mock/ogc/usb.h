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
typedef struct _usb_endpointdesc {
    uint8_t bLength;
    uint8_t bDescriptorType;
    uint8_t bEndpointAddress;
    uint8_t bmAttributes;
    uint16_t wMaxPacketSize;
    uint8_t bInterval;
} usb_endpointdesc;

typedef struct _usb_interfacedesc {
    uint8_t bLength;
    uint8_t bDescriptorType;
    uint8_t bInterfaceNumber;
    uint8_t bAlternateSetting;
    uint8_t bNumEndpoints;
    uint8_t bInterfaceClass;
    uint8_t bInterfaceSubClass;
    uint8_t bInterfaceProtocol;
    uint8_t iInterface;
    usb_endpointdesc endpoints[4];
} usb_interfacedesc;

typedef struct _usb_configurationdesc {
    uint8_t bLength;
    uint8_t bDescriptorType;
    uint16_t wTotalLength;
    uint8_t bNumInterfaces;
    uint8_t bConfigurationValue;
    uint8_t iConfiguration;
    uint8_t bmAttributes;
    uint8_t bMaxPower;
    usb_interfacedesc interfaces[4];
} usb_configurationdesc;

typedef struct _usb_devdesc {
    uint8_t bLength;
    uint8_t bDescriptorType;
    uint16_t bcdUSB;
    uint8_t bDeviceClass;
    uint8_t bDeviceSubClass;
    uint8_t bDeviceProtocol;
    uint8_t bMaxPacketSize0;
    uint16_t idVendor;
    uint16_t idProduct;
    uint16_t bcdDevice;
    uint8_t iManufacturer;
    uint8_t iProduct;
    uint8_t iSerialNumber;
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
