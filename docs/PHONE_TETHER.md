# Can an Android phone replace the Wii LAN adapter?

**Not yet. RiftWii can test a USB phone connection without installing
anything. It cannot use that connection for downloads or games.** The
test is built into both DOLs and off by default. It asks the phone for an
address and tries a name lookup through the phone. It does not change Wii
Internet settings, install an IOS or write to the running IOS.

## Try the built-in test on a Wii

1. Start with the usual SD files and the normal IOS58 menu. With RiftWii
   closed, add `phone_probe = on` to `sd:/riftwii/settings.txt` on its own
   line. Remove the line or set it to `off` to disable the test.
2. Leave drives and hubs disconnected. Use a data cable, unlock the phone,
   turn on USB tethering and wait for it to reconnect. The phone may use
   mobile data. Choose **Test network** in RiftWii's settings.
3. Check the `Phone:` lines in `sd:/riftwii/session.log` before restarting.
   Look for the interface type, an assigned address (only its first two
   numbers are shown), then a DNS answer for `example.com`. Check the
   connected-device list on the phone too. The menu's normal test runs
   **after** this and still reports the Wii connection, not the phone.
   A successful menu test on Wi-Fi is not evidence of tethering.
4. Test again with tethering off, unplug during a test, then reconnect,
   wait and repeat **Test network**. Check that the menu responds and a
   new address is confirmed. If a previous transfer is still outstanding,
   unplug to let IOS finish it and retry. If it never finishes, restart
   RiftWii. Record phone model, Android version, port and `Phone:` lines.
   Test both ports, then check normal drive and controller use separately.

## What the no-install path does

The [PowerPC probe](../wii/online/phoneprobe.cpp) uses IOS58's ordinary
USB service (`/dev/usb/ven` through libogc). It runs only on request,
not during startup, background retries, a game launch or an IOS reload.
It leaves normal network selection alone. Neither Wii nor GameCube netplay,
game sockets, RiftWFC nor the Wii Menu use this path. There is no TCP
connection or general socket provider here. Downloads would need a TCP
stack and integration with the menu's socket and TLS code. Games use
separate socket paths that would still need their own solution.

Why not change IOS at startup? The existing NAND helper changes one known
word after checking protection, the instruction and the readback. That
doesn't establish a place to run a driver, a verified entry into the wired
service, or a way to stop its users and synchronize ARM caches. None was
identified for even IOS58 revision 6176, let alone every reload target.
The earlier Gecko success below put the translator **in the emulator**,
not in IOS. Installing a d2x module is outside this no-install design.

The [phone code](../runtime/phonenet/phonenet.c) looks for one adjacent
control/data pair in configuration 1, not a brand. It checks up to 1,024
descriptor bytes, the CDC union when present, interrupt IN and both bulk
endpoints. RNDIS uses data alternate 0; NCM and ECM require alternate 1,
a MAC string (English language ID) and an Ethernet segment of at least
1,514 bytes. NCM supports only the block layout described below. The probe
uses a single IOS handle for the pair. Phones that require separate handles,
other configurations or other layouts are unverified. ECM is tested only
with synthetic frames, not every USB packet-boundary case.

The probe sends DHCP Discover and Request, matches the offer and confirmation
to the transaction and device, then sends one IPv4 DNS question to the
advertised resolver through the phone's Ethernet address. It can answer ARP
requests for the assigned address. This assumes a direct two-device link.
It does not renew the address or keep the link running. It attempts RNDIS
halt or switches CDC data back to idle on normal exit. It scans at most
eight entries, waits up to 900 ms per submitted transfer and shares a
five-second budget across transfers. These are not deadlines on IOS's
own synchronous initialization, listing, open or close calls. A late
completion owns a single fixed staging buffer until it returns. There is
no forced cancellation or automatic reconnection. Physical unplug and
handoff timing still need hardware tests.

### Direct Gecko test (no translator in the emulator)

A small standalone DOL reloaded IOS58 revision 6176 and called the same
`ProbePhone` as the menu, with Gecko's `--usb-phone` and read-only NAND.
Both traces said `translated=false`. Both found interfaces 0 and 1 and
logged `Phone: the phone assigned 10.0.x.x for this test only.` RNDIS
exchanged two 386-byte packets each way; NCM exchanged two 370-byte
packets each way. The next exchange was 115 bytes each way on RNDIS and
99 on NCM. Both logged `Phone: no usable DNS answer arrived through the
phone.` Traffic alone is not a successful lookup. This was not a full
menu launch, a real phone, an IOS patch or a demonstration of Internet
access. Gecko has no ECM phone model in this setup.

## Earlier research and lab plans

