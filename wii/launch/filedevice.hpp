// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <functional>

namespace riftwii::wii {

enum class FileDeviceOffReason {
    None,
    NoRuntime,
    PackExecutable,
    CodeBuild,
    CardOpen,
    CardRoot,
    GameIpc,
    GameIpcFunctions,
    GameHook,
    TestSwitch,
};

// False cancels the launch before the game takes over.
using FileDeviceConfirmation = std::function<bool(FileDeviceOffReason)>;

}  // namespace riftwii::wii
