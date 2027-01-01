# Wii save states in RiftWii

Wii save states are experimental and off by default. Testing so far is in
Dolphin. [GameCube save states](SAVESTATES.md) use a different runtime.

## What the worktree builds

In an eligible Wii game's Options, turn on Save states. The older test setting
`wii_save_states = on` in `sd:/riftwii/choices/<ID>.txt` also works.
Hold - and + for a second with Down to save or Up to load. Use a disposable
Dolphin profile and card. The game uses one continuous 80 MiB
allocation at `sd:/riftwii/wii/states/<ID>.state`. Keep it private. Use only
your own states. A restart allows another save to the same file if the
size, signature and game ID match or every byte is zero. An interrupted
save can leave a file with a blank header and nonzero data. Move that
file aside before trying again.

The SD slot must be free. A disc or plain USB image can leave it free.
A game on SD needs the slot for d2x. A resident file server, a virtual
SD card or a reset request can also own it. These launches cannot use
states. USB still needs a test with d2x installed.

Each of the 1,248 blocks holds 64 KiB before packing. The runtime checks
the whole file before copying anything back, then checks each block
again on the second read. Once copying starts, a failure makes it unsafe
to resume. The runtime copies RiftWii's return stub into low memory and
asks it to launch the channel. Without the channel the stub asks the
system to restart. If IOS stops answering, a restart can still be needed.
The state remains on the card.

Sector 5 keeps the last eight actions for the next launch's boot.log.
Each entry separates the wait for a safe moment from time spent on the
operation. An unfinished load can report only the time up to the start
of replacement if the card stopped responding. Sector 4 records oversized
replies. Sectors 8 through 27 hold the request table, block lengths and
checksums. Data starts at sector 28.

The controller read, idle loop, request submission, register writer and
reply reader run through five jumps recorded in the code ledger. The first line of the
probe holds a marker, counters and the debug command word. The launcher
logs its address in boot.log. To test the same operations without a controller, the bridge can write
the command word at offset 20 from the logged counter base.

| Word | Action |
| --- | --- |
| 1 | Wait up to four seconds, show the bar and resume. Writing zero releases the hold early. |
| 4 | Read sector zero through the card handle left by the launch. |
| 5 | Write memory and registers. At value 6 the bridge can compare memory before releasing with zero. |
| 7 | Check open requests and file history, verify the whole image, then read it again to restore it. |
| 8 | Read and verify the file without replacing memory. |

The test uses its own stack. The launch opens and selects the card after
unmounting the file system, as for a reset request. The in-game code polls
the system directly while interrupts are off. The register writer gives IOS a private
copy of each of the three long-lived requests, including input and output
storage. Each output has room for 2,048 bytes. The reply reader copies
the result and at most the destination size back to the game.

The test keeps up to 64 reply addresses in arrival order. The last card
interrupt delivers one reply. Further reads from idle supply interrupts
for the rest. An unknown reply prevents a restore before the first write.
The three live requests keep their private storage across the load. Their
game addresses come from the saved table. A timed-out card request disables
further transfers for that launch so its buffers are never reused by a
second request.

The first sector is written last and read back. The register record
uses sectors 1 and 2. Each packed block covers 64 KiB of the 24 MiB
of MEM1 and 54 MiB of MEM2. The writer zeroes the part of MEM2 below
the raised arena start. The header identifies the disc, runtime and
workspace. Register return sites and saved destinations are checked
before copying memory.

## Through RiftWii in Dolphin

### Packed files

Wii Sports completed five saves with two loads each at the title screen,
then five more saves with two loads each in bowling. The Wii Remote
still moved the player and the sound buffers changed after the last load.
Kirby's Epic Yarn completed the same title test. In Patch Castle, all five
save attempts timed out. No in-level state was available to load. Kirby's
Return to Dream Land already had a branch at the controller read site
(0x8006e030) when the installer checked it. Turning off the GameCube
controller's HOME shortcut let installation proceed, but Dolphin captured
no frame through frame 6,376. With the shortcut still off and save states
disabled, the intro played. Keep save states off for this game. Neither
Kirby game has passed a load in play.

A forced failure at block 120 of the second pass in Resort put the return
stub at its entry address. The next launch reported the interruption and
loaded the same file. The isolated profile did not have the RiftWii channel,
so a return all the way to the menu still needs testing.