The best chance of helping games as well as RiftWii is to translate inside
IOS, the system software running on the Wii's second processor. The hard
part is getting the Wii's wired network driver to talk to the translator.
There is no ready-made switch for that in d2x, the modified IOS used for
game images. A change to slot 249 would help only while that copy of IOS
runs. It would **not** give every game, the usual menu or the Wii System
Menu a new connection.

**First try the test build with the phone, not a new IOS.** Follow step 1
below. Then check a real adapter on the same Wii before building a phone
driver. If the aim is simply smoother play, a supported adapter connected
by Ethernet to the router or a Wi-Fi bridge avoids changing IOS altogether.
The phone might share mobile data instead of Wi-Fi, and may put another
router between players. A Wi-Fi 7 label alone says nothing about pauses.

### Additional hardware comparisons

1. **See what the phone offers.** Start from SD with the normal IOS58 menu,
   `Games on a USB drive` enabled, no drive or hub, and a data cable.
   Run the home screen's USB scan with tethering off, then enable USB
   tethering, wait for the phone to reconnect and rescan. Keep the phone
   unlocked. Repeat on the other port if needed. A report of no drive is
   expected. Save `sd:/riftwii/session.log` before restarting. Send just
   the `USB: device` lines for each run, the port, phone model and Android
   version. No serial numbers, account details or full console dump needed.
   If nothing appears, check the cable and tethering on a computer first.
2. **Establish a wired baseline.** Use a known working `0b95:7720` adapter,
   a wired Wii connection profile and no usable Wii wireless connection.
   Record whether the router sees a lease and a local server receives
   traffic under IOS58, then under the installed d2x 249 **base 56**. Record
   the d2x revision, actual running IOS and port each time. Start with no
   USB drive. A Wii Settings connection test alone does not test slot 249.
3. **Only after a separate lab prototype exists:** repeat with the phone.
   Check the upstream by turning mobile data off with phone Wi-Fi on.
   Verify a lease from the phone, local packet exchange, name lookup and
   an outbound connection. Check incoming peer traffic separately. Toggle
   tethering, lock the screen, unplug during a read and reconnect. Require
   a bounded failure and recovery, not a frozen menu or stale connection.
4. **Test each handoff.** Try the menu, a disc that keeps 249, one that
   reloads stock IOS, an SD image, then a USB image with the drive attached.
   Check Wii and GameCube netplay and a game's own RiftWFC login and match
   separately. Check drive reads, saves and controllers too. Stop on disc
   errors, power drops or hangs. Compare equal-length sessions against the
   same peer on Wii Wi-Fi, real Ethernet and phone: lost packets, worst and
   95th-percentile round trips, stalls and disconnects, not download speed.

The [test-only addition](../wii/storage/usbcatalog.cpp) prints the device
class, subclass, protocol and configuration count beside the existing
interface lines. It makes no new USB calls. The scan checks at most eight
entries per pass and may repeat lines. It skips descriptor reads for legacy
zero IDs. A missing line does **not** rule out a phone on base 56, nor does
an IOS58 listing prove that transfers work. No hardware run is claimed here.

## Technical findings

### 1. What the wired driver expects

WiiBrew records both `/dev/usb/oh0/0b95/7720` and
`/dev/usb/ehc/0b95/7720` in connection with IOS's Ethernet driver. That is
ASIX vendor `0b95`, product `7720`, AX88772. This is a documented target,
not proof of an exhaustive allowlist or that every IOS uses both paths.
Do not infer support for other ASIX product IDs from a PC driver.

