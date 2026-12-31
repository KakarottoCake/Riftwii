# Player numbers

Research for issue #708, 8 December 2026. The intended screen assigns the
four Bluetooth players without changing permanent pairings. GameCube ports,
USB controllers and the Wii U GamePad are outside this assignment.

## What the sources establish

libogc v3.1.0 is commit `c70bdf2fc36bf6c6c12d946ae3ad70d604366d1b`.
Its `GetActiveSlot` matches a reconnecting address against `active[]`;
otherwise connection handling chooses a free channel. Connecting updates the
active address and wakes a background SYSCONF saver. Disconnecting frees the
channel but retains its saved address. `WPAD_Shutdown` closes Bluetooth,
joins that saver, then saves guest information. It does not clear the active
list. `__WPADClearActiveList` is a separate operation. Therefore a changed
order must be written **after shutdown**, never while the saver can restore
its private copy. There is no public channel-move API; disconnecting alone
does not select a new channel. The screen needs a logical assignment while
libogc continues to own its channels.
[Source: wpad.c](https://github.com/devkitPro/libogc/blob/c70bdf2fc36bf6c6c12d946ae3ad70d604366d1b/wiiuse/wpad.c).

The `conf_pads` interface contains ten registered entries, four active
entries, a Balance Board and an unknown entry. Addresses in this structure
use the reverse byte order from `wiimote_t::bdaddr`. `CONF_GetPadDevices`
and `CONF_SetPadDevices` read and replace this structure; `CONF_SaveChanges`
flushes the cached SYSCONF file. These calls do not provide a transactional
NAND write or a channel-move operation.
[conf.h](https://github.com/devkitPro/libogc/blob/c70bdf2fc36bf6c6c12d946ae3ad70d604366d1b/gc/ogc/conf.h),
[conf.c](https://github.com/devkitPro/libogc/blob/c70bdf2fc36bf6c6c12d946ae3ad70d604366d1b/libogc/conf.c),
[bd_addr.h](https://github.com/devkitPro/libogc/blob/c70bdf2fc36bf6c6c12d946ae3ad70d604366d1b/gc/bte/bd_addr.h).

RiftWii's direct Wii boots use `SYS_ResetSystem(SYS_SHUTDOWN)` before
handoff. That mode does not clear the active list: libogc clears it for
power-off modes instead. `WII_LaunchTitle`, used by the system-channel
fallback, launches through ES without clearing that list.
[system.c](https://github.com/devkitPro/libogc/blob/c70bdf2fc36bf6c6c12d946ae3ad70d604366d1b/libogc/system.c),
[wiilaunch.c](https://github.com/devkitPro/libogc/blob/c70bdf2fc36bf6c6c12d946ae3ad70d604366d1b/libogc/wiilaunch.c).

WiiBrew identifies `BT.DINF` as the paired-controller setting. It does not
document a guarantee about player numbers.
[SYSCONF](https://wiibrew.org/wiki//shared2/sys/SYSCONF).

The public community reconstruction of retail WPAD is more specific:
`WPADiRetrieveChannel` compares the connecting address with each active
entry and takes the matching channel if free, falling back to a free
channel. WUD loads the device array through `SCGetBtDeviceInfoArray`.
Thus `active[i]` supplies player i+1's preferred reconnecting address;
it is not an exclusive reservation against other connecting controllers.
This is evidence from one SDK version, not proof for every game.
[WPAD.c](https://github.com/doldecomp/ogws/blob/e5a4d369011062fe243aa63f6c2e2853854c395d/src/revolution/WPAD/WPAD.c),
[WUD.c](https://github.com/doldecomp/ogws/blob/e5a4d369011062fe243aa63f6c2e2853854c395d/src/revolution/WUD/WUD.c).

Dolphin's emulated Bluetooth constructor replaces `BT.DINF` with its own
addresses and order, saving it for the game to read. A reload can therefore
replace an application's changes. RiftWii must skip this feature's SYSCONF
write in Dolphin. Bluetooth passthrough has different behavior and is not
verified here.
[BTEmu.cpp](https://github.com/dolphin-emu/dolphin/blob/d15875a37476671217867c7f794ce903d1993493/Source/Core/Core/IOS/USB/Bluetooth/BTEmu.cpp).

## Implementation

`playerorder.cpp` builds a replacement active list from registered
addresses. It rejects duplicate addresses, an invalid registered count,
unregistered active or selected controllers, and empty registered entries.
The remaining registered records, names, Balance Board and unknown record
are retained byte for byte. Existing active records move intact. An unchanged
screen does not request a settings write, even if inactive saved controllers
are absent from the screen.

`playerassign.cpp` keeps the requested order in memory. The HOME Menu's
battery button opens four cards; each Assign button waits for release and
then captures a fresh Bluetooth button press. It stops waiting after fifteen
seconds. Closing a changed screen disconnects live controllers omitted from
the order. Permanent pairings are never changed by assignment. Menu inputs,
LEDs and battery numbers continue to use libogc's channels until launch.

The two Wii boot paths in `boot.cpp` and the system-channel launch in
`main.cpp` call the writer after
`release_wii_remotes()`. Mere menu IOS reloads do not save an assignment.
The release helper checks WPAD's current state as well as its old shutdown
flag, so initializing controllers again cannot leave a live saver behind.
Reading or validation failures write nothing. A save failure is logged and
the cached controller record is restored, but libogc cannot guarantee recovery
from a partial physical NAND write or interrupted power. No custom NAND file
writer is used. A game running with a copied NAND may read that copy's own
settings; this feature does not modify copied SYSCONF files.

GameCube Bluetooth seeding remains a follow-up: its runtime is staged by
the separate GameCube plugin, which currently has no assignment field in
its launch interface. `gc_ports_slot_for` can reuse addresses seeded there,
but extending that interface and checking native-controller priority should
be done together. The current screen's help and guide describe Wii games.

## Hardware checks still needed

Check two and four controllers reconnecting in a different order, a vacant
player, a displaced controller, a Wii U Pro Controller, mixed extensions,
and launch retries. Verify both LEDs and the game's actual player inputs.
Check original Wii and vWii, disc and image launches, and saved pairing
bytes before and after. The preference cannot prevent a game's own player
selection or another controller taking a vacant channel. Wii U Pro input
still depends on RiftWii's existing in-game translation support.

No Dolphin run is authorized for this task. No real-Wii result is claimed.
