# Wii Netplay by Controller Sync

This page covers RiftPlay for Wii games. The menu calls the feature RiftPlay,
and the code and these pages call it netplay. [RIFTPLAY.md](RIFTPLAY.md) lists
the games that work.

## Current status

New Super Mario Bros. Wii (USA) reached World 1-1 on two Dolphins on
December 15, 2026, with 422 checkpoints and no mismatch (see Step 3).

Super Mario Galaxy 2 (USA, SB4E01) reached Sky Station Galaxy in Co-Star
mode on two Dolphins starting with empty saves. The host moved Mario with
the Nunchuk and the guest brought him coins. Both screens showed both
pointers. **The game is not fully in step.** The two consoles sometimes
showed different animation phases and enemy positions even though none of
the 1,878 checkpoints reported a mismatch. This was not a real Wii test.

### Galaxy 2 evidence (December 15, 2026)

Each name below refers to the host and guest screenshots in `.local/shots/`
(`_h.png` and `_g.png`). In the Sky Station run the bridge saved the last
rendered image when each console reached the requested controller update.
That is not necessarily the same rendered frame.

- Earlier runs: `gal_files` shows both pointers at file select. `gal_run`
  shows Mario leaning over the Luma in the opening book.
- `gal_road27` (34115): different shots of Bowser. Both later reached the
  Launch Star (`gal_fly26`, 89314) and chose the same mission (`gal_mission26`, 92830).
- `gal_idle26` (98449): both show the Co-Star instructions. Only the guest
  pressed A to dismiss them (`gal_costar26`, 99926). Its pointer swept over
  Star Bits while Mario stood still. `gal_grab26` (101521) shows three on
  the host versus two on the guest, but both reached five in `gal_move26` (101639).
- `gal_collect26` (106019), `gal_deliver26` (107743) and `gal_carry26`
  (107880): the guest picked up coins while Mario slept. `gal_finish26`
  (108092) shows Mario farther along the path with two coins on both screens.
- `gal_finalSky` (112692): three coins, five Star Bits and matching pointers,
  but the enemy near the sign is in different places. At update 112695 both
  reported `ckpt=1878`, `ldig=2888428702`, `lrd=10100`, `stop=0`, `desync=0`.
  The loader logged `rng 0x00000000`. The separately sampled word at
  `0x80a55d8c` differed (`0x6acc4b69` vs `0x39f91703`), but it is not a verified
  game-state check.

In a separate Sky Station run, both consoles waited before updates 92896,
93016 and 93137 (`held_<update>_{h,g}.png`). The host showed one Star Bit
and the guest two at all three stops, even though the current and previous
controller inputs matched. This was not just a difference in picture timing.
After the loader started clearing netplay memory, a trace still showed two
full controller sweeps on the host versus one on the guest at update 10.
Both had finished 11 reads per channel at update 9 and finished 13 versus
12 at update 10. A network wait had left the next sweep in the same TV
refresh. The gate now counts that sweep separately. A full Sky Station
retest is still needed before calling the game synchronized.

The loader logged `MEM1 16192 B, MEM2 9824 B`. At 60 updates per second,
each console sent 8 packets and 254 payload bytes per second while idle
(110790). During stick movement, pointer sweeps and guest A presses (110916),
the host sent 20 packets / 666 bytes and the guest 18 packets / 596 bytes
per second. These are individual 60-update samples, not averages. Pointer
sampling stayed at every other update. Stills cannot establish smoothness.
This run used the reconnect-test DOL and legacy configuration. The shared
setup keys were checked by host tests, not through the new setup screen.

Keep both remotes active. At update 21463 in a separate run, the guest's
remote disconnected and the guest missed the host's confirmation click
(`gal_ten_{h,g}.png`). Reconnecting restored both pointers but did not undo
the missed click (`gal_eleven_{h,g}.png`, update 24274). All 404 checkpoints
still matched. Without a detected random seed the checks cover selected
inputs and disc counts, not the game's screen or state.

## Design overview

Wii netplay links up to four playing consoles in a star through the host:
the host and up to three guests, with four controllers between them at most,
and up to two more consoles watching. Every guest has its own keyed link to
the host and never talks to another guest. A guest sends only its own seats'
inputs to the host, and the host sends each guest the inputs of every seat it
does not own (the host's own seats and those received from the other
guests). Watchers stay as they are, fed by the host. The players run the
same game, exchange controller inputs over UDP (`/dev/net/ip/top`) and
advance a frame only once every seat's input for it has arrived, rather
than predicting or rolling back.

