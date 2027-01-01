// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "riftwii/roomlist.hpp"

// The download of the public room list for the GameCube LAN join page
// (rift_menu.cpp), on the network's background thread so the page keeps
// answering. Everything big (the TLS connection's state, the answer and the
// rooms read from it) is one MEM2 block, taken by Open and given back by
// Close. All calls are the menu thread's.
namespace riftwii::wii::rooms {

// False when there is no MEM2 for it.
bool Open();
// Stops a download still running (at once: it is cancellable), then gives
// the memory back.
void Close();

// Asks for the rooms of this game. The download starts from Poll as soon as
// the network's thread is free; nothing is asked again until the next call.
void Request(const std::string& game_id, std::uint8_t revision);

enum class State { Idle, Loading, Ready, Failed };
// Moves the download along and says where it stands.
State Poll();

// The rooms of the last answer, once Poll says Ready. Valid until the next
// Request or Close.
const RoomListing* Listing(std::size_t& count);

}  // namespace riftwii::wii::rooms
