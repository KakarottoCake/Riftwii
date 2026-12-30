# RiftWii without an installed cIOS

IOS is the Wii's system software. Games on an SD card or a USB drive need a
changed one, and today that is d2x, a "cIOS" players install themselves. The
idea in [issue 718](https://github.com/KakarottoCake/Riftwii/issues/718) is
that RiftWii uses the console's own IOS instead and adds what it needs in
memory, for that one launch. Nothing would be installed or written to the
Wii's memory.

**This is not in RiftWii yet.** The test build can read the console's own IOS
files and start a copy of one installed IOS from memory, unchanged or with one
small piece of RiftWii's own in it. In IOS58 that piece can also serve a Wii game
from the SD card or a USB drive, also with mod packs. Saves on the card, for a game that is on
that card, have worked in Dolphin only, never on a Wii, and only after words that say what is at
stake. Nothing is ever written to a USB drive. Not all of the ways
to combine these have run: "What was not tested yet" names the ones that have not. In the test build all this is
used only after an autorun command asks for it. Release builds have none of this, and every
other launch works as before.

## What exists

| Part | What it does |
| --- | --- |
| `include/riftwii/iosimage.hpp`, `src/patching/iosimage.cpp` | Reads the file an IOS starts from, lists its pieces and recognizes its kernel, the innermost part of IOS |
| `wii/launch/iosimages.cpp` | Runs that over every installed IOS and logs the result. It also gives the reader to `iosmemory.cpp`. It only reads. |
| `include/riftwii/iosstart.hpp`, `src/patching/iosstart.cpp` | The MEM2 block and the ARM code that puts a copy of an IOS's boot content in place of the one the Wii loaded: the small stub at the next-IOS call, and the word that changes the running kernel to use it |
| `runtime/ios/`, `Makefile.iosrt` | RiftWii's own piece, the program that runs inside IOS on the ARM. Its built words are kept in `src/patching/iosrt_words.inc`, so only a change to it needs devkitARM; CI builds them again and compares. |
| `include/riftwii/iospiece.hpp`, `src/patching/iospiece.cpp` | Putting that piece into a copy of an IOS, and the checks that its memory is free |
| `include/riftwii/iosdisc.hpp`, `src/patching/iosdisc.cpp` | Finds IOS's own disc drive program among its files, and tells which of the builds RiftWii knows it is |
| `wii/launch/readtest.cpp`, `src/disc/readplan.cpp` | Test build only: autorun's `readtest` command, which times the same reads of a game through d2x, the piece or the disc |
| `wii/launch/iosmemory.cpp` | Test build only: autorun's `iosmemory` command. Starts an installed IOS from a copy in MEM2, and asks the piece whether it is there |
| `tests/iosimage_tests.cpp` | Made-up files, whole and damaged. Nintendo's are not in the repository. |
| `tests/iosstart_tests.cpp` | The ARM words run on a small ARM stand-in with a data cache, against a made-up kernel and image |
| `tests/iospiece_tests.cpp` | The changed image word for word, every refusal, and the piece's ARM words on the same stand-in (`tests/arm926.hpp`) |
| `tests/iospiecesaves_tests.cpp` | A game's saves on a made-up card: RiftWii's own FAT code for beside a game writes them through the piece's ARM words, whole and with a fault at every write |

## Using it in the test build

It is only in the test build (`make -f Makefile.wii TEST=1`). Put the commands
in `sd:/riftwii/autorun.txt` and read `sd:/riftwii/autorun.log`.

```
iosimages
IOS images: IOS58 is known (a Wii's kernel of IOS56 to 80, 2d0239d0, 15 pieces, 168920 bytes)
IOS images: IOS28 is left alone: it lets games use MEM2 up to 0x937e0000 (...)
IOS images: IOS58 can take RiftWii's piece
IOS images: 24 of 47 installed IOS versions are ones RiftWii knows
```

For IOS58 it also reads the other files, goes through the checks that
`iosmemory 58 piece count` makes on IOS58's own files, and logs what it finds in the
disc drive's program. It starts nothing. Reading them needs the hardware access that the
Homebrew Channel gives, so start RiftWii from there.

The eight letters and digits are the start of the file's SHA-1, so two logs
show whether two consoles hold the same kernel.

`iosmemory <ios>` reads that IOS's boot content, keeps it in MEM2, makes a
normal forced reload into that IOS number, and puts the copy in place of the
installed image the Wii loads. It needs the running IOS's kernel to be known
too (the kernel that has the next-IOS call changed), which may be a different
IOS from the target. It logs:

```
IOS memory: hook on IOS58: done
IOS memory: IOS58 copy result: all 168920 bytes the Wii had loaded at 0x10100000 were the same as the copy; they were wiped and the copy put there
```

`iosmemory <ios> mismatch` changes one word of the copy, so the loaded image
does not match it. The stub must leave the installed image alone and let the
normal reload go on:

```
IOS memory: test switch: changed the copy's last word (byte 168916 of 168920)
IOS memory: IOS33 copy result: what the Wii loaded at 0x10100000 differs from the copy, first in the word at byte 168916 of 168920
```

`iosmemory <ios> piece` puts RiftWii's piece into the copy first. The loaded
image is still compared with the unchanged copy; only then does the changed
one go in. After the reload RiftWii opens `/dev/riftwii`, a device only the
piece has. The command is ok only when the
piece answers in time with its fixed number, its version and this start's own
number, which RiftWii makes up and writes into the piece just before.

`iosmemory <ios> piece look` also has the piece find the disc drive's program
when the kernel loads it, and compare it with the console's own file. Nothing in
that program is changed. `iosmemory <ios> piece count` goes one step further: it
puts two detours in there, which count every request and every drive command and
pass them on. Both only take an IOS whose disc drive program RiftWii knows, and
both fail unless the piece says that exactly this was done. Two builds of that program
are known: a Wii's (by d2x's table in IOS56, 57, 58, 61, 70 and 80; RiftWii has only
looked at IOS58's, on one Wii) and a Wii U's (below).
What it saw is logged as `IOS memory: piece after the start: ...`. The command
`iospiece` logs it again at any later point. A disc launch then keeps that IOS,
whichever one the game asks for, and sends the counts to the debug port once
more when the game's partition is open.

`ioscard <file on the card>` has the piece read parts of that file's sectors
through IOS's own card device, from inside IOS, and compares a sum of them with
RiftWii's own read of the same sectors. RiftWii unmounts the card and stops its
driver first, and mounts it again afterwards, so the log has a gap that starts
with a line saying so; those lines go to the debug port as well. If the piece
does not say that it let go of the card, RiftWii leaves the card alone until IOS
is loaded anew, and only the screen and the debug port tell why. The same goes for a
game from the card, below. While the piece has the card, RiftWii does not restart itself
in place, after a crash, a failed launch or too little memory. It leaves: to the
Homebrew Channel when that started RiftWii, otherwise to the Wii Menu. Either is expected
to load its own IOS, but nobody has tried this way out yet. The piece writes to the card
only in `piecewritetest` and in a launch with saves on the card, both below.

`iosusb <usb: path>` does the same with a file on the USB drive. RiftWii reads
the sectors, notes which drive it is (vendor, product, logical drive, size and
its first sector), and shuts libogc's USB driver down. The piece then finds that
drive through IOS58's own `/dev/usb/ven` and reads the same sectors. It refuses a
drive that differs in any of these, more than one that fits, and sectors that are
not 512 bytes. The log stays on the card all the time. Every request of the piece
but the open of `/dev/usb/ven` has a time limit (see Known limits). After it the request is called off, the drive is reset, and it is
asked once more before the read fails. A drive that says it waits to be started
(sense 02/04/02) gets one START STOP UNIT in that read, always with the same bytes:
start, never stop or eject. It then has about 10 seconds to get ready. None is sent
before the drive is known to be the right one. While the piece may still have the
drive, libogc's USB driver does not start until IOS is loaded anew,
and RiftWii does not restart itself in place: it leaves, as with the card above. The
piece has no code that writes to a drive.

`iosmemory 58 piece count`, `sd <game>` and `launch` play a Wii game from the
card, with no cIOS and nothing in the drive. It has to be a whole ISO, WBFS or RVZ
on the card. Each of these is refused, with its own reason: a network share, a GameCube game, packs
with a save folder or downloadable content and saves kept on the card (unless the words below allow them,
for a game on the card), packs on USB beside a game on the card, code
mods, RiftPlay, the two games known to load another IOS, and a game that uses the card
slot itself. "How the card and the drive are shared" below has the details. Any other game that loads
another IOS while it runs is not refused: it loses the piece at that moment.

`launch with saves on the card, this card may be lost` in place of `launch` lets the piece
**write** to the card for as long as the game runs. Never tried on a real card: use one
nobody needs, and **never pull the card while a game runs with this**. It must be exactly these words, and only for a game on the SD card. Then
these work too: the Saves choices that keep a game's save on the card (RiftWii's own folders
and the shared emulated NAND's folder for that game), a pack's `<savegame>` with its copy
of the console's save, Riivolution's "file" device for a pack's code, a pack's
downloadable content (`<dlc>`), and the game's own Reset. Still
refused: the whole emulated NAND (Settings, NAND keeps: Saves, settings and Miis; it needs d2x's NAND emulation), and saves or
packs on the USB drive. Without the words everything
is as before: the card is only read, and such launches stop with the reason. "Saves on the
card" below has the details.

**Game images without a right signature**, which somebody changed, can be opened too.
IOS refuses to open the partition of such an image (the drive interface's reply 64, ES
result -2011). d2x takes any signature, and with `count` the copy of IOS in memory does
as well: two instructions that give the answer "wrong" give the answer "right" instead.
They are changed only when both are where d2x's table has them. The table has the same
two places for a Wii U's IOS58 as for a Wii's. That is all that is known there: the
table does not say what those instructions are on a Wii U, and nobody has run it on one. Otherwise the copy keeps
checking, and the log says why. This holds for everything that asks this copy of IOS
about a signature, not only for games, until another IOS is loaded or the console
restarts. The installed IOS stays as it is. Only the signature is let through: IOS still
compares the game's data with its hashes.

The log on the card ends when the piece takes the card, with a line saying so.
From there on only the screen and the debug port tell what happens. When the
launch stops before the game starts, RiftWii takes the card back, and the lines
since then are added to the log. Once the game runs, nothing shows the piece's
counts any more.

`usb <game>` in place of `sd <game>` plays it from the USB drive, a WBFS partition
included. RiftWii hands the drive over as `iosusb` does, and with an ISO or a WBFS the card and the log stay
RiftWii's as for a disc. Mod packs can be on the card, on the same drive, or on both.
An RVZ on the drive can be played too; then the piece also gets the card, because the disc's headers
are a file there, and the log ends as with a game on the card. **Packs beside a USB game and
an RVZ on USB have run in Dolphin only**, once each, never on a real console.
Refused as well: a USB DVD drive, more than one drive that
fits, and a wired Xbox 360 controller that is plugged in while USB controllers are on:
it would need `/dev/usb/ven`, which the drive uses. While the piece has the drive,
RiftWii's controller code does not open that device at all.

The GameCube adapter and USB controllers are off in such a game, with packs and an RVZ too, because
they were never tried beside the piece. With d2x they broke the reads of games on a USB drive. The log
says that they are off. With the
GameCube adapter setting on On, RiftWii tries them anyway (never tested), on `/dev/usb/hid` only, and
refuses the launch when that does not answer.
In an autorun file, `gcadapter off`, `auto` or `on` before `launch` is that setting.

`readtest`, after `sd <game>`, `usb <game>` or `disc`, compares the ways to read a game. It opens
the game as `launch` would: through d2x, or through the piece after `iosmemory 58
piece count`. Then it reads up to 32 MB of the game's files in order, 128 KB at a
time, and up to 512 parts of 32 KB from all over them. It does all that three times,
and ends without starting the game. The log has the speed of each round, the slowest
single read and one SHA-1 of the data. The game's file table alone decides what is
read, so it is the same for every way. The command fails when a round read other
data than the first, or when an earlier test of the same game did: the sums are kept in
`sd:/riftwii/readtest.txt`. To compare two ways, run them one after the other with the
same card and the same image. The time is that of the reads as RiftWii sees them,
with IOS's decryption in it. A game reads in its own pattern, so this is not its
loading time.

`piecewritetest this card may be lost`, after `iosmemory 58 piece count` and `sd <game>`,
has the piece **write** to the card without starting the game, and it never ran on a real one.
Use a card nobody needs; without those words the command does nothing. It needs an ISO,
WBFS (in parts too) or RVZ and no folder `sd:/riftwii/piecewrite` yet. First it asks for
writes that must be refused, each with the data that is there already: to the volume's
first and last sector, to and across the ends of the game's files, to the ends of the
disc (not for an RVZ, whose disc is not on the card as it is), and to the parts of those files that the disc has nothing of (a WBFS file's header,
its table, its unused blocks). Of those parts it takes the first and last four when there
are more. Then it writes, changes, renames and deletes files in that folder. It mounts the
card anew, so that libfat's cache can't answer, reads them back through the piece, takes
the card back and reads them again with RiftWii's own driver. It also reads a part of the
game before, between and after the writes. It ends without starting the game. The piece's
counts are read once more after libfat has let go of the card, as it writes what it kept
back only then, and also when a step before failed. If a write failed, or the counts can't
be had, the command fails and says that the card may be damaged and must be checked on a
computer. If RiftWii itself crashes while the piece has the card, no write goes to the
piece from then on, from any thread. RiftWii writes no `crash.txt`, says that nothing was
saved, gives the report to the debug port, and leaves without closing its open files.

`iosmemory <ios> piece mismatch` is for making the stub refuse as above. The
command is then ok only when `/dev/riftwii` can't be opened.

Any other result fails the command, so a script stops there: a game that runs
on the installed IOS is never taken for one on the copy.

A game's launch reloads into the IOS its TMD names, which would replace a copy
of another IOS number. To run a game on a copy, use the game's own IOS number
first (for example `iosmemory 33` for a disc whose TMD names IOS33), then
`disc` and `launch`. The launch then finds that IOS already running and keeps
it. RiftWii's log cannot show that when the game starts: a disc launch closes
the log before it looks at the IOS. The screen shows it for a moment
(`IOS33 already running`). In the real-IOS Dolphin build,
Dolphin's own log shows it: one `ES launch of IOS33`, not two.

After `iosmemory <ios> piece`, a Wii game's launch from the disc asks the piece
the same three questions again once the game's IOS is chosen, just before it
opens the disc, and stops with `Boot failed:` in the log without the right
answers. With `count` on IOS58, a Wii game on the SD card or a USB drive can be launched too, also with
mod packs that only read (see "How the card and the drive are shared"). Autorun refuses the
other launches then: channels, GameCube games, games on a network share, and rooms. The
answers go to the screen and to the console's debug port, which Dolphin writes to its
own log. As soon as the new IOS announces itself, both also say whether the copy was put
in place, in case it hangs after that. The refusals of the other launches, a launch that
stops for want of an answer, and a copy that never starts have not been run.

## How the way in works

- The running kernel has a word holding the address of the routine it calls
  just before the next IOS starts; that routine switches address translation
  and the data cache off. RiftWii reads the running IOS's boot content and
  looks up this word's address and value for its known kernel.
- To change that word, RiftWii needs ARM code running with the kernel's
  rights. The public `/dev/sha` bug (used by Homebrew loaders such as
  Nintendont's and NPLL's) lets the PowerPC make the top of MEM1 (the ARM's
  address 0) run: the PowerPC writes a few landing words there, then sends
  `/dev/sha` ioctl 0 with its context output vector pointing at the idle
  thread's saved context. Its two zero words clear the idle thread's saved LR
  and PC, and the idle thread runs the landing at address 0.
- The landing jumps to the block in MEM2, which checks the running kernel's
  two known words, changes the next-IOS call word in SRAM to our stub's
  address with one aligned 32-bit store, and parks the idle thread in a loop
  with interrupts back on. The block lives above `mem::kMem2Floor`, the part
  of MEM2 an IOS reload does not overwrite. The landing at the start of MEM1
  and MEM2's protection register are put back; the idle thread's changed
  context is in SRAM and lasts only until the reload replaces the IOS.
- When the reload reaches the next-IOS call, the kernel calls our stub in
  MEM2. It cleans and invalidates the ARM data cache, switches the MMU and
  data cache off itself (the job of the routine it replaced), and only then
  writes anything. It checks that r6 is a word-aligned MEM2 address and that
  every word of the loaded image equals the copy. On a match it wipes the
  loaded image with zeroes, copies the copy in, drains the write buffer and
  invalidates the instruction cache. If anything differs it writes only the
  reason code and returns, and the installed image starts. Should the MMU or
  data cache not switch off, it says so and returns too; the kernel then goes
  on without the job of the routine that was replaced, and whether the IOS
  still starts is not known.
- The result words are in the block in RiftWii's MEM2, above
  `mem::kMem2Floor`. `reload_ios` waits for its own MEM2 check words to read
  back after the ~10-30 ms window where MEM2 reads as zeroes, and only then
  returns; `iosmemory` reads the result through the uncached mirror. Nothing
  of the block is left in the PowerPC's cache before the reload, so its flush
  of MEM2 has nothing to write over the ARM's answer.
- If hooking or the reload fails and the old IOS keeps running, the block is
  left allocated in MEM2: the idle thread still runs its loop there, and the
  kernel word is put back when the reload did not start a new IOS. If the hook
  gives no answer within a second, the idle thread may still arrive later, so
  the landing and the block both stay, with the block called off.
- It never writes the NAND, and it refuses cleanly if AHBPROT is closed, the
  target or running kernel is unknown, the IOS is not installed, `/dev/sha`
  cannot be opened, the kernel word is not as expected, or MEM2 protection
  does not turn off. A failure may at worst need a power-off: hold POWER on a Wii, or pull
  a Wii U's plug.

The ARM words are in `src/patching/iosstart.cpp` with their assembly;
`tests/iosstart_tests.cpp` runs them. They were also assembled with
devkitARM's `arm-none-eabi-as` for `armv5te` and compared word for word.

## How the piece gets in

- An IOS's boot content starts with two lists. The table of pieces says what
  goes where in memory, and which processes may use it. The notes behind it
  name the processes the kernel starts itself: number, entry, priority and
  stack. d2x's, saoirse's and StarStruck's sources and Pro2vWii's all describe
  the same layout.
- RiftWii adds one entry to each: 32 bytes for the piece's memory and 40 for
  its process. In the file, everything behind the lists moves back by 96 bytes
  and is otherwise the same, word for word, but for the kernel's word, which
  `look` and `count` change, and the two signature checks, which `count` changes. The
  piece itself goes at the end.
- In memory the lists stay at `0x138F0000`, where the kernel looks for them,
  and grow by 72 bytes. IOS58, IOS33 and IOS36 give them far more memory there
  than they fill. In StarStruck, which rebuilds IOS, that is 768 KB, and the
  rest is unused until every process is started; then the kernel makes its heap
  over the lists themselves. Pro2vWii and RVLoader's Hiidra grow them in the
  same place.
  RiftWii refuses an IOS that has anything else there.
- The table is in the order of the addresses, and stays so. The new entry
  comes before the one for the lists, where Pro2vWii's go too. Hiidra puts its
  own after the lists.
- The piece is 288 KB of MEM2 at `0x13700000`: its code, its numbers, 32 KB for
  the game's sectors, 8 KB for USB sectors that others ask for, 223 KB for a game's list of at most 19000 pieces (gaps included), its queues and
  its stack. d2x puts its own modules' memory there on the ten IOS versions it is made
  from. RiftWii still checks for each IOS: the pieces
  in its boot content, the modules among its other files, and the kernel's own
  list of memory. A file that is not a module can't be checked: its number and
  size are logged. If anything is there, or closes that part of memory to
  other processes, or can't be read, the command refuses and says why.
- It shares process number 4 with the USB driver OH0, as all of d2x's modules
  do: IOS has only 20 numbers, and several processes can share one.
- The changed image is bigger than the loaded one. The stub checks its whole
  length: inside MEM2, below `mem::kMem2Floor` (what a reload overwrites
  anyway), and clear of the block that holds both images.
- **Pro2vWii.** Its driver's memory (`0x136C0000` to `0x136D9FFF`, and the page
  at `0x13A7C000`) stays free. But that driver only accepts an IOS of exactly
  15 pieces, and the changed copy has 16, so as it is now it would leave a
  changed copy alone. RiftWii's own check has the same limit: it does not add a
  piece to an IOS that already has another one's.

## How the detours get in

- The kernel has a word with the address of a routine it calls after it has
  loaded each module, before that module runs. In the changed copy this word
  names the piece's own routine, which looks at the module and then goes on to
  the kernel's. Pro2vWii uses the same word on a Wii U, and found the module's
  header in register r7 there. That this also holds on a Wii is what
  `piece look` is for: with anything else in r7 the piece counts it and touches
  nothing.
- Once the module is IOS's disc drive program, the piece compares a word that
  differs between its builds, and the start of two routines (the one that
  answers requests, and the one that gives a command to the drive), with the
  console's own file. d2x's table says where they are. The word in the file picks the
  build, and the piece gets that build's word and addresses. A program with a known
  word is refused when the build's other two places can't be right. Where it should read
  a disc's hash a routine has to start, and something in the program has to use it. Where
  it should keep what it knows of the disc there has to be memory of the program; what is
  in it can't be checked in the file.
- A detour takes the first 12 bytes of a routine: two instructions that jump to
  the piece, and the piece's address. The piece counts, runs the instructions
  that were there, and goes on behind them. RiftWii takes those instructions from
  the console's own file at that moment; none are in RiftWii.
- The disc drive's program does not wait for anything in the piece. The piece
  opens the card's or the USB drive's device only, and never `/dev/di`.
- For the ARM's caches, each changed word is written out of the data cache, the
  write buffer is drained, and the word's line is dropped from the instruction
  cache.

## How a game is read from the card or a USB drive

- RiftWii gives the piece the same list of the image's fragments that d2x gets.
  In it every sector of the disc is either on the card or the USB drive, at a given
  place, or empty. One word says which of the two it is for the whole image. The piece takes the list into its own memory first and then checks it:
  the count, the order, no gaps or overlaps, and that the pieces add up to the
  disc's size. RiftWii has checked the same before.
- The disc drive's program goes on opening the partition, decrypting and
  checking hashes. Only its commands to the drive are answered by the piece:
  reads, the disc's ID, the cover, a reset and a few more. What it does not know
  goes to the drive.
- A read runs through the piece's own room of 32 KB: the piece's process fills it
  from the card or the drive, and the disc drive's thread copies it to where the game wants it.
  Reading straight into the game's memory would save that copy. It is left out
  until the two ways can be compared.
- A read past the disc's end, to memory that is not the game's, longer than the
  room it names, or that the card or the USB drive fails is answered with a drive error.
- The disc drive's thread waits for the piece, and the piece never waits for the
  disc drive: it does not open `/dev/di`. When the piece's device is not there yet,
  the read fails instead of waiting.

What a game's start asks the drive: from IOS30 on, games first read 32 bytes far behind
the disc's end, and then send command `0xA4` with a 4. Both must fail. After the first
the error must be `0x052100`. After the second WiiBrew's page on `/dev/di` says that games
take `0x053100` or `0x052000`, and it says that the command does not work on retail
drives. The piece answers `0x053100`, as d2x does for its images; Dolphin's drive answers
`0x052000`. No run here shows which of the two a real drive gives.

## How the card and the drive are shared

- IOS's card slot must have one driver. While the piece has the card, RiftWii and the
  code it puts beside a game ask the piece for sectors, on `/dev/sdio/sdhc`. The name and
  the requests are d2x's, so both use it as they use d2x's.
- **For games it only reads.** RiftWii's own driver says that the card is write-protected,
  so libfat refuses a write before it keeps a change for later, and the piece refuses every
  write until it was told where they may go.
- **Only the words for it tell the piece that**, in `piecewritetest` and `launch`. The piece then
  takes writes inside the card's volume up to the end of its last cluster, never to the
  volume's first sector nor to its other reserved ones but the one that notes the free space
  (FSInfo), and never to a cluster of the game's files: every part of a WBFS, or an RVZ with its headers and group
  table. The disc's list alone would not do, as it has neither a WBFS file's header and
  table nor its unused blocks. RiftWii gives the piece those places with the permission;
  they go in what the disc's list left of its room, and if they don't fit nothing may be
  written. The piece drops the list from its cache, copies it once and checks the copy.
  The permission ends with the game's image. For a launch with saves the places also have
  the packs' files that the game reads from the card while it runs. A launch whose places
  don't fit is refused; about 30000 do for a game in one piece. Not in the list: files of a
  pack that are only read before the game starts, such as its XML file.
- **After each write** the piece asks the card whether it is done and whether anything went
  wrong, a protected or locked card and a wrong block length too, and tries up to three
  times with the same data. Some cards don't answer that question for a while after a bigger
  write, so it is asked up to 60 times, 5 ms apart. When the piece still can't tell what the
  card did, it writes no more until the card is started anew. One thing it can miss: an
  answer that was lost on its way takes the card's note of an error with it.
- **Before each write** the piece asks the slot whether a card is in and set up as at the
  start, and the card, by the address it got at the start, whether it is selected and idle.
  A card that was out has lost both, so another one that was put in is not written, and the
  piece writes no more from then on. That is by the SD card rules and the host tests. What IOS58's
  driver does by itself after a swap is not known: neither WiiBrew nor d2x's source, which
  looks at the card only at its start, says. **What a quick swap can still do:** between
  that question and the write there is a moment in which nothing is checked. If IOS's driver
  also set up a new card in the same way, gave it the same address and selected it, the
  piece would take it for the first one and write to it.
- **A card that still waits for blocks** after a write is told to stop (CMD12): at once when
  the write failed, otherwise after 20 looks. An error in its answer counts as one of the
  write's, and the good writes that needed a stop are counted. What is known: RiftWii's code beside a game
  sends no stop of its own after a write of several sectors, only waits, and
  d2x's and saoirse's names for a reply's fourth word speak of a stop, so the card slot
  seems to end a write that went well. What is not: whether it also ends one that failed,
  and what it then answers. Dolphin's card never waits like that, so only the made-up card
  of the host tests has shown this step.
- Each request's list, addresses and lengths are checked. The room must be the game's
  memory (in MEM2 up to `0x13600000`, where IOS58's own begins) and in whole cache
  lines, because the card writes straight into it. The piece's own 32 KB room is never
  used for this: the disc drive's thread may still be copying from it.
- **The USB drive the same way**, on `/dev/usb2`, for packs on it and for an RVZ. The
  requests are d2x's: start, size, and read at most 64 sectors. A request to write is refused and
  counted, and the piece has no code for it. So is the choice of a USB port: the piece has
  found its drive already. The log's `Selecting port` line fails for that reason and does no harm.
- What is read from the drive goes through a room of 8 KB of the piece's own, never the one
  the game's reads use, and is copied from there. A request that ran out of time can then
  not write into the game later. It costs time: 16 sectors for each command to the drive.
- One request runs at a time, the game's own or one of the others. A long read of a pack holds the
  game's up, and the other way round.
- A mod pack that only reads can be used. Refused, with the reason: packs on a USB drive when
  the game is not on it, code mods, saves on the drive, and RiftPlay; without the words that
  allow writing also packs with a save folder or downloadable content and saves on the card.
- **Beside a game on a USB drive nothing is kept on the card.** Saves there, a pack's save folder
  or downloadable content, and the words that allow writing are each refused with that reason. The
  piece refuses it by itself too: it takes no request to allow writes while it has a drive or while the
  game's image is on one, and starts no drive while the card may be written. That is also so for an
  RVZ on USB, whose headers are on the card.
- **Without the words nothing of RiftWii's writes to the card while such a game runs**, wherever the game
  is. Riivolution's "file" device is off then, as it can write; the log says so, and a pack that needs it
  has to do without. That holds for a game on USB too, although the card is still RiftWii's own
  then. A pack's memory patch that names the card slot is refused, with the words too.
- **A game with its own SD card driver** (Super Smash Bros. Brawl, for one) is another matter,
  because that is the game itself. Whether it reaches the card depends on RiftWii's code beside it:
  - From the card, and as an RVZ on USB too, the piece has the card. The launch is refused when the
    game's program names the card slot. A part that the game loads later is not seen (below).
  - An ISO or a WBFS on USB with packs that replace files has RiftWii's code beside it. The game
    finds no card.
  - An ISO or a WBFS on USB without packs, or with packs of nothing but memory patches, has no such code.
    The game can use the card as it does from a disc, and write to it.
- Up to the game's start RiftWii writes its log and its usual small files to the card, unless the
  piece has it. Screenshots and the crash recorder, where they are on, write to the console's
  own memory, as in every game.
- **The game's own Reset, without the words that allow writing, is not tested** with packs or an RVZ,
  and the game may not come back from it. With d2x, RiftWii writes a request to the card so that it starts again and
  brings the game back with its packs. Here the card is only read, so that request
  can't be written. The console then restarts the game by itself, without RiftWii's code
  beside it, and an RVZ can't be read without that code. For a game on USB it is the same,
  because RiftWii would start again without the piece. Where the piece has the card, only the
  debug port says so, because the log is closed by then. With the words, see
  "The game's own Reset" below.
- **When the piece did not let go** of the card or the drive after a launch that failed,
  every further launch of a Wii game is refused until IOS is loaded anew or the console restarts.
- **An RVZ:** the disc drive's program gets only the disc's headers, as a list with gaps.
  The data is read and decoded by RiftWii's code beside the game, as with d2x
  (`docs/RVZ.md`), from the card or the USB drive. The headers are on the card either way. Its group table and headers are written to the card before the piece
  gets it. Afterwards the file must still have the same size and headers.

### Saves on the card

RiftWii first makes the save folder ready, through libfat and the piece: it makes the
folder, marks it when the console's save is to be copied, and finishes a copy that an
earlier launch could not. libfat's cache writes a whole stretch from the first to the last
sector that changed. RiftWii reads what is on the card first and writes only the sectors
that are different, so nothing of other files is written again, and nothing that the piece
would refuse. Then libfat gets the card for reading only, and from
there on only the code beside the game writes. That is the code that does it with d2x too
(`runtime/rtfs.c`, `runtime/rtfat.c`), with the same requests: whole sectors, one cluster at
most at a time. It sends a failed one up to eight times in all.

That code does not keep up the card's note of how much is free (FSInfo), as with d2x. After a game made
its save, the note still has libfat's number from before the game, too high by the clusters of
the save's files. A computer's check of the card names that and offers to correct it. It is no damage: the
note is a hint, and what is free is read from the FAT itself.

The copy of the console's save is made by that code, at the game's first call and so while the
piece has the card. It opens the console's files for reading only. When it is cut short, the
mark stays, and the next launch finishes the copy or stops.

**The first of RiftWii's own writes that does not surely go well is its last one.** That is one
that fails, is refused, comes up short, gets no answer or comes too late. From then on RiftWii
writes nothing more to that card, by any driver: not the rest of the save folder, no request
for a Reset, no log, no settings, no `crash.txt`, and not what libfat still keeps back, so a file can
be left half changed. The piece's own count must agree before the game starts. If it does not, or
the piece does not say, RiftWii stops writing just the same. The game is not started then.
RiftWii says on screen and on the debug port that the card may be damaged and must be checked
on a computer, waits 20 seconds and leaves.

It leaves in the same way when it runs out of memory while it writes. **Only as long as no write
has gone wrong** it first lets libfat write what that keeps back, as the card is better off with
it. When RiftWii crashes there, nothing is written any more and the crash screen says that the card
may be damaged. In each case the log on the card says nothing of it.

`piecewritetest` asks for writes that the piece must refuse. Only that test's own question lets
such a refusal pass, and only for the piece's exact answer; any other answer ends all writes too.

A test card can ask for these ends: `sd:/riftwii/test/piece_trouble` with just `memory`, `crash`
or `refused` in it, and no line end. With a file `sd:/riftwii/test/kept_back.bin` of 1 KB or more on the card,
RiftWii changes its first 1024 bytes to 0xB6 right before that, in libfat's cache only. In the
Dolphin run of 30 December 2026 they were changed on the card after `memory`, and as before after
the other two.

**When a game's write fails for good** (after three tries, or when nobody can tell what the card
did) the piece takes no more writes until the console restarts. The game gets an error for
that call and for each later one that needs a write; reading goes on. RiftWii can't show
anything then. What a game tells its player is up to the game.

**What a power cut or a pulled card can leave.** This list is what the host tests found for
**the game's writes**, with a made-up card that keeps every sector that is not being
written. The order of those writes is the same as with d2x, and there is no journal. The list does not
hold for two things:

- **What RiftWii writes itself before the game starts** (folders, a save that is moved, the
  mark, the card's log, the Reset's file). That goes through libfat's cache, which does not
  keep such an order. A cut then can leave more than this damaged.
- **A real card that loses power in the middle of a write.** It can lose more than the
  sectors being written, also of other files.

So keep a copy of anything that matters. For the game's writes on the made-up card:

- The volume stays readable. The two copies of the FAT can differ in one sector, and
  clusters can stay marked as used that no file has; a check on a computer frees them.
- Files that the game was not writing are as they were, with one exception below.
- A file that grows has its old length until all of the new data is there.
- **A file changed in place can be part old and part new.** Neither the old nor the new save
  is promised then.
- A file that is emptied and written again is old, gone, empty or partly written.
- A rename can leave the file under both names. One that takes another file's place deletes
  that file first, so for a moment only the new file is there, still under its own name.
- The exception: in a folder with left-over names behind its end, those can show up again
  when a new name just filled a sector.
- The free space that the card notes for computers is not kept up. That is no damage;
  a check on a computer offers to correct it.

**Downloadable content** is only read. RiftWii's code beside the game answers the game's
requests for it from the card, as with d2x, through the "file" device, and nothing in that
needs d2x itself. It needs the words because that device can write and because the game's
card log is written when the game leaves. The content's files are kept clear of all writes, like the game's own.
A list of too many pieces stops the launch.

### The game's own Reset

With the words, a game that has RiftWii's code beside it (packs, saves on the card, or an
RVZ) can come back after its own Reset:

