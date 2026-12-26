// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

namespace riftwii {

// Adds "key = value" to `section` of an INI text ("[section]" headers,
// "key = value" lines, "#" comments) when that section has no such key
// yet. A key the player already set, to any value, is left alone, and so
// is every other line. Returns true when the text changed.
bool ini_add_default(std::string& text, const std::string& section, const std::string& key,
                     const std::string& value);

// CTGP Revolution's channel (sd:/ctgpr/config.ini, read from its
// [exploit] section): RiftWii starts it under a d2x cIOS, where CTGP's own
// IOS exploit can wait forever for hardware access. Adds
// "disable_ios_exploit = yes" unless the player set that key. Returns true
// when the text changed.
bool ctgp_config_defaults(std::string& text);

// Sets "key = value" in `section` of an INI text: the first such line's
// value is replaced (its indentation, the line break and every other line
// kept), or the line is added as ini_add_default would. `old_value`, when
// given, gets the value that was there ("" when the key was missing).
// Returns true when the text changed.
bool ini_set(std::string& text, const std::string& section, const std::string& key, const std::string& value,
             std::string* old_value = nullptr);

}  // namespace riftwii