Epic Yarn reached the picture check in Patch Castle. The recent graphics
commands lacked the screen copy marker the check needs. The title screen
had it. Looking back up to 64 KiB for diagnosis found no additional
matching marker in play. There is no evidence that an earlier point
in that command stream would be safe to restore.

### Earlier uncompressed tests

With private requests, the two games each passed 50 more holds and ten
saves with two loads apiece. In World 1-1 Mario jumped after every load.
In Resort freefall HOME opened after every load. Playing sound buffers
changed on the world map and the Resort title screen. HOME's Reconnect
command disconnected and reconnected the emulated Remote in both games.
A fresh Dolphin process starting RiftWii loaded the same Resort file and
HOME still worked. A separate run saved and loaded using the Remote
shortcuts. The Classic Controller combination has only a host test.

The repeated runs used the version before the restart table and controller
shortcuts were added. The bridge observed 57 to 65 frames per save and
82 to 91 per load. Each of the 40 loads was followed by six samples of
the playing sound buffer and every group changed. Neither game queued
more than one reply in these runs. The multiple-reply test is on the host.

The test menu switched the option on for Resort. Play then launched
with three private requests. With button input, a load before the first
save was refused. Red pixels appeared in the video buffer. Save and
load then produced green pixels. The emulator's captured pictures did
not include these brief overlays. The launcher logs the card location
and controls. On a new test card an oversized output also requests a
record in sector 4 for the next launch.

### Before private requests

With low-level sound emulation, 50 holds resumed in Mario World 1-1 and
50 in Resort freefall. Mario jumped and Resort opened HOME afterward.
Six reads of the playing sound buffer varied after each batch.

In two World 1-1 runs every block on the card matched a checksum taken by
the bridge during the hold. Both register records matched byte for byte.
The running game read all 2,496 blocks back and verified them in each run.

Before adding private buffers, four attempts to find a safe load point in World 1-1 found 237 otherwise
suitable moments. None had matching request locations and output buffers.
The file operation counter stayed the same. Holding the Bluetooth event
reply for 278 frames left the Remote data request open across five samples,
even while pressing A. IOS could still write into the old game's memory.
No game memory was restored in those runs.

## Launch checks with the option off

With the option off, all five instructions at the proposed hook sites
matched a test build of `main` at `57999536f`, in both games. No state
marker was present. The second memory arena began at `0x90000ba0`, as
in the previous round on this branch. That address was `0x90001b00` on
`main`. These checks cover the five hook sites only.

With low-level sound emulation and a fresh test card for each game, the
RiftWii test build reached the new save data prompts in both games. A host
check of the loaded games found the controller read, scheduler idle call,
request submission and reply reader in each. It left them untouched.
A later run with the option off reached World 1-1, accepted a jump and
opened and closed HOME. Resort reached freefall and resumed from HOME.
Both games kept their original instructions at the observed hook sites.
A separate Double Dash run made two GameCube saves and two loads with no
reported failures. All four checks saw eight different sound buffers.

## Earlier external snapshot experiments in Dolphin

With low-level sound emulation, the Mario title screen completed two loads
at each of 20 different save moments. Each pair started from the same
Dolphin slot. Pictures changed and six samples of the playing sound buffer
changed after each of the 40 loads. This checks that the game produced
samples. It does not establish what a player heard. A separate run that
continued to the next save without restarting from the slot stalled on
that save.

In World 1-1, 26 saves gave 22 distinct save pictures. Each loaded twice.
The character jumped after the button press on all 52 loads. A new
Dolphin process also loaded the exported level from the title screen and
accepted the jump. That run installed the hooks again from a cold boot.
It did not load a Dolphin slot. The state file was on the host computer.

In Wii Sports Resort freefall, 20 distinct save pictures gave 40 loads.
The pictures changed and the sound buffers varied after each load.

### Why the plane scene stopped

The same two Bluetooth request blocks traded places in a run that kept
drawing. In a separate test, exchanging their 40-byte request and callback
records in a copy of the same stopped game did not reproduce the freeze.

The sound test used the same save timing and changed when a load could
start. With 11 of 12 sound chunks left and the outgoing mailbox reading
`0x0071`, both loads froze. With two chunks left and a millisecond of
quiet, both loads continued through Dive. The Bluetooth request addresses
were the same in both tests.

In the freezes the sound interrupt was still running. The processor held
`0x8071`, with the mailbox busy bit set. The main thread was sleeping on
a queue that the graphics finish interrupt normally wakes. The trace
showed the same interrupt stack at all three checks while both Bluetooth
reply entries had cleared. A frozen picture alone cannot tell which chip
is holding up the game.