1. RiftWii makes `sd:/riftwii/restart.txt`, one sector, before the game starts. It needs the
   RiftWii channel to be installed, as with d2x.
2. At the Reset the code beside the game writes that sector through the piece, then starts
   the channel. The console loads its own IOS for that, so **the piece is gone**.
3. RiftWii starts and finds the request. Its line `piece=saves:` names the game and the card
   (the volume's serial number) and says that the game played through the piece with writes
   allowed. **RiftWii never goes on by itself then.** The first thing RiftWii's own program does with the card is
   to mount it for reading only and look for such a request; libfat may correct the card's note of
   free space as it mounts it for writing, so that comes later. **The installed channel is not that
   careful**, and after a Reset it is what starts RiftWii: see below. The file that the request names must
   still hold that game, by the disc's header in it. Then RiftWii asks on screen, with the
   game's name. It waits as long as it takes, and nothing is written meanwhile.
4. The answers:
   - **A** starts the game again, with writes to the card allowed.
   - **B** forgets the request and opens RiftWii as on any start, which writes to the card as
     always (settings, logs).
   - **HOME** leaves RiftWii: back to the Homebrew Channel, else to the Wii Menu, else the
     console turns off. Nothing is written. The request stays, and the next start asks again.

A and B first delete the request and read the card back, without libfat's cache, to see that it is
gone. Only then does RiftWii start its piece in IOS58 and the game with the same packs, or open its
menu. If the delete, any other write to the card or the reading back fails, RiftWii says so, writes
nothing more (not what libfat still holds either) and leaves. There is no menu then. **The first write
that fails in these steps is the last one the card gets**: the card's driver itself stops there, as libfat
would go on with its other writes and try the failed one again.

A Wii Remote answers, or a GameCube controller in the Wii's own ports, where Start is HOME. The
GameCube adapter and USB controllers don't work there, so on a Wii U only a Wii Remote does.

**The channel writes to the card before the question.** What is installed as the RiftWii channel is a small program of its own
(`channel/forwarder/main.c`). It mounts the card for writing and adds three lines to `sd:/riftwii/channel.log`, and only then does RiftWii
start. It doesn't look for a request, so it does that also when one is waiting, and also on a card that may be damaged because the game froze or the power went. "Nothing is
written" in this section, and "not one byte" in the runs below, are about RiftWii's own program. Dolphin never ran the channel in those runs:
they started RiftWii directly. The channel is part of the releases and has not been changed for this. It is open whether it should be.

The question comes at the next start **whenever that is**: the request can also be on the card because
the power went, or because its write got no answer, and RiftWii can't tell those from a Reset. So the
question also says that the card may be damaged and should be checked on a computer first, unless the
game reset itself just now. The request is only taken from that file, not from
another loader's arguments, `launch.txt` or `gc/exec.txt`, where the line is refused. It is looked for
before those and before `autorun.txt`, also when the card can only be mounted after RiftWii's
restart has loaded a fresh IOS. That restart may be on its way to a cIOS, to read or copy a disc. Then the
question comes under the fresh IOS58, and the cIOS after it.

A request that names another card or another game than the one it starts, or none (from an older test build), is refused
with the reason, and nothing is written. So is one whose file on the card can't be read or holds another game
by now, or is no Wii disc. B and HOME are there then, A is not. **A `restart.txt` that can't be read or understood** may be such a
request. The screen says that and no more, and has B and HOME too. An empty one, or none, is no
request. **For none, two readers must agree**: libfat (here devkitPro's libdvm 2.1.0, whose source says `ENOENT` for
a missing file or folder and `EIO` for a card that can't be read), and then RiftWii's own FAT32 reader. If that finds the
file, or can't read the card, the question comes, and says that the file is there only if one of the two saw it. On a FAT12 or FAT16 card libfat's word is enough, if the card's first sectors say that it is a whole one of those: no request is ever made
there, as a launch with the words is refused without a FAT32 card. A `restart.txt` on such a card is still asked about, and B opens the menu once
libfat, mounted afresh, finds it gone. A card with only a GPT, or with its volume in an extended partition, or with exFAT, is mounted by
neither of the two: RiftWii runs without a card then, so it asks nothing and writes nothing. That was read from the object code of
the installed libdvm 2.1.0 and not tried with such a card. The word "exfat" is in that library, but only in the part that
names a card's file system, which a test build doesn't use; the one file system driver in it is for FAT. A card without a serial number gets no request, so the game's
Reset then restarts it as without the words. **A copy of a card, made sector by sector, has the same
serial number** and can't be told from it.

If the write of the request went unanswered and it is *not* on the card, nothing is there to ask about, and the next
start is an ordinary one that writes its log and settings. A card that is put in while
Home is open is first looked at in the same way. With a request on it, or perhaps
one, Home says so and goes on without a card, and the next start asks. Until that card is taken out it is not looked at again,
and RiftWii's SD driver refuses every write, also when an IOS reload mounts the card again. That covers what RiftWii
itself writes: a game that runs, or d2x's NAND emulation, writes to the card without that driver. Home starts nothing from a tile while a card is left alone. While nobody watches
the slot, under a window over Home, the card can be swapped. Home notices that afterwards, as the new one can't be read before the driver
starts anew or has another first sector, and looks at it as at any other. **That is an assumption, not tried on a Wii**: it needs libogc's read to fail on the new card, or the two
first sectors to differ, and two partitioned cards can have the same one. A normal card is then taken for the one left alone:
nothing is written to it until it is taken out and put back in, or RiftWii is restarted. If the first sector of a card can't be read, Home tries
it again and again, as any card that it can't mount, and never mounts it to write without a look.

**RiftWii looks in these two places only**: at its start and when Home sees a card come back. When it loads another IOS (the
menu's or the session's cIOS, the USB check, a launch that failed) it mounts the card that it already had again,
to write (but not one that is left alone) and without a look. A card swapped in that moment is not covered, nor was it safe before.

In Dolphin nobody can answer. There a test card's `sd:/riftwii/test/piece_again` with just `yes`, `menu`
or `leave` in it, and no line end, does, in test builds only, and the log says so in one line. `fail` is `yes`
with a failure made up: RiftWii's driver says that the next write failed, and never sends it. **On a console
the file is ignored**, with a line on screen. Dolphin with the console's real IOS does not have the device by
which RiftWii knows it otherwise, so RiftWii also looks whether the processor's data cache is missing: a
change that is thrown out of the cache is lost on a console, but not in Dolphin (unless its cache
emulation is on, and then the file is ignored too). **That a console passes for one is not proven until it
has run there.**

If the piece can't be started again (the hardware is locked, or IOS58 is another one), RiftWii
says why and starts nothing; the request is gone by then. A RiftWii without the piece, such as every
release, does not know the line. It deletes the request, refuses it and says so. When the write of the request fails, the channel is
not started and the game restarts by itself, as without the words.

The piece guards sectors, not names. A pack's code can use the "file" device to delete the
game's own file from the card's folder, as with d2x. The file's data is still never written.

Known limits:

- **A card that never answers.** The piece waits for IOS's card driver without a time
  limit. If that never answers, the game's read never ends and the game stands
  still. By its source, d2x waits for the same driver in the same way.
- **A USB request that IOS never answers.** The piece calls it off after its time
  limit. If IOS does not give it back even then, no read is answered any more, empty
  parts of the disc included, because IOS could still write to the room.
- **An open of `/dev/usb/ven` that IOS never answers.** The piece has no limit for it:
  by WiiBrew, and in StarStruck's rewrite of the kernel, even the asynchronous open waits
  for the device. It is only opened before the game starts. RiftWii itself then gives up
  after 60 seconds: the launch or `iosusb` fails with a message, and RiftWii stays off the
  drive until IOS is loaded anew, as above. Nobody has seen this happen.
- **A drive that goes to sleep.** Nothing keeps it awake. The next read waits: about ten
  seconds when the drive says that it is not ready, and about twenty when it just does
  not answer, with one reset in between. After that the game gets a disc error, and its
  next read tries anew. A drive that says it waits for a command to start (sense
  02/04/02) gets that command once in the read. If it is still not ready about ten
  seconds later, the game gets a disc error as well.
- **A game that uses `/dev/usb/ven` itself**, for a microphone or a guitar. Then two
  programs use that device at once. RiftWii does not look for that.
- **USB controllers and the drive together.** By its source, RiftWii reads the adapter
  and the controllers on `/dev/usb/hid`, on a handle of its own, and the piece never
  opens that. Whether both work at once is not known: with d2x, the adapter broke the
  reads of games on a USB drive for testers.
- **A game that loads another IOS while it runs.** The new IOS has no piece in it, so
  the game loses its disc at that moment. RiftWii refuses Wii Fit Plus and Call of Duty 3,
  the two that d2x has a rule for. There may be others.
- **A game that uses the SD card itself while the piece has the card.** Then two drivers would
  have it at once. RiftWii refuses a game whose program, or a pack's memory patch, names the card slot.
  A part that the game loads later is not seen. Where RiftWii's code is beside the game, such
  a late open gets "no such device", and the launch is refused if the game's functions
  for opening a device could not be hooked for that. A WBFS or an ISO without packs, or with packs of nothing
  but memory patches, does not have that code.
- **Nothing to see after the start.** A read that fails then shows only as the game's
  own disc error.

For the ARM's caches: each list or range that RiftWii gives with a request is dropped
from the cache before it is copied; the room is written back and dropped around each
transfer from the card; what a read puts in the game's memory is written back before the
drive's program goes on; and what the card is to write is written back before the card
takes it.

The host tests run the piece's built words against a made-up kernel, disc drive
program, card slot and USB drives. Of RiftWii's own half they cover who may have the
card or the drive, libogc's drivers staying off meanwhile, and how the drive is told
apart from others. The order of the hand-over itself (`LetGoOfDrive`,
`StartIosPieceGame` and `EndGameInPiece` in `wii/launch/iosmemory.cpp`), the adapter's
choice in `boot.cpp` and the refused restart have no host test.

## On a Wii U

**None of this has run on a Wii U.** Dolphin has no Wii U's IOS either. What RiftWii
knows of a Wii U's disc drive program comes from d2x's table (IOS56 v5918, IOS57 v6175
and IOS58 v6432 of its Wii mode) and from the owner of one Wii U, who gave the same
word and addresses:

| | A Wii's | A Wii U's |
| --- | --- | --- |
| The word at `0x20200040` | `0x20207EA8` | `0x20207EC4` |
| What answers requests | `0x20200400` | the same |
| What commands the drive | `0x20200EF8` | the same |
| What reads a disc's hash | `0x20202944` | `0x20202958` |
| What it knows of the disc | `0x2022CD60` | `0x2022DD60` |

To test it, one step at a time, each in an autorun file of its own. Go on only when
the log has the line. RiftWii has to be started from the Homebrew Channel with
`<ahb_access/>` in its `meta.xml`: every step needs the hardware access.

| Step | Commands | The line that says it went well |
| --- | --- | --- |
| 1 | `iosimages` | `IOS images: IOS58 can take RiftWii's piece` |
| 2 | `iosmemory 58` | `IOS memory: IOS58 copy result: all ... bytes the Wii had loaded at ... were the same as the copy; they were wiped and the copy put there` |
| 3 | `iosmemory 58 piece look` | `IOS memory: piece after the start: the disc drive's program is as expected and was left alone (...)` |
| 4 | `iosmemory 58 piece count`, `iospiece` | `IOS memory: piece after the start: the detours are in the disc drive's program (...)` |
| 5 | `iosmemory 58 piece count`, `ioscard <file on the card>` | `the same` for each part, and `RiftWii has the card back` |
| 6 | `iosmemory 58 piece count`, `disc`, `launch`, with a game's disc in the drive | `IOS memory: piece with the game's partition open: drive commands` with numbers behind it, not `none`. The log ends with `Releasing the SD card`, and the game gets to its title screen. |
| 7 | `iosmemory 58 piece count`, `sd <game>`, `launch` | The game's title screen. The log ends with `RiftWii lets go of the card for good`. |

- **Step 1 only looks at IOS.** It turns the filesystem's permission check off in the
  running IOS's memory for that time, as RiftWii does wherever it reads the console's
  files. Steps 2 to 7 also start a copy of IOS58, and may hang.
- **What the first log must say of the disc drive's program:** `build word 0x20207ec4`,
  `its word is that of a Wii U's build`, the address of each place with `is there`, and
  `is one RiftWii knows`. The reason against it, if there is one, is in the line
  `IOS images: IOS58 can't take RiftWii's piece:`.
- **Step 6 keeps the copy of IOS58**, whichever IOS the disc asks for (`Keeping IOS58 with
  RiftWii's piece; reporting IOS... to the game`). The real drive answers: the detours only
  count and pass on. It ran in Dolphin with Super Mario Galaxy's disc, and with no other.
  The game must have no mod packs on, and its saves in the console's own memory.
- **No line, no success.** Most failures leave `FAILED` and the reason in the log. Some can't:
  an IOS that does not come up, a card that RiftWii can't take back, and all that happens
  once a game has started. Then the log just ends, and only the screen may have the reason,
  so take a photo of it.

What the steps write:

- **On the SD card,** every step writes `sd:/riftwii/autorun.log`. Steps 6 and 7 also write a
  small note about the game's picture (`sd:/riftwii/choices/<ID>.video`), and for a moment
  `sd:/riftwii/message_board_try.txt`. Step 7 may renew the list of images
  (`sd:/riftwii/imagecache.txt`). A crash writes `sd:/riftwii/crash.txt`.
- **In the console's storage (NAND),** starting the copy writes nothing, but no step is
  quite without a write. When the commands are done, RiftWii starts the Wii Remotes to wait
  for HOME. libogc then writes the console's settings file (`/shared2/sys/SYSCONF`) back,
  and again on the way out. The settings in it are the same, and its lists of Wii Remotes
  are as they are then. This was read from the built library, as its source was not at
  hand. RiftWii's menu does the same at every start. Two leftovers go too if they are
  there, as at any start of the menu: RiftPlay's record of its last game, and the copies
  of a channel started from the SD card.
- **Steps 6 and 7 also write what a normal launch does:** the game's line in the play log, and
  what the game saves. By Dolphin's source, IOS itself also makes the game's folder and
  puts the disc's TMD there when it opens a game that the console does not have yet.
- **What the steps change in IOS** is in memory only, and gone when the next IOS is loaded.

How each step ends:

- **Steps 1 to 5** end with `autorun finished`. HOME on a Wii Remote goes back to the Homebrew
  Channel, which is expected to load its own IOS. On a Wii that button worked under a copy
  with the first piece. On a Wii U it has not been tried.
- **Steps 6 and 7** end in the game: its HOME menu leads to the Wii Menu, or to the RiftWii
  channel where that is installed. No one has left a game on the copy that way yet. A launch
  that fails comes back to the log, and HOME leaves it.
- **A hang** has no way out but the power. The owner of one Wii U says that holding the power
  button does nothing in its Wii mode, so there the plug has to be pulled, although a text
  on the screen may say to hold POWER. Wait a minute first. While a copy of IOS starts,
  RiftWii writes nothing to the NAND.

## What was tested

The piece says its version in the log. Everything below up to "The parts together" was
run before the parts were joined, the runs on a real Wii too: with earlier versions of the
piece, on builds that each had only some of the parts.

In the Dolphin build that runs the real IOS (29 December 2026), with one
original Wii's system files and Super Mario Galaxy (RMGP01) as the disc:

| Commands | What happened |
| --- | --- |
| `iosmemory 58` | IOS58 was hooked, all 168920 bytes matched, and IOS58 started from the copy |
| `iosmemory 33`, `disc`, `launch` | All 161028 bytes matched, IOS33 started from the copy, and the game reached its title screen on it. The launch did not load IOS33 again. |
| `disc`, `launch` | The normal launch, to compare with |
| `iosmemory 33 mismatch`, `disc`, `launch` | The copy was refused at the changed word (byte 161024), the installed IOS33 started, and the game ran on it |

The three game runs lasted three minutes each and read about the same from the
disc (1615, 1647 and 1662 drive commands). All four runs were repeated for a
minute or less on the build with the review's fixes. On that build the same
three game runs were also done with Mario Kart Wii (RMCP01) and `iosmemory 36`:
all 161028 bytes matched and IOS36 started from the copy, and a changed copy was
refused. The launches on the copy, on the installed IOS36 and after the refusal
read the same from the disc (642, 643 and 642 drive commands). The game's screen
was not checked in those three. The host tests run the ARM words on their own.

On one original Wii (29 December 2026, one run of each, with the games' own
discs and no USB drive), on that same build:

| Commands | What happened |
| --- | --- |
| `iosmemory 58` | All 168920 bytes matched, and IOS58 started from the copy |
| `iosmemory 36`, `disc`, `launch` (Mario Kart Wii) | All 161028 bytes matched, IOS36 started from the copy, the launch kept it (`IOS36 already running` on screen) and the game started, then said it could not read the disc. The Disc Channel gives the same error with that disc, so this run does not count for the game. |
| `iosmemory 36`, `disc`, `launch` (Wii Fit) | IOS36 started from the copy. Wii Fit needs IOS33, so the launch loaded the installed IOS33 over it, and the game started. |
| `iosmemory 33`, `disc`, `launch` (Wii Fit) | All 161028 bytes matched, IOS33 started from the copy, the launch kept it (`IOS33 already running`), and the game reached its wrist strap screen |
| `iosmemory 33 mismatch`, `disc`, `launch` (Wii Fit) | The copy was refused at the changed word (byte 161024), the installed IOS33 stayed, and the game went past its wrist strap screen |

So the stub's cache handling was enough in these runs, and the result words
came through the time where a Wii's MEM2 reads as zeroes.

With RiftWii's piece in the copy, in the Dolphin build that runs the real IOS
(29 December 2026, Super Mario Galaxy as the disc):

| Commands | What happened |
| --- | --- |
| `iosmemory 58 piece` | IOS58 started from the changed copy, and the piece answered |
| `iosmemory 36 piece` | IOS36 started from the changed copy, and the piece answered |
| `iosmemory 33 piece`, `disc`, `launch` | IOS33 started from the changed copy. The piece answered after the start and again right before the game, and the launch did not load IOS33 again. |
| `disc`, `launch` | The normal launch, to compare with |
| `iosmemory 33 piece mismatch`, `disc`, `launch` | The changed copy was refused, the installed IOS33 started without the piece, and the launch went on |

The three launches lasted a minute each and read about the same from the disc
(1161, 1157 and 1131 drive commands). The game's screen was not checked. All
five were repeated on the build with the review's fixes, with the same results
(1163, 1169 and 1159).

On the same original Wii (29 December 2026, one run of each, no USB drive):

| Commands | What happened |
| --- | --- |
| `iosmemory 58 piece` | All 168920 bytes matched, IOS58 started from the changed copy, and the piece answered. The Wii Remote's HOME button then worked under it. |
| `iosmemory 33 piece`, `disc`, `launch` (Wii Fit) | All 161028 bytes matched and IOS33 started from the changed copy. The piece answered after the start and again right before the game, the launch kept that IOS (`IOS33 already running`), and the game played normally past its wrist strap screen. |

With the piece as the program in `runtime/ios/`, in the same Dolphin build and
with the same disc (29 December 2026, one run of each, 70 seconds):

| Commands | What happened |
| --- | --- |
| `iosmemory 58 piece look`, `disc`, `launch` | The kernel's call came 17 times, each time with a module's header, and the disc drive program was the known build. The partition opened on IOS58. |
| `iosmemory 58 piece count`, `disc`, `launch` | The detours went in. With the partition open they had counted 25 requests and 42 drive commands. |
| `disc`, `launch` | The normal launch, to compare with |
| `iosmemory 33 piece`, `disc`, `launch` | The piece answered after the start and right before the game |
| `iosmemory 33 piece count` | Refused: IOS33's disc drive program is another build |

The four launches read about the same from the disc (1159, 1198, 1201 and 1196
drive commands). The game's screen was not checked.

With `ioscard`, in the same Dolphin build (29 December 2026, one run): the piece
and RiftWii read the same from both parts of a file of 197 sectors, 394 sectors in
8 reads. RiftWii had the card back afterwards, and the disc game opened its
partition with the detours in. In a second run the card went to the piece and came
back three times in one start.

A game from the card, in the same Dolphin build, with no disc in the drive
(29 December 2026, one run, 110 seconds):

| Commands | What happened |
| --- | --- |
| `iosmemory 58 piece count`, `sd RMGP01`, `launch` | Super Mario Galaxy as a WBFS in 3343 fragments, scattered on purpose, reached its title screen. The drive got no command, and no read had failed when the partition was open. |
| `disc`, `launch` | The same game from the disc, to compare with: the same title screen |

The game read about 43.3 MB from the card and 42.4 MB from the disc. The first
number may still have some of RiftWii's own reads in it.

Two more games there, the same day, did not get to a title screen:

- **New Super Mario Bros. Wii (SMNP01), a WBFS in one piece.** IOS refused to open
  the game's partition (the drive interface's reply 64, ES result -2011). It did so
  with the piece, and in the same way for the same file as a disc without the piece,
  probably because of its signature: the RVZ of that game used on 30 December has a blank
  one. That was before the copy of IOS took any
  signature (see 30 December 2026 below). The launch then stopped as it
  should: the piece let go of the card, RiftWii had it back, and the log has the reason.
- **Super Mario Galaxy as an ISO, cut at 4 GB.** A FAT32 file can't hold more, and no
  game at hand is smaller. The partition opened, and then the game showed its disc
  error. Its last read was for data behind the cut, which the piece refused. So this
  shows that an ISO's partition opens and that a missing part is refused, and not that
  a game plays from an ISO.

A later set there with the review's fixes in the piece (29 December 2026, one run
of each):

