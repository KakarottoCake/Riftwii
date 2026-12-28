# GameCube controller sync

This page covers RiftPlay for GameCube games. The menu calls the feature
RiftPlay, and the code and these pages call it netplay.
[RIFTPLAY.md](RIFTPLAY.md) lists the games that work.

In the first tests, on December 15, 2026, Mario Party 4 matched on four Dolphins
through update 17,760 (fingerprint 3942580601), and on two with two players
each through 22,140 (3989385320). A Sunshine spectator matched the host
through the intro, the first Shine, Save and Continue, and four minutes of
host play in Delfino Plaza (1,100 checks through update 66,000, fingerprint
537303496). On December 18, Mario Party 6 between a real Wii and Dolphin
stayed in step from start to end over Wi-Fi (see `slack` below). Two real
Wiis together, four consoles on real hardware and internet connections
remain untested. Games
without a recognized update loop can now try the standard GameCube
controller routines. The paired tests below list how far each got.
Mario Kart: Double Dash!! (RVZ) ran its demo for 20 minutes without a
mismatch report. A race with players driving is not checked at a held
update yet (see "Comparing two consoles at one update").

## Design rules (GameCube and Wii)

RiftWii's netplay runs the same game on every Wii and sends only what the
players press. Each console must then make exactly the same choices from
the same inputs, frame after frame. These rules say how to keep it that
way. They apply to GameCube netplay (this page) and Wii
netplay ([WIINETPLAY.md](WIINETPLAY.md)) alike.

They come from two places: playing recorded inputs back on a real console
(the way tool-assisted speedruns are verified), and how emulators such as
Dolphin do netplay. They are ideas only. RiftWii writes its own code and
copies no replay tool's or emulator's source.

### From replaying recorded inputs on a real console

1. **Advance on the game's own reads instead of a timer.** A replay device
   moves to the next input when the game reads the controller, not on a
   clock. That is why it survives slowdowns and skipped frames. Our gates
   are at the game's controller read or video wait. An "update" is one
   time the game asked, not one sixtieth of a second.
   Excite Truck broke this rule through us: after an update made by its clock reads, its next controller read was another update only when a TV refresh had passed, so a slow frame gave one console an update more and the trucks drifted apart. That read now always belongs to the update before it (`wnet_read_same_update`).

2. **Every source of real time has to be shared.** A replay fixes the
   clock and the start-up state, not only the buttons. Anything a game can
   observe that comes from real time must either be the same on every
   console or be agreed like an input. Done so far: the game clock, when
   disc reads finish (released at agreed updates) and the TV field
   (`VIGetNextField` answers from the update count). The opposite case: the
   SDK's graphics reset times the chip itself, so its clock reads stay real
   and don't count toward an update (`wnet_clock_reset_read`). Still open: when the
   sound interrupt or another thread adds a request to the disc queue.
   Before calling a game fixed, ask what else it reads from the hardware's
   timing: the retrace count, the beam position, the time base, the sound
   position, ARAM transfers, Wii Remote report timing.

3. **Fixed timing beats fast timing.** Replays make a disc load take a set
   time instead of a real one. When a hardware event's timing can't be
   shared, make it a fixed function of the update count, or agree on it
   over the network, even if that is a little slower.

4. **Record where it goes wrong.** Replay tools log
   how many times the game polls the controller each frame, which points
   at the exact frame a replay went wrong. Our read records do this for
   disc reads. When a new split appears, add a record for the event you
   suspect (controller polls, sound interrupts, retrace waits per update)
   rather than guessing.

5. **One console is predictable, but two are not.** On one console the
   processor, video and sound share one clock, so a replay only fights the
   disc. Two consoles have two clocks that drift, so their sound and video
   interrupts fall at different points between updates. Never assume a
   hardware interrupt lands in the same update on both consoles.

6. **Compare at the same point.** A screenshot is the last frame drawn and
   can be a frame or two apart between consoles. Judge "the same" only by
   holding both consoles at one update (`test_hold`, test builds only) and
   comparing pictures and memory, and say which memory differs: frame
   buffers, display lists, stacks, timers, sound, or game objects.

### From Dolphin's and other emulators' netplay

7. **Check that everything matches before starting.** RiftWii checks the
   game and the build. It must also check the mod pack: a Riivolution pack
   that differs by one file splits the session. Each console sends a short
   fingerprint of what it is about to apply, and the host refuses to start
   on a difference and tells the players in plain words.