### Waiting for a reply

In 30 plane trials with the sound check, the experiment waited for both
Bluetooth requests to be open and passed each reply to the corresponding
saved request without writing the old header back. It saved 30 times and
loaded 58 times. Two loads reached the 240-frame limit, about four seconds
at 60 frames per second. The longest successful waits were 39 frames to
save and 59 to load. Of 28 pairs that loaded twice, 23 passed the Dive
screen-change check. Losing control while the game keeps drawing remains
a separate problem.

A second series also required a finished picture and stopped moving the
emulated pointer while the action was pending. The pointer was aimed
farther inside Dive before pressing A. The last series added one check
at save time. The same Remote data request, output buffer and size had
to appear at two eligible stops. Both series completed 29 of 30 pairs,
each with one refusal. They refused different moments.

In the last series the save requested at frame 311 waited 65 frames and
then loaded twice. The longest successful load waited 44 frames. The
second load in trial 12 was refused at 240 frames. All 29 completed pairs
passed the Dive screen-change check, with 22 distinct save pictures. All
88 checks of the playing sound buffer showed changing samples. The wait
limit excludes copying memory. The tests started each pair from a Dolphin
slot and did not reset the emulator between the two loads.

These tests do not establish that the extra check improves the overall
success rate. They also do not show that every buffer is safe to reuse.
The following checks limit when a game can be saved or restored.

## Where to stop

The controller hook would recognise a held combination once, hide it until
release and leave a request for the scheduler. At the idle loop every game
thread has put its registers in memory. With interrupts off, keep the
processor registers and time base and switch to a private stack before
reading or replacing the game's stack. Give up after a bounded wait and
report which check failed.

An empty graphics queue only says the chip took the commands. Check for a
copy to the screen that cleared the picture and no drawing since, as in
`gc_list_between_pictures`. Account for any bytes still in the processor's
32-byte write buffer. Check the disc, outstanding requests and sound on
both save and load. Require the second half of the playing sound buffer,
no transfer, interrupt or mail pending and a full millisecond of quiet.
Test again after changing scenes with the real sound program emulated.
The idle hook polls with interrupts off throughout the quiet interval.

## Wii Remote sessions

A load keeps the live Bluetooth connection. The game gets its old memory
back, including its understanding of how to read the attached controller.
In World 1-1 a still Nunchuk returned a centered stick before the load
and a diagonal stick afterwards. The same 31-byte input arrived from
slot 1 on endpoint `0x82`, handle `0x100`, channel `0x41`, report `0x35`.
Core buttons stayed clear. Over a thousand more replies arrived while
Mario moved on his own. The accessory bytes differed between launches.
A second run also showed an extension button held after loading.

RiftWii checks these conditions before restoring any memory.

| What stays live | What a load can rely on |
| --- | --- |
| Connection handle and L2CAP interrupt channel | The observed numbers happened to match in Dolphin. RiftWii compares them, without reassigning them. It does not restore the control channel. |
| Reporting mode | The last input report number and length must match. The game keeps the current mode. |
| Extension and MotionPlus | The same kind of extension must be attached. Its bytes may be scrambled with another key than at the save: see "The extension's key" below. Without both keys a load after a restart is refused. |
| Multiple Remotes | The game must have polled one player per observed route, up to four. Each player's controller type and each route's report must match. Reports may arrive in any order. After a restart each connection must also lead to the same Remote, by its Bluetooth address. Swapped or unknown Remotes are refused. |
| Later connections | A connection, disconnection, interrupt channel change or reported accessory change invalidates the previous save for that session. |
| Player lights, speaker and infrared camera | The last status report on each route must agree on lights, speaker enable, infrared enable and accessory presence. These flags can lag behind changes. They do not tell us camera sensitivity, camera mode or speaker volume. |

### The extension's key

At every start the game writes a new 16-byte key to a Nunchuk or Classic
Controller, which scrambles everything it sends with it. A restored game
still reads with the key of its own session, and a still stick looked held.

RiftWii follows the game's register writes (`rtstate_cipher_sent`) and so
knows the key the extension has now. The state keeps the key the game had
at the save. After a load every extension byte is changed from the one into
the other before the game sees it (`rtstate_cipher_reply`), in all report
layouts and in answers to register reads. Nothing is sent to the Remote, so
nothing can fail half way. When the game sets the extension up anew, both
sides agree again and the bytes pass unchanged. Other settings, such as the
camera's, change neither key. A load in the middle of such a set-up is
refused. Two 8-byte tables do the
work. They are made from the key and the game's own lookup tables
(`find_extension_tables`), with the code the Pro Controller translator uses
(`runtime/rtcipher.h`). A MotionPlus sends plain bytes once it is on.