- **Mario Kart Wii (RMCP01) as a WBFS in shuffled pieces of 1 MB** reached its title
  screen and the intro film, as the same game from the disc beside it did. IOS's
  log of the two whole runs has 58067 KiB asked for in the card's and 52079 KiB in the
  disc's, because the card's run got further into the film. Every read of the disc's run
  is in the card's too, and the card's repeats only the one read that the disc's repeats.
- **Mario Kart Wii and Super Mario Galaxy 2 (SB4P01) as ISOs, cut at 4 GB.** Both opened
  their partition with no failed read, and then asked for data behind the cut
  (up to 4437.8 MB and 4194.7 MB), so neither got to a title screen.

**The real limit of an ISO:** a file on a FAT32 card ends just below 4 GB, RiftWii has
no split ISOs and does not read exFAT. So only an ISO whose data ends below 4 GB can be on
the card at all. A WBFS leaves out what a disc does not use, and can be split.

`iosusb` there (29 December 2026, one run): three times in one start, with `ioscard`
between, the piece read the same as RiftWii in all 24 parts of a file in 100 pieces. No
request failed, ran out of time or needed a reset, and RiftWii had the drive back each
time. Dolphin counted no write to the drive.

Games from the USB drive there, with no disc in the disc drive (29 December 2026, one run
of each, 110 seconds, WBFS files scattered on purpose):

