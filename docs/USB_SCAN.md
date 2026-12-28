# USB storage scan deadlines

## What the report proves

The private tester report was read in place and was not copied into the tree.
These are the relevant device and timing facts, with no personal information:

Storage starts at 6.668 seconds. The first check begins at 6.672 seconds;
readiness is still failing at 19.305 seconds, when the old ten-second wait
is announced. USB scanning has ended by 90.854 seconds, and the absent-drive
error follows at 91.498 seconds. The later IOS device list includes
`152d:0583` with device identifier `e71e0021`.

The previous session similarly waits from 19.314 to 97.631 seconds. Both
sessions use IOS58 revision 6432. The device list also contains an ASIX network
adapter (`0b95:7720`) and a GameCube adapter (`057e:0337`).

At the starting revision, `5f2092d959cc394967e60ef2f1f480a4325c04bb`,
`wii/storage/usbcatalog.cpp:646` calls `isInserted()` before the wait,
`:655` calls it in the loop condition ten more times, and `:660` calls it
again before setting the absent-drive error. Only the ten one-second sleeps
are counted. Every check can open the device and run storage commands, so
the logged ten seconds never bounded the work. This cause is certain; the
old log does not identify the individual request that stalled.

The installed dependency is libogc **3.1.0-1**. Its
[`usbstorage.c`](https://github.com/devkitPro/libogc/blob/c70bdf2fc36bf6c6c12d946ae3ad70d604366d1b/libogc/usbstorage.c)
uses two-second transfer timers and command retries (`:87`, `:150`, `:286`).
`__usbstorage_IsInserted` (`:821`) opens devices and tries their logical
drives; `USBStorage_MountLUN` (`:592`) runs TEST UNIT READY, REQUEST SENSE
when needed, INQUIRY and capacity reads, with resets. Thus a false answer
means initialization failed, not necessarily absence. The mount routine
also overwrites the readiness result with later command results. RiftWii
previously discarded all these distinctions.

## Why this enclosure fails is still unconfirmed

| Suspect | Evidence |
| --- | --- |
| No bulk-only interface / UASP only | The old wait was reached only after RiftWii's descriptor check found storage protocol `0x50` (`usbcatalog.cpp:345ÃƒÂ¢Ã¢â€šÂ¬Ã¢â‚¬Å“356` at the starting revision). That argues against a UASP-only presentation in this run. The actual interface and endpoints were not logged. |
| Wrong alternate setting | Still possible. libogc selects a bulk-only interface but only changes a nonzero alternate. Its [IOS58 descriptor path](https://github.com/devkitPro/libogc/blob/c70bdf2fc36bf6c6c12d946ae3ad70d604366d1b/libogc/usb.c#L838) exposes one interface and omits other alternates. The report cannot establish which setting was active. No speculative interface switch was added. |
| Slow readiness / sense error / transfer failure | Possible; the long calls are consistent with command failures or timeouts. The old log contains no command, sense or return codes. The library already issues readiness commands, so merely adding another such command is not an evidenced fix. |
| 4096-byte logical sectors | Unknown: no capacity reply was logged. A successful capacity read with sectors at least 512 bytes would pass the library's readiness gate, so 4K sectors alone do not explain this particular absent-drive result. RiftWii's file readers require 512 bytes and now log a detected mismatch explicitly. |
| More than one logical drive | Unknown. The library already loops over the reported count. RiftWii's explicit path likewise treats GetMaxLUN as a count, not a last index. |
| Network or controller adapter mistaken for storage | The network adapter was explicitly excluded in the log and is also excluded by libogc's default storage scan. The GameCube adapter is a HID device. Neither explains the identified storage interface. |
| IOS58 or d2x incompatibility | Not proved by a USB ID. The failing scan runs on IOS58, before d2x takes over. Only hardware testing can establish whether this enclosure also fails under the launch IOS. |

## What changed

`ensure_usb` keeps libogc's standard `__io_usbstorage` reader for a
single drive. Only several drives use RiftWii's explicit picked-handle
reader, as before. Descriptor logging records device IDs and the interfaces
IOS exposes without changing which reader opens the drive. A listed device
remains a listed-but-unreadable device even when its descriptors cannot be
opened. Proven non-storage devices are excluded.
Before descriptor probes on a rescan, the standard reader is shut down.
On IOS58, closing a descriptor probe invokes and removes the live reader's
removal callback for the same device identifier. Starting the reader again
after the probes lets libogc reopen it and register a fresh callback.
An already-open picked handle is not descriptor-probed.

`UsbScanLimit` gives discovery, readiness and their retries a shared
ten-second deadline, including the default reader's `isInserted()` calls.
An empty or non-storage-only device list is retried within that same budget;
a drive appearing later gets only the time remaining. A Wii with no drive
waits the whole budget at every start. Settings > Drives > Games on a USB
drive set to *Don't look* (`usb_games = off`) skips the search, so Home's
scan ends sooner. The GameCube adapter then starts as Home opens instead
of waiting for the scan (the scan waits for its first look instead, so
its start meets none of the card reads). The USB keyboard, mouse and pen
tablet still wait for the scan, which ends sooner.

Settings > Drives > Look for games at start *Off* (`start_scan = off`,
issue #862) keeps the drive for those who use it, but not at the start.
Home shows `homelist.txt`'s library, and the scan thread reads only the SD
card's packs (`DriveLook::SavedList` in
`wii/menu/homescan.hpp`). The drive is opened, with the same ten-second
deadline, when a game's page or a Settings page needs it
(`DriveLook::OpenUsb`): it is mounted and its packs are read, but its game
folders are not. The picked game is then opened on its own
(`check_image_game`). The GameCube adapter and USB controllers start
as Home opens, as with *Don't look*. A drive with the menu's music is opened
at the start (`DriveLook::SavedListAndUsb`). A drive that could not be read is
looked for again at the next start, so one bad start does not lose its games.
A full look that was asked for (Look for games again, another game folder, a
drive turned on) is noted in `homelist-due.txt` until it ends, so leaving
RiftWii or starting a game before then makes the next start look.

With the setting on, a start that has the whole library in `homelist.txt`
only checks it (`DriveScanRequest::stoppable`). When the last look found no
drive and the player opens something, the search for one ends early too
(`SetUsbSearchStop`), and the check that goes on later searches again. A
drive that was there last time is still waited for and mounted, as its
packs may belong to the game, but its folders are not listed. The check
that goes on keeps the drive open instead of mounting it again
(`scan_usb_games`' `keep_open`).

Picked-reader buffer
and storage initialization failures stop immediately with their setup error,
instead of being retried and relabeled as a drive failure.
It ends as soon as the drive is ready: mounting its partitions is not
bounded by it, since a big drive's mount can take seconds on its own (a
326-game WBFS hard drive spent 7 s in libfat's attempt) and a spinning-up
disk must not leave it less time than before. After readiness, mounting, game
listing, WADs, emulator folders and USB packs have no overall deadline;
ordinary reads retain libogc's per-request behavior. The two thirty-second
listing limits and their timeout cleanup have been removed, so a legitimate
large or slow library keeps its results. The existing Play cancellation
still lets Home defer listing when the player starts an SD game.

The player still sees the device IDs and the translated unreadable-drive,
unsupported-interface or unsupported-sector-size message. In particular,
"listed but could not be read within 10 s" remains a read failure, never
an absent-drive result. The generic enclosure message is selected only for
`NotReady`; a readable drive's formatting, partition and WBFS errors keep
their original explanation. Several listed drives retain the interface
message when every drive is known to lack a bulk-only interface. A candidate
whose capacity reply proves incompatible sectors records the sector-size
reason; a readable medium with a formatting problem takes precedence over
an incompatible second drive. Unknown descriptors do not prove that a
storage interface is unsupported. For a single drive, the interface diagnosis
comes from descriptors; sector size comes from the default driver's mounted state.
Selected endpoints, logical-drive counts and the direct MountLUN/capacity
return codes are logged only on the several-drive picked path. They are
not available from libogc's private single-drive handle. Failed storage
statuses, command transfer failures and sense replies still go through the
request adapter on either path while `ensure_usb` is active.
Successful mounts clear the unreadable-device identifiers in `ensure_usb`
itself, including font mounts and DVD/WBFS mounts. Failed attempts retain them.

The linker routes the storage library's USB transfer calls through
`usbscanlimit.cpp` on the mounting thread, under the USB lock. Until the drive is ready,
RiftWii waits on its own asynchronous request with at most two seconds per
transfer and the remaining overall budget. Replies use permanent private
MEM2 memory, never the caller's stack or storage handle. If IOS answers late,
that memory remains reserved. A fixed pool has four transfer objects and
four 16 KiB buffers (64 KiB of MEM2 total). Until the old scan's deadline,
retries for that handle return a timeout without using another slot. Another
device can use a free slot immediately. A later scan can reserve
a different slot even if the old request never answers. Moving past a stuck
slot is logged once; its completion object and buffer stay untouched until
IOS replies. An eventual reply makes that slot reusable. With all four
slots stuck, the adapter logs the shortage once and refuses new requests;
the scan reports that it must wait for replies or the console must restart.
It never allocates more buffers or frees memory IOS may still write.
If the initial MEM2 allocation fails, no pool is constructed; the next outer
readiness scope retries the allocation. Allocation failure has its own
out-of-memory diagnosis. Request-pool exhaustion has a translated recovery
message and is recorded only in the scan that actually refused a request;
a later scan with no transfers cannot inherit that diagnosis.

Ordinary reads and writes no longer test whether any old scan request is
pending. Failed scans close their storage handles, so an old request must
not block a replacement drive's normal I/O. The pending check is used only
within readiness and checked for the selected handle: a candidate that still has an unanswered probe cannot be
handed to the ordinary reader as ready. A new readiness scope has no pending
request until it submits one, so a previous handle's request cannot replace
the new drive's interface diagnosis. Nested scopes share that state.

Completed requests, including IOS errors, answer the library inline. Its following timer is
suppressed exactly once, avoiding a timer aimed at a closed handle. Failed
submissions and unanswered requests return directly, without a callback.
Delivering completed errors lets libogc perform its usual endpoint cleanup.
Control results retain IOS's count including the eight-byte setup packet,
but only the payload bytes are copied to the caller. Bulk results keep their
separate size check. Command/LUN logging is invalidated when the handle changes
and at a new scan; errors before a command header say those values are unknown,
including errors at the deadline.
Storage control requests
and retry sleeps use the same deadline. Other threads and ordinary reads
outside `ensure_usb` retain the library behavior. The readiness scope holds
the recursive storage lock, so another thread cannot replace its deadline.
IOS58's cached device list, descriptor and resume operations still depend on IOS itself returning;
the deadline bounds device transfers, not a hung IOS kernel or scheduler.
V5 endpoint recovery also retains libogc's synchronous `USB_ClearHalt`:
it issues IOS `CANCELENDPOINT` for three queues, which a `CLEAR_FEATURE`
control request cannot replace. The wrapper checks the deadline before and
after recovery and refuses further work if it expired, but cannot interrupt
those IOS calls. Thus a stalled synchronous recovery can overrun ten seconds.
V0 recovery still uses the bounded `CLEAR_FEATURE` path. This is a deliberate
compatibility limit, rather than a new implementation of IOS endpoint recovery.
Network pack downloads retain their separate network timeouts. This adapter
does not interrupt parsing or a network request.

The reviewer's outermost-scope cleanup is preserved: an inline-answer
marker that libogc never used is cleared when that scope ends, so it cannot
suppress an unrelated alarm in a later readiness attempt.

The host suites exercise both the request engine and the actual Wii adapter:
shared deadlines, late replies, rescans without an old reply, copied buffers,
short/error replies, nested limits, timer suppression and other-thread
pass-through. They fill all four slots, check bounded allocation and one-time
abandonment/exhaustion logs, then recover a slot through a late reply. The
message-choice tests cover formatting errors, multiple unsupported interfaces,
unknown interfaces and incompatible sector sizes. They also check that a
simulated 45-second listing preserves
Home's results, and that USB requests, sleeps and alarms on the same thread
pass through after readiness ends. A regression test covers the unused
inline-answer marker across two readiness scopes. There is no configured
formatter or linter; surrounding style is matched by hand and
`tools/ci_rules.py` checks the project rules.
The third review adds control results of nine bytes for a one-byte payload
and eight bytes for no payload, oversized bulk replies, completed-error cleanup,
queue rejection, allocation failure followed by retry, per-handle pending
checks, scan-local exhaustion, unknown command logs, and both recovery paths.

The controller snapshots remain in `mem1tail.c`. After narrowing the fix,
both builds were attempted with `g_pad_catalog` and `g_pad_kept` restored to
`.bss`: the release DOL fit with 47,712 bytes to spare, but the test link
failed. Its `.bss` ended at `0x80ffffa0`, 4,000 bytes beyond the fixed
`0x80fff000` ceiling (6,048 bytes beyond the build's required 2 KiB margin).
The failed attempt is in `review-test-without-pad-move.log`. The move is
therefore retained, including launch-time initialization and end alignment.
No address limit or stack size was relaxed. The 16 MiB line remains inside
Home's scan stack, well before these snapshots, and the existing memory and
startup-stash checks still apply. Real hardware must confirm this layout.

## Validation

The host build and all 251 tests pass, including the request adapter and
Home's long-listing behavior. Both `make -f Makefile.wii -j8` and
`make -f Makefile.wii TEST=1 -j8` pass their memory, startup-stash, plugin
and packed-DOL checks. With the controller snapshots in the retained layout,
the release build has 56,576 bytes before the pinned buffers' ceiling; the
test build has 4,864 bytes. Project rules pass, and the translation check
passes all 2,047 entries in six languages. Only the two expected vendor
warnings appear (pugixml and libwiigui).

Local logs and copies of both packed DOLs are in the ignored
`build-host/usb-scan-checks/` folder, with `round3-` filenames. The final
build leaves `riftwii.dol` as the release DOL. The checked packed copies are
`round3-release-riftwii.dol` and `round3-test-riftwii.dol`. The final release
build log is `round3-release-final.log`; the final host build and test logs
are `round3-host-final-build.log` and `round3-host-final-tests.log`.

No Dolphin run was started: it cannot validate a real USB enclosure or d2x.
A Wii U with this enclosure must confirm the elapsed times, request/sense
results, readable games, unplug/rescan behavior, and the subsequent d2x
launch. Test another enclosure and a known-working drive alongside it to
check selection. Until those results exist, this change fixes the timeout
and diagnosis; it does not claim that the JMS583 now reads successfully.

## A drive opened again after a failed read

A failed read makes the menu look for the drive once more, because IOS
reports a USB network adapter starting as the drive's removal. libogc then
opens whichever drive is plugged in. `MountedUsbDrive`
(`src/fs/usbdrive.cpp`) remembers the mounted drive's sector size and a hash
of its sector 0, and compares both before anything else is read or written.
The same drive goes on as before. Another drive is refused for reads and
writes until the next scan, which `session.log` says once. The check runs
too when libfat mounts a partition of the drive, since that can open a drive
as well. It costs one 4 KiB buffer in MEM2, kept for the session.

A drive that was unplugged and plugged back in needs more than that. libogc
finds it again by its vendor and product ids and says it is there, but keeps
using the connection from before the unplug, on which every read fails
(`__usbstorage_IsInserted`). So when the driver says the drive is back and
its sector 0 still can't be read, the drive is closed completely and opened
again, at most once for each failed read, and then compared as above. A
failed read whose sector 0 can still be read (a bad sector) does not close
anything. Opening it again has the scan's limits: at most ten seconds, and
two for one transfer. As in a scan, they bound the transfers, not an IOS call
that never returns (the device list, V5 endpoint recovery). It is one try, not a wait for a drive that is still
starting up, and a drive that still owes an answer is closed again. The
reads that compare the drive keep libogc's own limits, as after a scan. When
no drive could be opened, the next read tries again the same way. A drive
RiftWii picked among several goes the same way: its open connection is tried
first, then it is closed and looked for by its own ids and sector 0. Once the
driver was let go of for a launch, nothing opens the drive again.

What is kept about the drive (folder listings, libfat's view of it) is not
read again after this, and its files may have been changed on a computer in
the meantime. A write placed by the old list could land in another file. So a
drive that was closed and opened again is only read from until the next scan.
Until then the menu can't save to it, a GameCube game whose memory card file is
on it does not start (it would save by the old list; this is checked again after
the menu's last read of the drive), and a launch that has to
write to the drive first (an emulated NAND folder on it, a channel disc's
header) can't do that part either. A file on `usb:/` opened for writing through
the libfat mount from before the unplug is a known limit: libfat keeps the
write that was refused and tries it again before some of its later reads, so
those can fail until the next scan. Later mounts are read-only from the start.

libogc also asks a drive for its sector size again after a minute without
reads, inside its own read and write calls. `usbscanlimit.cpp` sees every
command on its way out. One that asks for a different number of bytes than
the mounted sector size makes of it is not sent, so a drive that changes its
answer fails its reads instead of getting past the end of a buffer.
