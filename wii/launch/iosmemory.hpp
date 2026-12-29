// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
// SPDX-FileCopyrightText: 2025 Techflash (NPLL) <https://github.com/Wii-Linux/NPLL>
// SPDX-FileCopyrightText: 2022-2023 Palapeli (saoirse) <https://github.com/mkwcat/saoirse>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

// Starting an unchanged copy of an installed IOS from MEM2 (docs/OWN_IOS.md).
// Test builds only: autorun's `iosmemory <ios> [mismatch]`. It reads the IOS
// as ES would load it, hooks the running kernel's next-IOS call, reloads the
// IOS, and logs whether the copy or the installed image started.
namespace riftwii::wii {

// `mismatch_for_test` changes one word of the copy so the stub must refuse it
// and leave the normal reload in place. True only when the copy was put in
// place, or refused under `mismatch_for_test`; any other answer is an error,
// though an IOS usually runs then too.
bool StartIosFromMemory(int ios, bool mismatch_for_test, std::string& error);

}  // namespace riftwii::wii
