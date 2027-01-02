# Wii save states in RiftWii

Wii save states are experimental and off by default. Testing so far is in
Dolphin. [GameCube save states](SAVESTATES.md) use a different runtime.

## What the worktree builds

In an eligible Wii game's Options, turn on Save states. A mod's own tile
keeps its own setting. Save states and cheats do not work together, and
the row says so while a cheat is on.
Hold - and + for a second with Down to save or Up to load. Use a disposable
Dolphin profile and card. The game uses one 80 MiB file at
`sd:/riftwii/wii/states/<ID>.state`, in up to 256 pieces on the card.
Keep it private. Use only your own states. A restart allows another save to the same file if the
size, signature and game ID match. The header is blank in a new file, and
after a save that was cut short: there is then nothing to load until the
next save. Sector 7 then tells whose file it is. Any other file is left alone.

The image ends at `0x93600000`, where most IOS versions begin. If the
game's IOS begins lower, save states stay off for that launch and boot.log
says so.

For a pack or a redirected save, RiftWii prepares the state file before
handing the card to the resident file server. Both then use the same open
card. A virtual SD card, a separate controller Reset handler and d2x's
own SD file system still rule out states. So does a game that reads the SD
card itself through the SDK's card driver. An SD game uses d2x's sector and count
vectors even without a resident. A USB game uses the SD slot for states.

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
checksums. Sectors 28 through 32 hold the checked table of open IOS files.
Data starts at sector 33.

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
second request. If its answer still comes later, with the game's own
interrupt, a kept reply goes to the game in its place. Without one the
game gets nothing and the interrupt is acknowledged for it.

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
shortcuts. The Classic Controller combination also passed in the Wii Sports menu.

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
`gc_list_between_pictures`. Some games show a finished picture only when
the next one is due and rest before that: New Super Mario Bros. Wii does in
Gecko, and never passed that check in four seconds. After a tenth of a
second, the end of a picture with no drawing since will do too
(`gc_list_at_rest`). The old picture can then show once after a load. The
chip's signal that a picture is done, or a mark passed, can still wait for
the game at a save. The state notes that from the processor interface
(0xCC003000, bits 9 and 10; the pixel engine's own bits always read as 0),
and a load gives the game the same signals and takes back any other. New
Super Mario Bros. Wii stands still after a load without that. The
processor sends graphics commands 32 bytes at a time: what waits for more is
saved with the registers and put back by a load, and nothing is saved or
loaded while the chip has only half of a command. A load also empties the
chip's texture cache, sets the state's last mark again and puts back the
picture's registers, with the whole mode only when it is another one. The
chip's other settings are not in a state: a game sends them again with its
next picture. Check the disc, outstanding requests and sound on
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
| Later connections | A connection, disconnection, interrupt channel change or reported accessory change invalidates the previous save for that session. After a restart their count starts again and is not compared. |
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
differently after a restart, and such a load is refused. The Classic
Controller tests below used Dolphin.

## Regular game saves

Loading a state returns the game to that moment. Your newer save stays
on the console or SD card. **Saving in the game after loading an older
state replaces newer progress.** This includes automatic saves.

### Sharing a card with the resident

Closing a save and writing another one no longer blocks a load. This
applies after restarting too. The runtime leaves the live file system
alone. It checks open files instead of scanning the save folder.

Before copying, the idle hook waits for the disc and the normal IOS
requests to settle. Interrupts stay masked while the state uses the card.
The resident must have no pending reads, retries, RVZ work or speculative
fetch, no Reset in progress and no uncertain changes to the file system.
The file engine, queue, snoops, deliveries, import, clone, wait, retry,
write and card log must all be idle. A pending log entry alone owns no
transfer. A timeout while the card is busy cannot safely write a history
entry. The separate pad Reset can write a request sector and remains
excluded. Screenshots use the game's asynchronous calls to write to console
storage. The crash recorder writes there too, in a terminal exception
handler. The menu imports both on a later start.

| Resident memory | What a load does |
| --- | --- |
| Code, jumps, replay slots, entry points, flags, redirect table and in-memory replacements | Keep live. Check the launch and layout first. |
| Disc, SD and USB handles, addressing mode, card address, Reset block, request sector, BCA buffer and diagnostics | Keep live. The state borrows only the resident's SD handle and mode. |
| Read records, retries, split reads, callbacks, bounce buffers and completion scratch | Keep live. Wait for every record to be released. |
| RVZ extents, group table, decoder, work buffers, cached groups, read positions and counters | Keep live. Compare image and table sectors and bytes. Network images are excluded. |
| Save prefix, volume geometry, allocation hint, FAT and data sectors, chain caches, dirty entries and error flags | Keep live. Reject uncertain mutations and uncommitted open files. |
| File and directory slots, generations, modes, clusters, sizes, positions, directory cursors and learned file-system handle | Keep live. Compare a checksum of all occupied slots and the handle before restoring the game. |
| File requests and probe, queues, deliveries, snoops, clone and import names, job, temporary files, transfer buffers, gates, counters and log | Keep live. Wait for their owners to finish. Downloadable content with its own open handles is excluded. |

The launch checksum starts with RiftWii's own version and build. A state
holds the game's jumps into RiftWii's in-game code, which another build may
keep elsewhere, so a state is refused after an update, as on the GameCube.
It then uses the effective settings and compiled replacements.
Favorites and cover choices do not enter it. Memory patches include the
bytes read from value files. RiftWii records paths, sizes, modification
times and first clusters during pack lookup. It checks the redirect table,
executable, the game's image file and its TMD, picture and controller options, cheats, inline data, RVZ and group extents and the group bytes
already in memory. It samples the first and last sectors of the RVZ and
of large SD and USB redirects. USB sampling requires 512-byte sectors. Small redirects are sampled only near the start
of the list. An in-place edit with unchanged size, location and timestamp
can go unnoticed if it misses the sampled bytes.
Cheats that need the same jump area remain excluded. These are checks
against accidental differences. They cannot authenticate a state file.
Resident data stays below the captured part of MEM2. For code or jumps in
MEM1, the writer emits zeroes over the reservation and the reader skips
the same interval, including blocks cut by either boundary.

Sharing d2x's own mounted file system would require a way to reserve the
state sectors, flush its cached changes, wait for outstanding operations
and exclude writers until the transfer ends. The resident's flags alone
cannot show that d2x has finished.

### Shared-card test results

In Dolphin, New Super Mario Bros. Wii loaded the same World 1-1 state
during the death animation, on the map after losing a life and after
entering the level again. Each load passed 300 frames with no held
buttons and five presses and releases. The map and reentry loads each
followed at least three more play log updates. A separate map state
also loaded after three updates. In that run the log changed at frames
11,267, 14,863 and 18,459, about once a minute on the emulated clock.
Handle 9 stayed open in mode 3 at position zero between updates.
Restoring the game's alarm can bring the next update forward. After
both level restores the updates continued about 3,600 frames apart.
They update the Menu's play time, leaving the game's save alone.

With a file replacement, a memory patch and redirected saves, five
states loaded twice each and three fresh launches loaded the last one.
The same counts passed with redirected saves alone. Mario created
`wiimj2d.sav` (16,288 bytes) and `banner.bin` (29,344 bytes) in an empty
folder. Starting again with those files took 21 resident transfers with
no writes. The file checksums matched. The IOS table kept handle 2 for
`/dev/fs` on both sides of the load.

Both FAT copies agreed and every file could be read in the successful
series. Two complete pack runs differed outside the state file only in
directory timestamps. Dolphin locked that card during play, so this
comparison cannot isolate a single action. An extra pair of runs for
each setup started with identical cards. One saved and loaded and the
other did neither. The only differences outside the state were directory
timestamps and two launch log times. A deliberate change to a copy
of one FAT failed the check.

The SD RVZ run used d2x in Dolphin. Five states loaded twice each
and three separate restarts loaded the last state.
The checksum of all sectors outside the state allocation matched before
and after the run. A previous run stopped one load after a play record
write. The added launch file checks took less than 1 ms for the small
pack, 5 ms for 2,000 replacements and 4 ms for the RVZ on the emulated
clock. These times exclude allocating the initial 80 MiB state file.
They do not predict card speed on a Wii.

Changing the replacement file, the selected patch bytes, the game's
aspect setting or the RVZ stopped the load before copying. The next
launch reported the change. Adding a favorite line left the state usable.
With an RVZ read pending, a save and a load both waited 11 ms and
finished. With a save write settling on the card, a state save waited
299 ms and finished. Under the earlier rule a load waited 199 ms and refused the newer write.

Mario made a Quick Save with five lives, resumed it, made a state,
lost a life and made another Quick Save. Loading the state brought back
five lives. Restarting without saving showed four lives at World 1-1.
Making a Quick Save after loading instead gave five lives at the start
on restart. All four combinations of same-session or restart loads,
with and without another Quick Save, passed both on SD and on the
emulated console. The SD save kept the same checksum across a load.
The console check used the game's own Continue screen and map.

On Windows, `CloseMainWindow()` returned
false for the hidden Dolphin window. The old test script then killed
Dolphin. After two Quick Saves and 1,518 transfers, killing it left the
two FAT copies unequal. Sending the close message to the test process's
hidden windows and waiting for exit left both copies equal in three runs.
All 24 files passed the check each time without an extra card read.
Always wait for a clean exit before checking the card.

The d2x test profile played the MotionPlus video again after a restart.
With a separate profile past that video and a disc pack redirecting
saves, Resort created `sports2.dat` and `banner.bin` in an empty folder.
Starting with those files took 390 transfers and made no writes to
the folder. Finishing the opening skydive changed `sports2.dat`.
The earlier build refused the load. With the updated rule the sports
menu returned to the skydive and the newer file stayed intact. Both FAT
copies agreed and all 23 files were readable.

| Additional Dolphin runs | Saves | Loads | Fresh starts loading the state |
| --- | ---: | ---: | ---: |
| Mario WBFS on SD | 5 | 10 | 3 |
| Mario WBFS on SD with the pack | 5 | 10 | 3 |
| Mario WBFS on USB | 5 | 10 | 3 |
| Mario WBFS on USB with the SD pack | 5 | 10 | 3 |
| Wii Sports menu with a Classic Controller | 5 | 10 | 3 |

The WBFS images matched the original after every run. Two further SD
runs requested a save and a load while a disc read was outstanding.
Each waited 80 ms. The next 99,040-byte read at the same disc offset
gave the same checksum in both runs and a control without state transfers.

All 13 Classic Controller loads reported A, B, Left, Right and release
in the game's input buffer. Holding Plus and Minus with Down saved,
and with Up loaded in the same session and after a restart. Loading an
empty slot drew the red bar and the next log reported a mismatch with
zero copy time. Bowling requires unplugging the extension.
The Wii Sports profile had no console Mii and the game says guests
cannot save records. This leaves the progress test unverified there.

## What stays live

IOS, the Wii's system software, keeps running. The register writer records
the command before IOS replaces it with a reply. Failed opens have no
effect. A temporary open and close is fine, including for /dev/di, /dev/es
and /dev/fs. The same numbers, names and modes must be open at load time.
For ordinary files a read is fine if the position matches again. A
different position stops the load. Other device commands have their own
meaning. An ordinary console file gets a new number on every successful
open, even if IOS reuses the handle. Only the same uninterrupted open
can be matched. IOS writes can extend the file. A new launch cannot
prove continuity, so a state holding an ordinary file open is refused.
The Wii Menu's daily log at `/title/00000001/00000002/data/play_rec.dat`
can reopen with the same handle, mode and position. It holds no progress.
Redirected saves must retain the same open generation, directory entry,
mode and position and be at least as long as at the save. A new launch
cannot reuse the old generation.

The resident checksum includes the learned /dev/fs number even with
no redirected files open. It skips the two cached cluster hints.
The live resident and the saved game's IOS table must both match.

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
| 99,328 | Live resident location, launch checksum and check time, number of file pieces | 24 |
| 99,360 | The state file's pieces on the card: first sector and length of each | 2,048 |
| 102,400 | Live and saved file tables and outstanding file requests | 10,240 |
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
The current build check allows 23,040 bytes of state code. Five 16-byte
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
data including file tracking and the first pass's block checksums. The
first shared-card test build used 480 bytes of counters and entry stubs
and 19,872 bytes of code. That took 282,496 bytes, up from 280,576 with
17,952 bytes of code. With reply tracking and both card request forms,
the previous 21,312 bytes of code took 283,936 bytes. Removing the
folder scan and checking open files instead brings the code to 20,768
bytes and the total to 283,392 bytes.
These figures exclude up to 31 bytes of alignment and the same 80 bytes of
jumps in existing space. With states off the planner reserves none of it.
Mario with the test pack had its arena start at `0x90010cc0` with states
off and `0x90055fc0` with them on. All five hook sites held their
original instructions with states off.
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