The host measures each guest separately, allowing for a second trip when it
has to relay one guest's input to another. Disc-read hold, background
job marks and the music beat take the minimum (or the host's) value across
every console: the host combines each guest's read word with its own and
relays the agreed word to each guest, while the music beat rides in the
host's seat-0 input. Every guest sends its checkpoint to the host, and the host
compares each with its own. A mismatch, a STOP or a 15-second timeout from
any player ends shared play for everyone, and the host relays STOP to the
others.

Where the game's `OSReturnToMenu` can be hooked, leaving sends a best-effort
STOP before the game shuts down, then closes the socket and shuts the
network down: the game doesn't know it is on, and restarts IOS next. The
next start's log says how far that got. A STOP, a 15-second timeout or a checkpoint
mismatch ends shared play, and the game goes on. Netplay releases held reads and
hands control back to the game's own clock and physical remotes. Remote 1
on a guest is therefore back on channel 1, not its old online seat. The
game may ask for disconnected controllers. A mismatch still records the
checkpoints, but the picture no longer freezes for inspection.

### 1. In-game blob (`runtime/wiinet/`, prefix `wnet_`)

- **Freestanding PIC C + entry trampolines**: Built with `-Os -mcpu=750 -msdata=none -ffreestanding -nostdlib -fno-builtin -flto=auto`, linked at two bases (`0x00000000` and `0x12340000`) to verify position independence, and checked for empty `.rodata`/`.data`/`.bss` as well as strict size caps in `tools/check_ingame_mem1.py`.
- **Small footprint**:
  - Code blob (`riftwii_wnet.bin`, up to 32 KiB): with its state at the bottom of the MEM2 arena, reached through 23 jumps (368 bytes) at the top of the MEM1 arena, because games are short of MEM1. The resident runtime's code moves to MEM2 the same way in netplay. Mario Party 9 then loses 11,360 bytes below its file table instead of 87,008. A game that clears MEM1's top has the code at `arena2_hi` and the jumps in low MEM1. A game that runs no code from MEM2, or a launch with `debug_off = netmem2`, keeps the code below `arena1_hi`.
  - State block in MEM2 (`struct rt_wnet_state`, up to 16 KiB): 64 synced frame slots (4 seats each), links for three guests and two watchers, 32-byte-aligned network buffers, 32 disc reply slots without a disc staging buffer, and recent checkpoints for each playing link.
- **Reported footprint**: Loader logs exact MEM1 and MEM2 byte reservations on every launch.
  The installed context reuses the loader header. The state reserves eight
  extra bytes per stretch of the disc holding only music and movie files, up to 512 (Mario Party 9 has 709 such files in nine places), rounded to a cache line.
  Unchanged disc files go by name (`.brstm`, `.mo`, `.thp`, `.bik`). For netplay only, the loader checks the first
  patched file of each ending for big-endian RSTM music, THP, Bink or Mobiclip (MOC5) movies. If it matches, the
  loader checks each other file with that ending separately. This lets renamed songs such as Newer's `.er` files
  play locally without exempting unrelated data. The check sees the first bytes after all patches are applied.
  The loader joins adjacent streams at their final disc addresses. Files that don't fit still wait for everyone.
  The pack check covers file paths and sizes, not all file contents, so setup version 9 also compares a fingerprint
  of the exact list the game will use. A mismatch stops the launch.

### 2. Config (`sd:/riftwii/netplay.txt`) and setup handshake

The [room exchange](NETPLAY.md#what-the-room-protects) gives each player
and watcher a separate link to the host. Setup and save transfers use
that key too. In the game, a send number takes the place of `WNI1` and
a 16-byte tag protects the rest, including stops, checkpoints and watcher
replies. The receiver checks the tag and rejects old sends before decoding.
The file alone has no key. Packet sizes and timing remain visible.

Key-value / token lines in `sd:/riftwii/netplay.txt` (same style as `sd:/riftwii/gc/test/netplay`):
- `role host` | `role guest`
- `port <local_udp_port>` (default `53800` for host, `53801` for guest)
- `peer <ip>:<port>`: the host lists one line per guest, up to three, or none when it plays alone for a watcher, and a guest or watcher lists only the host.
- `players <total>` (2..4, default 2)
- `local <n>` (local physical Wii Remotes owned by this console, 1..3 and always fewer than `players`, default 1. A room's host playing alone for a watcher can own all 4. Seat ranges are assigned host `0..local_host-1`, then guests in arrival order up to `total-1`)
- `start <n>`: the first seat this console owns (0..3). The room writes it for a Wii guest from the roster (the host takes the first seats, then guests in arrival order), so every console knows which seats it sends and which the host relays to it.
- `seats <n>` is the shared setup screen's name for `local` (also `local_seats`). With `seats` and no `players`, the consoles add their local counts during setup, up to four players in all.
- `delay <frames>` fixes the host's delay for testing. With zero or no setting, the host samples replies for three seconds after everyone answers. It uses the slowest guest's 10th percentile as the steady trip and the largest spread above that across guests. Delay never exceeds 16 updates.
- `slack` selects the room's button delay: Short (2), Normal (4 or omitted) or Long (8). They measure spread to the 90th, 95th or 98th percentile and add one, two or four spare updates respectively, plus up to two for jitter. Rooms with several guests allow two legs and two extra updates for forwarding.
  In the game the delay then follows the connection. Every console counts how many updates early everybody's input arrives (`wnet_note_lead`, the fewest in a second), a guest reports it with its checkpoint, and when both ends together keep 2 (Short), 3 (Normal) or 4 (Long) updates to spare for about five seconds, the host takes one update off, also below the delay measured at the start (never under one update). Waits in 6 of 30 seconds put it back, and the next try waits twice as long, up to a minute. In `tools/wiinet_sim.cpp` (an hour, Normal, two consoles) the average falls from 83 to 50 ms at home, 117 to 83 ms across a country and 183 to 150 ms across an ocean, while the picture hitches 0.4 to 0.9 times a minute instead of 0.3. A guest's report carries up to 7 updates to spare: when one console runs ahead of the other, one has them all and the other none. A game that stands still for a load (`WNET_PAUSE_FRAMES`, four TV refreshes from one update to the next) makes the others wait, whatever the delay, so that second and the next count for nothing. A console that only waits for a slower one doesn't keep the delay up either. Before, two testers' Wii Sports Resort (188 ms round trip, 78 loads and 1,270 waits in 30,094 updates) went from 10 updates to 16 and stayed there. In the simulator, with those loads and waits, two consoles come back to 9 or 10. Three or four still keep the delay they started with.
- `batch <frames>` (maximum idle frames held before sending, normally 8). The host lowers it so idle frames wait only when the delay has 6 or more frames to spare after the trip (`wiinet_batch`), one more frame of batch per 6 spare: Long on a home network sends idle frames in twos, Normal sends every frame. A host relaying another guest's inputs counts the second leg through the host as part of that trip, so the spare is measured after both one-way trips. Every packet carries all unconfirmed input, so the packets after a held-up one stand in for it. Batches of 2 with 4 spare frames (Normal between the US and Europe) made the picture stutter for testers. Eight left a frame or two, so any hiccup paused both games.
- `save host` | `save fresh`: the save every console starts from (section 6). The room writes `save fresh` on every console when the host picks **Saves: Fresh**, and the host's save is the default.
- Test switches (for determinism/desync verification): `fault 1 <FRAME>` (at every checkpoint from update FRAME on, change the `rng` words this console reports, not the game's own, so the consoles must stop), `rng <ADDR>...` (up to four game words, in hex, compared at each checkpoint). Lost and late packets are tested with a relay on the PC between the two consoles

Before handing control to the game (while IOS stays alive via `preserve_current_ios = true`, after `NetStopForLaunch`), the loader runs `NetStart`, binds a nonblocking (`kIosNonBlock = 4`) UDP socket, opens `/dev/net/ip/top` (`net_fd`), exchanges `WNNP` setup packets with the peer to agree on `(total_players, host_seats, guest_seats, delay, batch, clock_seed, ticks_per_frame)`, and measures RTT. It logs plain-English seat instructions (and displays `ProgressNote` on the launch screen when available), e.g.:
`You are player 2. Use Wii Remote 1; it plays as player 2. Other Wii Remotes are turned off.`

### 3. Frame gate and controller sync

The host checks that the playing consoles cover every seat exactly once.
It measures each guest separately and starts the shared clock at the
earliest time reported by any playing console, including the host.
Guests send their seats to the host. The host sends each guest the other
seats and the agreed disc progress. Every 60 updates players capture a
checkpoint and repeat it in subsequent packets. They compare it 24 updates
later, waiting if needed. This avoids stopping for a network trip every
second, but a mismatch can now take 24 updates to stop play. Watchers
still compare at capture. A console reports pressure after three waits over a
quarter frame in an interval. Only the host decides, and sends its decision
with its next report. It raises the delay one update when every console
reported pressure: a console that is loading or slow is waited for but doesn't
wait itself, and more delay wouldn't help it. A second in which any console
stood still for a load counts for nothing. After 120 checks (two minutes)
without pressure anywhere it lowers the delay one update, never below the one
measured at the start. At comparison, every player repeats their own last
sample once for a raise, while for a lower they skip one sample, as that update's
input was already sent. The wait report also says why sharing ended. If a player leaves or stops responding,
the host sends a stop to the others and play continues locally.

When an update has to wait, each repeated nonblocking receive is followed by
a question IOS answers at once (the console's address), and the game thread
sleeps until that answer. Lower-priority loading threads can run without
making input wait for the next TV refresh. Interrupt handlers, callers with
interrupts off and games without a known `IOS_Ioctl` wait awake. The receive
itself is never slept on: that sleep has no time limit.

**A receive IOS never answers.** Four testers' Wii Sports room ended at its
first updates: the host's receive was still out after 15 seconds, while IOS
went on answering its sends. Why IOS keeps it is not known. After half a
second without an answer the console closes that socket and goes on with a
spare one on the same port (`wnet_change_socket`), so the others notice only
the pause. The loader opens the spare; it is used once. The report then says
at which update that was.

The game writes wait counts and how far it got (`WNET_STAGE_*`) to
`/shared2/riftwii/waits.bin` after sharing stops and at each step of leaving
for the menu. An out-of-step game instead saves its frozen history once,
at the stop if possible, otherwise on the way back to the menu. It needs
one NAND cluster, like the old 160-byte record. No new network messages.
The first console to see a split tells the others to stop, often before they
have made that check themselves. The message carries its checkpoint, and a
console told to stop makes the check it still owes, so both save their history.
The next start imports them into the log (including TEST autorun) and
deletes the record. A power cut or an exit without working file calls may
leave no report. Packet gaps include reordered packets overtaken in transit.

**When a console "didn't answer for 15 seconds".** Each record then holds the
number of its last packet to the other console, the number of the newest one
that came from it, how many were refused, and what IOS last answered to a send
and a receive (`wnet_note_network`). Compare both reports: packets one console
sent and the other never had were lost on the way. A send with no answer (-1)
means that console's own network stopped. If only one direction is dead, the
console that stops first can still tell the other, whose report then says
"another console stopped"; both saying "didn't answer" means nothing passed
either way. Losing every packet for 12 seconds one way, or 6 seconds both ways,
does no harm (two Dolphins, Mario Super Sluggers).

One cause is a phone hotspot or shared connection that gives a console another
outside port in the middle of a game. The other console follows it there
(`wnet_open_packet`; [NETPLAY.md](NETPLAY.md) says when that can't work), and
its report says how often.

**Disc reads on one console only.** When a read ended on this console alone
(see the disc read hold below), the record says how many there were and where
on the disc the first one began, in words from the start of the game's
partition: the file table names the file. If the first one wasn't a disc read
(finished loads and calls to the Wii's own memory are held the same way), the
report says so instead. The number of failed reads beside it
tells whether the SD card or USB drive had trouble. A game that ends with "a
disc read took this console more than 5 seconds" is one of the few that wait
for each read.

**Comparing two reports.** Find “compare updates through” with the same
check number in both logs. Match the decimal numbers after `@`, ignoring
log timestamps. Start with the oldest row and compare only up to `|`.
These are the last 180 updates through the failed check, not through the
later stop. A difference older than that, or one that does not affect a
watched value, can go unseen. A short hash can also match by chance.

After the space each character is six bits, high bits first, using
`0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_`.
Read 1 character for delay, 11 for the game clock in ticks (only shared
with clock sync on), 6 for the watched random word (zero if none), then
3 each for disc reads released and agreed. Read six per seat: two for
the input row including rotation, two for the returned controller samples,
one for the rebuilt Motion Plus data and one for sample count (63 or more
shows as 63). No controller call means no returned samples. The local
part after `|` packs reads started and completed (16 bits each), wait in
milliseconds (8 bits, capped at 255), pending jobs (8 bits) and busy threads
no longer waited for (3 bits). All read counters keep their low 16 bits.
The floating-point state is the first available reading (`ffffffff` if
unavailable). Calibration is local to the Remote's console. 255 means the
game's measurement flag wasn't available. A watcher that stops at the check
doesn't deliver that update's samples, and players compare 24 updates later.

Run `build-host/wiinet_sim 5` for five minutes of updates per scenario.
Rates are per console per elapsed minute, assuming nine milliseconds of game
work per update. A hitched update may miss more than one screen refresh.

Resident Evil 4 reads only Wii Remote 1. Another read of channel zero
from the same place starts a new update even if a network wait left both
reads in the same screen refresh. Other games still need a full sweep of
all four channels for this rule. The guest's input travels as seat two,
but the game itself still has one player.

On RB4E08 the seed setter at `0x80141b74` and the generator next to it
use the same halfword at `r13 - 0x6770`. The loader finds the pair by
their instructions, not a fixed address. To check the result in a test
room, the equivalent manual setting is `rng 8043e2b0`. The seed is the
upper half of the watched word, and the lower half was zero in Dolphin.

- **Generic hook sites** (found dynamically via `hbmsearch.hpp` / `symsearch.hpp`, never hardcoded per game):
  - `KPADRead` / `KPADReadEx` (`find_kpad_read`): main frame gate.
  - `WPADProbe` (`find_wpad_probe`): reports connected state and extension type (`0` = core, `1` = Nunchuk, `2` = Classic, `-1` = none) for every seat `0..3` so remote seats appear connected locally even with no local Wii Remote there, and surplus local Wii Remotes (`phys_chan >= local_count`) appear disconnected (`-1`).
  - `KPADGetUnifiedWpadStatus` (`find_kpad_unified`) & `WPADRead` (`find_wpad_read`): synced raw statuses when used (e.g., Classic Controller games. Wii Sports Resort counts a Motion Plus as connected from them).
  - Games that read buttons through `WPADRead` need `WPADSetDataFormat` too. Both hooks go in together, and neither does when a cheat in the game's list writes over one of them, or the list can't be read to its end (`codes_write_over`). Each seat remembers the buffer size the game requested, even when another console plays that seat. The controller library still reads its own Remotes. The report has the camera's two dots where the player points, and its sticks and triggers are what KPAD would read back as the shared ones (`wnet_raw_axis`: a Nunchuk's stick counts from 15 to 71, a Classic Controller's from 60 to 308, its triggers from 30 to 180; Mario Strikers Charged counts the Nunchuk's the same way in its own code). The report has the shared acceleration of the Remote and of its Nunchuk, both in counts of 104 to one g. A seat that can't be read has zeros. After sharing stops, `WPADRead` is the console's own again, but the game still gets no more bytes than the format it asked for: the Remote on that channel can be in a longer format, asked for on another seat. That holds for formats 0 to 8 (a bare Remote, a Nunchuk, a Classic Controller), whose sizes are known. A channel the game puts in a later one isn't shared: the request and the reads are the console's own, as they are without these hooks, and its Remote isn't put in another seat's format meanwhile. The room compares whether both hooks went in (with the music list), and setup version 13 came with them (`kSetupVersion` lists what each one brought). A Remote that is busy keeps the Nunchuk or Classic Controller it had (`wnet_rest_pose`): it is busy for a moment whenever its data format is set, and Mario Strikers Charged sets it by the extension it sees. Shown a bare Remote for that moment, it asked for a bare one's format some updates later, which made the Remote busy again, for good.
  - Start-up clock: before the first update each thread's clock moves one step per read, but not for reads with interrupts off (the disc driver's own log, whose number depends on the disc's timing). Games such as Wii Party seed their random numbers from it.
  - `SCFindByteArrayItem` (`find_sc_find_byte_array`): under netplay returns a fixed 22 zero bytes for SYSCONF item 12 (`IPL.NIK`, the console owner nickname) so games that hash the nickname into their random seed agree on every console, while other items and lengths pass through. If the function is not found, one log line says the nickname may still split.
- **A Remote that is missing for a moment**: after a launch from the menu every Remote is gone until its player presses a button. Donkey Kong Country Returns reads only connected Remotes (`game_polls_connected_remotes`) and its updates are those reads, so once both players' were gone it never made another, and the consoles stood on a black screen at update 63. Mario & Sonic at the London 2012 Olympic Games does the same: only its clock reads were left to make updates, one every three seconds, and its first fade from black took minutes. For such a game a missing Remote is a connected one at rest until it's back (`wnet_sample_local`), as one that isn't ready yet already was.
- **Wii Remote info**: `WPADGetInfoAsync` (`find_wpad_get_info_async_later`, only in games where nothing sleeps until it answers) gives every player's Remote the same answer on every console: a full battery and what is plugged in, told to the game at the next update. Another console's Remote can't answer here, and Mario Party 9 checks every player's battery before it loads a board.
- **Rumble and speaker**: `WPADControlMotor` (`find_wpad_control_motor`) is hooked so a seat's rumble goes to the Wii Remote that plays it (`wnet_seat_to_phys`), and a seat played on another console rumbles nothing here. The speaker follows the same seat map via `WPADControlSpeaker` (`find_wpad_control_speaker`), `WPADSendStreamData` (`find_wpad_send_stream_data`), `WPADCanSendStreamData` (`find_wpad_can_send_stream_data`), and `WPADIsSpeakerEnabled` (`find_wpad_is_speaker_enabled`) when linked in: a local seat routes to its physical remote, while a seat played on another console touches no remote (`WPADSendStreamData` returns `-1`, and `WPADCanSendStreamData` / `WPADIsSpeakerEnabled` return `0`). `WPADControlSpeaker`'s callback is netplay's own for every seat: success while that Remote is connected, on an update every console agrees on (`WNET_SPEAKER_BEAT`, counted from the Remote's connection). Mario Party 9's "Communications with P1's Wii Remote have been interrupted" message waits for the speaker to be back on, and used to close only on the console holding that Remote. When the game's speaker functions are not all found (or cannot all be hooked), netplay falls back to turning the speaker off (`gx_speaker_off`) on every console.
- **GameCube, USB and Classic controllers as Wii Remotes** ("Controllers act as", `rtgcwii.shared`): the pad code's hooks go in first and netplay's on top, so the sampler's own `KPADRead` and `WPADProbe` of a local Remote (`wnet_sample_local`) get the stand-in where no real Wii Remote is, with its kind (none, Nunchuk or Classic Controller) and everything it presses. From there it is a shared seat like any other. What the stand-in does beside that is left out, as only this console's game would see it:
  - It never calls the game's connect or extension callbacks (the loader leaves their addresses 0): `wnet_notify_seats` tells every console's game the same. New Super Mario Bros. Wii split at the wrist strap screen when one console's stand-in announced itself.
  - The game's own `PADRead` and `SIProbe` find all four GameCube ports empty.
  - A console shares its first Remotes, so a controller in any port plays the lowest free number (`rtgcwii_share_ports`), and its rumble goes back to its own port.
  - Without a stand-in (the setting on Default with GameCube controllers, Classic Controllers as GameCube controllers, or a pack with its own controller code) the pad code stays out of the game, and boot.log says so.
- **Controller gate**: A repeated channel normally advances only after a TV refresh. After all four channels have been read, another channel-zero read from the caller that started the sweep also advances, even without a refresh. A separate HOME watcher does not trigger this exception.
- **Synced & quantized `wnet_seat_input` (44 bytes/seat)**:
  - Wii Remote buttons (`hold`, `u16` / `u32` low 16 bits + unused upper bits, quantized/masked)
  - Pointer `pos_x`, `pos_y` (signed 10-bit quantized, step `1/256` covering `[-1.996, +1.996]`), `dpd_valid`
  - Pointer tilt (`tilt`, one byte): the sensor bar's direction (`horizon`) in 64 steps per quadrant, within one degree. The sender holds small changes around a rounding boundary before recording the frame. Only a changed tilt costs a byte, independent of pointer position. Losing the bar resets the direction to (1, 0). Distance stays at 1, and changes and speeds for direction and distance stay at zero.
  - Accelerometer `acc_x`, `acc_y`, `acc_z` (signed 8-bit quantized, step `1/32 g` covering `[-3.97g, +3.97g]`), and `acc_value`, `acc_speed` and `acc_vertical` derived identically on both consoles from the quantized vector, with the formulas checked against New Super Mario Bros. Wii's own KPAD in Dolphin (`acc_vertical` is the length of the X-Y part over the whole vector, and minus Z over the whole vector, so raising the remote's nose gives a negative Y. A sign the other way inverted tilt, as two testers found on 2612-970).
  - Extension type (`dev_type`: none/core/nunchuk/classic) + Nunchuk stick (`s8 x/y`) and acceleration (`fs_acc_x/y/z`, as the Remote's) or Classic Controller buttons (`u16`) + L/R sticks (`s8`) + L/R triggers (`u8`). The same behind a Wii Motion Plus, where WPAD counts them as devices of their own (6 and 7; `wnet_ext_bytes`). Wii Sports Resort's archery also wants the raw report to say that it has the Nunchuk's part (bit 0 of byte 54, `wnet_unified_sample`), or it leaves the Nunchuk's pull out and the bow draws at its slow speed
  - Both sender and receiver feed their game ONLY the quantized values so behavior stays bit-identical.

- **Controllers read in the retrace interrupt** (`find_controller_start_wait`, `wnet_on_retrace_work`): Mario Party 8 reads them, and counts its own time, in its retrace callback. That comes at another point of the game's work on every console. So a retrace only counts once that work is done (`wnet_at_rest`): no thread runs and the game's own waits for the retrace (not for the graphics chip: `GXDrawDone` sleeps too, nor a movie's decoder, which waits on the same queue), or all threads have slept for three retraces with a held disc read out. The files the game waits for in loops come back when it asks whether they are there (`find_read_status`), without an update, as in Donkey Kong Country Returns. Any other retrace is left out whole (the callback isn't called and the SDK's count goes back). The game's wait of 120 retraces before its first read is cut to none, as it loads files meanwhile, and nothing sleeps in an interrupt (that was a crash at the wrist strap screen). After nine seconds without rest one retrace counts all the same, so a game that never rests makes an update every nine seconds. Once netplay has ended every retrace counts.
  - A file it loads piece after piece can wait in the drive's queue behind a piece of music, which isn't shared. Then the game's look at the drive waits for that too (`find_first_waiting_read`), so each update brings one piece on every console.
  - The game's thread is the one waiting for the retrace, never the one the interrupt fell on: when that was the sound thread, its clock reads made the updates and it waited for a retrace while it held the sound's lock, and both consoles stood at the wrist strap screen with an update every nine seconds (one start of the release build from the menu). The first update waits up to 19 seconds for the game to be at rest. The check read the loader's time, set ahead, as long past, so it didn't wait at all.
  - Its look for a Wii Remote (`WPADProbe`) comes from that interrupt too and gets the shared players. Only WPAD's own interrupt handlers get the console's Remotes (`retrace_busy`).
  - Its movies ended when each console's sound and drive were done. `find_movie_player` changes the player itself: five pictures in twelve retraces (24.976 a second, as all 121 movies have) instead of one for each empty sound buffer, and a read ends in the update it began in (`wnet_on_movie_picture`), unless a shared read is out before it. The second player, for the previews on a minigame's screen, waits for retraces instead of counting them without a pause, and takes one frame for each piece it reads. On a 50 Hz picture the movies would run a sixth slower than their sound. A pack whose memory patches change any of the instructions replaced here can't start in RiftPlay (`words_to_replace`).

### 4. Wire format and bandwidth optimization

Packet magic `WNI1` (header + piggybacked peer ack/checkpoint + encoded frame run):
- **Idle run-length encoding**: consecutive unchanged frames collapse into an idle run tag + count.
- **Change mask per active frame**: only changed subfields (buttons, pointer, accel, stick/classic) are serialized.
- **Pointer, buttons and accelerometer**: every frame. The pointer went every 2nd frame before, which saved under 1 KB/s and made it 30 steps a second and up to a frame late. Games detect a shake from the accelerometer's change between frames (New Super Mario Bros. Wii: the up-down reading changing by 0.28 g or more four frames running), so a repeated frame hid every shake.
- **Motion between updates**: a Wii Remote reports its motion 200 times a second and `KPADRead` gives a game every reading since its last call, three or four an update. A game that asks for more than one gets three, and in every third update four, which makes 200 a second: the newest and, while the Remote or its Nunchuk moves (a reading more than 1/16 g from the newest on an axis), the two before it, 6 bytes more in that update. With a Nunchuk each reading has its acceleration too: 3 bytes more for the newest and 12 instead of 6 for the two before it. Of four readings each hand keeps its own peak. The packets left it out before, so the game saw a Nunchuk that lay still: in Wii Sports boxing that hand never moved (two testers). The peak is the stronger of the two oldest. The fourth is the newest reading of the update before once more, with this update's buttons: no more are sent, and the three shared ones stay as they are without it. (A peak in that one reading is seen again, with no change in speed.) (At 50 updates a second a real Remote gives four every time; the game still gets one in three.) Wii Sports Resort's 3-on-3 basketball takes four steps an update, a reading each, and starts a shot only when the last step had one with B held, so with three every time nobody could shoot (two testers). A Remote and Nunchuk at rest send nothing extra and the game gets the newest reading each time. Every reading carries the same held, pressed and released buttons, as the SDK works them out once a call and copies them into all (seen in the 2006, 2007 and later libraries). Wii Sports baseball goes through the readings and ends on the second newest, so while a press was in the newest alone, A did nothing on its "VS." screen (two testers). Later libraries can also give each reading its own buttons, but none of the 19 games checked that have the setting turns it on. Before, a game got one reading an update: Wii Sports lost a throw's peak and counted the rest a third (testers on a Wii and a Wii U: weak throws).
- **Batching & redundancy**: up to `batch` idle frames (or `active_batch` active frames, flushing immediately on new button edges when headroom allows) packed per UDP datagram, re-sending unacknowledged recent frames in every packet for instant recovery from single-packet drops without separate ACK packets. A packet holds 1,024 bytes (`WNET_MAX_PACKET_BYTES`), which sets how long a round trip can be before the packets alone slow the game down: with three players waving a Remote and a Nunchuk each, 13 updates or 217 ms. In 512 bytes it was 150 ms before the Nunchuk's movement was shared, and would be 100 ms with it.
- **Bandwidth counters**: the runtime records packets and payload bytes sent and received over each 60 updates. This is one second at 60 updates per second, excluding network headers.

### 5. Determinism, disc IPC hold, and checkpoints

- **Shared virtual clock**: Before the first controller update, each thread advances its own clock by 1/256 of a frame per read. After that, the game thread gets the shared seed plus one frame for startup and the agreed elapsed frame time. If startup ran longer, the clock holds its last reading until frame time catches up. Adding each console's startup reads to every update made New Super Mario Bros. Wii choose different random seeds. Every other thread (up to 16) keeps advancing per read as well as per update, and the updates that pass take those steps up again, so a thread that often looks at the clock does not run fast (`wnet_clock_step`). A thread that read the clock for the first time after the first update used to get the console's own clock. Wii Sports Resort's loader starts the random numbers from it. Interrupts and alarms keep hardware time.
- **Sound chip before the game starts**: the menu's sound leaves the chip at 48 kHz. The SDK's sound start-up (`AIInit`) wants 32 kHz and, to change over, times the chip's sample counter against the clock until the result is in range (about 1,700 to 2,100 ticks). The start-up clock above gives 3,955 every time, so games that do this before their first controller update (Wii Sports, Mario Party 9, Kirby's Epic Yarn) stayed on a black screen, only when started from the menu. The loader now changes the rate itself with the real clock (`set_sound_rate_for_netplay`), and the game finds nothing to do. `debug_off = netaudio` leaves it out.
- **Disc read completion hold**: Hooks `IOS_IoctlAsync` (chained after `resident` if active). `/dev/di` read (`0x71`) completion callbacks are intercepted in the blob (no large staging copy because IOS DMA writes directly to the game's buffer), incrementing `local_completed_reads`. The callback is delivered at the `KPADRead` gate once `released_reads < min(completed_reads_per_seat)`, and auto-unblocked after 4 VI retraces without a gate if the main thread blocks in a synchronous load wait. "Blocks" means it sleeps, but not for the graphics chip (`GXDrawDone`, found by `find_draw_done_queue`), and for the next picture (`VIWaitForRetrace`) only from 4 retraces after the first such sleep seen since the last update (`wnet_sleeps_for_read`). Both come in every frame, and a frame of a load can take longer than 4 retraces. A read that ended just then went back to the game at once, while the other console kept it for the agreed update, 3 or 4 later. Everything loaded after it moved too, so a load could end on different updates. In Mario Super Sluggers all of these early reads were at `GXDrawDone`, none at a real wait: 14 on each of two emulated consoles in 558 reads. With only that one left out, about as many came at `VIWaitForRetrace`, the next sleep in its frame. In other runs up to three reads went back early on one console only, and once a scene began an update apart. That is the likely cause of two testers' split (a strikeout on one Wii, a single on the other). A read that failed goes back to the game at once and doesn't count (`wnet_read_failed`): the game's disc library asks for it again and tells nobody. It used to count, so one failed read left that console's game a read behind, and 600 updates later netplay ended without a reason in the report. Two testers' Mario Super Sluggers lost each other's Wii Remotes in the middle of a match with that same record; one failed read in Gecko does the same (host: no reason and no stage, one read more than the guest). A read that worked and that no other console has finished 600 updates later goes back on that console alone, out of its count (`wnet_note_extra_read`), so later reads end at the same update everywhere again. The checkpoints tell whether the games went apart only where the game's random numbers are known; Mario Super Sluggers' are not. **Known limit:** a main thread that is busy for 120 retraces without a gate gets its finished reads by each console's own time. Two consoles building the same level at different speeds could then differ. Ending netplay there would stop games that play on without harm, so only the checkpoints watch for it. Donkey Kong Country Returns has its own rule (below).
- **Spectators and bad connections**: the host keeps 64 updates of inputs, up to 16 of them (more for a guest that runs ahead) not played yet, so about 0.6 seconds are left to send a spectator again what got lost, the way there and back included. An outage longer than that loses the spectator, but the players play on and don't notice.
- **Disc reads before the first update** (`wnet_wait_early_reads`): there is no agreed count to hold these for, so each goes back to the game as it ends. Until the first controller update, every clock read of the game, and that update itself, waits until none is on its way. A game that asks again and again whether its first files are there then asks equally often on every console, and all begin the updates with the same files loaded. Donkey Kong Country Returns split at its title screen without this: the console with the faster drive had read further, so its clock (and the random numbers taken from it) differed and it reached the title earlier. That game also reads no controller until a Remote's "connected" message arrives, and loads until then, so for it (`game_loads_until_remote_connects`) netplay announces the players at the first clock read after the game asks to be told, not when each console's own Remote connects.
- **Long chains of small reads** (`game_loads_in_small_reads`, Donkey Kong Country Returns): each read held for the agreed count takes a button delay more, and this game loads a level with well over a thousand of them, one at a time, so the clouds before the first level stayed for minutes. The game has one thread, which starts its reads at the same updates on every console. Once a read has been out for about a second's worth of updates (`wnet_long_load`), each console waits at the update for its own disc and hands the reads begun by then back at once. Music read during play stays with the agreed count. The same game looks at more than a thousand files in one frame of a load and reads the clock before each, so 20,000 clock reads without a controller read, not 1,000, count as waiting on the clock (`WNET_CLOCK_SPIN_READS_MANY`). It reads only the connected controllers, and an update always starts at the first of them (`game_polls_connected_remotes`). It also copies whole files from the disc to `/tmp` in the Wii's own memory, a piece read and a piece written in turn, and reads them back from there. That memory's speed differs from console to console, so its opens, closes, reads and writes count as disc reads (`wnet_on_ipc`, on the function every IOS call ends in, `find_ipc_send`). RiftWii's own file server uses that function too, for instance to copy a new save to the SD card while the game waits for one call, and its requests pass untouched (held back, that call never ended and netplay stopped on the way into a level). The small commands the SDK sends the drive before a read end before the game or an update looks again (`WNET_DI_COMMAND`). Its movies are read on the same thread and count too. Between two updates its reads go back at places in the game, not by time: the loop that loads one file at once finishes what it has begun each time round (`wnet_on_force_load`, `find_force_load_loop`. Its own watchdog restarts the game after ten seconds in there), and the quiet time after which a waiting game gets its reads anyway begins again at each read and each look at the clock. It asks `KPADGetUnifiedWpadStatus` for one raw sample per reading `KPADRead` gave it and looks for shakes in each: `wnet_on_unified` sets all of them (it set only the first, so the rest was whatever the game's stack held). It divides them by the Remote's calibration (`WPADGetAccGravityUnit`, `find_acc_gravity_unit`), which is all zeros until the Remote has connected and is never there for another console's player: the shake filter filled with "not a number" on one console, which then allocated and loaded in a different order. The game's own calls now get the 104 counts per g netplay's samples are made with (`wnet_on_gravity`), in every game, while the controller library's calls keep the real calibration. Dolphin, December 23, one fast and one slow console: menus, world map and level 1-1 to update 11,008 with the same picture at the same update. A shake on the host broke the hut's door on both. The read counts differed for a few updates at a time while files loaded and came together again.
- **Clock reads with interrupts off**: these stay on the shared clock too (Super Mario Galaxy 2 times its music beat from one). Three kinds keep the real clock (the third is the next point). One is the SDK's alarm path: the clock wrapper `__OSGetSystemTime`, which `OSSetAlarm` calls with interrupts off, and the plain read it makes next (`wnet_clock_alarm_read`), because the alarm interrupt checks against the real clock. Another is the SDK's graphics reset (`GXAbortFrame` and the same code in its graphics shutdown), which holds the graphics chip in reset for 50 ticks and times that with the plain clock read (`os_get_system_time`). On the shared clock the reset lasted for 1000 reads and ran a network update inside, and New Super Mario Bros. Wii went black on a real Wii between the HOME menu and the Wii Menu (two times out of two, and none out of two with the real clock). These reads run no update, hand over no disc read and don't count toward an update (`wnet_clock_reset_read`), as their number depends on each console's speed. The loader finds the code by its instructions (`find_graphics_reset`). When it isn't found, these reads stay on the shared clock as before and the log says so.
- **The log of calls to IOS**: newer SDKs (Super Mario Galaxy 2, Kirby's Return to Dream Land, Wii Play: Motion, Mario Party 9) note each call to IOS with the time, with interrupts off. That read keeps the real clock and doesn't count toward an update (`wnet_clock_ipc_read`, and `find_ipc_log_read` finds it at launch). The number of calls isn't the same on every console, as the file server reads the SD card through them: when Wii Play: Motion saved a chosen Mii, a tester's nearly full card took about 5,800 calls to find a free cluster, which made 6 updates on the host alone, and the game split. The search itself is now made before the game starts (`Fat32Volume::first_free_cluster`), so the game doesn't stand still for it either.
- **A wait for the graphics chip**: Mario Strikers Charged asks the clock over and over until the chip has drawn the frame. After a second it takes the chip for hung, throws away what is left to draw and resets it. Its two reads there keep the real clock: `find_draw_wait` finds the loop at launch and both calls become `mftb r3`, so nothing of netplay's runs in it (checked on the US release only; a release whose loop differs waits as before, and the room compares whether it was found). On the shared clock every 1000 reads made an update, as many as the chip was slow, and when the other console was gone the wait for it ended in this loop with the change to the real clock, which the game took for a second gone by. Two emulated consoles with a chip made 8.6 ms slower: 488 updates for 243 frames, the consoles 8 frames apart and a false "Hung in WaitDrawDone" after the guest was closed; with the change one update a frame, both on the same frame, no false hang. An emulator's chip is done at once, so none of this shows there by itself.
- **A check for a hung graphics chip**: Mario & Sonic at the London 2012 Olympic Games hands a frame to the chip and has another thread ask over and over how long that was ago. After 0.4 seconds it throws the frame away and resets the chip. That thread's clock moves one step with each of its reads (`wnet_clock_step`), so the 0.4 seconds were over after about 14 ms. With the chip of two emulated consoles slowed to 20 ms a frame, every other frame was cut off; alone, none was. `find_hung_chip_check` finds the check at launch and one instruction makes it always say no, so no frame is cut off (checked on the US release only; the log says when it isn't found). It stays that way when sharing ends and the game goes on alone, so a chip that really hangs then isn't reset: in the moment the clocks go back to the real time, the check could see 0.4 seconds gone by that never were.
- **A game that stands still** (`game_records_freezes`). For Mario Sports Mix, London 2012, Wii Sports and Wii Party, the next start reports which parts of the freeze watch went in. With crash logs on, the loader prepares `/shared2/riftwii/watch.bin` and marks it after installation. The watch checks the game's clock reads, including its own thread's, and the call that wakes threads at each TV refresh when it can find it. After updates have started it takes one snapshot after 30 seconds without a shared update while sharing is on, or without a change of the displayed buffer address. Once sharing has ended only the picture counts, as the game goes on alone then. A game may draw into the same buffer or swap black pictures, so neither signal proves a freeze.
  - The snapshot includes the last saved places and callers of up to 64 threads, pending disc reads, background waits, the graphics chip and how sharing ended. The watch saves through the game's own background file calls so it leaves other replies alone. An installation marker alone means no snapshot made it back. A stopped processor, disabled interrupts or an unresponsive file service can still prevent a save.
  - A failed check that stops the game in `OSPanic` can still be recorded immediately. The loader turns the final halt into a trap where it can identify the call. Exceptions keep their own file, `crash.bin`, and the menu writes the reports to `sd:/riftwii/gamecrash.txt`.
- **Background threads finish first** (`wnet_settle_threads`): at each update, once the agreed disc reads are handed back, the game thread waits until no other thread of the game has work left (none in the SDK's thread list is ready to run). A load, its unpacking and the "done" the game thread sees then end at the same update on every console. Wii Sports Resort used to restart its random numbers ten updates apart, so even the crowd in the bowling hall differed. A game without a load waiting loses nothing. During a load the picture can stand still for as long as unpacking takes. A thread still busy after five seconds is not waited for until it has slept.
  - It looks for 2.2 ms after every retrace, not once: a thread that asks over and over whether something is done sleeps for a moment each time, and one look a retrace nearly always found it awake (the thread that waits for files in London 2012's movies, for half of the time those took). The report says how often a thread was still busy after five seconds and where the last one was in the game.
  - **Mario Sports Mix (US, RMKE01)** uses the shared disc replies without waiting for all other threads to sleep. Its movie worker can stay ready with all ten slots full until the game advances. Waiting for that worker repeatedly stalled the basketball tutorial for five seconds. Setup version 21 makes the choice from the disc ID for the whole game, including menus and matches. This also means unrelated background work can finish at different updates. Other games retain their existing waits.
- **Files that aren't on the disc** (`find_file_open_end`): the SDK's `DVDFastOpen` leaves the file's place and length as they were when there is no such file. Wii Play: Motion never looks at the answer: its loader asks for `/RFL/debug_rsd.bin`, which the disc doesn't have, and reads from wherever the leftovers on its thread's stack point (32 bytes on one console, 1,280 on the other). When a leftover length was 0 that console skipped the read, reached the title about 15 updates early and split there. The end of the function is rewritten in the same space, so a missing file is at 0 with 0 bytes on every console. Eleven of the games checked have the same instructions (Mario Party 9, Super Mario Galaxy and Mario Kart Wii among them). Where they aren't found the log says so and nothing changes.
- **Background loads in some games**: a game that loads on another thread and asks from the game thread each frame whether the job is done can see "done" at different updates on the two consoles, because the job's speed depends on each console's spare time. For Super Mario Galaxy and Super Mario Galaxy 2 netplay hooks that check (`FunctionAsyncExecutor::isEnd`, found by its instruction shape in `find_async_end`, and checked on the US releases of both games, where it matches exactly once and, in Galaxy 2, at the address the earlier game-ID table used. Other regions use the same engine but have not been checked). Each job takes one of 8 slots in the order the game first asks about it, a console marks the slot once it has seen the job done, and the marks travel in the top 8 bits of each update's finished-reads word (`wnet_agreed_reads`, while reads keep the low 24 bits). The answer is "done" from the update both consoles' marks have reached (`wnet_async_answer`). New Super Mario Bros. Wii polls its loads inline (its disc library's done byte), so there is no check to hook. Instead netplay hooks the step where the loader thread marks a load finished (`find_load_done`, checked on the US release, 0x8016b4d0) and hands that mark to the game through the same hand-over as the disc reads (`wnet_on_load_done`), so it reaches the game at the same update on every console. Without it the title demos started their levels at different updates and split after a few minutes (two Geckos).
- **Music beat (New Super Mario Bros. Wii)**: enemies hop on the music's beat, which the game reads from the playback position of its music stream. Sound plays on each console's own hardware time, and music files are exempt from the disc-read hold, so a console that waits for the other's inputs (or simply runs a little slower) hears the beat at another update. Two Dolphins, one at 90% speed with 22-36 ms of lag, split at update 40,980 with the beat trackers nine beats apart (a Goomba stomped on one screen, Luigi lost a life on the other). Two testers saw the same after about ten minutes (2612-970, Wii U host, Wii guest). Netplay now hooks the step where the game caches the beat for gameplay (`dAudio::updateBgmInfo`'s last store, found by its instruction shape in `find_music_beat`, checked on the US release), and every console, the host too, overwrites the cached tempo, beat and accent with the host's values for that update (`wnet_on_beat`). The host's values travel with its seat-0 input as one word (`wnet_seat_input.music`, tempo in the top 16 bits, then beat and accent: the packing the game's own replay records), sent only when it changes. The third cached byte stays local: the game's own replay doesn't record it either. Sound playback itself stays local. Switched on by the game list (`game_shares_music_beat`, SMN), agreed in the setup check like the other policies, and logged at launch. When one console has the hook and another doesn't, the setup check stops the launch. When no console finds the step (a release whose code doesn't match the shape), every console logs that the beat stays local and the game starts anyway, with the old risk of splitting after a while.
- **Music position (Wii Play: Motion)**: the title screen launches its drifting pictures from the music's playing position, and each picture draws random numbers. Left on the title, two Dolphins split within 1,700 to 2,300 updates every time. Every console now gets the host's position from the function the game asks (`find_music_position`), through the same hook and input word as the beat above. It is rounded down to 1,024 samples (about 32 ms), so that it doesn't cost every update a word, and stands until the host's game asks again.
- **Waiting for a tune to stop (Wii Party)**: before a new tune, the board's scripts stop the old one and ask once an update whether it is gone. The sound library fades a tune that plays (five updates) but drops one still waiting for its music from the disc at once, and each console reads music at its own speed. So one console's script could go on updates before the other's, and what it drew next differed (testers got different 1 vs 1 minigames after 25 minutes). `find_tune_gone` finds the function that answers, and at launch it is changed to end a fading tune there and then and say it is gone: no wait on any console. **Known limit:** scripts that ask whether a sound effect still plays (`80019CB0` in the US release) get each console's own answer; on the board that only moves the effect, but one of the other modes (module `mr722`) draws random numbers depending on it.
- **A timer the game never sets (Wii Party)**: each character on Board Game Island has a timer for its next idle move, and the game never gives it a first value. It starts as whatever that memory held before, which is each console's own, and a character whose time is up draws three random numbers. When the island came back after a minigame, two testers' consoles drew 318 and 315 numbers in the last second and split. `find_operator_new` finds where the game makes its objects, and at launch four words at its end, which only an exception the game doesn't have would reach, are changed to set that timer to 0 (the word at 876 of an object of 884 bytes), and the branch that went past them goes through them. Switched on by the game list (`game_leaves_timer_unset`, SUP), checked on the US release only. When the function isn't found the launch says so and goes on, and the game can split as before. It takes no room in the game. Clearing all memory as the game gets it (an option of the SDK's heaps) also set the timer, but froze three of four emulated pairs within 20,000 updates, the game waiting for the graphics chip.
- **Poserobics (Wii Party)** sets the beat by the position of a piece of music. Playback can differ between consoles. Even a missing sound can reset the countdown, moving a random draw to another update. In RiftPlay, setup version 20 makes the game count updates for the beat. The music can drift from the poses during a network delay. Both places that read the position already accept -1 for an unknown position. For Wii Party (SUP), `find_sequence_position` looks for the position and handle release functions together. The first returns -1. If the sound is gone, the game skips that function and releases an empty handle with the answer set to zero. The release code changes that answer to -1 only when it sees the call to the position function six instructions before the return address. The room compares the search result. If either function is missing or ambiguous, the launch log says the beat still follows local music and the game can split. The same goes when a cheat in the game's list writes over any part of the two functions, or the list can't be read to its end (`codes_write_over`): then every console leaves both as the game has them. Only the US release has been checked.
- **Checkpoints**: Every 60 updates the consoles compare watched random seeds, or the frame, buttons, pointer X and stick axes when no seed is known. Both paths include disc counts. A mismatch stops play and leaves both sets of values in memory. The loader finds a game's seed from its code: the `0x0019660D`/`0x3C6EF35F` generator, Resident Evil 4's shifted halfword, and the MSL C library's `rand()` (`state = state * 1103515245 + 12345`, its state a word in small data, as in Kirby's Epic Yarn, RK5E01). Wii Party (SUPE01) has a generator of its own beside that one, a multiply by 16807 (`find_schrage_rng_seed`), and picks its opponents and minigames with it: both are compared.

- **Wii Motion Plus** (Wii Sports Resort): the console a Wii Remote is connected to lets the game's own library work out its rotation, and shares the result (speed, angle and direction, 25 bytes with the mode, only when it changes) with the buttons. The loader finds the library's parts by the shape of its functions (`src/patching/motionplus.cpp`). A guest's Wii Remote works on the block of the seat it plays, so the game's centering reaches it. The game asks a channel for Motion Plus and waits for a callback, but only a channel with a Wii Remote of its own ever got one, which made the "OK!" in the player choice blink. Now the game's request and its callback go to netplay's own memory (the loader points the game's three small functions there), and netplay gives the answers at the same update everywhere (`wnet_share_motion_modes`). Resort shows a video from another program when the Wii never showed it. In netplay it is taken as seen. Checked in two Dolphins with both releases of Resort, the guest at 60% speed. Wii Play: Motion (SC8E01) never asks for the zero point's progress and has neither that function nor the one that ends it, so those two are optional, and its Motion Plus is shared without them (Dolphin, 22 Dec).

### 6. Saves: everyone starts from the host's save

Two consoles that read different saves split at the game's first look at them: New Super Mario Bros. Wii with different saves goes to the world map on one console and a new game's opening on the other. So every console starts from the host's save.

- **The host** plays on the game's SD save, never on the Wii's own: its **Saves** folder on the SD card, or, when Saves leave the save on the Wii, the game's *SD, from Wii save* folder (`sd:/riftwii/saves/<GAME ID>/clone`). A folder that exists is used as it is, even an empty one (then everyone starts fresh), except with Saves set to *Emulated NAND* on the SD card, where an empty folder gets the Wii's save copied in, as outside netplay (another loader makes the folder up front). A missing folder (or a copy cut short) first gets the Wii's save copied in, except with Saves set to *SD, fresh start*, where it stays empty (`CopyNetSaveInto` in `wii/storage/netsavepack.cpp`), and the launch stops with the room it needs when the SD card is short of it. The launch screen says which. After the setup and before the game loads, it packs that save (`PackSdSave` / `PackNandSave` in `wii/storage/netsavepack.cpp`) and sends it to the guest and the watchers.
- **A guest or watcher** plays on a copy of it in `sd:/riftwii/netplay/save/<GAME ID>`, served by the resident runtime's save redirect whatever its own Saves choice is. The folder is replaced at each netplay launch as a guest or watcher (the new copy is written beside it first, so a write that fails leaves the last one as it was, but only a card whose free space is under the new copy's size plus a 1 MB reserve removes the old one first, and then a failed write leaves none). A watcher that can't install it is left out at the setup check, as one that stops answering is, and the console's own save, on the Wii or the SD card, isn't opened.
- **After the game:** a console whose player played on the copy (a guest, or anyone in a Fresh room, but not a watcher) leaves `sd:/riftwii/netplay/save/<GAME ID>.ask` beside it, holding the title ID. The first Home screen after the game asks, and asks again at the next start if the Wii was switched off before an answer or the save could not be kept: **Keep** (the safe button: A and B press it) moves the copy into the game's *SD, from Wii save* folder, the save a netplay host plays on when the game's Saves is *On the Wii* or *SD, from Wii save*, while **Delete** removes it. When that folder already has a save, RiftWii asks before replacing it and keeps the old one beside it as `data.before-<date>-<n>`, as **Get a save** does, and the game's **Saves** page then shows **Restore an older save**, which swaps a backup back in and keeps the save in use as a backup in turn. **Don't replace** leaves the copy where it is until the next netplay game. The note, its folder names and the backup list are in `include/riftwii/netsavekeep.hpp` (host tests: `netsavekeep_tests`).
- **The bundle** (`include/riftwii/netplaysave.hpp`): the save folder's files and folders in a fixed order, with names checked (12 characters, 64 for a whole path, at most 1,024 entries and 16 MB) and FAT-hidden entries left out. Its fingerprint is FNV over the whole bundle.
- **The transfer** ("RWSX" messages on the netplay socket: Offer, Status, Data, Done): the host offers the size and fingerprint. A guest whose copy from last session packs to the same fingerprint says so and nothing is sent. Otherwise the host sends 1,200-byte chunks, up to 32 ahead of what the guest reports, and sends again from the guest's offset after a quarter second without progress. The guest checks the whole bundle on arrival and asks once more if it is damaged. A guest that stops answering for 30 seconds fails the launch, while a watcher is dropped from the session instead. A 2.9 MB Mario Kart Wii save took about 2 seconds between two Dolphins on one PC.
- **Saves: Fresh** (the room's choice, `save fresh` in `netplay.txt`): everyone, the host too, starts with no save in their netplay folder, and the host's real save is left alone.
- **Not shared:** a pack that keeps its own saves (each console plays on its own, with a log line). The host's language and TV shape are shared another way (section 7).
- **Refused, on every console alike:** a code build inside a disc image, a pack whose program can't be hooked, and games that check their own code (MetaFortress). A host whose save is on the USB drive is asked to pick another Saves choice. Every netplay console skips d2x's NAND emulation for saves: the host's save is read, and a guest's folder filled, after d2x would have started.
- **Saving during play:** each console writes its own copy (the host its SD save, a guest its netplay folder) when the game saves, from the same inputs. In Dolphin, a New Super Mario Bros. Wii quick save used up on both consoles and a lost life left the two files byte-identical, with no checkpoint mismatch. Netplay doesn't hold save-write completions the way it holds disc reads, so a slow SD card on a real console is still a risk to check.

Dolphin, 18 Dec, New Super Mario Bros. Wii, host with a World 1 quick save and guest with a finished World 9 save: before this, the two file selects showed different files and the consoles reached different maps. With it, both showed the host's file and reached the same map and World 1-1. With `save fresh` both started from "save data has been created", and both real saves were unchanged afterwards.

---

### 7. Settings: the host's language, TV shape and Miis

A game's menus lay out differently in 4:3 and 16:9, so a pointer lands on different buttons, and each language loads different files, so the disc reads differ. Every console's game therefore sees the host's language and TV shape. This reuses the launch patches the game page's **Language** and **Aspect** choices already use (`patch_game_language`, which turns the SDK's `SCGetLanguage` read into a fixed value, and `gx_force_aspect` for the widescreen read), so it adds nothing to the game's memory or the netplay code. Serving a whole SYSCONF copy instead would need a second redirect in the resident (it only redirects `/title/<type>/<id>/data`).

- **The host** works out what its game will see: the game's own Language and Aspect choices, or the console's settings (with the region default the Language patch already applies), or the console's own where RiftWii won't patch that game. It sends them in its mod pack list (`NetGameSettings` in `include/riftwii/netplaypacks.hpp`, two header bytes, version 2). They're outside the list's fingerprint, so a guest's own settings are replaced, never refused.
- **A guest or watcher** gives its game the host's values over its own choices, with a log line, and the setup screen says when the host's TV shape will look stretched or squeezed on its TV. A Wii U doesn't switch its picture to 4:3 or 16:9 for a guest's game (`wii/core/tvshape.cpp`): the host's shape arrives after the hardware access that needs is gone.
- **The check:** after the patches, each console adds `kWiinetPolicySettings` to the setup check when its game sees the host's values: patched to them, or its own settings already the same. A console whose patch couldn't land (a game that checks its own code, a plain code build, or one that reads the setting some other way) and whose own settings differ stops everyone, saying to set that Wii's language and TV shape to the host's.
- **Not shared:** sound mode, sensor bar position and pointer sensitivity (they don't change what the game does, as far as anyone has seen), video mode, and Miis kept in a Wii Remote's own memory (the "Wii Remote" tab of a game's Mii screen). The owner nickname has its own hook (section 3).
- **Miis:** a game that lists the Wii's Miis puts them at different places on consoles with different Miis, so one press picks different things: with Miis on one console only, Wii Sports opened "Wii Console" there and "Guest" on the other, and split at "Select a Mii" (testers saw it in Wii Sports and Wii Play). The out-of-step check compares buttons and disc reads, so it doesn't notice. The host sends its Miis in front of the save, in the same transfer (`net_shared_join`: "RWMI", a list of slots and Miis, then the save's bundle). Every console, the host too, writes a Mii file with exactly those Miis to `/shared2/riftwii/miis.dat` on its NAND (`wii/storage/netmiis.cpp`), and the loader changes the Mii file's path in the game's program to that one (`patch_mii_path`). The SDK's Mii library holds the path as plain text once: seen in Wii Sports, Mario Party 8, Wii Party, Fortune Street and Mario Super Sluggers (US). No console's own Mii file is written. A path inside a module loaded later, or in a second program, isn't changed. Checked in Dolphin with seven made-up Miis on the host and another one on the guest, the guest at 60% speed: Wii Sports showed the same seven on both and stayed together up to the start of a bowling game.

---

## Progress log

- **2026-12-15 (Step 1)**:
  - Host test suite built and passed (`260/260` tests).
  - Wii `TEST=1` DOL built (`riftwii.dol`).
  - Dumped `SMNE01` (NSMBW, 3,491,808 bytes) and `RMCE01` (MKWii, 2,749,248 bytes) `main.dol` via Dolphin `autorun` and verified all generic finders (`find_kpad_read`, `find_wpad_probe`, `find_kpad_unified`, `find_ipc_symbols`, `find_ipc_api`, `OSGetTime`/`OSGetTick`/`__OSGetSystemTime`, `VIWaitForRetrace` `retraceCount`).
  - Discovered MKWii has a secondary same-frame `KPADRead` caller (`0x8000781c` HOME watcher) after `CoreControllerMgr` (`0x802161a4`), motivating the `VI retraceCount` + `chan_seen_mask` gate guard.
- **2026-12-15 (Step 2: verified in Dolphin)**:
  - Enabled `clock_sync` (`OSGetTime`/`OSGetTick`) and `di_hold` by default in `WiinetConfig` (`wii/hooks/wiinethook.hpp`), widened `find_os_get_time` scan window (`k <= 24` in `src/patching/wiinetsearch.cpp`), expanded `RT_WNET_DI_SLOTS` to `32` with IRQ-safe slot claim/release and a 24-frame safety cap (`runtime/wiinet/wnet_hook.h/.c`), and deferred same-frame checkpoint emission until `frame` enters the ready window.
  - Verified host tests (`261/261` passed, `ctest --test-dir build-host -j8 --output-on-failure`) and both `make -f Makefile.wii` and `make -f Makefile.wii TEST=1` builds (`riftwii_wnet.bin` 15,552 B MEM1, `rt_wnet_state` 9,824 B MEM2, zero new warnings).
  - Re-tested two-Dolphin `SMNE01` (NSMBW) lockstep co-op using frame-timed navigation and single bulk state reads:
    - Host `autorun.log`: `Wii netplay: connected (RTT ~11 ms, delay 8 frames, batch 7, clock on, di_hold on)`, `You are player 1. Use Wii Remote 1; it plays as player 1. Other Wii Remotes are turned off.`, `blob 15552 bytes at 0x817f0e00, state 9824 bytes at 0x90000ba0 (MEM1 15552 B, MEM2 9824 B); KPADRead 0x801ed3c0/176, WPADProbe 0x801e0f40, retrace 0x8042a86c, OSGetTime 0x801b5fb0, OSGetTick 0x801b5fa0`.
    - Visually verified PNG screenshots (`nsmbw_14_world_1_1_idle_h/g.png` at `H frame=5812 / G frame=5813`, `lrd=506/505`, clock `597`: Luigi left, Mario right identically on both. `nsmbw_15_mario_moved_h/g.png` at `frame=5967/5968`, clock `593`: host-only input moves Mario onto the `?` block while Luigi stays back on both. `nsmbw_16_luigi_moved_h/g.png` at `frame=6134/6135`, clock `590`: guest-only input moves Luigi under the `?` block while Mario stands right on both. `nsmbw_17_both_moved_h/g.png` at `frame=6236/6237`, clock `587`, `ckpt=103`, `desync=0`, `lrd=537/537`: Luigi hits the `?` block (`100` score, coin `01`) while Mario moves left toward the sign identically on both screens).
    - An earlier run showed an intermittent P1/P2 spawn order difference (`16_luigi_moved_h/g.png`) when unhooked `__OSGetSystemTime`/pre-gate `OSGetTick` RNG calls were still possible. Step 3 hooks `__OSGetSystemTime` and adds watched NSMBW RNG words + 5-minute verification.
- **2026-12-15 (Step 3: RNG checkpointing, full clock hook, fault & 5-minute NSMBW run)**:
  - Fixed `displaceable()` in `src/patching/hook.cpp` so PPC XFX instructions (`mftb`, `mfspr`, `mtspr`) do not misinterpret SPR/TBR field `12` (`mftb r3`) as GPR `r12`, enabling the `OSGetTick` (`0x801b5fa0`) hook cleanly.
  - Added `__OSGetSystemTime` (`hook_ossystime`) trampoline in `runtime/wiinet/wnet_entry.S` / `wnet_hook.h` / `wiinethook.cpp` (`kWiinetVeneerCount = 7`) so direct callers (such as NSMBW `0x800b2e70 -> 0x800d9784`) receive the synced shared clock on the game thread.
  - Added generic `EGG::Random` / LCG seed discovery (`find_lcg_rng_seed` in `src/patching/wiinetsearch.cpp`), dynamically finding NSMBW's global RNG seed `0x80429f44` (`mRnd`) and placing it in `ctx->rng_addrs[0]`. Also fixed `wnet_in_outage()` in `runtime/wiinet/wnet_hook.c` to measure outage duration by hardware timebase ticks rather than `cur_frame` so simulated outages recover cleanly after stalling.
  - Fault injection test (`fault 1 240`): host caught mismatch at frame `240` (`desync=1`, `dl[0]=0x09b6753a`, `dp[0]=0x09b7753b`) and stopped both consoles (`guest stop=1`).
  - 5-minute NSMBW stability test (`--duration 300`, `outage 8500 30`): reached World 1-1 (`frame 6559`) and stayed in step through `frame 25372`/`25373` (`422` checkpoints, `0` desyncs, `rng=0x19bc4fc4`, `ldig=0x2c0e6815`, survived the 30-frame outage at frame 8500). Visually verified `nsmbw_14_world_1_1_idle_h/g.png`, `nsmbw_17_both_moved_h/g.png` (`Everyone Lost!`), and `nsmbw_18_longrun_end_h/g.png` (`Mario x04` in bubble over `?` block, `Luigi x05` by castle path, clock `390`, score `00000200`) match identically on both screens.
- **2026-12-15 (Step 4: bandwidth measurement and tuning)**:
  - **Before optimization** (`delay 8, batch 7`, immediate flush on background DI read count change, 2-frame stall retransmit): `IDLE_BW` in World 1-1 measured `12 pkt/s, 318 B/s` (with `loss 9`: `15 pkt/s, 391 B/s`), active movement `11-35 pkt/s, 201-990 B/s`, cumulative to frame `6555`: `1,431 packets / 37,165 bytes`.
  - **Optimization**: stopped early packet flushing on background DI read-count increments under `WNET_FLAG_LOW_BW` (`runtime/rtwnet.c`, keeping immediate flush on controller input changes), relaxed stall retransmit backoff to 4 frame-times (`runtime/wiinet/wnet_hook.c`), and raised default cadence to `delay 9, batch 8` (`runtime/rtwnet.h`, `wii/hooks/wiinethook.hpp`).
  - **After optimization** (with `OSGetTick`, `__OSGetSystemTime`, and `OSGetTime` all hooked `['0x4963afb8', '0x4963afe8', '0x4963af38']`): `IDLE_BW` dropped to **`8 pkt/s, 254 B/s`** TX & RX on both consoles (`8 pkt/s, 184-254 B/s` during light World 1 play, `31-32 pkt/s, 905-913 B/s` during rapid button mashing), cumulative to frame `6555`: **`957 packets / 27,126 bytes`** (`-33%` packets, `-27%` bytes). Unit tests in `tests/wiinetplay_tests.cpp` (`wiinetplay` and `hook` targets) pass after edits.
