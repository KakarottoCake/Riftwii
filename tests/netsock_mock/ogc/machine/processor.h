// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// libogc's interrupt switches, as netsock.cpp's SendLock makes its mutex:
// the host tests have no interrupts, so they only keep the cookie.
#define _CPU_ISR_Disable(cookie) ((cookie) = 0)
#define _CPU_ISR_Restore(cookie) ((void)(cookie))