### What was checked

All in Dolphin, where a load counts only after 300 frames with nothing
held, each direction and 2 pressed and released:

- Mario, World 1-1, with a bare Remote: in one session and after restarts.
- The same with a Nunchuk, after four separate restarts: a still stick
  reads as centered, and the four directions, C and Z register and release.
- Resort in play with MotionPlus, after a restart: the pointer and turns in
  both directions read as in the session of the save.
- Bowling with a bare Remote, in one session and after a restart, before the
  keys were handled.
- Two Remotes at Mario's file selection: three loads in one session and one
  after each of two restarts. Both players' buttons register and release,
  each on its own controller.

No real Wii has been tried. There the connection numbers may come out
differently after a restart, and such a load is refused. A Classic
Controller uses the same scrambling but has not been tried either.

## Regular game saves

The game's own saves stay on the console. If the game writes a save after
a snapshot in the same launch, the runtime refuses the older snapshot. The game keeps
running with the newer save. A seek back to the same position or closing
the file does not cancel that refusal. A restart loses the write history,
so equal operation counts across launches cannot prove the files stayed
unchanged. Avoid loading a state from before a regular save, especially
after restarting. A refused load leaves play where it was.

In New Super Mario Bros. Wii, Quick Save raised the operation count
from 51 to 63. Loading the map state was refused. The game continued,
made another Quick Save and reopened it after restarting Dolphin.
In Resort, the first skydive ended with a change from 29 to 35. The
older state was refused. Changing Sensor Bar Assist raised the count
to 41. On restart the game skipped the skydive and showed the new
setting. This checks a setting, not the scores of a player.

## What stays live

IOS, the Wii's system software, keeps running. A memory copy cannot undo
a file open, a close, a seek or a write. Track successful operations from
launch, including handle reuse. Refuse a load if the set, identity, position
or contents could have changed, or if any operation went unobserved. A
matching handle number alone proves nothing. Never roll back the player's
files.

Keep requests and reply data that IOS can still write in reserved memory
from submission through completion. Pair only known, unique requests in
both directions. Check sizes and the complete address ranges before copying
a reply. Deliver it once through the game's normal reply path. An unknown
request, a missing partner, a full queue or an unprotected destination must
stop the attempt before restoring anything. The earlier external script scans memory
and redirects replies after they arrive. That is too late to protect a
reused buffer. The two sample files both show the system request and Remote
data. The Bluetooth event already appears as a reply in both files. The
original scan missed it because it looked only for requests. The experiment
uses a physical vector pointer to distinguish a reply awaiting delivery from
old records. This needs to be checked against actual submissions and
completions before it can be trusted.

The runtime pairs requests by file handle, command and request number.
It can change destinations while a reply is outstanding because IOS only
has the private buffers. The host model checks that each destination fits
inside one of the supplied ranges and rejects overlapping destinations.
The runtime also rejects saved destinations that overlap one another
or point into its reserved MEM2 area. It does not identify every other
reserved region in the launch.

## Space in the console

In the current 256 KiB reservation, offsets from the start are as follows.
Unused gaps separate the stack, requests and transfer buffers.

| Offset | Use | Bytes |
| ---: | --- | ---: |
| 0 | Plain block | 65,536 |
| 65,536 | Compression table | 8,192 |
| 94,208 | Return stub and room for its stack | 3,072 |
| 98,304 | Action history | 512 |
| 126,976 | Private requests, replies and controller data | 8,192 |
| 155,648 | Stack top, grows down | |
| 159,744 | Index and local flag | 10,244 |
| 171,008 | Encoded packet, at most 129 sectors | 66,048 |
| 258,048 | Card request and register area | 4,096 |

The last 32 KiB transfer buffer below the card request overlaps the
packet. It holds the header or registers only between block transfers.

The experiment uses the debugger area at `0x80002000`. RiftWii already uses
parts of that space for jumps. Place the new code beside the existing
in-game code, subject to the same build limits and executable memory checks.
The standalone code has an 18 KiB limit. Five 16-byte
jumps must fit unused slots in the existing area. Reserve data at the low end of
the game's second memory arena after the other hooks, raising the arena
start before the game runs. Refuse unsupported layouts. Keep this reservation
out of the restore, including during the second read of the file.

