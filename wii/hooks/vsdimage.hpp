// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

// The virtual SD cards' images (wii/hooks/vsdhook.hpp) as the menu sees them:
// every .raw file in the riftwii folder of the SD card and of the USB
// drive (sd.raw, pm.raw, rex.raw...). While code builds are listed or
// their codes read, one image's own card is a drive of the menu's,
// "vsd:" (read only), so the code builds inside it show and run like the
// ones on the SD card: their keys start with the image's name
// ("pm.raw/codes/RSBE01.gct"), their paths with "vsd:/", and launching
// one serves that image to the game as its SD card.
namespace riftwii::wii {

constexpr const char* kVsdDrive = "vsd:/";

struct VsdImageFile {
    std::string name;      // "pm.raw"
    std::string location;  // "sd:/riftwii/pm.raw" or "usb:/riftwii/pm.raw"
};

// The SD card's images, then the USB drive's (only while the menu's USB
// view is up) but for a name the SD card already has, sorted by name. An
// image split in parts (rex.raw.001, rex.raw.002...: riftwii/vsdparts.hpp)
// is listed once, by its own name (rex.raw).
std::vector<VsdImageFile> ListVsdImages();

// Where the image `name` is, the SD card's first; "" when it is nowhere.
std::string VsdImageLocation(const std::string& name);

// The size and last-written time of each file of `image` (the image
// itself, or its numbered parts in order), as one text for
// riftwii/vsdbuildcache.hpp: whatever rewrites the image changes it. False
// for an image on the USB drive, or when its files cannot be read.
// `files`, when given, gets the files stamped, as VsdMount::files() gives
// them.
bool VsdImageStamp(const VsdImageFile& image, std::string& stamp, std::vector<std::string>* files = nullptr);

// How many reads of a mounted image have failed since RiftWii started. A
// folder whose read failed lists as empty, as a missing one does: a look
// inside an image counts as whole only if this did not change meanwhile.
unsigned VsdFailedReads();

// The image a code build's key is inside: "pm.raw" for
// "pm.raw/codes/RSBE01.gct", "" for a build on the SD card itself.
std::string VsdImageOfKey(const std::string& key);

// Mounts the image `name` as "vsd:" for its lifetime (nested ones of the
// same image share the mount; another image's cannot mount meanwhile).
// ok() is false when there is no such image or its card cannot be read.
// files() are the files it mounted (the image, or its numbered parts): the
// name is looked up again here, so they may not be the ones stamped a
// moment before (the USB drive's image of that name, or the image whole
// where its parts were stamped, or the other way around).
class VsdMount {
public:
    explicit VsdMount(const std::string& name);
    ~VsdMount();
    VsdMount(const VsdMount&) = delete;
    VsdMount& operator=(const VsdMount&) = delete;
    bool ok() const { return ok_; }
    const std::vector<std::string>& files() const { return files_; }

private:
    bool ok_ = false;
    std::vector<std::string> files_;
};

}  // namespace riftwii::wii