| Commands | What happened |
| --- | --- |
| `iosmemory 58 piece count`, `usb RMGP01`, `launch` | Super Mario Galaxy, in 3343 fragments, reached its title screen: 44660 KiB read from the drive, 43460 KiB from the disc up to the same point of its own run |
| the same with `usb RMCP01` | Mario Kart Wii, in 2851 fragments, reached its title screen, the intro film and the demo's races: 140852 KiB read |
| the same with `usb RMGP01`, then `readtest` twice in place of `launch` | The same data in all rounds as through d2x, from the disc and from the card |

All 1537 and 3521 of the games' decrypted reads were answered without an error. When the
partition was open and after the read tests, the piece had counted no reset and no timeout. Dolphin
counted no write to the drive and no failed command in any of the three.

`readtest` with Super Mario Galaxy, there too (one run): the piece, twice in one
start, d2x on IOS249, both from the same scattered WBFS, and the disc drive with the
game's disc read the same data in all of their rounds. The speeds from Dolphin say nothing about a Wii.

The same on the build with the piece's card slot rule fixed (29 December 2026, one run of
each): `readtest` read the same data twice again. Galaxy from the card got to its title
screen, and IOS's log has all of its 1296 reads answered as good. New Super Mario Bros. Wii
as an ISO could not be tried: its data ends at 4467 MB. The fixed path itself was not
reached, because IOS starts the card there by itself.

