// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/netshare_client.hpp"

namespace riftwii::wii {

// Starts only when the network worker is free; never scans on the GUI
// thread. The result stays available until the next scan. Call the result
// accessors after NetSharesBusy() becomes false (they join the worker).
bool StartNetShareScan();
bool NetSharesBusy();
const std::vector<netshare::Game>& NetShareGames();
const std::string& NetShareError();
// Menu thread, after both busy flags are false: hands the completed list
// to Home without copying connection settings or retaining two lists.
void TakeNetShareGames(std::vector<netshare::Game>& out, std::string& error);

// The launch side may borrow the same bounded IOS transport independently
// of discovery. Keep it alive longer than the netshare::Client that uses it.
std::unique_ptr<netshare::Transport> NetShareTransport();

}  // namespace riftwii::wii
