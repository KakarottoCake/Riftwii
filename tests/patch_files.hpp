// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "riftwii/apply.hpp"

namespace riftwii {

// Bound file positions to what fseek can represent on Windows.
constexpr std::uint64_t kMaxFileBytes = 256ULL * 1024ULL * 1024ULL;

class FileByteSource final : public ByteSource {
public:
    static OpenStatus open(const std::string& path, std::unique_ptr<FileByteSource>& out,
                           std::string& error);
    std::uint64_t size() const override;
    bool read(std::uint64_t offset, std::uint8_t* destination,
              std::size_t length) const override;

private:
    FileByteSource(std::string path, std::uint64_t size);
    std::string path_;
    std::uint64_t size_;
};

// Maps absolute disc/sd paths onto two host (or sd:/) directory prefixes by
// plain string concatenation. Resolved planner paths never contain "..",
// so joining cannot escape the roots.
class DirectoryProvider final : public ContentProvider {
public:
    DirectoryProvider(std::string disc_root, std::string sd_root);
    OpenStatus open_disc(const std::string& disc_path, std::unique_ptr<ByteSource>& out,
                         std::string& error) override;
    OpenStatus open_external(const std::string& sd_path, std::unique_ptr<ByteSource>& out,
                             std::string& error) override;
    OpenStatus list_external(const std::string& sd_dir, std::vector<ExternalEntry>& out, std::string& error) override;

private:
    static std::string join(const std::string& root, const std::string& abs_path);
    std::string disc_root_;
    std::string sd_root_;
};

}  // namespace riftwii