With the card shared, there too (29 December 2026, one run of each):

- **Mario Kart Wii with a mod pack on the same card.** The pack puts the French wrist
  strap screen in the place of the other PAL languages'. The game showed it in French, then
  the title and the intro film. RiftWii's code beside the game read the card 14 times
  through the piece, 6 of them from the pack's file, and all 1362 of the game's own reads
  were answered as good.
- **Super Mario Galaxy as an RVZ in 198 pieces** reached its title screen. 654 reads of
  70329 sectors came through the shared device and none failed.
- Nothing asked to write to the card in either run.
- Refused with the reason, before the game started: a pack whose memory patch names the card
  slot, a pack that keeps saves on the card, one with downloadable content, an RVZ in more
  than 1024 pieces, and a file with Wii Fit Plus's ID. RiftWii had the card back after
  each one that had handed it over.

**New Super Mario Bros. Wii, whose image has a blank signature**, was launched as an RVZ
in 13 pieces on 30 December 2026, first on a copy of IOS that checks signatures and then
on one that takes any, in the real-IOS Dolphin build with
an IOS58 v6176. Before the copy took any signature, IOS refused the partition with ES
result -2011. With it, the partition opened with ES result 0, the drive got no command,
no read had failed by then, and the game ran.

On one real Wii, the same day, all from the SD card with the drive empty:

- **`readtest` with Mario Kart Wii**, a WBFS split into two files: the same data through
  the piece and through d2x on IOS249. In order it was about 4.4 MB/s through the piece and
  3.9 MB/s through d2x, from all over the game 2.3 and 2.0 MB/s.
- **Mario Kart Wii**, alone and with the strap screen pack: a race each time. HOME and Wii
  Menu led back to RiftWii.
- **New Super Mario Bros. Wii**, the RVZ with the blank signature: a level was played.

### The parts together

The first build with the card, packs, RVZ, any signature, USB and the Wii U's table in one
(version 11 of the piece, commit `a144814b0`) ran on 30 December 2026 in the real-IOS Dolphin
build only, one run of each:

| What | What happened |
| --- | --- |
| `ioscard`, and `readtest` twice with Super Mario Galaxy from the card | The same in all 8 parts; the same data in all rounds as in the earlier runs |
| Super Mario Galaxy, WBFS in 3343 fragments on the card | Title screen, 1294 decrypted reads, none failed |
| Mario Kart Wii, WBFS in 2851 fragments, and the strap screen pack, both on the card | The French strap screen, 1270 decrypted reads, none failed; nothing asked to write to the card |
| New Super Mario Bros. Wii, RVZ with a blank signature on the card | Its intro; 622 reads through the shared card, none failed |
| `iosusb`, and `readtest` twice with Super Mario Galaxy from USB | The same in all 8 parts; the same data in all rounds. Dolphin counted no write to the drive and no failed command. |
| Super Mario Galaxy, the same WBFS on USB | Title screen, 1460 decrypted reads, none failed; no write to the drive |