8. **Share the starting point.** Same save (the host's), same clock, same
   settings on every console before the first update. Anything that seeds
   the game at start-up comes from the host.

9. **Only the host changes the delay, at an agreed update.** A later
   option: the host plays with no added delay and the guests carry it, for
   one-against-many play or uneven connections.

10. **No rollback.** An emulator can rewind to a snapshot and replay, but a
    real console can't. Our answer to lag is a small fixed delay and
    pausing. RiftWii doesn't guess inputs.

11. **What makes emulator netplay easy is what we lack.** In Dolphin the
    disc, sound, video and processor run on one emulated clock, so only
    inputs need sharing. On real consoles each runs on real time, and rules 2
    to 5 are how we make up for it.

## Playing from the menu

Open a game's page and choose **RiftPlay** (between Play and Mods). One
console picks **Host a room**, and the others pick **Join a room** and either
choose the room under "Rooms on your home network" or type the host's
address (the host's room shows it). **Watch** joins with every controller
off. The room lists each player, their controller and ping, and checks
that everyone has the same game, revision and mods. The host sets
Button delay (Short, Normal, Long: `slack` 2, 4 or 8 for GameCube, while Wii
games keep their tuned 9-frame minimum on Short and Normal and add 4
frames on Long), how many controllers
each console brings and whether watchers may join, then presses **Start
game**. Every console writes the `netplay.txt` below at the same moment,
shows which controller to use for three seconds and starts the game.

Every console starts from the host's save. For Wii games the host plays on the game's SD save (copied from the Wii first when there isn't one, unless the game's Saves is *SD, fresh start*), which is sent during the setup (a few seconds for a big one, nothing when a guest still has it from last time) and the others play on a copy in `sd:/riftwii/netplay/save/<GAME ID>`, and their own saves aren't touched. After the game, a guest is asked once whether to keep that copy as the game's SD save or delete it. A Wii room's host can pick **Saves: Fresh** instead, so everyone, the host too, starts with no save ([WIINETPLAY.md](WIINETPLAY.md#6-saves-everyone-starts-from-the-hosts-save)). The exception is a Wii pack that keeps its own saves: each console then plays on, and writes to, its own save for that pack. Every console's Wii game also gets the host's language and TV shape. A console that can't be given them stops the launch ([WIINETPLAY.md](WIINETPLAY.md#7-settings-the-hosts-language-tv-shape-and-miis)).

The host can take anyone out of the room: **Remove a player** (-) lists the
others in it. The one picked is told so, and the room refuses its address
until it closes. Two Wiis in one home share an internet address: the others
already in the room stay, but one that leaves can't come back to it. The room
remembers the last eight addresses, and a ninth lets the first one back in. A
new room starts afresh.

## Room codes

A room asks the meeting server, `meet.riftwii.com` (UDP 53781), for a code
and shows it, like `KART-42QX`. A friend in another home picks **Join a
room**, then **Room code**, and types it. Nobody forwards a port. The code
only finds the way: the server tells each console the other's address, and
both send to each other until their routers let the packets through. The
room and the game then go straight between the consoles, protected as
below. The server never carries them. Codes are not listed anywhere.

- All of it uses the room's own UDP socket, because a router opens the way
  for that port only. `RoomCode` in `plugins/netplay/session.cpp` runs the
  client GameCube LAN rooms use (`src/net/meet.cpp`) with mode 2 (netplay).
  The server's messages are at most 256 bytes and start with `RWBA`, and a
  room's are always longer.
- The server learns the game's ID and revision, a number made from the
  mods, and this console's address. It refuses a code for another game,
  revision or set of mods before the two consoles talk.
- The host's place at the server is kept while the room is open and given
  back when it closes or starts the game. A guest gives its place back as
  soon as it is in the room. When the server can't be reached, the card
  says so and the room works by address. A host asks again 30 seconds
  after its request, or the look-up of the server's name, failed, and
  after the server closed its room.
- `netplay.txt` gets the address and port the packets really came from, so
  a router that gives a console another outside port should work, as long
  as it keeps giving that one. The game opens the same local port again,
  and the consoles send to each other first during the setup.
- A network can give a console a new outside port or address while the
  game runs, as phone hotspots do. The other console then follows it: a
  packet that opens with a player's key came from that player, wherever it
  came from (`gc_net_open`, and `wnet_open_packet` in Wii games). This
  needs the packets to get in. A router that lets in only what comes from
  the exact address and port its console sent to still keeps them out,
  unless RiftWii (UPnP) or the player opened the port on it.
- A new port during the setup still ends the setup, as that goes by the
  address. Only simulated homes (`tests/netcrypt_tests.cpp`) and two Dolphins
  behind one router have run so far.
- It can't work when a router uses another outside port for every address
  it sends to (a "symmetric NAT", as on some mobile and shared
  connections). The guest is told to join by address after the host set up
  internet play, and the host's card says a friend could not connect.
  There is no relay.

## Joining by address

A friend outside the home network can also join by the host's public
address, and the host's router is asked to open the port (UPnP or NAT-PMP).
Closing the room closes it. A game can't, so the port is noted in
`sd:/riftwii/open-ports.txt` and RiftWii closes it the next time it starts,
or the router does after 8 hours.

When the router doesn't open it (UPnP off, as on many Xfinity gateways),
the address card shows **Set up internet play**: in a room with a code only
once a friend couldn't connect with it. Its guide shows the UDP
port and this Wii's local address to forward in the router's settings,
then offers **Check again** (asks the router once more, say after UPnP was
turned on) and **I've forwarded it** (for routers that never answer). After
the second, the card shows the public address marked "If the port is
forwarded". When the router didn't give that address, the room looks it up
once: `https://api4.ipify.org/`, then `https://ipv4.icanhazip.com/` if the
first fails. Those sites only learn the address the request comes from,
and the answer is kept only if it is one dotted public address
(`public_ipv4`), and the log shows its first two numbers.

RiftWii can't check the public address the card shows. It is what the
router (or the look-up site) said, and a router behind another one names an
address nobody outside can reach. If friends can't join by it, compare it
with what a "what is my IP" page shows on the same network.

A `netplay.txt` only steers a launch that came from a room. One left on
the card by an earlier session is ignored, with a line in `boot.log`, so a
later plain Play is never netplay by surprise. A file alone cannot start
a protected session: the room also hands over keys in memory.

GameCube netplay runs through its own `gcnet` add-on (`gcnet.<version>.rwp`,
next to the other plugins in `apps/riftwii/plugins/`), while normal GameCube
launches use the `gamecube` add-on. Features netplay cannot use (real or
external memory cards, Broadband Adapter LAN play, Triforce arcade, and
multi-program or bonus-disc launches) are omitted from `gcnet` and refused
cleanly if requested ([PLUGINS.md](PLUGINS.md#the-gcnet-plugin)).

## What the room protects

The host and each guest or watcher make a fresh key when they meet
(X25519, then HKDF-SHA256 over the shared secret and both messages).
From then on, RiftWii encrypts and checks each message with
ChaCha20-Poly1305 before reading it. This includes the room controls,
pack checks, saves, settings, controller input and acknowledgments.
There is no unprotected fallback. Use the same build on every console.

Each direction counts sends separately, including retries. The room,
setup and game use separate ranges. A bad tag cannot move the count
forward. A duplicate or an older packet is dropped like a lost packet,
and the sender repeats anything still needed. In play the count replaces
the fixed first four bytes and the check adds 16 bytes. Room and setup
messages keep their whole header and add 20 bytes instead.

Only play with people you trust. Discovery, the first greeting and
reply, and refusals are public. They can reveal names, addresses and
game details. There is no identity check against someone who intercepts
and replaces the initial exchange. People on the network can still see
packet sizes and timing, delay traffic or block it. A guest can read
the save sent to them. The keys do not go in `netplay.txt`.

## Playing by address

Use matching builds, the same game and revision, a single ISO or RVZ and
equal memory card sizes. The host sends its game save to each guest, up to
eight chunks per request. Setup times out after 90 seconds without progress.
The host repeats the final settings until every guest confirms.
The room writes `sd:/riftwii/netplay.txt` on each console. Example host:

```text
role host
port 53790
peer 192.168.1.21:53791
seats 1
```

Example guest:

```text
role guest
port 53791
peer 192.168.1.20:53790
seats 1
```

The host can add `slack N` (1 to 9, default 4): the frames of controller
delay added on top of the measured travel time L, with the total capped
at 12 frames: delay D = min(L + slack, 12). With 10 frames of travel and
`slack 8`, D is 12, so only two frames of the slack apply. The slack is the
room a late or lost packet has before both games pause: a console waits at
most a third of it before sending (it sends every 1 + (D - L) / 3 updates,
in whole updates, and each packet also repeats any samples not yet
acknowledged) and keeps the other two thirds for Wi-Fi hiccups. More slack is
smoother but the controls answer later. On a home network the default gives
a delay of 5 frames (about 83 ms) and about 30 packets a second each way.
`slack 2` feels quicker, `slack 8` suits a slow or busy Wi-Fi link. Guests
take the host's value. (Earlier builds sent every D - L + 1 updates,
about 12 packets a second: the batching used up the whole slack, so any hiccup
paused the game, as a real Wii to Dolphin Mario Party 6 game over Wi-Fi
showed.)

Replace the addresses and UDP ports with the other console's. List one
`peer` per guest on the host (up to three). Guests list just the host.
The host takes the first seats, then guests in arrival order, four players
in all. Plug controllers into ports 1 through `seats` on each console.
Other ports are off. Use `seats 0` to watch. The console still exchanges
timing and read confirmations. For a remote guest the host asks its router
to open the port using UPnP, then NAT-PMP if needed. A router can change the
guest's source port: a `peer` line needs the port the host sees, which the
room fills in by itself.

A room also writes `peer_seats 1 0 2` on a GameCube host: the controllers
each guest had in the room, in the order of the `peer` lines. The start stops
if a guest asks for another number.

## How other games synchronize

The loader prefers the three tested layouts: Mario Party 4's update and
controller callback and the two controller managers used by Sunshine and
Double Dash. Otherwise look for `Netplay uses SDK controller reads` in the log.
This still requires recognizable controller, clock, video and disc routines.

The first game thread to read controllers waits for shared input on each
read. If an interrupt samples controllers, it cannot wait for the network.
It collects local input and returns the last agreed input instead. The game
thread then exchanges input when it waits for the screen to refresh. Other
threads use the same input without advancing the session. A game that never
returns to that wait can stall. Several reads per game update can increase
traffic, and a screen refresh need not correspond to a game update.

Every 60 updates the consoles compare controller and disc histories,
including completion counts and delivery updates. Without a known game
loop there are no game-specific random numbers or loop counters to check,
except in a game whose random stir loop the loader finds (below): there
the SDK's `rand()` state is compared too. Equal fingerprints alone cannot
prove equal game state.

## December 15 paired tests

Two Dolphins on separate cards, one controller each (spectators for Luigi's
Mansion and The Wind Waker), the guest with up to 12 ms of extra disc delay,
on that day's build. "In step" means the run's 150 seconds ended
with equal fingerprints and no report.

| Game | Exchange point | Result |
| --- | --- | --- |
| Mario Party 7 | Video wait | In step through update 8,220 |
| Soulcalibur II | Controller read | In step through 8,700 |
| Luigi's Mansion | Controller read, spectator | In step through 4,980 |
| The Wind Waker | Controller read, spectator | In step on three launches (4,020 to 5,100) after the field fix below. Before it, one launch in two stopped at 60 |
| Mario Party 6 | Video wait | In step on five launches (2,220 to 2,580) after the field fix. One 150-second run stopped at 7,320 |
| Mario Party 5 | Video wait | Past start-up on every launch after the field fix, but stopped at 1,500, 2,100 or 4,200 on four of five runs |
| Super Monkey Ball 2 | Controller read | Stops during the opening movie (240, 900 or 1,080) |

**Soulcalibur II into a match (December 20).** Two Dolphins played VS
Battle from the memory card prompt through character and stage select into
three rounds, in step through update 19,140 (319 checks). Three things were
in the way:

- Its music and movies come from two CRI archives, `bgm.afs` and
  `movie.afs`. The player refills its buffer by how much each console has
  played, so the opening movie's fifth piece was 370,688 bytes on one
  console and 362,496 on the other. `.afs` reads are local for this game
  (the per-game list in `gcnative.cpp`), and the fights' data is in `root.olk`
  and stays shared.
- Its main loop keeps calling a function that draws `rand()` and refills
  its Mersenne Twister until a video retrace callback moves a byte flag:
  about 8,800 draws an update, and as many more as each console waits for
  the other. The two random states parted before the first fight (a
  different sound bank loaded on each). Even one call a pass parted them,
  as the loop doesn't run exactly once an update at start-up. The loader
  finds the loop (`find_gc_random_stir`) and leaves the call out, so the
  random numbers move only when the game's logic draws them, from the
  seed the shared clock gave both consoles.
- The same wait could hang. Netplay runs the retrace callbacks once an
  update. When this update's ran during the frame, before the loop noted
  the flag, the loop waited for one that only the next update brings (the
  host stopped at character select, the guest timed out). The loop now
  waits until `retrace_done`, the update whose callbacks have run, equals
  the current one.

**Kirby's Return to Dream Land through its title loop (December 20).** Two
d2x Dolphins (the disc image is too big for a Gecko card) ran the title
screen and its demo movies, in step through update 32,880 (548 checks).
Three things were in the way, all on the Wii side:

- Both consoles stopped on the game's crash screen ("Non-recoverable
  Exception 7") as the first scene after the title loaded. Every thread
  slept, the alarm interrupt read the clock, and the clock hook handed the
  held disc read back right there, before the interrupt had made its own
  context (MSR RI still clear). The game's callback copies the read with
  floating-point loads, a fault the SDK can't recover from at that point.
  The clock hook now hands reads back only with RI set
  (`wnet_clock_may_hand_over`).
- Its movies (Mobiclip `.mo` in `mov/`) counted as shared reads: the
  host read its opening movie one held read every two seconds, the
  guest's player never started. Movies (`.mo`, `.thp`, and since Excite Truck Bink's `.bik`) now play at each
  console's own pace like `.brstm` music (`set_wiinet_music`).
- Netplay's wait for the next retrace was a busy loop at the game
  thread's priority. The guest's game thread read the controller again
  before each retrace during the movie, so the movie thread below it
  never ran. The wait now sleeps on the queue the game's own
  `VIWaitForRetrace` sleeps on (found with the retrace counter). Growing
  the netplay context for those two addresses also showed that the
  blob's assembly kept its own copy of the context size: both now read
  `runtime/wiinet/wnet_layout.h`.

**Start-up split (fixed).** Mario Party 5 and 6 ask `VIGetNextField` once
at start-up and wait one more frame on one of its two answers. The answer
comes from the TV beam's position at that moment, so on about every other
launch one console waited a frame more and every later read came one
update later (Mario Party 6: read 10 issued at update 4 on one console, 5
on the other). In netplay the loader now makes the function return the
parity of the shared update count (`find_vi_next_field`), the same on
every console and changing once per update.

**Streamed sound and movies (open).** Mario Party 5 and Monkey Ball 2 read
streamed sound from the disc in requests the sound hardware's interrupt
starts on real time (18,304 and 37,824 bytes). Their deliveries are still
agreed, but such a request can join the game's disc queue before or after
a request of the game's own: in Monkey Ball 2's opening movie the host read
two sound pieces before the next movie piece and the guest after it, and
the disc histories split. Pacing those interrupts by the update count, not
real time, is the likely fix, but it is not done.

## Comparing two consoles at one update

A still from each console's window is the last frame each drew, often a
frame or two apart: a race's item roulette or an animation looks different
in two stills even when the games agree. To compare, the test harness
writes `test_hold` (in `gc_netplay`) on both consoles. Each stops at the
gate before that update, untimed, and lets go when it is cleared. Nothing
on a console writes it. A harness script holds two Dolphins at one
update, saves both stills and compares MEM1 in 4 KiB blocks. Double Dash's
demo held at update 9,211 drew the same picture on both. The MEM1
differences were display lists, the two frame buffers, thread stacks,
clocks and alarms, none of the race's own state.

## Traffic and test records

One minute of simulated 60 Hz play on the same lossless link, counting
28 bytes of UDP/IP headers per packet in both versions. Each cell is
packets per second / bytes per second, rounded. The moving test changed
one stick byte every update on both sides (`.local/rates.cpp`, 3,600
updates with all checkpoints compared). That run used nine frames of
slack and the send period of the time (every D - L + 1 updates). The
"after" columns were measured before 071791cc4, which sends every
1 + (D - L) / 3 updates, so the same slack now gives at least about 15
packets a second, and the default four about 30 (see `slack` above).

| Direction | Idle before (39d6dd8de) | Idle after (before 071791cc4) | Moving before | Moving after (before 071791cc4) |
| --- | ---: | ---: | ---: | ---: |
| Host to guest | 32 / 2,974 | 8 / 518 | 62 / 5,884 | 8 / 752 |
| Guest to host | 31 / 2,882 | 7 / 458 | 61 / 5,792 | 7 / 692 |

The host relays all players' inputs. Batches encode repeated frames and
changed controller bytes, with acknowledgments and checks on the same
packets. That measurement used nine frames of slack (a ten-update delay
on a short link), while the default four gives five. One idle second
in `.local/t5-22match.log` measured 7 packets / 491 bytes each way including
28 bytes per packet for UDP and IP. The earlier 30 / 1,949 and 29 / 1,885
payload samples were 2,789 and 2,697 bytes with headers. During four-console
play `.local/t5-hub.log` recorded 39 sends / 2,766 bytes and 26 receives /
1,782 bytes at the host in one second, summed over three guests. These are
samples, not sustained rates. With two active controllers per machine,
`.local/t5-newpair.log` at step 200 shows 7 packets each way, 511 and 515
bytes. In `.local/t5-22ports.log` the two machines saw opposite local and
remote stick pairs (32/64 and 95/127), and neither sent ports three and four.

The loader now searches for the SDK clock and both drive status functions,
not seven call addresses or module offsets. On a second status check for
the current read in one update, the game thread waits for that read's
callback before advancing. A callback that starts a new read doesn't make
the same check wait for that one too. Simple flag-setting callbacks can
also finish without another controller update.
The clock stays live for interrupts and the detected SDK range. Game code
calling the patched functions, including from loaded modules, sees shared
time. Inline clock reads and other SDK layouts are not covered.

A game that keeps its own video field count is handled separately. When no
controller manager, sampling callback or periodic pad alarm fits, the loader
finds the two calls in the SDK's VI interrupt handler that run the game's
pre and post retrace callbacks (`lwz r12, slot(r13); ...; mtlr r12; blrl`,
only inside that handler, only when nothing between the load and the call
changes r12, and no more than two such calls) and sends them to a stub. From
the first agreed update on, each callback runs at most once per update and is
passed the agreed update number. Before it (while the update number is still
zero) every field runs them with the SDK's own count, as without netplay. The
callback's function pointer is read from the game's small-data slot, because
the MEM1 veneer uses r12.
Hardware waits and the SDK's own retrace loops keep the real field word.
F-Zero GX counts its fields in the post retrace callback this way. Mario
Power Tennis copies the SDK retrace count into game state in its main loop,
and the loader finds that main loop (a saved copy compared after the count, the
wait between them, and the store back) and keeps the agreed update in the
saved word, so its loaded-module wait loops advance together. The stub and
the finder are in `runtime/gc/gc_entry.S`, `runtime/gc/gc_rt.c` and
`src/patching/gcnetsearch.cpp` with host tests in `tests/gcnetplay_tests.cpp`.

Sunshine (`GMSE01`) uses a controller manager rather than the sampling
callback. Its multiply-and-add generator accesses `8040ce30` in this build,
and the loader finds the instruction sequence, not that address. On the first
attempt the host delivered 16 reads before update one and the guest only
one (`sun1-*.txt`). The first wait now holds reads as soon as the controller
thread enters, even though the update number is still zero. Both screens
show the plane in `.local/sun2l-0.png`. Guest jitter was up to 12 ms.
That run took eleven updates per consecutive read. In the controller
manager path, a contiguous read started on the previous chunk's delivery
update now waits for local storage at the next update. A new stream still
uses the shared counts. `.local/fastintro-host.txt` shows one update per
movie chunk. `.local/fastintro-151.png`, `air3-0.png` and `air13-0.png`
show both screens on the airstrip, swimming and back on the runway. The
guest had zero seats. During movie loading, one second at update 7,800
cost the host 7 packets / 1,151 bytes sent, 6 / 977 received. The idle
target does not describe heavy loading. The guest watched the host clear
the airstrip (`shine4-0.png`), save on the test card and enter the plaza
(`trial-240.png`). `.local/plaza.log` sampled both machines every five
seconds for 245 seconds of host-only stick and button input. At the end
both had compared update 66,000 with no mismatch (`plaza-245.png`).

The PowerPC build puts 557,760 bytes of session data (including 524,288
bytes for reads) and 3,584 bytes of socket state in MEM2. The release
runtime is 91,008 bytes, the test runtime 92,672. Only the 2,820-byte front
of the blob is copied into MEM1, 2,880 with alignment and scratch space,
while `main` at 57999536f places its whole runtime there. Release and test DOLs
were 2,738,528 and 2,755,712 bytes. Their GameCube plugins used 351,936 and
355,040 bytes of the 393,216-byte plugin area. All 261 host tests passed.

## Earlier runs (historical, not setup instructions)

## Baseline (first run)

The paired Dolphin capture `.local/final.txt` shows updates 54,055 and
54,057, 900 comparisons each, no mismatch, and 260 counted reads each.
At 54,000 both reported 3094376531. Guest disc jitter was 12 ms. The
last one-second sample was 12 sends / 396 bytes each. The first run's
commit notes about 13–15 packets/s. Delay four, period four left only one
frame for delivery. Test plugin/GC blob/DOL: 412,764 / 87,136 / 2,748,896
bytes. Release: 403,556 / 81,760 / 2,716,576 bytes.

## Frame boundary

Mario Party 4, US revision 1 (`GMPE01`): the main loop calls 8002e910 once
on the path to updating game logic, before consuming the pad tables. The
sampling callback at 80005cb4 calls PADRead from interrupt context. Waiting
there would prevent alarms, including the disc and network worker, from
running. Gate the main thread instead and sample once per admitted update.
Leave the hardware time base running for IOS, audio and alarms.

The disc executable initializes the word at 801d342c to 0000d9ed.
80005a30 advances it by multiplying by 1103515245 and adding 12345. The
only direct store to that small-data offset in the main text is in this
generator. But three other paths mix its result with the low time-base
word (80032624, 800326d0, 800327a4), and 8005fb04 seeds another generator
directly from the clock. Those four calls and the two save timestamps use
a shared clock derived from the host card header plus 1,012,500 ticks per
update. Leave the generators intact. Loaded modules may have other sources.

## Transport

RWBA packet kinds (5 is LAN play's Check, see GCNET.md): 1 for LAN greetings,
2 for Ethernet bundles (both version 1), 3 for controller data (version 2, and version 1 controller packets
are refused) and 4 for setup. After a warm-up echo the guest times eight round trips
before copying the host card. Allow half the minimum plus the full spread,
rounded to the next 60 Hz frame (L). Reject travel above 12 frames. Use
D = min(L + slack, 12), period k = 1 + (D - L) / 3. The first unsent sample must
leave after at most k - 1 more samples, leaving two thirds of D - L for late
packets. While the game waits at the gate for input, the console looks for
it every 2 ms. Send changes immediately with one
frame or less to spare. Lost packets and missed deadlines stall the game,
and nothing is predicted. Frame numbers start at one. The initial delay is neutral.
Repeat unacknowledged
samples only. Each batch starts from the last acknowledged state, retained
in a 32-slot ring. Idle frames still need positive confirmation: silence might
mean a lost button press.

Delay stays fixed in play. For a future one-frame change the host proposes
a sampling boundary F at least two windows ahead. Every player must confirm
the old delay, new delay and F before a commit. Pause at F without the
commit. Through F-1 use the old mapping. For 4 to 5 repeat the last pad at
F+4 and use sample F at F+5. For 5 to 4 discard sample F (sample F-1
already owns F+4). From F+1 use the new mapping. Never rewrite sent input.

## Checks and reports

On each 60th update, each console takes its check snapshot right away and
keeps playing instead of pausing for a round trip. The consoles have 24
updates to compare that snapshot and trade verdicts, which covers even the
longest allowed connection (12 updates each way) without a hitch. If either
verdict is still missing 24 updates later, the game waits there so the
check finishes before the next 60th update reuses the single snapshot slot.
If a check finds a difference, every console stops as soon as it learns of
it, and both the message and the saved report still name the 60th update
where the snapshot was taken. The short 32-bit fingerprint can
collide. The full comparison also checks the three generator words verbatim,
the main loop counter (801d3a54, incremented at 800059dc–800059e4),
separate running 32-bit input and disc digests, the completion count and
an independent 32-bit digest of both streams in order. This gives each
history two lanes, separate from the packet's authentication tag. The decoded input header is
32 bytes, plus 32 when it carries a checkpoint digest, which repeats until
replaced. A host stop is verdict 2,
and the guest also checks locally so a missing verdict cannot allow progress.
The histories include frame numbers, so swapping two completion times can
be visible even when the count agrees. This is not proof of identical RAM.
No scan of stacks, audio, video, IOS buffers or loader memory. The host
compares one digest per console (a watching console sends one too, with no
seats) for that exact frame and ignores duplicates. It keeps the mask of
differing fields in its own report and sends every guest the stop verdict
when any console differs, so every console stops and records that check's
update.

The test switch accepts `loss N` (discard every Nth send), `outage MS F`
(stop network service starting at F), `lag MS` (vary the wait before a
send up to that limit) and `fault TYPE F`. Set one fault or outage per run.
Fault 1 advances the first generator, 2 holds the next eligible guest read
at a live update gate for one extra update, 3 flips
a byte in the third generator. A quarter second at a blocked gate records
the missing player, and ten seconds ends the wait. The reserved SD file
`riftwii/netplay/desync.bin` is 4096 bytes, big endian. Read four words
(frame, difference mask, waiting seat, timed-out seat), then local and peer
sets of eight words (three generators, inputs, disc, count, loop counter,
combined history). Mask bits 0–2 identify exact generator differences,
3 inputs, 4 disc, 5 loop counter and 6 combined history. Offset 80 holds
180 pairs of ten-byte pads indexed by frame modulo 180. Offset 3680 holds
32 triples (frame, disc offset, length) indexed by zero-based completion
modulo 32. Offset 4064 holds the text reason. Copy it before relaunch.

## Asynchronous work

| Source | What the game can see and what remains open |
| --- | --- |
| Disc | Each console sends its completed read count with its input. Normally both counts must include a read before the game receives it. Reads up to 512 KiB wait in a staging buffer. For larger reads only the callback waits. The SDK controller fallback checks a worker's completion routine for the instruction that passes the DVD wait queue. Those blocking transfers finish locally, while other background requests go through the shared count. Blocking reads, repeated status checks and simple flag callbacks can finish between updates. The direct manager also allows consecutive chunks of a stream at the next update. |
| Audio, DSP, ARAM | The disc file table identifies music, sound and movie files by their names even on a seek into the middle: ADX, PDT, SSM, HPS, AST, STR, IDSP, H4M and THP (and `.dat` for Kirby Air Ride, `.afs` for Soulcalibur II: a per-game list in `gcnative.cpp`). They stay out of the read count and both hashes, so each console reads them at its own pace, but a movie's end can still change the scene, on each console in its own time. Playback positions, interrupts and DMA completion remain local. Games that branch on them need more work. |
| Memory card / EXI | Every player starts from the host's save: the host always sends this game's own card, `sd:/riftwii/gc/cards/<GAME ID>.raw`, even when the Memory card option picks the shared card or a named one (the log says so), and a host without one formats a fresh card first. The guest plays on `sd:/riftwii/gc/test/guest.tmp`, and its saves there are thrown away at the next netplay launch and its own card is never opened. The guest's requests carry its card size, and the host stops with a log line when the sizes differ. The game-thread gate waits for pending card callbacks, and between two updates none arrive (`gc_net_card_due`), so every console sees a card operation end at the same update. A game that waits for the card without making updates gets its results after four fields. Before that Mario Party 4 could accept a file selection on only one console in a Dolphin/Gecko pair, and that pair has not been run again. |
| Clock | Patched game calls use the shared card seed and update number. Interrupts, SDK waits and direct hardware clock reads still use local time. |
| VI and pads | Screen refreshes continue during waits. The Mario Party 4 layout runs its sampler once per agreed update. The general path leaves interrupt sampling in place. When the SDK fallback found the VI handler's callback calls (above), a game's own pre/post retrace callbacks run at most once per agreed update, so a field counter the game keeps in one (F-Zero GX) follows the update number, while callbacks in other games, or at call sites the finder doesn't recognize, still run on local fields, and Mario Power Tennis's main loop saves the agreed update as its retrace count instead of the local field. The SDK's own retrace polls and waits keep local fields. |
| I/O worker and alarms | Interrupts run between checks. Storage and network delays can lengthen a wait, but only counted disc callbacks have a host fence. Other callbacks can still affect logic. |

## Milestones

1. Two consoles through a complete session with deliberate differences detected.
2. Four consoles with loss and jitter on one link.
3. Real Wii performance, interrupts, memory use and Wi-Fi.
4. Internet play, regional latency, adaptive delay, timeouts and long sessions.

## Open problems

**Real hardware:** one real Wii against Dolphin (Mario Party 6, December
18) stayed in step, but it stuttered over Wi-Fi until 071791cc4 kept two thirds
of the slack for late packets. Two real Wiis, four consoles and internet
play still need testing.

**Milestone 1 is mostly there.** Two consoles stayed in step through the
opening, a board, a practice round and a full minigame, and the
deliberate-difference and outage tests pass on the same build (below). Not
yet shown: a whole party to its results screen. The test driver only
presses A, Start and the stick, so it wanders into menus rather than
finishing a party.

- Super Smash Bros. Brawl's RiftPlay button points to Brawl Online (its 16 MB save doesn't fit in memory to be shared).
- Mario Kart Wii's RiftPlay button points to RiftWFC. Wii games with their own online play are lower priority for netplay.
- Players must use identical pack files. The pack check catches different packs, options and sizes. It misses files of the same size with different contents.
- The shared clock cannot cover games that read the hardware clock directly.
- A guest whose card differs in size from the host's stops the host with a
  log line, but the guest only gives up after 90 seconds without progress.
- A timeout at a non-checkpoint can leave the two update numbers apart. The
  wait message is in the in-memory report, not a screen overlay. Return to
  the loader depends on the launch path, and a failed return leaves the game
  stopped.
- Real Wii timing, Wi-Fi, SD writes, interrupts and controller adapters
  need two consoles. No real Wii measurements were made.

## Third-run evidence

How the opening went wrong, from per-read records on both consoles (when
the game asked, when the read finished, when the game was given it) and per
gate records (who waited, how long, how many reads were issued meanwhile):

1. The old rule waited for the host's read count. A guest that had not yet
   asked for the host's next read could never match it, so the strict gate
   stalled, and letting it pass gave different completion updates.
2. With the count-in-the-input rule, both consoles gave the game each read
   on the same update (272 reads matched, read by read), then the host
   stopped coming back to the gate after update 1682. Its main thread was
   running, not sleeping: Mario Party 4's file loader (0x80009080 and
   0x800091dc) starts a read with no callback and spins on its status. The
   read had finished but is only given out at a gate, which the spinning
   thread never reaches. Two Dolphins stopped at update 11840 on read 654
   (64 bytes), identically. Switching both places to the SDK's blocking read
   fixed it, as the five flag loops before.
3. Thread list at a later stop: only the main thread (priority 16) and one
   priority-8 thread, both sleeping normally, so the gate does not starve a
   loading thread in this game.

Runs (guest disc delayed by up to 12 ms a read, loopback):

- `advance-6.log`: 89,100 updates, 1,485 fingerprint comparisons, all equal,
  and 665 reads each, every one given out on the same update. Ended on the
  Manta Rings rules screen, which wants Start rather than A.
- `party2.log`, continuing the same session: practice round, the full
  Manta Rings round (identical positions and scores on both screens), then
  the board's settings menu. 136,057 updates, 724 reads, no difference.
- The largest read was 524,288 bytes, the game's own chunk and exactly the
  staging buffer. Bigger reads now skip staging instead of failing.
- `advance-7.log`, final build: 71,927 updates, 1,198 comparisons, all
  equal, 606 reads (stopped by the time limit).
- `v3-fault-1-180`, `v3-fault-3-180` (a changed random word, a changed
  memory word, on the guest at update 180): both consoles stopped at 180
  and both SD reports say "out of step at frame 180".
- `v3-outage-3000-120`: both stalled at 120, resumed, and matched at 600,
  with no report. `v3-outage-13000-120`: both timed out at 120 and the reports
  say "player 2 timed out" (host) and "player 1 timed out" (guest).
- Saves: the host's card holds `MARIPA4BOX0`, the guest's own card
  `MARIPA4BOX1`. After a session the guest's temporary card holds
  `MARIPA4BOX0` and matches the host's card except the first 12 bytes of
  the header, the serial each console's card is given. The guest's own
  `GMPE01.raw` is unchanged (SHA-1 94cd1a2e60b9 before and after).

## Second-run evidence

Two Felk Dolphins used separate SD images, bridges 55748/55749 and UDP
53790/53791. The guest added up to 12 ms of disc delay. Local captures
are under `.local/` (ignored, not release assets).

- `second-party.png` shows Mario and Peach chosen on different machines.
  This intermediate build matched 211 checks through 12,660, then stopped
  both at 12,720. The two SD records showed the same 18,304-byte requests
  at 12,691 versus 12,692. The host now freezes completions after publishing
  its fence until admission. A full party and multiple minigames remain unverified.
- `v2-fault-1-180` and `v2-fault-3-180`: both SD files said “out of step at
  frame 180” on the injected frame, masks 1 and 4. The third word was 0 vs
  0x01000000. A synthetic disc digest change was detected in an earlier
  build, but that is **not** a delayed callback. The real late-read switch
  did not find an eligible gate before the opening stalled. The host test
  exercises a 17→18 completion and checks both digest lanes.
- `v2-outage-500-120` and `v2-outage-3000-120`: both resumed update 120,
  and both matched 2045609759 at 240 after 0.5 s and 3002122371 at 180 after
  3 s. Later load gates still stalled. With 13 s off, the first matrix
  recorded both at 120 and both SD files named the timed-out peer. These
  outages deliberately start at a checkpoint, not an arbitrary update.
- `strict.txt`: dropping every 17th send with an 8 ms lag setting matched
  through 240, then stalled on the logo. `gate-title.txt` on the later
  build matched 143 checks through 8,580 (218472469), then timed out at
  8,620 vs 8,617 with 99 vs 95 reads. Do not treat that as successful play.
  Four more boots (`advance-1.log` through `advance-4.log`) stopped on the
  Hudson logo. All four matched through 240, then the host reached 45 reads
  while the guest still had 25. The last stopped at 285 vs 282. The current
  build therefore cannot reliably get through the opening, even on loopback.
- One guest probe range was 81,023–202,523 ticks: L=1, D=2, k=2. The 3 s
  recovery sample measured 30 sends / 1,949 bytes host and 29 / 1,885 guest
  in a second. Dolphin reported about 88–89 ticks per ordinary update and
  peaks of 109 for the measured pad/checkpoint section, excluding callbacks,
  network and report I/O. These are not hardware costs.
- Test plugin/GC blob/DOL: 416,324 / 89,760 / 2,750,016 bytes. Release:
  403,556 / 81,760 / 2,716,576 bytes. The test plugin occupies 390,496 of
  393,216 arena bytes. Host suite: 260 passed. Both builds and project
  rules passed. No configured formatter or linter.
