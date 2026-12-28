// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/source.hpp"

#include <cstring>
#include <limits>
#include <utility>

namespace riftwii {

const char* to_string(OpenStatus status) {
    switch (status) {
    case OpenStatus::Ok: return "ok";
    case OpenStatus::NotFound: return "not found";
    case OpenStatus::IoError: return "I/O error";
    case OpenStatus::TooLarge: return "too large";
    case OpenStatus::Invalid: return "invalid";
    }
    return "unknown";
}

MemorySource::MemorySource(std::vector<std::uint8_t> data) : data_(std::move(data)) {}

std::uint64_t MemorySource::size() const {
    return static_cast<std::uint64_t>(data_.size());
}

bool MemorySource::read(std::uint64_t offset, std::uint8_t* destination,
                        std::size_t length) const {
    return MemoryView(data_).read(offset, destination, length);
}

bool MemoryView::read(std::uint64_t offset, std::uint8_t* destination,
                      std::size_t length) const {
    if (offset > data_.size() ||
        static_cast<std::uint64_t>(length) > static_cast<std::uint64_t>(data_.size()) - offset) {
        return false;
    }
    if (length > 0) {
        if (destination == nullptr) return false;
        std::memcpy(destination, data_.data() + static_cast<std::size_t>(offset), length);
    }
    return true;
}

std::uint64_t ZeroSource::size() const {
    return std::numeric_limits<std::uint64_t>::max();
}

bool ZeroSource::read(std::uint64_t offset, std::uint8_t* destination,
                      std::size_t length) const {
    if (offset > size() || static_cast<std::uint64_t>(length) > size() - offset) {
        return false;
    }
    if (length > 0) {
        if (destination == nullptr) return false;
        std::memset(destination, 0, length);
    }
    return true;
}

}  // namespace riftwii