Since version 12 the piece also gives the USB drive to others, for packs beside a USB game and
an RVZ on USB. Commit `0d8d54e07` ran the same day in the same Dolphin build. The six cases above
passed again, and these ran for the first time, one run of each:

| What | What happened |
| --- | --- |
| Mario Kart Wii, a WBFS on USB, with the strap screen pack on the card | The French strap screen, then the title and the demo's races |
| The same with the pack on the same drive | The same; 29 reads through `/dev/usb2`, 20 of them from the pack's file, none failed |
| New Super Mario Bros. Wii, the RVZ with a blank signature, on USB | Its intro; 1006 reads through `/dev/usb2`, none failed |
| Mario Kart Wii on the card with the pack on a USB drive | Refused with the reason, and RiftWii had the drive back |

In these and in the two USB cases above Dolphin counted no write to the drive, no failed command
and no transfer error, and nothing asked `/dev/usb2` to write. In the three new games nothing
wrote to the card while they ran.

**Saves on the card, in Dolphin only** (30 December 2026, version 10 of the piece, commit
c19819e86, made-up cards, one run of each). Five runs, all as they should be:

- New Super Mario Bros. Wii as an RVZ, with no save: the game made one by itself ("save data
  has been created"). A second start of the same card went well too.
- Mario Kart Wii with a pack that keeps its save on the card and copies the console's: the
  copy had its 4 files, and the game got to the race it shows by itself.
- What has to be refused was refused, and without the words nothing was written.

After each run a check of the card's file system found nothing wrong, and the game's file was
byte for byte the same. Dolphin's card never fails, never stays busy and can't be pulled, so
this says nothing about faults.

**Saves again, in Dolphin only** (the same day, commit d31ceda06, one run of each, thirteen runs).
The script's verdict was "fail" for ten of them, mostly because no game's Reset was made ready: a
mistake of RiftWii's, corrected since. What those runs do show:

- New Super Mario Bros. Wii made its save on the card and read it back in a second start, and
  got a copy of the console's save; Mario Kart Wii with the pack got a copy of the console's
  four files. No write was refused or failed, none went to a file that is only read, the console's own
  saves were not written, and the cards were in order afterwards. The pack with
  made-up downloadable content started, and its files were counted as only read.
- When RiftWii ran out of memory or crashed while it wrote, it said that the card may be
  damaged, wrote nothing after that and started no game. No write had been refused there.
- The run with a refused write shows nothing: the test build crashed before that write, by a
  trap that Dolphin takes and a Wii would not.

**Saves a third time, in Dolphin only** (the same day, commit fd58e9d09, one run of each, seventeen
runs, fourteen of them as they should be):

- The first and second start with a save, the copy of the console's saves and the pack did as above.
- **When RiftWii ran out of memory, crashed or had a write refused,** it said that the card may be damaged and
  started no game. A file that was changed only in libfat's cache right before was changed on the card
  after it ran out of memory, and as it was after the crash and the refused write. After that refused one
  nothing more was asked to be written.
- **At the game's own Reset** Mario Kart Wii with the pack and New Super Mario Bros. Wii as an RVZ wrote
  their request to the card. The next start refused both, and wrote nothing: the request said `from=disc`
  and had no path, as `autorun.txt`'s `launch` had not told the code that makes it which file the game is. That
  is corrected since. A launch from the menu has always told it.
- **A request made by the test's script, in the right words,** and answered with yes was deleted and read back,
  and RiftWii started its piece again and then New Super Mario Bros. Wii, which made its save.
- With no answer, with "no" and with another card's request, not one byte of the card changed.
- The pack with made-up downloadable content started. The script counted one title where RiftWii's log says
  two, and RiftWii is right: it serves a title's folder named in capitals under both spellings.

**Saves a fourth time, in Dolphin only** (the same day, commit aa515d87b, one run of each, nineteen
runs, all as they should be). They were made before the corrections that are named below.

- What went well the third time did so again.
- **At the game's own Reset** both games wrote a request with where they are on the card. The next start asked,
  was answered with yes, deleted the request, read the card back, started the piece again and then the game
  with its save. The test started RiftWii then, not the channel.
- **The question** was on screen, from a picture in MEM2, with no answer for as long as the run took. Not
  one byte of the card changed, nor with a request made on another card.
- **B** took the request off and opened RiftWii's menu. No other file changed than on a start without a request.
- **HOME** changed not one byte, and RiftWii left. Dolphin ended with that, so where it leads was not seen.
- After a game had made its save, FSInfo's number was too high by just the clusters of its files: 2, 3 and 93.
  The check of the file system had no other complaint.

**Saves a fifth time, in Dolphin only** (the same day, commit 2dd70b049, one run of each, twenty-three runs, all
as they should be). They were made after these corrections: the first failed write ends all others while the
request is taken off; the request's file must still hold the game; what the screen says of a `restart.txt` that
can't be understood; a card that is only mounted later, or put in at the menu, is looked at before it can be
written; and the question's picture is given back before the menu or a launch. The late card has host tests of its
steps only. New in these runs:

- **A request for another game than its file holds**, and a `restart.txt` of 512 bytes that mean nothing, were
  refused, each with its own text and without A. Not one byte of the card changed.
- **A card with no `restart.txt`** but with an answer to a question went to the menu, and nothing was asked.
- **A made-up failure of the first write** after "yes": RiftWii said that a write failed and that the card may
  be damaged, asked the card for no write at all, started nothing and left. Not one byte changed. In which
  step it noticed, the mount or the delete, is not in its words.

Corrected after those runs, and what of it had not run in the sixth round below either. With host tests: the reasons on screen for a `restart.txt` that can't be read, a file that is no Wii disc and a serial number that can't be
read; when a card at Home starts and stops being left alone, the swap that nobody saw included; and the SD driver's refusal of
writes meanwhile. Only compiled, with no test at all: Home's use of those two, its notice and its other words for such a
card, and B when the question had no picture in MEM2.

**Saves a sixth time, in Dolphin only** (the same day, commit 10259352c, one run of each, twenty-six runs, all
as they should be). It is the build with the saves alone (version 10 of the piece), not the one with the parts together. Nothing of
the Mac was bound to an emulated remote or pad, and the remote's reports have no button in any run. The twenty-three of the fifth round went as they had. New:

- **The question stood without an answer** in two more runs, for 109 seconds each. Not one byte of the card changed.
- **A FAT16 card** without a request: nothing was asked, and RiftWii's menu opened.
- A second reader must now agree that there is no request. It did in every run that starts without one on a FAT32 card.

After those runs only this was changed in RiftWii: a launch that failed after RiftWii had let go of the card, to load the game's own IOS,
got it back with `fatInitDefault`, and now gets it through RiftWii's SD driver as everywhere else. That has not run. No
launch with the piece gets there, as it keeps the IOS that is running.

**The parts together with saves, in Dolphin only** (the same day, version 13 of the piece, commit 0edc3d025, one run of
each, thirty-five runs). It was the first run of a piece that can both read a USB drive and write to the
card, one of the two in each run. The script passed thirty-two and failed three:

- **Passed:** the ten cases of "The parts together" and twenty-one of the twenty-three of the fifth round of saves went as they had with
  one half each. Dolphin counted no write to the drive in any run with a USB drive, no failed command and no transfer error.
- **New, and passed:** a game on USB, launched with the words that allow writing to the card, was refused with the reason. The
  piece's card was never opened, and nothing asked to write to it.
- **Failed: Mario Kart Wii with the real Retro Rewind and its save on the card.** It got to Retro Rewind's title
  screen, with 11 writes done and none refused. The script was wrong: it still wanted the log to say that the game's own
  Reset is lost, as on a card that is only read. With the words the Reset is kept, and the log said that its
  request was ready.
- **Failed: the question that nobody answers.** 27 seconds after it came, the answer was yes, and the game
  started and wrote to the card, as it should after a yes. **The press came from the run's emulated Wii Remote**, not
  from RiftWii: in Dolphin's own record of what IOS and RiftWii said to each other, the remote's reports have A down from 28.3 to 33.4
  seconds after the start, once in the whole run.
- **Failed: B at the question.** RiftWii's menu opened as it should. Then its "What's new" window was closed, which the run it is
  compared with had left open, so `whatsnew_seen.txt` differed. Here too the remote's reports have A down once, from 16.81 to 16.88 seconds.

What pressed A is not in the logs. The Mac's mouse fits: Dolphin binds A to its left button by itself, those runs had that binding,
and the Mac was in use. So that round has not shown that the question waits for an answer. The fourth, the fifth and the sixth
round of saves have, the sixth with nothing of the Mac bound, and so has the round below.

**The parts together with saves a second time, in Dolphin only** (the same day, version 13 of the piece, commit ad7e883a6, one run of
each, thirty-nine runs). Nothing of the Mac was bound to an emulated remote or pad, and no report of the remote has a
button. The script passed thirty-eight and failed one:

- **The three that had failed passed.** Retro Rewind ran with its save on the card, and the log said that the request for its Reset was ready.
  The question stood without an answer for 47 seconds in one run and for 108 in two more, and not one byte of the card changed. With B as the answer the menu
  opened and no other file changed than on a start without a request.
- **The rest passed too:** the other parts as before, and all twenty-six runs of the sixth round of saves. In no run was anything written to the USB drive.
- **Failed: the game's own Reset during a game on USB**, which was new. It was the script that was wrong. It looked for RiftWii's line in the log that has it only when
  the piece has the card. It also wanted to see the game come back, and this Dolphin can't show that: the game's own shutdown was there, 64 seconds after the
  start, and ended with requests to the console's network program, which got an error. Then the game asked for nothing more and the picture stood still. The two runs of a Reset
  with a game on the card stopped at the same request. Judged again without that demand, the same logs pass: the log said that the Reset is lost, and
  why, no request was on the card, and nothing was written to the card or the drive. **It does not show that the game comes back.**

RiftWii's code changed in one place since the build of those runs, and that has not run: in the test build the log now names the piece, and not d2x, as
what has the card when a game without RiftWii's code beside it loses its Reset.

**Saves in the host tests.** There the runtime's own
FAT code plays a game that makes a save beside the old one and puts it in its place, changes
it, makes it longer, fills a folder until it grows, renames and deletes, and a pack that makes
a folder and files with the "file" device. The piece's ARM words do the 282 writes of that to
a made-up card. The end is right with answers that stay in the ARM's data cache and with
ones that don't, and a second start reads the save back. Then the same again with one fault
at each of the 282 writes: the card refuses it once, or for good; it is written, or
half written, but no answer comes; the card is gone, with nothing or half of it written.
A single refusal changes nothing. After each of the others no later write
reached the card, every later call that had to write failed, a strict check of both
copies of the FAT found nothing beyond the list in "Saves on the card", and no sector
outside the save, the pack's written files, the FAT and free space had changed. The
made-up card answers at once, but for tests of their own in which it does not answer up to
60 times after a write, is pulled or swapped between two writes, or has only its last
cluster free. The game's calls go through RiftWii's real code beside the game
(`runtime/resident/rt_hook.c`), its sending again included. Three things in there no test has
run with the piece: calls that the game does not wait for, the pause between two tries, and
the PowerPC's own cache, which must be written back before the piece reads from memory.

**The Reset's request and downloadable content in host tests.** The lines that make the request
run there for a WBFS, an ISO and an RVZ, with and without packs, as picked in the menu and by
`autorun.txt`, and the next start's own code takes each of them; a game on a USB drive gets no line for the
piece. RiftWii's code beside the game writes the request through the piece's words: the sector is the only one that
changes, what is in it reads back as the same launch, a RiftWii without the piece refuses it,
and after a write that failed the channel is not started. The same code opens, reads and
seeks in a made-up title's content; a write into that content's file is refused, a save beside it
works, and with the card gone the read fails.

## What was not tested yet

- **Version 13 of the piece, which can do both: read a USB drive and write to the card**, on a real Wii. In
  Dolphin each run used one half. RiftWii's code that starts the piece, hands the card and the
  drive over and takes them back (`wii/`) has no host test,
  but for the driver of the shared card (`d2xsd.cpp`), the search for the USB drive before the piece gets it (`usbhold.cpp`, with the
  time limit in `usbscanlimit.cpp`), RiftWii's own reader of the card slot (`sdio.cpp`) and the parts kept apart for the tests (`src/`,
  `include/`).
