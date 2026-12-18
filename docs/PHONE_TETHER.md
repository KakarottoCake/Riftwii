# Can an Android phone replace the Wii LAN adapter?

**Not by plugging it in. A prototype is doable with caveats.** The Wii
looks for a particular Ethernet adapter. A phone speaks a different USB
language. Changing the name or numbers the Wii sees would not make the
phone understand the adapter's commands.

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

## What to try on the Wii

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

Neither inspected emulator has a ready-made tethered phone. Our Gecko
test fork runs IOS on an emulated Starlet, but
its high-speed USB schedule sends transfers to a simulated storage drive.
Its older controller model is incomplete. A new scripted USB device could
first play the adapter and record IOS requests, then play the phone. That
would test more of the real IOS path than Dolphin, but is separate work.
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

## Recommended order and rough effort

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
