# GameCube Broadband Adapter: LAN and online play on Wii

How RiftWii lets GameCube games that used the Broadband Adapter (BBA)
play over the Wii's Wi-Fi. LAN play between Wiis is built, at home and over
the internet with a room code. Online play through revival servers is
planned. The roadmap below gives the state of each stage.

## Plain overview

The adapter traffic described here is separate from [controller-sync
netplay](NETPLAY.md#what-the-room-protects). In a netplay room, each
guest has a separate key with the host. The memory card and setup are
encrypted, as are inputs and checkpoints. The game replaces the fixed
`RWBA` word with a send number and adds a 16-byte tag. It drops bad or
old packets before reading input. This does not encrypt LAN adapter
frames or hide packet sizes and timing.

A few GameCube games could plug into an Ethernet network through a small
adapter snapped into the bottom of the console (Serial Port 1, or SP1).
On the Wii, there is no GameCube Broadband Adapter port or hardware, but
the Wii does have Wi-Fi, and RiftWii already hooks a GameCube game's
Expansion Interface (EXI) calls to pretend a virtual memory card is
plugged into Slot A (`runtime/gc/gc_card.c`).

The idea is the same here: when a game talks to the adapter's EXI slot,
RiftWii answers as a Broadband Adapter in memory. Frames the game asks
the adapter to send are handed to the Wii's Wi-Fi through IOS sockets,
and frames coming back from Wi-Fi are placed into the adapter's receive
ring and announced with the adapter's interrupt.

For **LAN play** between Wiis (Mario Kart: Double Dash!!, Kirby Air
Ride, 1080° Avalanche), each Wii sends and receives whole
Ethernet frames wrapped in UDP packets on the local network. For
**online play** (Phantasy Star Online on revival servers), a small
built-in router later turns the game's IP packets into normal Wii TCP
and UDP sockets, because real Wi-Fi routers will not forward arbitrary
raw Ethernet frames onto the internet.

## Which games and where the adapter sits

- **Broadband Adapter (DOL-015):** Mario Kart: Double Dash!! (LAN),
  Kirby Air Ride (LAN), 1080° Avalanche (LAN), and Phantasy Star Online
  (Episode I & II, Episode I & II Plus, Episode III on revival servers).
- **Modem Adapter (DOL-012):** Phantasy Star Online also supported the
  dial-up Modem Adapter, while the LAN racing and action games use only the
  Broadband Adapter. Both adapters plug into Serial Port 1.
- **EXI bus address:** Serial Port 1 is **EXI channel 0, device 2**
  (channel 0, device 0 is Slot A's memory card, and channel 0, device 1 is
  the internal real-time clock, SRAM and boot ROM).
- **Adapter EXI ID:** `0x04020200`, returned by `EXIGetID(0, 2, &id)` or
  by selecting `(0, 2)`, writing `0x00 0x00`, and reading 4 bytes.

## How the adapter works

The GameCube Broadband Adapter is an EXI-to-MAC bridge wired to a
Macronix-style Ethernet controller ("MX") with 4 KiB of internal packet
memory (`0x000..0xFFF`, 16 pages of 256 bytes).

### Command framing after `EXISelect(0, 2, freq)`

The first byte written after selecting `(0, 2)` chooses which side of
the bridge the transfer talks to:

- **EXI bridge registers (2-byte header, bit 7 = `0`):**
  - Byte 0: bit 6 (`0x40`) = `1` for write, `0` for read, and bits 5..0 =
    6-bit bridge register number (`0x00..0x0F`).
  - Byte 1: `0x00`.
  - Data bytes follow immediately in big-endian order (for example,
    `0x00 0x00` then 4 read bytes returns `0x04020200`).
- **MX registers and packet memory (4-byte header, bit 7 = `1`):**
  - Byte 0: `0x80` for read, `0xC0` for write (bit 6 = write).
  - Bytes 1..2: 16-bit big-endian address inside the 4 KiB space
    (`0x0000..0x0FFF`).
  - Byte 3: `0x00`.
  - Data bytes follow immediately (by `EXIImm` or `EXIDma`). Multi-byte
    registers and descriptors inside MX memory are **little-endian**.

### Bridge registers (`0x00..0x0F`)

- `0x00` (`EXI_ID`): 4-byte device ID (`0x04020200`).
- `0x01` (`REVISION_ID`): 1-byte hardware revision (`0x00`).
- `0x02` (`INTERRUPT_MASK`): 1-byte mask for bridge interrupts (`0x00`
  masks all, and drivers write `0xF8` to enable bits 7..3).
- `0x03` (`INTERRUPT`): 1-byte status, write-1-to-clear. Bit 7 (`0x80`)
  is set whenever the MX chip has an unmasked interrupt pending.
- `0x04` (`DEVICE_ID`, 2 bytes, default `0xD107`), `0x05` (`ACSTART`,
  1 byte, default `0x4E`), `0x08..0x0B` (challenge/response), `0x0F`
  (bridge reset read during initialization).

### MX registers (`0x00..0xFF`, page 0)

- `0x00` (`NCRA`): control A. Bit 0 (`0x01`) software reset (resets TX/RX
  state and defaults while preserving the MAC address and link status),
  bit 1 (`0x02`) start TX from packet buffer, bit 2 (`0x04`) start TX
  from the direct FIFO (`WRTXFIFOD`), bit 3 (`0x08`) receiver enable
  (`SR`).
- `0x01` (`NCRB`): receive filter and interrupt threshold (`0x01`
  promiscuous `PR`, `0x02` capture effect `CA`, `0x04` pass all
  multicast `PM`, `0x08` pass bad frame `PB`, `0x10` accept broadcast
  `AB`, `0xC0` RX interrupt count). Defaults to `0x01` after reset.
- `0x04` (`LTPS`) & `0x05` (`LRPS`): last TX and RX status bytes.
- `0x08` (`IMR`) & `0x09` (`IR`): MAC interrupt mask and status
  (write-1-to-clear). Key bits: `0x02` RX (`INT_R`), `0x04` TX
  (`INT_T`), `0x08` RX error, `0x10` TX error, `0x80` RX buffer full
  (`INT_RBF`).
- `0x0A..0x1B`: 12-bit little-endian page pointers:
  - `0x0A` (`BP`): receive ring start page (typically `0x01`).
  - `0x0C` (`TLBP`), `0x0E` (`TWP`), `0x12` (`TRP`): TX pointers.
  - `0x14` (`RXINTT`): 16-bit RX interrupt hold-off timer.
  - `0x16` (`RWP`): receive write page pointer (advanced by adapter).
  - `0x18` (`RRP`): receive read page pointer (advanced by driver).
  - `0x1A` (`RHBP`): receive ring high boundary page (typically `0x0F`,
    or `0x10` in libogc's `gcif.c`).
- `0x20..0x25` (`NAFR_PAR0..5`): 6-byte unicast MAC address.
- `0x26..0x2D` (`NAFR_MAR0..7`): 64-bit multicast hash filter (indexed
  by the top 6 bits of the IEEE 802.3 CRC-32 over the 6-byte
  destination MAC).
- `0x30` (`NWAYC`) & `0x31` (`NWAYS`): PHY auto-negotiation config
  (`0x84`) and link status (`0x1E` = 100BASE-T full duplex link up, and bits
  `0x01` / `0x02` indicate 10/100 link up).
- `0x32` (`GCA`): GMAC configuration A.
- `0x3D` (`MISC1`): misc control (`0x3C` on reset). `0x50` (`MISC2`):
  bit 7 (`0x80`) `AUTORCVR`.
- `0x3E..0x3F` (`TXFIFOCNT`, read-only) & `0x48` (`WRTXFIFOD`): direct
  TX FIFO byte count and FIFO write port. Writes to `0x48` append to
  the 1518-byte TX FIFO without incrementing the transfer address,
  and setting `NCRA_ST1` sends the accumulated frame, clears `ST1` and
  `TXFIFOCNT`, and sets `INT_T`.

### Receive buffer and ring wrap

Page `0x00` (`0x000..0x0FF`) holds the MX registers, and pages `0x01..0x0F`
(`0x100..0xFFF`, 3840 bytes) hold the receive ring. A driver writes `BP`,
`RHBP`, `RWP`, and `RRP` (note `gcif.c` writes `RHBP = 0x10`, so
clamping `RHBP` to `0x0F` keeps every write inside the 4 KiB buffer).

Each received frame begins at page `RWP` with a 4-byte little-endian
descriptor:
- bits `0..11`: next packet page pointer (the new `RWP`)
- bits `12..23`: total byte count (`4 + frame_len`)
- bits `24..31`: RX status (`0x20` set when multicast/broadcast).

The `frame_len` bytes follow immediately at `(RWP << 8) + 4`, wrapping
page-by-page from `RHBP` back to `BP` at each 256-byte page boundary.
`RWP` advances by `ceil((4 + frame_len) / 256)` pages. `RWP == RRP`
means the ring is empty, so a new frame is accepted only if at least one
sentinel page remains free (`pages_needed < free_pages`). Otherwise the
frame is dropped and counted, existing unread frames stay untouched, and
`INT_RBF` is set. Sequential reads from the packet buffer also wrap at
`RHBP` back to `BP` so a driver can read a wrapped frame in one DMA
transfer.

### Interrupt line

When `(BBA_IR & BBA_IMR) != 0`, the MAC chip asserts bit `0x80` in EXI
bridge register `0x03`. When `(exi_int & exi_int_mask) != 0`, the adapter
raises its EXI interrupt.

On GameCube and Wii hardware, EXI channel 0, device 2 does **not** use
channel 0's EXI interrupt (which belongs to Slot A's memory card). Its
interrupt line is routed to **EXI channel 2**: drivers register their
interrupt callback with `EXISetExiCallback(2, handler)` (as seen in
libogc's `gcif.c`, which registers `EXI_CHANNEL_2` while talking to
`EXI_CHANNEL_0, EXI_DEVICE_2`). In stage 2, RiftWii's GameCube blob
will trigger channel 2's EXI control-block callback (`ecb[2]`) from an
`OSAlarm`, just as `gc_card.c` triggers `ecb[0]`.

## How RiftWii will carry frames

1. **(a) LAN between Wiis (build first):**
   Whole Ethernet frames carried inside UDP datagrams on the local
   Wi-Fi network (for example, UDP broadcast/multicast or peer list on a
   fixed RiftWii port, with a small magic+length header to ignore stray
   traffic). Because the games speak raw Ethernet + IP + UDP broadcast
   on the LAN (such as Mario Kart: Double Dash!! on UDP port 26512 and
   Kirby Air Ride on UDP port 26502), Wiis on the same Wi-Fi network can
   play together with no TCP/IP stack in the middle. (Dolphin's adapter
   doesn't speak this wrapping, so playing against Dolphin would need its
   own bridge. Not planned.)
2. **(b) Built-in IP router (for online play):**
   A small freestanding IPv4/ARP/DHCP/DNS/TCP/UDP gateway in C (like
   Dolphin's `BuiltInBBAInterface`) that answers the game's ARP and DHCP
   locally and translates its TCP streams and UDP datagrams onto Wii IOS
   `/dev/net/ip/top` sockets. This is what Phantasy Star Online needs to
   reach revival servers over the internet.
3. **(c) XLink Kai (later option):**
   Framing Ethernet packets as `e;e;<frame>` UDP messages with
   `connect;` / `keepalive;` handshakes to an XLink Kai client on the
   LAN (like Dolphin's `XLinkNetworkInterface`).

**Why LAN first:** LAN play covers the three local-multiplayer titles
(`MKDD`, `Kirby Air Ride`, `1080° Avalanche`) with one UDP socket and no
in-game TCP/DHCP state machine. It lets us verify EXI hooks, channel-2
interrupts, and `/dev/net/ip/top` behaviour inside real games on Wii
hardware before adding a TCP/UDP gateway behind the exact same
`gc_bba_receive_frame` / `gc_bba_take_sent_frame` interface.

## Where each piece runs and memory budget

- **Device model (`struct gc_bba`):** Platform-free C in `runtime/gc/`,
  compiled into the GameCube blob's MEM2 body ([docs/GCMEM2.md](GCMEM2.md)).
  Size is roughly **7.3 KiB** (4 KiB packet memory, two 1518-byte TX
  buffers, registers, and counters). Zero bytes in MEM1 beyond the
  existing EXI hook veneers already in the 2.7 KiB front.
- **Network transport (in-game IOS sockets):** Runs in the GameCube
  blob's cooperative I/O worker (`gc_io_*` in `runtime/gc/gc_rt.c`),
  calling IOS `/dev/net/ip/top` (`SO_POLL`, `SO_SENDTO`, `SO_RECVFROM`
  with nonblocking flag `4` and `EAGAIN = -6`, matching the pattern
  already used for Wii RVZ network shares in `runtime/rtnet.c` and
  `runtime/resident/rt_hook.c`). Needs roughly **8–12 KiB** in MEM2 for
  32-byte-aligned IPC request/vector structs and TX/RX UDP staging
  buffers.

### What must be measured on a real Wii

1. **IOS `/dev/net/ip/top` survival across GameCube `OSInit()`:** Verify
   on real Wii and vWii hardware that the Wii Wi-Fi stack in IOS stays
   active and answers `/dev/net/ip/top` IPC requests after a GameCube
   game rewrites BATs 0..3 and resets PPC/EXI/PI state.
2. **IPC and Wi-Fi latency:** Measure round-trip time and jitter when
   interleaving UDP sends/receives with disc reads and controller
   polling on the shared PPC-to-IOS doorbell (`gc_ipc_send`).
3. **EXI interrupt timing and `ecb[2]` layout:** Confirm retail games'
   channel-2 EXI callback slot in `ecb` (`0x40` stride, `0x38` on 2001
   SDK) and check whether games have strict expectations on TX/RX
   interrupt delay.
4. **Frame pacing:** Confirm 60 fps audio streaming and disc reads stay
   glitch-free while pumping LAN frames.

## Roadmap after stage 1

- **Stage 2: EXI wiring and loopback probe (built):**
  - Enabled in test builds (`make -f Makefile.wii TEST=1`) by creating the
    empty test switch `sd:/riftwii/gc/test/bba`.
  - When the memory card's EXI hooks are in place, the loader places
    `struct gc_bba` in MEM2 (`gc_rt_cold.bba`), records the SDK's EXI
    control-block stride (`0x40`, or `0x38` for the 2001 SDK), and sets
    the adapter MAC to `00:09:BF:52:57:01`.
  - Inside the game, `gc_on_exi` (`runtime/gc/gc_card.c`) routes EXI
    channel 0, device 2 (`EXISelect`, `EXILock`, `EXIGetID`, and
    `EXIImm`/`EXIDma`/`EXISync`/`EXIDeselect`/`EXIUnlock` while selected
    or locked) to `gc_bba`, while `EXIProbe`/`EXIProbeEx`/`EXIAttach`
    stay with Slot A.
  - Adapter interrupts schedule `gc_rt_cold.bba_alarm`, which invokes the
    game's channel-2 EXI callback (`ecb + 2 * bba_block_bytes`) as
    `callback(2, os_context)` and re-arms while an unmasked interrupt
    remains pending.
  - What the game sees: `EXIGetID(0, 2)` returns `0x04020200`, adapter
    initialization succeeds and link status reports 100BASE-T full duplex
    up. Checked in Dolphin with Mario Kart: Double Dash!! (GM4E01): with
    the switch on, its title menu adds LAN MODE (absent with the switch
    off), the game sets the adapter's interrupt mask and receive pages,
    and races still play. Gecko shows Double Dash as a green screen with
    or without the adapter, so it can't check this game.
  - Not done yet: no menu setting, and no network transport. Frames the
    game transmits are taken, counted in `gc_rt_cold.bba_tx_dropped`, and
    dropped, and nothing arrives on the receive ring.
- **Stage 3: Wii-to-Wii LAN over UDP (built, test switch):**
  - Still enabled only in test builds (`make -f Makefile.wii TEST=1`) via
    `sd:/riftwii/gc/test/bba` (no menu setting yet).
  - After `NetStopForLaunch`, the loader brings Wi-Fi back up, opens a
    nonblocking UDP socket bound on any address to RiftWii's unassigned
    LAN port `53780` (above 49152), computes
    the subnet broadcast address from the Wii's IP and netmask (falling
    back to `255.255.255.255` with a log line if the netmask cannot be
    read), opens an in-game `/dev/net/ip/top` handle, and makes the
    adapter MAC from `00:09:BF` and 3 random bytes, new at each launch, as
    every console in the room sees it. It doesn't ask for `SO_BROADCAST`: a real Wii has no
    such option and refuses it (Dolphin accepts it), and its UDP sockets
    reach broadcast addresses anyway. If any network step fails, the loader logs one plain
    line and falls back to stage 2's drop-only mode so the game still
    boots.
  - Each UDP datagram carries an 8-byte header (`RWBA`, version `1`,
    reserved `0`, big-endian 16-bit Ethernet frame length `14..1518`)
    followed immediately by the whole Ethernet frame (`runtime/gc/gc_bbanet.c`,
    host-tested in `tests/gcbbanet_tests.cpp`).
  - An 8-entry peer table in MEM2 (`struct gc_bbanet_state`) learns each
    sender MAC's source IPv4 address from decoded incoming datagrams
    (oldest-first replacement). Unicast frames go to the learned IP,
    and broadcast, multicast, and unknown destinations go to the subnet
    broadcast address. Incoming datagrams whose source MAC matches this
    Wii's own MAC are dropped so echoed broadcasts do not loop back.
    Datagrams from outside the home network (the Wii's IP and netmask) are
    dropped too, unless the netmask couldn't be read or the switch file
    names a peer; in Join mode only the host's address is listened to
    (`gc_bbanet_source_ok`).
  - Inside the game, `gc_rt.c` pumps `GC_IO_NET` on the cooperative I/O
    worker only when no disc read, stream, or memory-card job is active,
    using MEM2 DMA buffers (`tx_buf`, `rx_buf`), wrapping finished frames
    from `gc_bba_take_sent_frame` with `SENDTO` and polling `RECVFROM`
    about every 1.5 ms (`poll_alarm`) and right after a send. Counters
    (`tx_frames`, `tx_dropped`, `rx_frames`, `rx_refused`, `last_error`)
    record live status in `struct gc_bbanet_state`.
  - Use `tools/gcnet_peer.py` on a PC on the same network to inspect
    frames and optionally answer ARP (`--echo-arp`).
  - Checked in Dolphin (one console, whose IOS sockets are the PC's) with
    Mario Kart: Double Dash!! (GM4E01). LAN MODE is picked with **Start**,
    not A, and asks "Begin LAN setup. OK?". The game asks for an address
    by DHCP, which nobody answers here (the request travels wrapped, so a
    home router never sees it), then takes its own link-local address
    (169.254.x.x), as GameCubes do on a plain switch, and shows "Looking
    for Nintendo GameCube systems..." with its countdown. 23 frames went
    out (DHCP, then SSDP announcements) with none dropped and no IOS
    error, and 10 frames sent to the game's port from the PC all reached
    the adapter. Dolphin's own adapter answers DHCP itself, so it reaches
    the same screen sooner. Windows keeps the port to Dolphin's socket, so
    `tools/gcnet_peer.py` can't listen on the same PC as Dolphin.
  - Two consoles on one PC: the switch file may hold test settings, one
    per line, so two Dolphins can play each other. Windows gives a port to
    one socket only, and Dolphin gives every copy the same console ID, so
    the same adapter address (each would drop the other's frames as its
    own echo):

    ```text
    port 53781               listen on this UDP port
    peer 127.0.0.1:53780     send every frame there
    mac 00:09:bf:00:00:0b    this adapter's address
    ```

    An empty file keeps the LAN port, subnet broadcasts and the console
    ID. With A on 53780 sending to 53781 and B the other way round, both
    copies of Double Dash reached "2 Nintendo GameCube systems are
    connected.", and from there one race together: Start on one console
    set the mode for both, both entered, and both raced Baby Park (Versus,
    50cc) with each other's kart on screen and their race clocks within a
    tenth of a second after 30 seconds. This needed one fix in the adapter model: channel 0's EXI
    lock is a single lock, shared with the memory card, and a second
    taker is refused and called back at the unlock, as the SDK's EXILock
    does. Told yes every time, the game's adapter interrupt handler and
    its sending code drove the adapter at once (they collided when one
    console asked for the other's address mid-announcement), the
    interrupt stayed masked, frames piled up unread and the game showed
    "Linking error".
  - Needs testing on real Wiis: Mario Kart: Double Dash!!, Kirby Air Ride
    and 1080° Avalanche LAN between two Wiis, that IOS's network keeps
    working once a GameCube game runs, and that disc reads and streamed
    music don't stutter while frames flow.
- **Stage 4: Menu setting, internet hub, drop recovery, local DHCP (implemented):**
  - **Player setting and launch wiring:** Per-game `LAN play` setting
    (`Off`, `This network`, `Host over the internet`, `Join over the
    internet`) in `GameSettings` (`gc_lan`, `gc_lan_host`,
    `include/riftwii/launch.hpp`, `src/patching/launch.cpp`) and the game
    options page (`wii/menu/rift_menu.cpp`). "Join" accepts an IPv4 address
    or host name with an optional `:port`, validated and parsed by
    `src/net/gclan.cpp` (host-tested in `tests/gclan_tests.cpp`) and
    resolved before launch in `wii/launch/gcplugin.cpp` using
    `ResolveServer` / `net_gethostbyname` (never inside the game).
    A name whose answer is no console's address (`0.0.0.0`, loopback,
    multicast, broadcast) stops the start with the message for a name that
    couldn't be found.
    "Join" also takes a room code (Stage 5). "Host" shows a pre-launch
    room screen with a room code from the meeting server and how many
    friends are ready, and the port `53780` forwarding instructions with this
    Wii's home IP are the fallback, shown when there is no room or a friend
    can't connect directly. The launch asks the router to open the port
    (`wii/online/portmap.cpp`), except when the room brought every friend in
    and was still open at Start, on a server that answers
    (`MeetHostNeedsPort`). RiftWii can't close it from inside the game, so it
    notes it in `sd:/riftwii/open-ports.txt` and closes it at its next start
    (`CloseLeftOpenPorts`); otherwise the router does after 8 hours. Asking for a room means the meeting server sees
    the host's public address (RiftWii itself still never looks it up). Both
    Wi-Fi and USB Ethernet go through the same IOS `/dev/net/ip/top`
    driver. In `TEST=1` builds, `sd:/riftwii/gc/test/bba` still
    overrides the setting (`port`, `peer`, `mac`), but release builds ignore
    that file.
  - **Internet play with port forwarding (hub):** Host binds UDP port
    `53780`, and Joiners bind UDP port `0` and send everything to the host.
    Uses byte 5 of the RWBA header as packet kind: `0` = Ethernet frame,
    `1` = 16-byte Hello payload (`game_id[6]`, `disc_rev`, `flags`,
    `mac[6]`, 2 reserved bytes). Joiners send a Hello roughly once per
    second (and immediately upon reconnect), and the host replies with its own
    Hello, refuses mismatched game IDs/revisions (`hello_refused`), expires
    silent joiners after 10 seconds, accepts frames only from
    `(mac, ip, port)` entries that said Hello, delivers host-bound/broadcast frames
    locally, and forwards incoming frames to up to 7 joiners (all except
    sender for broadcast/multicast/unknown, or owning peer for unicast).
    A seat stays with the address that took it: the same MAC from another
    address or port is refused until the seat has been silent for 10
    seconds. One IPv4 address holds at most 4 of the 7 seats, and one
    `(ip, port)` never two.
    **Check (kind `5`, 24 bytes):** a Joiner's Hello says with flags bit 0
    that it answers a Check. The host answers such a Hello from an unknown
    `(mac, ip, port)` with a Check: an 8-byte proof, the Joiner's MAC (6) and
    2 reserved bytes, and keeps nothing. The Joiner sends its Hello again
    with the proof after the 16 bytes (a 24-byte payload), and only then has
    a seat. The proof is a keyed hash (HalfSipHash-2-4) of the address, port
    and MAC with a key made for each launch. This shows that the Joiner
    really is at the address it uses, and nothing the host sends to an
    address before that is larger than what came from it.
    A Hello without the flag comes from a build before Check and is seated
    as before. When a proven Joiner would find no seat, it gets that of an
    unproven one that has sent no frame yet. Older builds take part both
    ways: an older host ignores the flag and never sends a Check, and a
    Joiner that hears nothing after three Hellos with a proof goes back to
    the short one (the host may have been restarted as an older build).
    All hub/hello/expiry rules live as pure C in `runtime/gc/gc_bbanet.c`
    with host tests in `tests/gcbbanet_tests.cpp`.
  - **Drop recovery (IOS Wi-Fi & socket recovery):** Inspection of
    libogc's `network_wii.c` (`net_init_chain` / `net_wc24cleanup`) shows
    IOS does not automatically re-associate Wi-Fi or restart its IP stack
    after a drop. Startup issues `/dev/net/kd/request` `ioctl 7`
    (`NWC24iCleanupSocket`) and `ioctl 6` (`NWC24iStartupSocket`) with a
    32-byte output buffer, followed by `/dev/net/ip/top` `ioctl 31`
    (`SOStartup`). In `runtime/gc/gc_rt.c`, all recovery calls stay on
    the cooperative `GC_IO_NET` worker, one IOS request at a time without
    blocking the game: when non-`EAGAIN` socket errors persist for 1s,
    `gc_bbanet_step` closes the socket (`ioctl 3`), moves `link_state` to
    `GC_BBA_NET_STATE_DOWN`, and retries every 2s (up to 30 tries). If
    `SO_GETHOSTID` (`ioctl 16`) returns `0` or a small error, it kicks KD
    cleanup/startup and `SOStartup`. Once an IP returns, it opens a fresh
    UDP socket (`ioctl 15`), sets `SO_RCVBUF`
    (`ioctl 9`), binds `local_port` (`ioctl 2`), sets nonblocking (`ioctl 5`
    flag `4`), sets `link_state` back to `UP`, increments `reconnects`,
    and triggers an immediate Joiner Hello. While down, `gc_card.c`'s
    `bba_pump_tx` discards and counts sent frames (`down_drops`), and the
    BBA model keeps `NWAYS` reporting link-up so the game stays in LAN
    mode. Writing a non-zero count into `gc_bbanet_state.test_down_polls`
    (via Dolphin memory poke) simulates socket failures for that many
    worker polls so drop detection and recovery can be exercised directly.
  - **Local DHCP responder (`runtime/gc/gc_bbadhcp.c/.h`):** To eliminate
    the ~40-second DHCP timeout while "Establishing LAN link", `bbanet_do_send`
    inspects outgoing UDP `68 -> 67` BOOTP/DHCP DISCOVER/REQUEST frames
    and injects a local DHCPOFFER/DHCPACK frame with a deterministic
    `169.254.x.y` address derived from the BBA MAC (avoiding `.0.` and
    `.255.`, netmask `255.255.0.0`, no router option). Host-tested in
    `tests/gcbbadhcp_tests.cpp`.
- **Stage 4b: Packet and IOS IPC call reduction (implemented):**
  - **Measurement counters (`struct gc_bbanet_state`):** Appended at fixed
    offsets immediately after `test_down_polls` (`0xE6C`) so Dolphin
    inspection scripts can sample packets and IOS `/dev/net/ip/top` IPC
    calls per second without shifting earlier fields:
    - `+0xE70` (`3696`) `tx_dgrams`: UDP datagrams sent (`SO_SENDTO >= 0`)
    - `+0xE74` (`3700`) `rx_dgrams`: UDP datagrams received (`SO_RECVFROM >= 0`)
    - `+0xE78` (`3704`) `ios_send_calls`: IOS `SO_SENDTO` calls made by `GC_IO_NET`
    - `+0xE7C` (`3708`) `ios_recv_calls`: IOS `SO_RECVFROM` calls made by `GC_IO_NET`
    - `+0xE80` (`3712`) `ios_recv_eagain`: `SO_RECVFROM` calls returning `EAGAIN` (`-6`)
    - `+0xE84` (`3716`) `tx_carried_frames`: Ethernet frames carried in sent datagrams
    - `+0xE88` (`3720`) `rx_carried_frames`: Ethernet frames carried in received datagrams
    - `+0xE8C` (`3724`) `local_arp_replies`: outgoing ARP requests answered locally
  - **Frame bundling (RWBA kind `2`):** Packet kind `2` carries 1 or more
    Ethernet frames in one UDP datagram: after the 8-byte `RWBA` header
    (whose bytes `6..7` hold the total payload byte length), each frame is
    prefixed by a 16-bit big-endian length (`14..1518`) followed by its bytes.
    Single-frame datagrams continue to use kind `0` (`gc_bbanet_pack_frames`)
    to save 2 bytes and stay compatible with older peers, and the receiver
    (`gc_bbanet_decode_bundle`) accepts both kind `0` and kind `2`, strictly
    bounds-checking payload length, every frame length, total bytes consumed,
    and frame count (at most `16` frames per bundle), rejecting malformed
    input without partial delivery. On transmit, `bba_pump_tx` queues up to
    4 frames in MEM2 (`tx_q`), holding small frames up to `bundle_hold_ms`
    (`2 ms` by default, via `tx_alarm`) and flushing at once when 4 frames
    accumulate, the bundled datagram would pass `~1400` bytes (or no second
    minimum frame can fit), or `bundle_hold_ms == 0`. `bbanet_do_send` packs
    the queued frames into one datagram per destination (`dest_ip` in LAN/Join,
    joiner slot in Host), and Host forwarding also re-bundles incoming frames
    per target joiner.
    - *Traffic pattern note (Mario Kart: Double Dash!!):* During lobby
      discovery bursts, SSDP/ARP exchanges, or disc-read stalls, the 4-frame
      queue prevents back-to-back frame drops and coalesces
      bursts into kind-2 datagrams. During steady-state 60 Hz race play,
      however, Double Dash typically paces one game-state frame every
      ~16.67 ms (`>> 2 ms`), so a 2 ms hold rarely catches a second frame and
      only adds up to 2 ms of latency per tick. Dolphin counter runs can
      compare `tx_carried_frames / tx_dgrams` at `bundle_hold_ms = 2` vs
      poking `bundle_hold_ms = 0` (immediate flush that still coalesces
      same-tick bursts or disc-read backlogs without holding single frames).
      If steady-state races show `tx_carried_frames` near `tx_dgrams`,
      `GC_BBA_NET_BUNDLE_HOLD_MS` should be set to `0` so no unnecessary
      delay is added. (Not yet measured in Dolphin in this stage.)
  - **No idle hellos when traffic flows:** Once a Joiner receives a Hello or
    frame from the Host (`join_acked = 1` after start or reconnect), it sends
    a Hello only when `>= 1 s` has elapsed since its last sent datagram to
    the Host (`gc_bbanet_joiner_needs_hello`). While `join_acked == 0`, it
    still retries Hellos every `1 s` so a lost initial Hello recovers even if
    the game sends frames. Any valid frame from a Joiner refreshes its
    `last_seen_ms` on the Host (`gc_bbanet_find_sender`), keeping the 10 s
    expiry and game/revision check intact, and the Host answers a Joiner
    Hello only on a new/changed `(ip, port)` endpoint or when it has not sent
    that Joiner anything for `>= 1 s` (`gc_bbanet_host_needs_hello_reply`).
  - **Local answers and own-MAC skip:**
    - *Local ARP responder (`gc_bbanet_arp_*`):* Learns each peer's virtual
      `(IPv4 -> MAC)` from accepted incoming ARP packets (IPv4 frames only
      keep a known pair fresh, and an address two consoles claim is left to
      the network until one has had it alone for 10 seconds; 8-entry table
      in `gc_bbanet_state`, ignoring `0.0.0.0`, broadcast, multicast,
      loopback, and own MAC). Normal outgoing ARP requests whose
      target IP is known and active (`< 10 s` old) are answered locally with
      a 60-byte ARP reply instead of broadcasting across Wi-Fi/internet.
      RFC 3927 Duplicate Address Detection probes (`spa == 0.0.0.0`) and
      gratuitous ARP announcements (`spa == tpa`) are still sent on the
      network so address-conflict detection and peer learning stay identical
      to a real LAN.
    - *Own-MAC destination skip (`gc_bbanet_is_to_own_mac`):* Outgoing frames
      addressed to `cold->bba_mac` are counted as handled locally without
      sending a UDP datagram, since an Ethernet switch never reflects unicast
      frames back to the sender and incoming own-source frames are filtered.
  - **Adaptive receive poll backoff (without `SO_POLL`):** While `NCRA_SR` is
    on, `poll_alarm` polls every `1.5 ms` (`91,125` ticks) for `50 ms` after
    any sent or received traffic (`last_activity_ms`), keeping busy-exchange
    reply latency unchanged, then backs off across consecutive empty `EAGAIN`
    polls (`3 ms -> 6 ms -> 9 ms`, cutting idle `RECVFROM` IPC calls by ~6x).
    Sending a datagram resets the schedule to fast and arms a `1.5 ms`
    wakeup on `tx_alarm` if `poll_alarm` was backed off. IOS `SO_POLL`
    (`ioctl 11`) was intentionally not used: a `0 ms` `SO_POLL` takes one
    IOS IPC call when idle and two (`SO_POLL` + `SO_RECVFROM`) when data is
    ready, while a blocking timed `SO_POLL` would occupy the single shared
    `ctx->io_pending` slot and stall disc reads and audio streaming.
  - **Host as hub routing (`gc_bbanet_hub_route_slots`):** Verified that
    broadcasts/multicasts from a joiner are delivered locally and forwarded
    to all other helloed joiners (never echoed back to the sender), and
    unicast frames are sent only to the joiner (or host) owning the
    destination MAC.
- **Stage 5: Meeting server (NAT traversal):** Optional lobby/rendezvous
  protocol using new RWBA packet kinds so players behind strict NATs can
  connect without router port forwarding. Part 1 (#794): Host over the
  internet gets a room code from `meet.riftwii.com` and Join takes the
  code (client in `src/net/meet.cpp`, Wii side in
  `wii/online/meetsession.cpp`).
  - **Trust:** a code join trusts the meeting server's introduction of the
    host's address. A join by address doesn't use the meeting server at
    all, but a host name still goes through DNS (`ResolveServer`), so only a
    typed IP address trusts no server.
  - **Nothing is encrypted:** the room token and the pair secret can be
    read by anyone on the network path. The token only lets its holder
    send Keepalive and Leave for that member (a host's Leave closes the
    room). Someone on the path who has read the pair secret can send a
    Punch with a spoofed source: the client then marks that path open, and
    the join may treat it as the host's and start with it, and the console
    also sends its small Punch reply to that address. A Punch without the
    matching secret is dropped with no reply. A later server idea: a separate leave token, so the
    keepalive token alone can't close a room.
  - **What the console checks (`meet::Client`):** Created, Joined and Error
    count only after this attempt's Challenge. A member's addresses and pair
    secret stay as first given (the server never changes them for an id), a
    joiner's host stays in the list as long as the room, and one id is
    punched three times 5 s at most. A Closed is asked about: the console
    sends a Keepalive every 500 ms and ends the room when no list of it
    came for 1.5 s. With a version 3 meeting server (its cookie ends in
    `RWM3`) the console uses the version 3 forms instead: only an answer
    with this attempt's nonce, and a Peer, Room or Closed with this
    member's token, counts, and such a Closed is final at once. Older
    servers and older consoles are talked to as before. A host whose room was closed before Start still sends
    to the friends who had connected.
  - **Older builds:** the code is kept in the same setting as an address
    (`gc_lan_host`). A build older than this one reads a saved code such
    as `M3GB-3AUC` as a host name. If a DNS server answers for it, that
    build would join whatever address came back. Before joining on an
    older build, replace a saved code with the host's address.
  - **What the menu does:** choosing "Host over the internet" contacts
    `meet.riftwii.com` (the game's ID and revision, and this Wii's address)
    as soon as the room screen opens, before Start or Cancel. That is the
    design Ishtar asked for. A joiner's meeting-server address comes from
    the menu's lookup before the launch, so a headless or autorun launch
    with a saved code can't join: use the host's address there, or launch
    through the menu.
  - **Public rooms:** the game's **Room** setting (shown under LAN play when
    it is Host over the internet) is Unlisted by default. Public sets the
    Create's public flag, so the room is listed on riftwii.com/rooms and in
    the Discord bot (the meeting server builds the list and never puts an
    address, name or token in it, only the code, game, revision and seats.
    See the protocol docs in
    [RiftWii/riftwii-meet](https://github.com/RiftWii/riftwii-meet)). The
    meeting server fixes the flag when the room is created and has no
    message to change it later, so it is a setting rather than a choice on
    the room screen. The screen's first line says "Public room code" or
    "Unlisted room code", and a public room says that anyone can join.
    Whoever joins is told the host's public address, which the Room row's
    help says, and as the two consoles connect directly the host sees the
    joiner's address too, a stranger's in a public room. A friend types the
    code with any case, with or without the dash, and with spaces or tabs
    around or inside it.
  - **Joining from the list:** "Join over the internet" opens a page with
    "Type a code or address" first, then the public rooms for this game ID
    and disc revision, and "Refresh". Picking a room saves its code in
    `gc_lan_host` as typing it would, so the launch is the same as for a
    typed code. The list is `GET
    https://rooms.riftwii.com/v1/rooms?game=<ID6>`, asked for when the page
    opens and on Refresh only, on the network's background thread
    (`wii/online/roomfetch.cpp`), and not at all with Downloads off. It is
    untrusted (`src/net/roomlist.cpp`, `tests/roomlist_tests.cpp`): a body
    up to 64 KiB and its first 200 entries are read, broken JSON lists
    nothing, and an entry is shown only with mode `lan`, the same game and
    revision (whatever the server filtered), a well-formed code, `max` 2 to
    8 and a free seat. Codes are never logged. In `TEST=1` builds,
    `sd:/riftwii/test_rooms_live` asks for the list with Downloads off, and
    `sd:/riftwii/test_rooms.json` then stands in for the server's answer.
- **Stage 6: Built-in IP router (PSO online):** Implement a bounded C
  ARP/DHCP/DNS/UDP/TCP gateway in MEM2 against `/dev/net/ip/top`, and
  test Phantasy Star Online on a revival server.
- **Stage 7: Optional XLink Kai client:** Add XLink Kai UDP framing as
  a transport option.

## Sources

Behavioural references read (read only, with no code, tables, or comments
copied):

- Dolphin Emulator Project (`GPL-2.0-or-later`):
  - `Source/Core/Core/HW/EXI/EXI_DeviceEthernet.h` and
    `EXI_DeviceEthernet.cpp` (EXI ID, EXI/MX command framing, registers,
    receive ring descriptors and wrap, MAC/multicast hash filter, TX
    FIFO, interrupt clearing)
  - `Source/Core/Core/HW/EXI/BBA/BuiltIn.h` and `BuiltIn.cpp`
    (built-in ARP/DHCP/TCP/UDP gateway design, LAN UDP ports)
  - `Source/Core/Core/HW/EXI/BBA/XLINK_KAI_BBA.cpp` (XLink Kai UDP
    framing)
  - `Source/Core/Core/HW/EXI/BBA/TAPServerConnection.cpp` (tapserver
    frame-length framing)
- devkitPro / libogc (`zlib-style`):
  - `lwip/arch/gc/netif/gcif.c` (driver initialization sequence, EXI
    channel-2 callback registration, `0x0F`/`0x04`/`0x05` bridge
    commands, `NCRA`/`NCRB`/`BP`/`RHBP`/`RWP`/`RRP`/`WRTXFIFOD` usage)
- RiftWii internals:
  - `runtime/gc/gc_card.h`, `runtime/gc/gc_card.c`,
    `src/patching/gcexi.cpp` (EXI hooks and control block layout)
  - `docs/GCMEM2.md` (MEM2 body layout for the GameCube blob)
  - `runtime/rtnet.c`, `runtime/resident/rt_hook.c` (in-game IOS
    `/dev/net/ip/top` `SO_POLL`, `SO_SENDTO`, `SO_RECVFROM` pattern)