- **The return after the game's own Reset during a game on USB.** The log says that the Reset is lost, and why. In Dolphin the
  game shut itself down and stopped there (see above). On a Wii it may come back without its pack, or the screen
  may stay black.
- **Packs beside a USB game and an RVZ on USB, on a real Wii.** Nor how fast they are there through
  the 8 KB room.
- **The refusal of a launch after the piece did not let go** of the card or the drive.
- **The joined build on a real Wii.** The runs there had some of the parts each.
- **Bigger packs on a real Wii.** The one that ran there swaps one file.
- **A game that opens the card slot itself, late.** Only the host tests have shown that it
  gets "no such device". Nor has a launch been refused because an open could not be hooked.
- **A game on USB with its own SD card driver**, with or without packs.
- **The piece's USB reads and a game from a USB drive on a real Wii.** Both halves, the
  piece and RiftWii's hand-over, ran together in Dolphin only, with its made-up drive,
  which never stalls, sleeps, is slow or gets unplugged. The piece's answers to all of
  those, and to two drives, ran in the host tests only. RiftWii's side of such a
  failure, a launch that stops with the drive in the piece's hands, ran nowhere. Nor
  did a hub or the second port.
- **Whether IOS's own request 17 (cancel) clears a stalled endpoint of a real drive.**
  The piece uses it after a stall, as libogc's `USB_ClearHalt` does on this device. If
  it does not, the drive is reset instead.
- **START STOP UNIT on a real drive.** It ran in the host tests only.
- **The GameCube adapter or USB controllers beside the piece's USB drive.**
- **`readtest`'s speeds.** They need a real Wii.
- **Writes through the piece on a real card.** The host tests run them against a made-up
  card, and Dolphin ran the write test with an earlier version of the piece. Its card never
  fails.
- **A game that saves through the piece on a Wii.** Dolphin has shown only the two games
  above.
- **The question about a Reset's request** on a real Wii: its picture in MEM2, its buttons on a real
  controller, and the ways out of it. The host tests have its steps in their order, with each one failing, and
  which button is which answer.
- **That a console ignores `piece_again`.** The check for a data cache is unproven: it has not run on one.
- **A write that a card fails while the request is taken off.** Dolphin has run only a made-up failure.
- **A card that is pulled or swapped**, but on the made-up card.
- **Parts of the write test that no host test has**: the words it needs, that libfat lets go
  of the card before the counts are read and the game's image goes, and its asking for
  writes that must be refused. The host tests do have the piece's own refusals.
- **The game's own Reset** from its press to the game again, in one go. Dolphin does not start the
  channel for the game there. The two halves have run one after the other (see above).
- **The installed channel on a card with a request.** Open: it writes its log to the card before RiftWii can ask
  (see "The game's own Reset").
- **A game that uses a pack's downloadable content.** In Dolphin a pack with made-up content
  started, and no game asked for that content.
- **An ISO up to a title screen.**
- **A fourth game.** Super Mario Galaxy, Mario Kart Wii and New Super Mario Bros. Wii are
  the only three that ran.
- **A changed copy being refused on a real Wii.** That has run there only
  without the piece.
- **A long session on a copy.** Wii Fit was played on the changed copy, but
  for how long was not recorded.
- **How often it works.** Each real run was done once, on one Wii. A mistake
  in the cache handling could show only now and then, and Dolphin cannot show
  it: its memory is always up to date for both processors and its ARM cache
  instructions do nothing.
- **A Wii U.** Its build of the disc drive's program is only known from d2x's table
  and one owner's report, and nothing here has run on one. Three things were only seen on
  a Wii's IOS and are taken to hold there: the kernel hands over a module's header between
  `0x13000000` and `0x14000000`, a game's memory ends at `0x13600000` under IOS58
  (`IOSRT_GAMES_MEM2_END`), and the memory for the piece is not used by anything that the
  files don't name. Before a reload on a Wii U, RiftWii also changes ES, a part of the
  running IOS, to keep the hardware access for the picture's shape, and it may do so again
  before a game. That has not run together with a copy.
- **A disc of Mario Kart Wii or Wii Play on the copy of IOS58.**
- **Any system files** other than the ones used in the runs above.

The stub does not assume that the kernel passes the loaded image in r6 or has
flushed its caches: it checks r6 and every word, flushes the ARM data cache
itself, and leaves the installed image alone when something differs.

## What was found

[Pro2vWii](https://github.com/siahisaforker/Pro2vWii) adds a controller driver
to the Wii U's Wii mode this way and keeps it there when a game loads its own
IOS. Its developer lets RiftWii use the code. Two places in the kernel matter:
the call after a module is loaded, and the last one before the next IOS starts.

- **A Wii's kernels are not a Wii U's.** None of the IOS versions of an
  original Wii matched Pro2vWii's list. The same two places are there, but the
  routines they name sit 32 bytes earlier.
- **IOS36 is a kernel of its own on a Wii.** On a Wii U it is the same as
  IOS31 to 35.
- **IOS28 leaves games more memory**, the part Pro2vWii's driver lives in. It
  is left alone on both consoles.
- **IOS9 to 22 are built differently** (one file of 50 or 51 pieces). Neither
  Pro2vWii nor RiftWii knows them yet.
- **The versions Nintendo emptied** (such as IOS4 or IOS60) have a known
  kernel, but not the pieces a game needs.

| Kernel | Wii | Wii U |
| --- | --- | --- |
| IOS28 to 35, 38 | known | known |
| IOS36 | known, its own | known, as IOS35 |
| IOS37, 41 to 55 | known | known |
| IOS56 to 62, 80 | known | known |
| IOS9 to 22 | not known | not known |

Checked with one Wii's system files (in the Gecko emulator) and one Wii U's.
Other consoles may hold other versions.

## What is missing

1. Saves and packs that write, on the card the game is played from, without the words that
   allow it. Before that they have to work on real cards.
2. The same for a game on a USB drive, first with its saves on the card.
3. Runs of the joined build on a real Wii (see "What was not tested yet").
4. Keeping all that when the game loads its own IOS.
5. Longer tests on original Wiis, and any on a Wii U.
6. The piece's counts and its last error after a game has ended. They are in its
   memory only. RiftWii could look for them at its next start, but whether that
   memory survives the way back is not known.
7. Starting the piece from the menu instead of an autorun file. At least two
   things are missing for that. Home's watch for a card that is taken out and put back
   starts the card driver itself, so it must know that the piece has the card. And after a
   failed launch there is no offer of a problem report, because RiftWii does not restart.

Dolphin's ordinary IOS imitates IOS instead of running it, so it can't test
this. The real-IOS Dolphin build and Gecko run the real one.

d2x stays the way games start, also for every IOS that isn't known.