The following is the **chip's protocol**, not a capture of Nintendo's
startup sequence. A representative descriptor has interrupt IN `81` for
status, bulk IN `82` for receive and bulk OUT `03` for transmit (hex, from
the host's perspective). Verify against the reference unit at both speeds.

| Exchange | What the stand-in would have to do |
| --- | --- |
| Standard control on endpoint zero | Supply matching device, configuration, interface and endpoint descriptors and track configuration changes. |
| Vendor control, device recipient (`c0` read, `40` write) | Handle reset `20`, PHY selection `22`, GPIO `1f`, PHY ID `19`, software/hardware management `06/0a`, register read/write `07/08`. The PHY is the part that reports cable and link state. |
| Address and receive setup | Support MAC address read/write `13/14`, receive control `0f/10`, multicast mask `16`, medium status/mode `1a/1b` and packet spacing `12` as observed. Return consistent register values and link events, not unconditional success. |
| Bulk data | In normal framed mode a little-endian 16-bit byte length and its one's complement precede an Ethernet frame. Check the low 11 length bits against the complement on receive. Walk aggregated frames on even boundaries; retain partial headers and bodies. Handle the zero-length `00 00 ff ff` terminator on exact USB packet boundaries where required. |

Strip that wrapper before sending to the phone and rebuild it on return.
Use the phone's host-side Ethernet address consistently so replies reach
IOS. Report link down on disconnect. Capture the actual request values,
status bytes, framing mode, short transfers and reset timing before fixing
the supported subset. A USB trace shows bus traffic, not IOS's internal open
calls or which device IDs it rejected.

Sources: WiiBrew [OH0](https://wiibrew.org/wiki//dev/usb/oh0) and
[EHC](https://wiibrew.org/wiki//dev/usb/ehc), [ASIX chip and datasheet](https://www.asix.com.tw/en/product/USBEthernet/High-Speed_USB_Ethernet/AX88772),
[published descriptor dump](https://kinneko.hatenadiary.org/entry/20130717/p44),
Linux v6.12 [request definitions](https://github.com/torvalds/linux/blob/v6.12/drivers/net/usb/asix.h)
and [wire behavior](https://github.com/torvalds/linux/blob/v6.12/drivers/net/usb/asix_common.c).
Protocol facts only; do not port Linux code or its structure.

### 2. What the phone offers

Android's tethering configuration distinguishes RNDIS and NCM. Start with
RNDIS only if the actual phone offers it. ECM is another possible device
implementation, not a third guaranteed Android setting. Switching modes can
replace the whole USB device. Identify the new function by its interfaces,
not the phone brand, device class or old product ID. Read the association
or CDC Union descriptor to pair control and data; ignore unrelated functions.

| Interface clues (hex) | Minimum host work |
| --- | --- |
| RNDIS, often `e0/01/03` or `02/02/ff`, with data class `0a` | Send `SEND_ENCAPSULATED_COMMAND` on the control interface, wait for interrupt IN response-available, fetch `GET_ENCAPSULATED_RESPONSE`. Match completion IDs, handle unsolicited status. `INITIALIZE` negotiates transfer limits; `QUERY` current address, frame size and link; `SET` `OID_GEN_CURRENT_PACKET_FILTER` for directed, broadcast and needed multicast traffic. Service keepalives and reset or halt on teardown. |
| CDC-ECM `02/06/00` plus `0a` | Read the Ethernet descriptor, MAC string and segment limit. Select the data alternate setting with bulk IN/OUT, set the Ethernet packet filter if supported and handle link notifications. One raw Ethernet frame per transfer; use a short or zero-length packet to mark the end when needed. |
| CDC-NCM `02/0d/00` plus `0a` | Read `GET_NTB_PARAMETERS`, agree on block format, input size, alignment and optional checksum mode, activate the data alternate setting and filter. Parse the transfer header (NTH), then pointer tables (NDP) containing offsets and lengths of individual Ethernet frames. Start with one frame per outgoing block; accept multiple on receive. |

RNDIS bulk traffic uses `REMOTE_NDIS_PACKET_MSG`, not raw Ethernet.
For a plain 44-byte header, `DataOffset` is 36 measured from byte 8.
Respect `MessageLength`, `DataLength`, alignment and multiple messages.
Decode little-endian fields explicitly. Cap transfer sizes, message counts
and outstanding requests; reject overflow, truncated ranges and cyclic NCM
tables. Use finite timeouts and cancel both directions on re-enumeration.
With the stand-in, IOS still handles address assignment (DHCP), ARP, IP and
sockets. Do not run a second DHCP client on the same link.

Sources: [Android tethering configuration](https://android.googlesource.com/platform/packages/modules/Connectivity/+/refs/heads/main/Tethering/src/com/android/networkstack/tethering/TetheringConfiguration.java),
Microsoft [control channel](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/control-channel-characteristics),
[messages](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/remote-ndis-messaging)
and [packet layout](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/remote-ndis-packet-msg),
USB-IF [CDC 1.2 including ECM](https://www.usb.org/document-library/class-definitions-communication-devices-12)
and [NCM 1.0 package](https://www.usb.org/sites/default/files/NCM10_012011.zip).

### 3. Where translation could live

Starlet is the ARM processor running IOS. In the public d2x tree at
`33ad1ee`, devkitARM builds linked ARM ELF modules with a startup file and
linker script; `stripios` prepares the output. The installer map associates
modules with specific IOS bases. Base 56 v5661 maps MLOAD, FAT, EHCI, DIPP,
ES and FFSP; base 58 v6175 uses USBS instead of EHCI. USBS itself opens
`/dev/usb/ven`. MLOAD has commands to load and run ELF images and threads.
That is a possible lab entry point, not a way to intercept existing traffic
automatically.

**The key mismatch:** the base-56 EHCI module registers `/dev/usb2`, not
either Ethernet path above. Adding a fake entry there alone cannot satisfy
a driver opening `oh0` by name. Even on newer IOS, the USB manager hands
other modules host handles for direct transfers. A list entry without a
working handle, insertion/removal events and transfer completions is not a
device. Registering a new service does not redirect an existing client.

First trace which service the Ethernet driver actually uses on this base,
including insertion waits before open. If controllable, put a narrow proxy
at that boundary: leave unrelated devices alone, answer adapter operations
locally and queue Ethernet frames to a separate phone worker. Never block
the USB service waiting for a request that needs that same service. If the
boundary is inside Nintendo's host or Ethernet module, finding and changing
the dispatch, permissions or startup order would require reverse engineering
Nintendo IOS for each revision. No public d2x hook found here solves that.
Stop there unless a separate clean-room investigation is approved. RiftWii
does not ship modified IOS, Nintendo code, keys or console files.

| RiftWii path | Which IOS must have the change? |
| --- | --- |
| Menu | Normally IOS58, optionally the selected d2x slot. A 249-only change misses the normal menu. |
| Wii disc | Normally the title's requested IOS. A selected menu cIOS can be kept. Resident SD use, code builds and controllers can also keep the running IOS; IOS57 titles, keyboard needs and `sd_launch_ios` affect the decision. A reported IOS number in game memory need not be the running one. |
| Wii SD/USB image | Keeps the selected launch cIOS. An explicit slot wins; automatic selection can prefer a matching base before 249/250/251 and other fallbacks. Do not assume 249. |
| GameCube | The USB image path can reload d2x for drive reads; do not assume an SD launch makes that switch. Check the IOS where the network handle opens. Both resident Wii and GameCube workers use `/dev/net/ip/top`. |

An IOS reload discards a temporary module and open handles. Re-establish
the link before opening sockets under the destination IOS. A working wired
path should also serve a game's own sockets there, including RiftWFC; it
cannot fix peer reachability through the phone's address translation.

Sources: d2x [build](https://github.com/wiidev/d2x-cios/blob/33ad1ee/source/ehci-module/Makefile),
[installer map](https://github.com/wiidev/d2x-cios/blob/33ad1ee/data/ciosmaps.xml),
[MLOAD](https://github.com/wiidev/d2x-cios/blob/33ad1ee/source/mload-module/main.c),
[EHCI name](https://github.com/wiidev/d2x-cios/blob/33ad1ee/source/ehci-module/module.h),
[USBS](https://github.com/wiidev/d2x-cios/blob/33ad1ee/source/usb-module/usb2.c),
WiiBrew [USB manager](https://wiibrew.org/wiki//dev/usb/usb).
RiftWii: [architecture](ARCHITECTURE.md), [hardware notes](USB_HARDWARE_TEST.md),
[menu](../wii/launch/menuios.cpp), [launch options](../wii/launch/launchrun.cpp),
[disc rules](../wii/launch/boot.cpp), [slot selection](../wii/storage/usbcatalog.cpp),
[GameCube launch](../wii/launch/gclaunch.cpp), [GameCube sockets](../wii/launch/gcplugin.cpp)
and [Wii sockets](../runtime/resident/rt_hook.c).

### 4. PowerPC fallback: possible access, not a system connection

On IOS58, libogc routes class `03` to HID (human input devices) and other
nonzero class requests to VEN; zero combines both. `ff` is **not** a
vendor-only filter here. Even a storage scan can return non-storage entries.
This is a rule for choosing lists, not proof IOS exposes every class.
Look for `e0`, `02` and `0a` separately. IOS v5 presents interfaces as
separate entries; libogc's normal descriptor read omits other alternate
settings. Verify both halves can be resumed, paired and used for control,
interrupt and bulk transfers, including alternate selection. Do not claim
success from seeing one interface.

Without VEN, libogc falls back to the older `/dev/usb/oh0` class query,
not d2x's `/dev/usb2`. Base 56's v4 HID is no general phone transport.
The inspected d2x EHCI list returns enumerated IDs without filtering by
class. Its loop supports control and bulk but has no matching interrupt
transfer case; insertion/removal hooks do not reply there. Its port-release
routine gives up ports 1 and 2, empty ports and USB 1.1 connections. A
high-speed phone on port 0 could compete with the game drive; test the other
port via OH0, not as a presumed second high-speed path. Check the installed
build before relying on any of this. Do not open extra USB services during
launch: [boot.cpp](../wii/launch/boot.cpp) records subsequent disc failures
on base 56 after such probes.

Even with working transfers, the PowerPC would need a phone driver and its
own network stack or a cooperating relay. RiftWii would have to replace its
menu and in-game socket paths, including memory and timing work in both
runtimes. This would not connect games' own online play. Use it as a lab
test, not the proposed replacement.

Sources: [libogc USB implementation](https://github.com/devkitPro/libogc/blob/master/libogc/usb.c),
WiiBrew [VEN](https://wiibrew.org/wiki//dev/usb/ven) and [OH0](https://wiibrew.org/wiki//dev/usb/oh0),
d2x [request loop](https://github.com/wiidev/d2x-cios/blob/33ad1ee/source/ehci-module/loop.c),
[initialization](https://github.com/wiidev/d2x-cios/blob/33ad1ee/source/ehci-module/tinyehci.c)
and [ports and listing](https://github.com/wiidev/d2x-cios/blob/33ad1ee/source/ehci-module/tinyehci/ehci.c).

### 5. What can be tested without a Wii?

Neither stock emulator had a ready-made tethered phone. Our Gecko
test fork runs IOS on an emulated Starlet. Its high-speed USB controller
originally supported a simulated drive. The `usb-lan` experiment below
first added an Ethernet adapter, then the two phone models in phase 2. Its older USB controller
model is still incomplete.
Source: Gecko's `crates/gecko/src/hollywood/starlet/`, see
`lle/modules/ehci/{schedule,drive,storage}.rs`, `lle/modules/usb.rs` and
`hle/usb.rs`.

Dolphin has selected emulated accessories and can pass through a real USB
device with libusb and an allowlist. That could exercise a PowerPC parser
if the host releases the phone and its new ID is allowed. Dolphin substitutes
its own IOS services; it cannot validate the d2x module. Host tests can
replay captured frames, malformed lengths, disconnects and timeouts.
Only hardware settles port ownership, power while charging, interface access,
reload timing, simultaneous disk traffic and actual netplay jitter.

Sources: Dolphin [scanner](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/Core/IOS/USB/USBScanner.cpp),
[VEN](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/Core/IOS/USB/USB_VEN/VEN.cpp),
[emulated devices](https://github.com/dolphin-emu/dolphin/tree/master/Source/Core/Core/IOS/USB/Emulated)
and [RiftWii hardware limits](USB_HARDWARE_TEST.md).

## Live patching instead of a cIOS module

**Don't rely on a live patch for the phone driver yet.** Changing one
decision in running code is not the same as safely starting and stopping a
second driver. A live change could cover the normal IOS58 menu without an
install. For a first phone prototype, use a module with its own memory and
worker on one known d2x base, if it can reach the wired driver. Neither
route automatically connects every game. No IOS change was made here.

### What survives a launch

With hardware access available, [the NAND helper](../wii/launch/nandpermissions.cpp)
waits for MEM2 protection to turn off, looks for the shape of the check
and verifies the original word again before changing it. The fast search
uses the cached view, discarding stale IOS lines without writing them back.
The change goes through the uncached view in one aligned word so adjacent
bytes survive. It reads back the result and restores protection. A checked
record keeps the old and new values. The last user closes the change; a
different IOS or an unexpected instruction is not permission to restore
old code over it. The cached match is tied to slot, revision and contents.

[The channel helper](../channel/common/keepaccess.c) instead recognizes a
short sequence in the current title service and changes its decision for
the next launch, preserving neighboring bytes and restoring protection.
It does **not** copy code into the next IOS or keep USB handles alive.
[RiftWii's reload helper](../wii/launch/ios_reload.cpp) closes NAND changes
and clears the saved match before a real reload, even a forced reload of
the same slot. `AlreadyRunning` is not a reload. After any actual restart,
check the running version, revision and access again; never reuse addresses,
queues, pending transfers or saved words from the old instance.

| Transition | Consequence for a temporary driver |
| --- | --- |
| [Menu startup and return](../wii/launch/menuios.cpp) | Start after the final choice of 58 or a configured/session slot, before networking. A fresh restart, switching slots or returning to 58 needs a new instance. Check the actual result after retries. |
| [Launch selection](../wii/launch/launchrun.cpp) | Non-disc launches and discs on the menu cIOS or an already selected launch cIOS normally keep it. Getting to the image's slot may itself reload IOS. Reconnect there, not just in the menu. |
| [Wii disc handoff](../wii/launch/boot.cpp) | Otherwise `boot_after_unmount` asks for the disc's IOS. A real change loses the driver; already running or an allowed missing-IOS fallback keeps the old instance. A reported version in game memory is not evidence of a reload. |
| Exceptions in `boot.cpp` | Resident SD normally keeps the working driver; `sd_launch_ios=game`, automatic IOS57 selection and keyboard requirements can favor the game's IOS. Code builds on 58/cIOS and a supported active GameCube adapter can independently keep IOS unless the keyboard rule applies. RVZ and virtual SD also preserve it. |
| GameCube, channels and later reloads | GameCube keeps the menu IOS for SD or the launch d2x for USB. Copied-NAND channel retries can switch slots or force a reload. An app or game that successfully reloads after handoff loses the change with nobody left to reapply it. A blocked reload is different. |

Even on a kept IOS the menu shuts down networking. A driver would have to
survive closing and reopening the connection without relying on the loader's
heap or on its threads still running. Shut down outstanding work before an
intentional reload. If the wired service has already decided no adapter is
present by the time RiftWii gets control, a late change also needs a tested
way to request a fresh scan.

### Why writing bytes isn't enough

- **Ownership.** Blank space in IOS's part of MEM2 could be a future stack,
  heap allocation or transfer buffer. An IOS heap allocation has an owner
  and lifetime but is not necessarily usable for instructions. A reservation
  on the game side must survive the loader's departure, game memory clears
  and other resident code. None proves a usable Starlet mapping. No safe
  unused region has been established.
- **Execution.** A branch from a running function would execute in that
  thread's context, not create a new service. ARM versus Thumb state,
  instruction boundaries, return behavior, register preservation and other
  threads already executing there all matter. The ARM memory manager maps
  virtual addresses and checks domains and page access under the current
  privilege level. PowerPC access to physical memory does not grant those
  rights. Don't assume a modern per-page execute-disable bit on ARMv5.
- **Visibility.** The ARM926 has separate instruction and data caches. An
  uncached PowerPC readback proves only what reached memory. A dirty ARM
  data line can overwrite it; instructions already fetched can still run.
  A miss or later eviction may expose a change, with no guaranteed delay.
  Reliable publication and rollback require coordinated Starlet-side cache
  maintenance and instruction-stream synchronization while users are stopped.
  Gecko's `arm/cp15.rs` tracks translations and special cache operations,
  not a hardware timing guarantee. A successful emulator run cannot settle this.
- **Waiting.** IOS processes use resource managers, message queues and
  system calls. A USB request must be allowed from that process. Waiting in
  the very thread needed to dispatch its completion can hang all USB traffic.
  Use an independent worker with a bounded stack, buffers, asynchronous
  completions, timeouts and cancellation. Drain it before freeing anything.

Sources: [Starlet](https://wiibrew.org/wiki/Hardware/Starlet), Arm's
[ARM926EJ-S manual, chapters 3–4](https://developer.arm.com/documentation/ddi0198/latest/),
[IOS processes and resource managers](https://wiibrew.org/wiki/IOS) and
[thread, queue and asynchronous calls](https://wiibrew.org/wiki/IOS/Syscalls).

### Which boundary to investigate

At USB level the replacement must cover discovery and insertion waits,
open, configuration, control, interrupt and both bulk directions, including
close, cancellation and unplug. Faking a product ID alone misses all the
work after enumeration. At Ethernet level it could instead supply send,
receive, address and link changes, but only if the network service starts
without its usual USB device. Preserve ownership of queued frames and the
driver's completion order. Neither boundary is identified by a bus capture.

For each slot **and base revision**, compare a wired boot with an unwired
one. Establish which service owns each operation, when it starts, whether
it passes a direct host handle and which thread completes it. A shape match
would need independent checks of the surrounding behavior and exactly one
match on every supported build. Refuse unknown or ambiguous builds. Keep
only clean-room descriptions and synthetic tests, never IOS excerpts,
dumps or fixed addresses from one console.

### What Gecko showed

**IOS58 revision 6176 talks to `0b95:7720` over high-speed USB when a
wired profile is selected.** With Wi-Fi selected it still enumerated the
device, assigned address 1, selected configuration 1, reread descriptors
and suspended port 0. No ASIX requests followed. The baseline got an
address, but the network service reported status 5 (Wi-Fi up). That was
not a wired lease.

Gecko `usb-lan`, based on `03f651f89b90`, adds `--usb-lan <new-trace-file>`
to tinyapp. It is off by default and shares port 0 with `--usb-drive`, so
choose one. Use `--wii --dol <probe> --starlet-lle --nand-read-only` with
the usual private console paths and a fresh `--sdcard` folder. Do not infer
IOS from direct boot: `crates/gecko/src/wii.rs` initializes the reported
version to 56. The small local test program explicitly reloaded 58 and
recorded the result, revision and network status on SD. This was not a
RiftWii game launch.

The network settings service (`/dev/net/ncd/manage`) initially returned
`-6` on open. After startup, setting a temporary configuration returned
transport success but service status `-3`, even with the wireless lock.
Reading it back still showed Wi-Fi. Instead the test wrote a **synthetic**
7,004-byte `/shared2/sys/net/02/config.dat` through the emulated filesystem
before reloading 58. Version 8, interface 2, timeout 30, first profile flags
`a7` (wired, automatic address and DNS, tested, selected), other profiles
empty. Readback confirmed wired selection. This tests that combination,
not which individual flags are essential or whether a connection test passed.

`--nand-read-only` opens the image without write access and keeps changed
pages in memory (`lle.rs`, `lle/nand.rs`). They survive the IOS reload but
not process exit. No private image was copied or changed. For persistence,
a separate private writable copy kept outside the repositories and away from the original console files
could be passed as `--nand` without that flag; never do this to the original.

The wired run resumed the port and reread device and configuration
descriptors. The successful run had **113 setup requests**: 13 standard
(five device descriptors, three short and three full configuration reads,
set address and set configuration) and 100 vendor requests. In the table,
`c0` reads and `40` writes. Values are hex. IOS ran the first five rows
twice, then the last two once each. No request stalled.

| Requests in order | What IOS asked for |
| --- | --- |
| `c0 0b` × 22, `c0 19`, `40 22` | Two bytes per EEPROM word `0000` through `0015`, PHY ID, then select `0001`. |
| `40 20` × 5, `40 10` | Reset values `0040 0000 0028 0008 0028`, then receive off `0000`. |
| `40 06`, `c0 09`, `c0 07` × 2, `40 08` × 2 | Software management, status, PHY `0010` registers 2 and 0; write `05e1` to 4 and `3300` to 0. |
| `c0 1c`, `40 1d`, `40 1b`, `40 12`, `40 14` | Read monitor, set `0002`, medium `0336`, spacing `0c15` index `000e`, write six address bytes. |
| `c0 07` × 3, `40 0a`, `c0 09`, `40 10` | Read PHY registers 0, 1, 4; hardware management, status, receive `0398`. |
| `c0 0f`, `40 16` | Read receive mode, write eight multicast-filter bytes. |
| `c0 13` × 2, `c0 0f`, `40 16` | After three interrupt reports, read the six-byte address twice, read receive mode and write the multicast filter again. |

One eight-byte status reply with the link bit set did not get as far as
bulk traffic. The working model makes `a1 01 01 00 00 00 00 00` available
every 128 ms of emulated time (interrupt interval 11). Both the prefix and
repetition changed, so this does not establish which was necessary. Excerpts
from the trace file:

```text
setup c0 0b value=0015 index=0000 length=2 ok
setup c0 19 value=0000 index=0000 length=2 ok
setup 40 22 value=0001 index=0000 length=0 ok
...
setup 40 10 value=0398 index=0000 length=0 ok
...
interrupt IN link up 8 bytes
...
bulk OUT 346 bytes frames=Some(1) pending=0
bulk IN 346/16384 bytes
bulk IN waiting
bulk OUT 346 bytes frames=Some(1) pending=0
bulk IN 346/16384 bytes
bulk IN waiting
bulk OUT 46 bytes frames=Some(1) pending=0
```

The probe's own log on the SD card independently confirmed the result:

```text
bytes written 7004
reload 0
IOS 58
revision 6176
NCD get 0
get result 0
wired selected 1
starting DHCP 1
if_config 0
address assigned 1
link query 0
link 3
```

**Link 3 means wired.** The address request succeeded and the trace shows
both transmit and receive. The first two exchanges are consistent with
DHCP; lengths alone would not prove it. This is not a ping, a game login,
a real adapter capture or a demonstration of phone tethering. A later
61-byte transmission exposed an assumption that every odd frame has a
padding byte. The model now aligns consecutive frames but accepts an odd
final frame at the end of a short transfer. The repeat with
the final Gecko build showed `bulk OUT 61 bytes frames=Some(1) pending=0`,
then a 64-byte reply, with the same 113 control requests and wired status.
All 17 Gecko library tests passed. Synthetic tests cover
split headers and bodies, malformed lengths, register writes, reset, link
reports and two ARP requests in one transfer.

The adapter reuses Gecko's Wi-Fi DHCP, ARP and host socket forwarding in
`lle/modules/sdio/wifi/network.rs`. `ehci/lan.rs` handles the USB wrapper;
`ehci/schedule.rs` handles interrupt queue heads and leaves empty reads
pending. Only bus requests, lengths and summaries are needed, not packet
contents. The older controller in `lle/modules/usb.rs` was not involved.
The trace proves a client used the chip; it cannot name an internal IOS
open path. See [NCD calls](https://wiibrew.org/wiki//dev/net/ncd/manage),
[profile and status fields](https://github.com/dolphin-emu/dolphin/blob/8d2ad1a662472955497e5bb79d7b9ec6999e1f0d/Source/Core/Core/IOS/Network/NCD/WiiNetConfig.h)
and the protocol sources in section 1, including the
[status layout](https://github.com/torvalds/linux/blob/v6.12/drivers/net/usb/asix.h).
The adapter is a behavioral model,
not a full EEPROM, electrical link or phone simulation.

### Revised order

1. Repeat the wired capture on hardware, then on the intended d2x base.
   Compare a real lease and local exchange, unplug and reconnect, not just
   a descriptor or link notification. Collect the phone scans in parallel.
2. Identify the actual service boundary and test a reversible link change
   with a separate worker. Stop if the worker cannot own the buffers or
   receive completions without blocking the USB service.
3. Implement one observed phone protocol and replay the captured adapter
   transactions on one base. Require two-way traffic, bounded disconnects
   and concurrent disk reads before the launch matrix.
4. Reconsider stock IOS58 only with an owned mapping, safe synchronization
   on real hardware and a tested shutdown/reload path. Otherwise keep the
   experiment limited to the module's base.

## Phase 2: a pretend phone and the translator

**In Gecko, the Wii's real IOS58 went online through a pretend Android
phone, both kinds, with nothing but the translator in between.** It thought
it was talking to the Nintendo LAN adapter the whole time.

### The pretend phone

Gecko's `usb-lan` branch gained `--usb-phone <rndis|ncm> <trace>`: a phone
with USB tethering on, either the RNDIS kind most Android phones offer or
the CDC-NCM kind newer phones use, with made-up vendor and product numbers.
Behind it sits the same small network (address, ARP, forwarding to the PC)
as the pretend adapter. Plugged in on its own, IOS58 reads its descriptors
and then leaves it alone, as expected: IOS only drives the AX88772.

### The translator

`runtime/phonenet/` is the translator, in freestanding C with no heap and
no library calls, so the same file can later go into an IOS module. To the
Wii it answers like an AX88772: the 113 setup requests from phase 1, its
register, EEPROM and PHY replies, link reports and the chip's frame
framing. Underneath it speaks RNDIS (initialise, query, packet filter,
keepalive, message framing) or NCM (NTH16/NDP16 blocks) to the phone. The
USB side is one callback, so host tests, Gecko and a future IOS module all
drive the same code. The caller owns its memory (`phone_size()` bytes).

- Original phase-2 size, built for the Starlet (`arm-none-eabi-gcc -Os -mthumb`): **3,607
  bytes of code, no data**.
- `tests/phonenet_tests.cpp` replays the 113 requests and round-trips
  frames both ways for both phone kinds, including frames split across
  transfers, several in one transfer, bad lengths, link changes and a
  phone that answers late or not at all.

### What Gecko showed

With `--usb-phone-via-translator <rndis|ncm>` the Wii sees an AX88772
whose every request is handled by the C translator, which talks to the
pretend phone. The phase-1 probe (wired profile, IOS58 revision 6176,
read-only NAND), for each kind of phone:

| | RNDIS phone | NCM phone |
| --- | --- | --- |
| Setup requests IOS sent | 113 | 113 |
| Wired, address assigned | yes, link 3 | yes, link 3 |
| TCP connection to the PC | connected | connected |
| Test message there and back | 4 bytes each way, "pong" | 4 bytes each way, "pong" |

This is Gecko, not a Wii: a real phone's quirks (Android's RNDIS host
checks, power, reconnects) and real-hardware timing are still untested.

### Original proposal (superseded by the no-install test above)

1. Capture a real phone of each kind (descriptor dumps, phase 0's scan)
   and check the pretend phones against them.
2. Put the translator in an IOS module on one d2x base and test it on a
   Wii with a real phone: address, a ping, then a netplay game.
3. Live patching (above) only after that works.

## Original rough effort estimates

Estimates for one developer, one Wii revision and one phone, not a release
schedule. Work on the first two checks before committing to a driver.

1. **1–2 days:** collect the two scans and wired baselines. Confirm the
   phone shares the intended network and a peer can reach it.
2. **3–10 days with tracing equipment:** capture a real adapter and identify
   the IOS service boundary. Prove a simulated link change reaches the wired
   driver without disturbing storage. **Stop if no safe interception point
   exists.** New emulator hardware or IOS reverse engineering is not included.
3. **1–3 weeks:** implement one observed phone protocol in isolation and
   prove two-way Ethernet traffic with bounded buffers and disconnect tests.
4. **2–4 weeks:** join the two sides on one base, demonstrate DHCP and normal
   IOS sockets, then test reloads and drive contention. Use a recoverable lab
   setup, not an overwrite of the working slot.
5. **Several more weeks:** run the handoff and latency matrix, then decide
   whether other bases, phones or protocols justify separate support. A
   working slot-249 demo is not evidence of console-wide compatibility.
