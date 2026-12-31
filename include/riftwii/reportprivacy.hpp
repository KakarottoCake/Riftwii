// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

// What a problem report leaves out. Players post reports where anyone can
// read them, so what names a person, a console or a network is taken out of
// the text and enough is kept to follow what happened: the first half of an
// address, a controller's last byte, "(host)" where a PC's name was.
namespace riftwii {

// The host names a text says a player typed: the LAN play host in a choices
// file and in the launch log's lines, and the PC of a network share. They
// also turn up in lines that don't say what they are ("DNS: ... for <name>"),
// so they are gathered from every part of a report before any is changed.
// Added to `names` in lower case, each once.
void collect_private_hosts(const std::string& text, std::vector<std::string>& names);

// `text` without, in this order:
// - the LAN play host of a choices file and of the launch log's lines
//   (gc_lan_target_for_log takes its place);
// - the user of any link ("smb://user@host/"), and the PC's name in an
//   smb://, cifs:// or nfs:// one;
// - each of `names` (collect_private_hosts): one with a dot anywhere, one
//   without only on a line about the network, as it may be a common word;
// - room codes ("K7QM-42QX");
// - the last two numbers of an IPv4 address ("192.168.x.x"; netmasks,
//   0.x and 127.x stay) and all of a MAC or Bluetooth address but its last
//   byte ("xx:xx:xx:xx:xx:5f");
// - a console ID: `console_id` (0: not known) wherever it is written as 8
//   hex digits, and the one older versions logged for a moved channel.
// What the logs already shorten this way stays as it is.
std::string hide_private_text(std::string text, const std::vector<std::string>& names,
                              std::uint32_t console_id = 0);

}  // namespace riftwii