| Original estimate | Bytes | Total bytes |
| --- | ---: | ---: |
| Private stack | 16,384 | 16,384 |
| Processor and hardware registers | 4,096 | 20,480 |
| One block to unpack and check | 65,536 | 86,016 |
| Packed block | 65,536 | 151,552 |
| 4,096 two-byte packing table entries | 8,192 | 159,744 |
| Card transfer buffer | 32,768 | 192,512 |
| 256 pairs of starting sector and length | 2,048 | 194,560 |
| Eight 512-byte request and reply records | 4,096 | 198,656 |
| Eight 2,048-byte reply buffers | 16,384 | 215,040 |
| Header, log and card requests | 4,096 | 219,136 |

The original estimate was 214 KiB. The planner now leaves 256 KiB for
data including file tracking and the first pass's block checksums. Together
with the code and 480 bytes of counters and entry stubs that takes 272,576 bytes plus up to 31 bytes of alignment.
The build checks the main buffers against this reservation. The stack
high-water mark and live request sizes still need measuring. Keep the
runtime's live card handle and sector map across a load.

## File size

In Dolphin, the packed data including the header used 60,387 sectors
(29.49 MiB) in World 1-1 and 77,045 sectors (37.62 MiB) in Resort.
The uncompressed Resort run took 59 frames to save and 86 to load.
Packing took 62 and 82 frames at a similar point. These timings include
the wait for a safe moment. They do not predict physical SD card speed.

### Earlier host estimates

The supplied Dolphin samples contain 25,165,824 bytes from `0x80000000` and
56,623,104 from `0x90000000`, including the request area from `0x935E0000`
up to `0x93600000`. Those bounds apply only to the samples. Use the actual
launch memory map on hardware and exclude IOS and live runtime storage.

Together the samples' two ranges per game make 81,788,928 bytes, or 1,248
blocks of 65,536 bytes. Each went through `gc_pack_words` in Wii word order.
Each packed block unpacked byte for byte. Blocks that did not fit stayed
plain. The last column allows 16 bytes per block, 4,096 bytes at the front
and rounding the end up to a 512-byte sector.

| Sample | Plain blocks | Payload bytes | Bytes through last sector |
| --- | ---: | ---: | ---: |
| Wii Sports Resort | 257 | 39,089,604 | 39,113,728 |
| New Super Mario Bros. Wii | 145 | 23,653,872 | 23,677,952 |
| All blocks plain | 1,248 | 81,788,928 | 81,812,992 |

These are memory measurements and a file estimate. Reserve extra space for
registers and any additional ranges. For example, one more 4,096-byte
register record plus its 16-byte header brings the worst case to 81,817,600
bytes after rounding. An 80 MiB allocation leaves 2,068,480 bytes spare.

A host stress test filled all 1,249 blocks with synthetic data, using a
simulated card split into 256 fragments in reverse order. All raw blocks
used 81,878,544 bytes. Alternating raw and compressible blocks used
41,029,008 bytes. Both restored 81,854,464 bytes exactly. Changing the
last byte in either file stopped the load before the first memory write.
The stream used 148,372 bytes of scratch space within the data budget.

## Writing the card

Before launch, create the full file on the physical SD card and record its
sector runs. Check that they cover exactly the allocation and are disjoint
from the virtual card image. Keep the game away from the physical file.
Use the virtual SD driver's card requests, splitting at run boundaries and
at 64 sectors (32 KiB). Flush outgoing data and invalidate incoming buffers.
Poll for answers as the crash recorder does with interrupts off. A crash
recorder can discard another reply. A game that must resume needs every
reply preserved and delivered in order.

Clear the completion header first. Stream the numbered blocks, write their
checksums, then write the finished header last. Keep log sectors separate
and report failed attempts on the next launch. Before loading, check the
launch identity, options, patches, layout, all lengths and checksums, and
unpack the entire file into scratch space one block at a time. Recheck live
requests before the second pass. A read failure after replacement starts
requires a controlled return to the menu.

## Limits on the Wii

Save states default to off. RiftWii excludes channels, code builds,
the virtual SD card, LAN games, RiftPlay and all games with
online play, including Mario Kart Wii. Unknown eligibility must leave it
off. Real hardware still needs tests of memory ownership, cache and card
timing, replies during a long transfer, sound across scene changes and
graphics state the console cannot read back. Dolphin cannot verify these.
