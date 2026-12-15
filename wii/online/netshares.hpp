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

// Menu edits retain the original text; a missing file starts empty.
bool LoadNetShareSettings(std::string& text, std::string& error);
bool SaveNetShareSettings(const std::string& text, std::string& error);

enum class ShareTestFailure { None, Network, Login, Share, AccessDenied, Folder, Protocol, Signing, Random, Other };
struct ShareTestResult {
    std::size_t games = 0;
    ShareTestFailure failure = ShareTestFailure::None;
};
// Uses the same worker as Home, with independent results so a test cannot
// replace a pending Home scan. Read only after NetBackgroundBusy is false.
bool StartNetShareTest(const netshare::Address& address);
ShareTestResult NetShareTestResult();

// The launch side may borrow the same bounded IOS transport independently
// of discovery. Keep it alive longer than the netshare::Client that uses it.
std::unique_ptr<netshare::Transport> NetShareTransport();

}  // namespace riftwii::wii
