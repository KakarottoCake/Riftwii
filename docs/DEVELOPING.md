# Developing RiftWii

Start with `MAP.md` for where the code is and `ARCHITECTURE.md` for how it
works together. This page covers building, testing and releasing.

## Building

Everything builds on Windows inside devkitPro's MSYS2 shell (plain Git
Bash cannot find the C++ headers). From the project root:

```
# the host library and its tests
cmake -S . -B build-host -G Ninja
cmake --build build-host
ctest --test-dir build-host --output-on-failure

# the Wii app: riftwii.dol and riftwii.elf
export DEVKITPRO=/opt/devkitpro DEVKITPPC=/opt/devkitpro/devkitPPC
make -f Makefile.wii
```

The host build needs zlib's headers and library (`zlib1g-dev` on Debian/Ubuntu,
`zlib-devel` in devkitPro's MSYS2), for the streaming ZIP reader and its tests.
With Python 3 installed, `ctest` also runs the offline tool tests and three
GameCube loader checks. The theme picture test needs Pillow. Install it with
`python3 -m pip install Pillow` or `py -3 -m pip install Pillow` on Windows. `vsd_entries`
shows as skipped until the Wii build makes `build-runtime/riftwii_vsd.bin`.
The Wii CI job requires that file and checks its entry points.

The Wii build needs devkitPPC, libogc, libfat and the portlibs `Makefile.wii`
lists (FreeType, zlib, libogg/tremor), and the `zstd` command-line
tool (devkitPro's MSYS2 has it), which packs the runtime blobs, the
translations and the GPL text. Python 3 then adds the translations and the
GPL to `riftwii.dol` as the start-up stash (`tools/dol_stash.py`,
[MEMORY.md](MEMORY.md)); `riftwii.elf` has no stash. The menu font is not
in the DOL at all: it ships as `apps/riftwii/font.ttf` next to it. Last, the DOL is
packed (`tools/pack_dol.py`): its sections Zstandard-compressed behind a
small stub (`runtime/dolpack/`) that unpacks them when it starts, about
half the file the in-app update downloads and the Homebrew Channel reads.
The unpacked DOL stays as `build_wii/riftwii-unpacked.dol`, which the
plugin check and `tools/size_report.py` read. `make -f Makefile.wii
PACK=0` leaves `riftwii.dol` unpacked (for bisecting a start-up problem).
A packed DOL that does not unpack whole turns the screen red and stops.
Before the DOL, `Makefile.runtime` builds the in-game blobs into
`build-runtime/` (the resident runtime and its RVZ build, the pad hooks,
screenshots, the crash recorder, the Wii Remote log, the virtual SD card,
the GameCube blob, the return stub and the DOL's unpacker; MAP.md's
`runtime/` table lists them), linking each at two addresses to check it is
position-independent. The DOL embeds them with the Gecko code handler; the
GameCube ones go into the `gamecube` plugin instead.

The plugins ([PLUGINS.md](PLUGINS.md)) are built in the same `make`,
before the DOL, by `Makefile.plugin` (`make -f Makefile.wii plugins`
builds only them). Each is linked at two bases and
`tools/make_plugin.py` writes the `.rwp` with the DOL's version and build
stamp (the version and the commit, `2610-469-ga5ef290f`):
`build-plugins/plugins/<name>.<version>.rwp` goes to
`sd:/apps/riftwii/plugins/` next to `boot.dol`, and
`build-plugins/<name>/<name>.elf` (linked at 0) is the ELF a crash
report's `plugin <name> +0x...` offset is looked up in. The DOL's rule
ends with `make_plugin.py check`, so a DOL is never built next to
plugins it would refuse. Copy the DOL and its plugins together: a DOL
refuses plugins from any other build.

Things that bite:

- `Makefile.wii` compiles every source into one flat folder, so two
  sources may not share a base name (`redirect.cpp` and `rtable.c`, not
  two `redirect`s).
- Versions follow Dolphin's numbering: a release is its year and month
  (`2610`), and every build after it is that plus the commits since the
  release's tag (`2610-123`). `CMakeLists.txt` holds the YYMM
  (`project(Riftwii VERSION ...)`) and the tag (`RIFTWII_BASE_TAG`);
  `Makefile.wii` counts the commits with git at every build and rebuilds
  only the sources that print the version. A release is tagged with
  `v` and the DOL's version (`v2610-123`), built from that commit.
- The pugixml `-Wmaybe-uninitialized` warning is expected.

## Tests

`ctest` runs nearly 300 suites, mostly one per area (`tests/<area>_tests.cpp`): the XML
parser and planner, the patch engine, FST and disc parsing, FAT32 and
NTFS walkers, the WBFS mapper and WBFS drives, the resident runtime's C code (compiled
for the host with fake IOS calls), the FAT32 and NTFS engines, the
GameCube adapter driver and the PAD search, the titles, cheats and
settings files. The in-game code is built for both the host (tests) and
the Wii from the same sources.

CI runs the suites twice on Linux: as built above, with no build type, and
again with `-O2` (`-DCMAKE_C_FLAGS=-O2 -DCMAKE_CXX_FLAGS=-O2`), because the
Wii build is optimised and some bugs only show once the compiler optimises.
A few suites only run on x86-64 Linux: the low-memory ones (`rtfs`, `rtfat`,
`hook`, `rvz` and their differentials) need memory below 4 GiB, and some
others need the linker's `--wrap` (Linux and MSYS2 only). Elsewhere they are
skipped or not built, which is expected.

Translations: `python tools/lang_source.py` checks that every table entry
is still in the menu's sources and writes `wii/lang/*.po`. New Japanese
text must be in `wii/font/menu.ttf`: `lang_source.py` and the `menufont`
host test fail when a character is missing. With fontTools installed, run
`python tools/make_menu_font.py cut 'build-font/MPLUS1[wght].ttf' wii/font/menu.ttf`
to rebuild from the pinned Google Fonts source described in the script.
This static M PLUS 1 SemiBold subset ships as `apps/riftwii/font.ttf`,
with `OFL.txt`. The whole face stays in MEM2 across unmounts and updates;
no font data is embedded in the DOL (`wii/menu/fullfont.hpp`).
`wii/font/rounded.ttf` stays unchanged for logo art (`make_channel_art.py`) and supplies 205 rare
characters absent from the new source when the card font is generated.
Korean keeps `apps/riftwii/korean.ttf` and `Korean-OFL.txt`; it too stays in
MEM2 once used. `tools/make_korean_font.py` builds it from the pinned Noto
Sans KR source; [KOREAN_FONT.md](KOREAN_FONT.md) records its coverage and
checks. Translation checks also verify Korean against this file.

## Running in Dolphin

`docs/HARNESS.md` describes the isolated Dolphin setup
(`build-dolphin/user`). In short:

```
DOLPHIN_DIR=/c/path/to/Dolphin-x64 tools/dolphin/run.sh 240
```

runs `riftwii.dol` (or `DOL=...`) for 240 seconds and prints the USB Gecko
and Dolphin logs. Dolphin rebuilds its SD image from
`build-dolphin/user/Load/WiiSDSync/` at every boot, which takes more than
a minute on a large card, so short runs never reach the menu.

Two scripts on the card drive a run without hands on a controller:

- `sd:/riftwii/autorun.txt` skips the menu and runs commands, one per
  line, logging to `sd:/riftwii/autorun.log`: `disc`, `sd <path-or-id>
  [cios]`, `usb <path-or-id> [cios]`, `probe`, `layout`, `meta [dir]`,
  `dump <disc path> [sd path]`, `dol [sd path]`, `xml <sd path>`,
  `set <option>=<choice>`, `hook`, `nofallback`, `boot`,
  `launch`, `fillarena` and `wait <seconds>` (see the arena test below),
  `room host [code] [local-port]`, `room join <host-ip>:<host-port> [local-port]`, `room watch <host-ip>:<host-port> [local-port]`
  (a room code in place of the address joins through the meeting server),
  `channelread <16-digit-title>` (reads a channel's program,
  ticket and certificates as a launch does, without starting it) and
  `channelboot <16-digit-title>` (reads them and starts the channel),
  `returncopy <sd:/folder> <16-digit-title>` (copies the return channel
  and the IOS it starts on from the Wii's own NAND, where both must be
  installed, into that emulated NAND, as a launch from it does; it fills
  in an existing emulated NAND and does not make a new one).
  For a two-player test, select the same game on both cards first (`disc`,
  `sd SMNE01` or `usb SMNE01`). Replace `launch` with `room host 53801`
  on one and `room join <host-ip>:53801 53802` on the other. Start the
  host first. The default local ports are 53790 and 53791. Use matching
  test plugins. The room saves `netplay.txt`, passes keys in memory and
  launches automatically, also with `online = off` on the card. `room host code` also asks the live meeting
  server for a room code and, in a test build only, writes it to `autorun.log`
  (`Test build only, room code: ...`) for the other side's `room join
  <code>`. The test room skips router setup, but the game
  launch still uses the normal network settings. For three or four Wiis,
  start the extra guests with the same host address and a different local
  port each. The Wii test host waits six seconds after the last room size
  change and needs a reply from each guest before starting.
  `netshares` scans the SMB2/NFSv4.0 addresses in `sd:/riftwii/shares.txt`
  on the network worker and logs every game's safe share label, relative
  path, size, format, ID6 and title. It waits for the scan before the next
  command; passwords and bad configuration lines are never logged.
  `netshare <address> <path> [cios]` picks an RVZ on a share as the game
  (then `launch`), and the line is logged without its address. See
  [NETSHARES.md](NETSHARES.md) for server setup and limits.
  `pastetest` sends one line of made-up text to each problem-report paste
  site (dpaste.com, mclo.gs, paste.c-net.org) through the Wii's own TLS and
  HTTP code and logs each site's answer, so a site that changed or stopped
  taking uploads shows up without sending anyone's report.
  The driver is in the test build only:
  `make -f Makefile.wii TEST=1` (the DOL is `riftwii.dol` again, so keep a
  copy of the release one). A release build leaves `wii/launch/autorun.cpp`
  out, and with an `autorun.txt` on the card it starts the menu and logs one
  line in `session.log` that it ignored the file. Switching between the two
  without `clean` is safe: a stamp (`build_wii/riftwii_test.stamp`) rebuilds
  `main.o` and `memlimits.o` when `TEST` or `WII_DEFINES` changes. The test
  build must act like the release one, so a test that needs the release
  build's room must not pass on the test build's extra: use the artificial
  limits below (`test_limits.txt`) to hold the memory back. CI builds both.
- `sd:/riftwii/guiscript.txt` (test builds only, like `autorun.txt`: a
  release build logs that it ignored the file) plays input into the menu and saves
  screenshots (`wait`, `point`, `nopoint`, `press`, `gcpress` for a GameCube
  controller's A or B on port 1, `hold`, `release`,
  `glide`, `shot`, `slowmo <factor>` to stretch every
  transition for frame-by-frame screenshots, `failnext` and `crash`
  to test the way back from a failed launch and the crash screen, and
  `poweroff` as the last line to end the Dolphin run; see
  `wii/menu/guiscript.hpp`). After a restart the menu reads
  `guiscript-restart.txt` instead. Pull the screenshots (and
  `crashscreen.bmp`) out of the SD image afterwards.
- `sd:/riftwii/test_netplay_menu` (an empty file, test builds only) lets
  such a script open the netplay pages with `online = off` on the card. The
  room then asks the live meeting server for a code, and does not ask the
  router to open its port.

- GameCube games have test switches too: empty files in
  `sd:/riftwii/gc/test/`, read only from there so a stray file among a
  player's cards, saves and controls cannot set one. `trace` enables repeated
  SD trace writes for diagnostics; normally only a crash writes a record,
  preserving its problem report without periodic writes during play. Full
  tracing can itself cause stutter. After a disc music request, heartbeats
  appear as `where=stream` in `py -3.13 tools/gc_trace.py trace.bin --all`.
  Compare `stream_fetched` and `stream_consumed` (bytes read and decoded
  for this playback), `ai_vr` (stream volume, one byte per channel) and
  `ai_cr` (bit 0 enables playback). `ai_sc` is the hardware sample counter;
  RiftWii's software mixer does not need it to advance. The last track
  stays visible after cancellation; check `stream_playing` too.
  PAD diagnostics are coalesced until the
  next heartbeat, so their timestamp and live SI registers describe that
  later sample rather than the triggering PADRead. Without `trace`, a hang
  has no saved heartbeat history, and a normal exit has no saved Bluetooth
  history; runtime counters remain in RAM. The switches that act for the
  player work only in the test build (`make -f Makefile.wii TEST=1`, which
  builds the plugins with `RT_TEST_BUILD`); a release build names them in
  `boot.log` and ignores them, so a file left from a test run or dropped by a
  pack's zip cannot press buttons, crash or restart a game. These are
  `press`, `leave`, `crash`, `crashblack`, `streamonly`, `rumbletest`,
  `reset`, `exec`, `discchange` and `state`, beside `fakeremote` and `fakepro`.
  The release blob leaves their code out too, so every GameCube game keeps
  those bytes of MEM1 (`GC_TEST_ONLY_FLAGS`, `runtime/gc/gc_rt.h`).
  The rest (`trace`, `sd_slow`, `nowiden`, `keeparam`, `novihook`,
  `nomotor`, `nosisample`, `handover480p`, `handover480i`, `avekeep`,
  `nodsppatch`, `noarhold`, `nobt`) work in both builds, for testers'
  runs on a Wii. `press` (presses on port 1), `leave` (holds the way back), `crash` and `crashblack` (a
  crash on purpose, also on a blanked screen), `streamonly` (disc music
  alone), `nowiden` (16:9's hook without the widening), `keeparam` (ARAM
  addresses as the SDK gives them), `fakeremote` (a made-up Wii Remote
  through the controls map instead of the Bluetooth, for Dolphin, whose
  emulated remote a script cannot press), `fakepro` (the same with a
  made-up Wii U Pro Controller, which Dolphin cannot emulate, in its own
  report layout), `rumbletest` (the game's PADControlMotor called for the
  test remote's port), `novihook` (VIConfigure left as the game made it:
  480p only through the game's own mode), `nomotor` (PADControlMotor not
  hooked), `nosisample` (the SI's polling interrupt kept off, as on a Wii
  with no GameCube controller plugged in, so the PAD sampling stand-in
  runs), `nodsppatch` (the game's sound program left unpatched on a Wii),
  `noarhold` (ARAM DMA interrupts fire at once, without RiftWii's hold-back
  alarm), `nobt` (no Wii Remotes during the game: their Bluetooth is left
  alone), `handover480i` (an NTSC game given 480p handed over in 480i, as earlier
  builds did), `handover480p` (an NTSC game handed over with the VI and the
  Wii's video encoder already in NTSC 480p instead of 480i), `avekeep`
  (the encoder left as the menu's own mode set it, not set to the game's
  region; both for red and blue swapped in 480p) `exec` (a switch to another program at the 1500th pad read, to the
  disc's own with the argument `rwtest`: `sd:/riftwii/gc/exec.txt` is
  written, the game leaves, and RiftWii's next start launches it again),
  `state` (with Save states on: saves one at the 1500th pad read and loads it at
  the 2100th and after every 900 more), `discchange` (with a disc 2 beside the game: the blob stops the motor
  itself at the 1500th and 2200th pad reads, so a two-disc game's change
  can be tried in a game that never asks for one; ARCHITECTURE.md, "5.
  GameCube games"), `bba` (answers EXI channel 0, device 2 as a GameCube
  Broadband Adapter so a game sees one, and bridges Ethernet frames over
  UDP port 53780 when Wi-Fi is up, falling back to stage 2 drop-only mode
  if network setup fails. Use `tools/gcnet_peer.py` on a PC on the same LAN,
  optionally with `--echo-arp`, to inspect frames and test ARP replies) and
  `reset` (the blob presses Reset twice, the
  restart, `GC_FLAG_RESET_TEST`). The first GameCube
  line of `sd:/riftwii/boot.log` lists the ones that are on. The test
  remote's results take the `projection_callers` words of the trace
  (`tools/gc_trace.py`), which that run does not need.

  `sd_slow` gives every runtime SD request a minimum duration of 1.5 ms
  plus 0.12 ms per KiB (9.18 ms for 64 KiB), including writes and SD status
  commands. The deadline starts before sending to IOS. It delays reporting
  completion, so it works with instant Dolphin replies and with the
  asynchronous worker; remove the file to disable it. Boot logs name it
  once when enabled. Leave `trace` off when comparing audio.

  `py -3.13 tools/gc_hooks_emutest.py --devkitppc C:/devkitPro/devkitPPC`
  runs the EXI hook trampolines and the DVDLow and load hook trampolines
  of `runtime/gc/gc_entry.S` and of its old copy in
  `tests/fixtures/gc-legacy/` with the same game registers (Unicorn); the
  reset and exception (fatal) hooks are not covered. The current blob is
  entered as a game enters it: its front set up as the loader does, at
  MEM1's top, and its body run from a copy in MEM2. Both copies must
  make the same calls with the same arguments and
  leave the same stack and the same registers, except the scratch
  registers the new trampolines use: r12 and CTR for the EXI hooks (the
  far jumps'), r11, r12 and CTR for the DVDLow and load hooks (all
  volatile in the PowerPC EABI, and each hook is entered at a function's
  first word, so no caller relies on them). It is a manual check: it needs devkitPPC and
  `pip install unicorn`, and neither ctest nor CI runs it.

  `py -3.13 tools/gc_io_emutest.py --devkitppc C:/devkitPro/devkitPPC`
  checks the built PowerPC worker with Unicorn (`pip install unicorn`)
  and devkitPro's zstd executable. It exercises slow IOS completions,
  preserved registers/stack, SD/USB bytes, replacement commands, stream
  cancellation, refills without controller polls, ring wrap across USB
  fragments, save changes during writes, and a compressed RVZ group.
  Its simulated instruction clock is a deadline test, not a hardware
  performance measurement, and it does not replace game tests in Dolphin.
  `--keep-going` runs every test after a failure and lists the failures.
  It calls blob functions by their symbol in the ELF, so each must keep its
  symbol through LTO. The ones LTO was seen to inline or split
  (`gc_bt_poll`, `gc_card_flush`) are marked `GC_EMUTEST_ENTRY`
  (`runtime/gc/gc_rt.h`), which keeps them whole; the rest keep theirs today.
  A call to one that has lost its symbol stops with a message naming it:
  mark that one too. Marking costs the game a little speed, so only the
  functions that need it are marked. It finds zstd on `PATH` first, then
  under devkitPro's MSYS2.

Dolphin cannot run a d2x cIOS, so SD and USB image boot can only be
checked on a Wii (`docs/USB_HARDWARE_TEST.md`). What Dolphin does check
well: the menu, disc launches with packs, the resident runtime (its
Gecko lines and Dolphin's DI and SD logs), savegames, and heap placement
(RiftWii poisons the IOS reload area there, see `ARCHITECTURE.md`).

### The plugin test switch

`sd:/riftwii/plugin_test.txt` loads plugins at the menu's start, which
nothing else does, and logs every step to `session.log`:

```
load gamecube
```

The plugins are read from the running DOL's
folder (`argv[0]`, else `sd:/apps/riftwii/plugins/`; Dolphin passes no
path), or from `plugins = <folder>` in `settings.txt`.

The refusals: a `load <name>` line for a plugin that isn't there, or a
file changed with `tools/make_plugin.py variant` (`--damage` for a broken
hash, `--api 2` or `--stamp 2610-1-g00000000` for another RiftWii's
plugin, `--name` to load it under another name), each give one log line
saying which check failed and Home's notice with the sentence a player
would see. Nothing of a refused plugin runs. Leave no `plugin_test.txt`
on a tester's card.

## Logs to ask testers for

- `sd:/riftwii/session.log`: the menu, from start to the launch.
- `sd:/riftwii/boot.log`: the last launch, up to the jump into the game.
- The Wii model, the System Menu version and which cIOS is installed.

## The Wii Remote log

A Wii U Pro Controller works in RiftWii's menu (libogc reads it) but in no
game. To learn why, a launch keeps what the game's Bluetooth and Wii Remote
libraries would print in a debug build (`runtime/wlog`): retail games
compile those prints into empty functions, and the blob takes their place.
Leaving the game through HOME > Wii Menu saves it to
`/shared2/riftwii/wpadlog.bin`; RiftWii's next start turns it into
`sd:/riftwii/wpadlog.txt`, which goes into problem reports. Link keys are
never written out and Bluetooth addresses keep only their last byte.

It is on when the menu saw a Wii U Pro Controller: a pairing alone is not
enough, because the log takes 43 KB of the game's MEM2 and the blob 10 KB of
MEM1 (Newer Super Mario Bros. Wii from an RVZ ran out of MEM2 with them).
`wpad_log = on` in `settings.txt` keeps it for every launch but code builds
(Dolphin tests, while a code build needs `pro_controller = every`, below),
`wpad_log = off` never. Not in games that clear MEM1's top. A code build
(Super Smash Bros. REX, Project+, the Project M mods) has no room for the
log: it gets the Pro Controller translator alone (`riftwii_wlog_translate`,
about 9 KB), at the top of the game's MEM2 below the adapter's code and the
crash recorder, through jumps in low memory, when the menu saw a Pro
(`pro_controller = every` in Dolphin). It stays out where it doesn't fit,
where a code in the list writes into its memory, or where the game's MEM2
set-up isn't one RiftWii knows how to run code from. boot.log says which,
except where the log ends before the plan (a virtual SD card on the SD card,
or the game-time runtime reading the SD card): it then says only that the
translator was wanted, and the rest is on screen. A code in the run before
the game that changes its memory, or moves the MEM2 arena's end over it,
takes its hook back out (as the adapter's check does for its own code).
Codes that change it later, while the game runs, aren't seen.

Test builds (`make -f Makefile.wii WII_DEFINES=-DRIFTWII_TEST_LIMITS`) can
also run a game short of memory, to find out whether a crash is one:
`sd:/riftwii/test_limits.txt` with `game_mem1_kib = N`, `game_mem2_kib = M`
or `game_mem2_top_kib = T` takes that many KiB off the end of the game's
MEM1 arena, the start of its MEM2 arena or its end. In Dolphin, Newer Super
Mario Bros. Wii v1.30 runs with 336 KiB less MEM2 and dies at the start with
352 KiB less.

For this one, build with both switches,
`make -f Makefile.wii TEST=1 WII_DEFINES=-DRIFTWII_TEST_LIMITS`: it runs
from `autorun.txt`, which the limits-only build ignores.
`mem2_arena_left_kib = N` leaves the loader's MEM2 arena as a large
library's menu does (covers and the Wii Menu's sounds), N KiB left, at
autorun's `fillarena` or `launch`, whichever comes first (not `room`); `heap_grow_kib = H`
grows the heap by H KiB first and frees it after, so the heap has room as on
the tester's Wii (pass more than MEM1's heap, e.g. 12288, to grow it into
MEM2; the line says if it landed in MEM1). The log says "MEM2 arena filled"
with what was left, or "the MEM2 arena limit was NOT applied" with why, and
then the test is void. Values over 65536 (all of MEM2) are refused and the
arena is left alone. A refused or unapplied limit stops the script, and so
does a `fillarena` with nothing to do (no setting, or a build without test
limits). The USB drive's memory is taken at start-up (main.cpp,
ReserveUsbBuffers; docs/MEMORY.md), so the knob shows that a full arena still
works; the "USB buffers" line shows it. To try a drive plugged in late, on a Wii:

```
fillarena
# plug the drive in while this waits (1 to 120 seconds)
wait 30
usb RMCE01
launch
```

The same blob runs the Wii U Pro Controller translator and keeps a trace of
the game's Bluetooth traffic in the log (docs/BLUETOOTH.md).
`pro_controller = off` keeps the trace and leaves the traffic alone;
`pro_controller = every` takes every link as a Pro Controller, so the
translator runs in Dolphin (whose Wii Remote then has no buttons of its
own). `build-dolphin/wlog_memdump.py` saves the log from the running game's
memory when HOME > Wii Menu cannot be reached.

What the logs showed: right after a controller connects, the game's Wii
Remote library reads one byte at address 0x1770, past the end of a Wii
Remote's memory, and takes the error a Wii Remote answers as "firmware 2.1
or later". The Pro Controller hangs up on that read instead. `wpad_probe =
valid` in `settings.txt` (a test, off by default) makes the probe read
0x0016 and the answer's handler take the error path anyway, so Wii Remotes
behave as before (`find_wpad_probe` in `src/patching/wpadlog.cpp`; found in
Mario Kart Wii, City Folk and Brawl).

## A game that only fails on a console

`debug_off` in `sd:/riftwii/settings.txt` turns RiftWii's launch extras
off one at a time (`wii/launch/boot.cpp`, `debug_off`), so a tester can bisect
what Dolphin cannot show:

```
debug_off = bca, fault, dolswitch, 480p, returnto, consoletype, prerun
```

`bca` the retail BCA answer, `fault` the crash recorder, `dolswitch` the
cheats' hook on jumps to another executable, `480p` the 480p fix,
`returnto` the return-to patch, `consoletype` the console type RiftWii
writes at 0x8000002C on a Wii, `prerun` the code handler's run before the
game's entry, `closepart` the partition close before a Homebrew Channel
app (CTGP) starts, `wpadlog` the Wii Remote log, `musicresume` the menu's
music coming back after an SD, USB or burned-disc launch's cIOS reload (it
fades out before the reload either way). `identify` lets a
WiiWare or Virtual Console game start with RiftWii's loader even when ES
won't run it as its own title (only for testing in Dolphin, whose ES
refuses that to anything but the Wii Menu; the game's saves may not open).
`padmem2` puts the in-game pad code (the GameCube adapter and the
stand-in) back below the MEM1 arena's top, where it was before it moved to
MEM2, for a game that turns out not to run code from MEM2 (it then belongs
in `game_runs_no_mem2_code`). It leaves a code build and a game that clears
MEM1's top alone: they keep the pad code at MEM2's top, and one of those
games that runs no code from MEM2 gets none either way. `netmem2` does the
same for netplay's code and the resident runtime's in a netplay game. `netaudio` leaves the sound chip
at the menu's 48 kHz for a netplay game (docs/WIINETPLAY.md). `reset` the hook that has a Wii game's own Reset (HOME Menu > Reset)
start the game again through the RiftWii channel
([HEADLESS.md](HEADLESS.md)). `slotb` keeps the codes that write to memory
card slot B on a Wii U (a USB Gecko log; RiftWii switches them off there,
`switch_off_slot_b_codes` in `src/data/cheats.cpp`). `boot.log` names each one left out. Start with all of them,
then halve the list. The PMEX Remix crash on a Wii (2.7.0 RC9.2) was found
this way: it was the crash recorder.

A code build (REX, Project+, a `gameconfig.txt` build) can also start
without these extras at all, set per mod in `sd:/riftwii/codemods.txt`
(`include/riftwii/codemods.hpp`; the Mods page's Extras row, or asked at
each Play), or `code_build_extras = off` for a launch without the menu (autorun, another loader): only its codes, `gameconfig.txt`'s words, the code
handler's run before the game and the USB controllers plugged in. REX went black on a tester's Wii U (2610-412).
A code build's crash recorder goes by its own Crash logs switch instead
(off unless on; `code_build_crash_logs = on` without the menu), with
extras or without (#496).

`build-dolphin/sim.sh` runs one code-build launch on a card image
without folder sync and scores it (PASS or BLACK); `sim_matrix.sh` runs
every code-build card with the extras on and off. Test builds' keys in
`test_limits.txt`: `wii_u_card_slots = 1` treats the console as a Wii U
with no memory card slots, so the slot B codes are switched off in Dolphin
too; `wii_u_picture = 1` treats it as a Wii U where the picture's shape is
set (`wii/core/tvshape.cpp`), so the writes show in Gecko's or Dolphin's
boot.log; `console_type_as_wii = 1` writes the console type in
Dolphin as on a console. Dolphin's IOS leaves MEM2's top where the same
IOS does on a Wii (0x935e0000 under Brawl's IOS36, 0x933e0000 under
IOS58), so a game needs no squeeze to have a Wii's memory;
`wii_mem2_top = 1` forces IOS58's layout, and `game_mem2_top_kib`
alone builds a layout no Wii has (Project+ goes black in it).

Dolphin has no cIOS and Gecko can't read its slots, so neither shows the
cIOS reminder before an SD or USB game ("Your cIOS is out of date", "Your
cIOS installation is incomplete"). In a test build,
`sd:/riftwii/test_cios.txt` stands in for the slots, one a line:
`249 current`, `251 old d2x v5`, `250 notd2x` or `248 empty`.

A slow network, as a real Wii's Wi-Fi often is (Dolphin uses the PC's):
in a test build, `sd:/riftwii/test_slow_net.txt` makes every download
through `HttpGet` (covers, 3D covers, boxes) slower, one `name value` a
line: `rate_kbps 32` (KiB a second), `latency_ms 1500` (added to each),
`stall_every 5` (every 5th times out), `outage_after 2` with
`outage_count 4` (downloads 3 to 6 time out, a dropped connection). The
log's first download names the settings. The release build leaves it out.

`debug_crash` in `settings.txt` (with `debug_off`, not in `test_limits.txt`)
breaks the game on purpose, to try the crash recorder: `debug_crash = pad` puts a read from address 0x28 at the
start of the game's PADRead (its main thread, every frame), or give a
hex address. In Dolphin, turn on MMU emulation (`FELK_MMU=1` for
`build-dolphin/felk-run.sh`), or the bad read is only a warning and the
game crashes a few steps later instead. The next RiftWii start that opens
the menu writes `sd:/riftwii/gamecrash.txt` (an autorun start skips it). Never leave it in a tester's settings.

`debug_reset = N` in the same file has the game restart itself N seconds
(1 to 60) after its main thread first sleeps, through its own
OSRestart(0) as the HOME Menu's Reset does, so the Reset can be tried in
Dolphin without driving a controller (a stub at 0x80001200 on the game's
OSSleepThread; `apply_debug_reset` in `wii/launch/boot.cpp`). It needs
OSSleepThread's first word free, so it is not set up when the adapter's hook
has the way back on (both take that word): drive the HOME Menu with a
Wii Remote then (Felk's `set_wiimote_buttons`). `debug_gecko = on` has the
runtime report every disc read it sees over the USB Gecko in slot B
(Dolphin's: `SlotB = 7`, TCP port 55020, or the next ports up to 55023
when the first is still taken, `tools/dolphin/gecko_log.py`):
`R<word offset>:<length>@<buffer>`, `M...` for a read it changed, and
`X...` for the steps of a Reset (`XR` OSRestart called, `XW` the request's
write and its IOS result, `XL` the channel's launch result: it only
reports when IOS refused). Never leave either in a tester's settings.

## USB Gecko log and the WiiRD debugger

Two rows in Settings > Help, for anyone with a USB Gecko (or Dolphin's
emulated one: `SlotB = 7`, read with `tools/dolphin/gecko_log.py`):

- **USB Gecko log** (`usb_gecko_log = on`): once RiftWii has mounted the
  SD card and read the setting from it (as it opens `session.log`),
  every `logf` line goes to the USB Gecko in slot B as it is logged, with
  the same timestamps as `session.log`, and so does whatever libogc and
  the libraries print to stdout and stderr (`wii/core/gecko.cpp`). The setting lives on the
  card, so nothing goes out before it mounts or without a card; after
  that, the PC keeps getting lines the card can't take, such as those
  logged after the card is put away at power-off. If nothing on the PC
  reads, the log turns itself off rather than hold up the Wii. Without a USB Gecko the setting
  does nothing but log one line saying so.
- **WiiRD debugger** (`wiird_debugger = off | on | pause`): Wii games
  start with Gecko OS's code handler with the debugger built in
  (`vendor-gecko/codehandler.s`, slot B, or `codehandlerslota.s`, slot A,
  whichever slot a USB Gecko answers in, B first), instead of the plain
  one, with the player's cheats if any and an empty code list if not.
  WiiRD or Gecko dotNET on the PC can then pause the game, read and
  write memory, set breakpoints and send codes. `pause` holds the game
  at its first frame until the PC lets it go. With no USB Gecko in
  either slot the plain handler is used and `boot.log` says so. So it is
  for a game whose launch puts RiftWii's hooks right after the code
  handler (code builds, and the games that clear the top of MEM1,
  `game_clears_mem1_top`): the debugger's longer handler would run over
  them, so WiiRD and `pause` are off for that game, even with a USB
  Gecko in a slot (`boot.log`: "WiiRD debugger: off for this game"). The
  handler's breakpoints write branches into the game's exception vectors
  (0x80000300, 0x80000D00, 0x80001300) when the PC asks for one, so an
  exception there goes to the debugger rather than to the game's own
  handler (and RiftWii's crash recorder, which hooks that). GameCube
  games are not covered (their code handler is the plugin's).

In Dolphin the RiftWii channel is not installed, so a Reset there shows
the fallback (`Reset: ... the RiftWii channel is not installed` in
`boot.log`, the game restarting without its packs). To see the request
round trip anyway, install the channel's WAD with Dolphin (File > Install
WAD to the Wii NAND) or, without it, `debug_reset_keep = on` next to
`debug_reset`: the title launch then is made to a title Dolphin does not
have, IOS refuses it, and the request is left armed instead of put back to
`--idle--`, which is what the channel's start would find; boot RiftWii again
(Dolphin's `-e riftwii.dol`) and its start takes the request up.

## A menu that freezes only on a console

`debug_gx` in `settings.txt` watches the menu's drawing
(`wii/menu/drawtrace.hpp`). `debug_gx = watch`: for a minute after a
game's page opens, and whenever the frames stop with the GUI not halted,
the menu's watchdog thread logs a `GUI watch` line once a second: the
frame count, where the GUI thread is (`render step "GX_DrawDone"` is a
GPU that never finished its frame), whether the menu's own thread is
suspended, and how often GX's command buffer filled up. `debug_gx =
drawdone` adds the GX trace: the GUI waits for the GPU after every
element it draws and keeps the last 16 in memory (class, name, last
picture's address, size and format); when the frames stop, `GX trace`
lines name them, the one the GPU stopped in first. Drawing is slower with
it. Off by default; a GX buffer that filled up is logged either way
(`Graphics: the menu's drawing ran ahead of the GPU`).

## Issue triage

`.github/workflows/triage.yml` runs `tools/issue_triage.py` on every new
issue and pull request. It uses plain word rules (no AI, no outside service, no secrets):

For issues:

- **Kind:** `bug`, `enhancement` or `question`, mostly from the title. When
  the rules aren't sure, the issue gets none and waits for a person. A kind
  someone already picked stays.
- **Area:** `gamecube`, `controllers`, `mods`, `netplay`, `wii u`, from the title or the
  answers in the bug and controller override forms (`.github/ISSUE_TEMPLATE/`).
- **`needs report`:** a bug without a problem report link, one of RiftWii's log
  files or a crash record. The workflow also posts one comment that says how to send a report.
  It doesn't ask maintainers, the controller override form, or reports about
  how the menu looks. The label comes off when the player
  comments, whatever they say, or adds the link to the issue.

For pull requests, when their first CI run starts, or else at the next CI run of anything:

- **Kind:** `bug` or `enhancement`, only when the title makes it plain
  ("no longer freezes", "Add ...").
- **Area:** the same as for issues, from the title or when at least half of
  the changed code belongs to it, plus `menu`, `storage`, `channel`,
  `launching` and `network` from the code. The last two only count files that
  belong to no other area.
- **`documentation`** or **`tests and tools`:** nothing else changed. A
  tool that makes something that ships (the packed DOL, the art) doesn't count.
- **None of these:** the area its title is about, or else the one most of its
  files belong to. A file no area has (`wii/core/`, for example) counts as
  `menu`, and a tool that only packs RiftWii as `tests and tools`. That can be a loose fit, but no pull request is left without a label.

A later push only adds labels while the workflow hasn't added any and nobody
has taken one off, so a label someone removed doesn't come back. A pull request
without a CI run of its own (it isn't for main, or it has a merge conflict) gets
its labels at the next CI run of any other pull request, of main or by hand:
each one also looks for open pull requests that have no label yet.

It never closes, assigns or removes anything else. A label the repository
doesn't have yet is made the first time it is needed. Actions > Issue triage >
Run workflow labels one older issue or pull request by its number, without a
comment.

To see what the rules make of an issue (not a pull request), without changing it:

```bash
gh api repos/KakarottoCake/Riftwii/issues/909 > issue.json
python3 tools/issue_triage.py --issue-file issue.json
```

A wrong label is a rule to fix in `tools/issue_triage.py`, with the issue's
title added to `tests/issue_triage_tests.py`.

## Releasing

### The release workflow

`.github/workflows/release.yml` does steps 3 to 5 below on GitHub, from
main's latest commit, with CI's pinned devkitPPC ([RELEASING.md](RELEASING.md)
has every step, check and error in full). Before running it:

1. Bump the version as in step 1 if the release line changes, run the
   checks of step 2, and commit the screenshots (step 4).
2. Write `release/notes.md` (the GitHub release notes) and
   `release/discord.md` (the testers' message), delete the `NOTES NOT
   WRITTEN YET` line in each, and push them to main. Each file's comment
   lists the names the workflow fills in (`{{VERSION}}`, `{{TAG}}`,
   `{{DOL_SHA256}}`, `{{SCREENSHOTS}}`, `{{RELEASE_URL}}`,
   `{{TESTER_ROLE}}`...). A line in `discord.md` that is only
   `![...](docs/screenshots/<file>.png)` goes out as an attached picture.
   The player README in the zip is `release/zip/README.txt`: add the
   release's line to it as before.
3. Wait for CI to pass on that commit, then Actions > Release > Run
   workflow with **dry-run**. It builds everything and publishes nothing:
   the run's summary shows the filled-in notes and Discord message, and
   its artifact holds the zip, `riftwii.dol`, `riftwii-update.pack` and
   both texts, for a last look (and a run in Dolphin) before they go out.
   Then have a tester start that artifact's `riftwii.dol` on a real Wii,
   from the Homebrew Channel and from the RiftWii channel, and publish
   only once it reaches the menu. Dolphin does not model everything a
   console does at start-up: 2611-239 ran in Dolphin and failed on every
   Wii (`docs/MEMORY.md`, "The 16 MiB line").
4. Run it again with **publish**. It makes the release `vYYMM-N`, titled
   "RiftWii YYMM-N", as the latest release, with the three files; then,
   unless the Discord box is unticked, it posts the message and its
   pictures to the testers' channel, pinging the tester role and nobody
   else. A commit with no new number (already released) is refused.

The workflow refuses, before anything is built or published: a publish
from a branch other than main, a commit whose CI hasn't passed, notes
that are unchanged since the last release's tag or still say `NOTES NOT
WRITTEN YET`, a Discord message over 2000 characters or with more than 10
pictures (10 MB), and a screenshot that is not committed. If only the
Discord post fails, "Re-run failed jobs" sees the release already made
from that commit and posts the message again.

It needs, once, in the repository's Settings:

- **Secrets and variables > Actions > Secrets**: `DISCORD_RELEASE_WEBHOOK`,
  the channel's webhook URL (Discord: the channel's Edit Channel >
  Integrations > Webhooks). It never goes in the repository: `ci_rules.py`
  refuses a commit with one. Putting it in a `release` environment instead
  (Settings > Environments) keeps it from every other workflow, and the
  environment can ask for an approval before each publish.
- **Secrets and variables > Actions > Variables**: `DISCORD_TESTER_ROLE_ID`,
  the tester role's ID (Discord: Developer Mode on, then right-click the
  role > Copy Role ID). A publish that posts to Discord refuses to run
  without it.

`tools/make_release_zip.py` and `tools/release_notes.py` are the
workflow's two steps and run the same by hand, for a release made the
old way:

```bash
make -f Makefile.wii version          # the YYMM-N this commit builds as
py -3.13 tools/make_release_zip.py --version YYMM-N --dol riftwii.dol \
    --channel build-channel/installer.dol --plugins build-plugins/plugins \
    --out riftwii-vYYMM-N.zip
py -3.13 tools/release_notes.py render --version YYMM-N --dol riftwii.dol --out texts
```

### By hand

1. Bump the version in `CMakeLists.txt` and `hbc/meta.xml` (`version`,
   `release_date`), then `make -f Makefile.wii clean` and build.
2. Run the host tests and the Dolphin checks above.
3. Pack the zip: `sd-card/apps/riftwii/` with `boot.dol` (the new
   `riftwii.dol`), `meta.xml`, `icon.png` and `music.ogg` (all from `hbc/`),
   `font.ttf` (`wii/font/menu.ttf`, the whole menu font) and `OFL.txt`, `korean.ttf`
   and `Korean-OFL.txt` (both from `wii/font/`),
   and `plugins/` with every file of `build-plugins/plugins/` from the
   same build (`make_update_pack.py` refuses plugins that don't match the
   zip's `boot.dol`);
   `sd-card/apps/riftwii_channel/`
   with `boot.dol` (`build-channel/installer.dol`, from
   `make -f Makefile.channel`) and `channel/installer/hbc/meta.xml` and
   `icon.png`; `sd-card/riivolution/`,
   `sd-card/wbfs/`, `sd-card/games/`, `usb-drive/wbfs/` and
   `usb-drive/games/`, each with a short text file saying what goes
   there; a `README.txt` for players at the top.
   The GPL goes with every copy: also at the top, `LICENSE.txt` (the
   repository's `LICENSE`), `NOTICE.md`, and `SOURCE.txt` naming the
   tag and commit the zip was built from and the repository URL. The
   README's last section says the same in a few lines and lists the
   credits. Settings > Credits and license shows `LICENSE` itself (the
   build packs it).
   The in-app update's pack: `py -3.13 tools/make_update_pack.py
   riftwii-vYYMM-N.zip riftwii-update.pack` (the themes, then the
   zip's plugins, menu font, channel installer and icon). It fails a zip
   without `plugins/gamecube.<version>.rwp` (the DOL has no GameCube
   loader of its own any more), `font.ttf` (its kanji), `korean.ttf` or
   `Korean-OFL.txt`. Attach the pack to every release: the in-app update
   downloads it with the DOL and writes its plugins first.
   Before going on, check the zip has the plugin folder: `unzip -l
   riftwii-vYYMM-N.zip | grep apps/riftwii/plugins/` lists one
   `<name>.<version>.rwp` per plugin, with this release's version. A zip
   without it starts, but every feature that lives in a plugin says the
   add-on is missing. `tools/make_release_zip.py` copies
   `build-plugins/plugins/` itself and refuses a folder without the
   `gamecube` plugin or with another version's; a zip packed by hand
   needs the folder copied, so check either way.
   Keep `build-plugins/*/*.elf` with `riftwii.elf`: a crash in a plugin
   is named as `plugin <name> +0x...`, an offset into that ELF.
   The theme kit when a picture or a setting changes (a new one in
   `src/art/theme.cpp`'s list, or a new look): `cmake --build build-host
   --target theme_kit`, then `py -3.13 tools/make_theme_kit.py
   build-host/theme_kit.exe --repo` (templates painted by the menu's own
   code) refreshes `themes/kit/MyTheme` and `themes/kit/templates`;
   commit them with the release.
4. Screenshots for the notes go in `docs/screenshots/` and are committed
   before the tag; the notes load them from
   `raw.githubusercontent.com/KakarottoCake/Riftwii/<tag>/docs/screenshots/`.
   `gh release create vYYMM-N` (not `--prerelease`) with three files: the zip,
   `riftwii.dol` (what the in-app update downloads) and
   `riftwii-update.pack`. The notes give what changed and the DOL's
   SHA-256, and end with a "License and source" line: GPL-3.0-or-later,
   the source at the tag, the credits in `NOTICE.md`.
5. Every release is for everyone. It is published as GitHub's latest
   release (no `--prerelease`), titled "RiftWii YYMM-N", and every
   RiftWii updates to it: the update check reads `/releases/latest`.
   There is no Stable or Beta any more. Older builds still have that
   setting: on Stable they read the latest release too, but on Beta they
   take the newest release of all, pre-releases included, so a test
   build for a few testers goes out as a DOL in a message, never as a
   GitHub pre-release.
6. When a third-party piece is added: a row in `NOTICE.md` (what, where
   from with the commit, license), `SPDX-FileCopyrightText` lines (one per
   holder, above the license line) in each file that follows it, and a
   line in `CREDITS.md` and in
   `wii/menu/credits.txt`. Binaries built from someone else's source ship
   with that source, as `vendor-gecko/` does.

### How an update is trusted

The in-app update trusts what GitHub serves for the latest release:

- The release is read from `api.github.com` over TLS. The certificate
  chain and host name are checked against the roots in
  `wii/online/tlsroots.c`.
- Only an asset URL of the form
  `https://github.com/<KakarottoCake|RiftWii>/riftwii/releases/download/<tag>/<file>`
  is accepted (`riftwii_release_asset_url`, `src/net/update.cpp`). Its
  download follows redirects only to GitHub's release-asset hosts, over
  HTTPS.
- Each asset must match the SHA-256 digest the API lists for it.

Updates are not signed yet, so a build signed by a stolen GitHub account
would still pass. Signing is planned, not built:

- An ECDSA P-256 signature (BearSSL, already vendored, verifies it) over
  `riftwii.dol` and `riftwii-update.pack`.
- The private key stays with the maintainer, outside the repository, and
  the public key is built into the app.
- The updater refuses an unsigned or badly signed update only once the
  key is in use.

Losing that key would strand every build that checks for it, so it is
backed up before the first signed release.

## Ground rules

- No Riivolution code. Behaviour comes from its public patch-format
  documentation and from Dolphin's independent implementation; see the
  provenance list in `NOTICE.md`. MIT and compatible sources may be
  adapted with credit in `NOTICE.md`.
- No Nintendo keys or assets in the repository.
- Nothing hardcoded for one game or one mod.


## Homebrew apps

Home lists apps from `sd:/apps/<folder>/boot.dol`, with optional `meta.xml`
and `icon.png`. USB game volumes are not libfat devices, so this launcher
does not list USB apps. ELF-only apps are listed with an explanation.

Apps inherit RiftWii's current IOS and hardware access. Metadata requests
such as `ios`, `ahb_access` and `no_ios_reload` do not reload IOS or grant
AHBPROT access; use the Homebrew Channel for apps needing another environment.
An app's normal exit (libogc's `exit()`, which jumps to `0x80001800` when it
finds "STUBHAXX" there) comes back to RiftWii: before the app starts, RiftWii
puts its return stub there (`runtime/stub/`), which launches the RiftWii
channel, or failing that the Homebrew Channel, or the Wii Menu. When the
Homebrew Channel started RiftWii, its own stub is left, so the app goes back
there. When the Wii Menu button is set to the Wii Menu, or the app loads over
`0x80001800`–`0x80002400`, no stub is put and the exit goes to the Wii Menu.
The start popup says where (all but an app over the stub, which only
starting it shows), and `boot.log` says why.

An app may fill MEM1 over RiftWii's own memory (`0x80A00000` up): WiiSX and
Wii64 reach about `0x80BC0000` with the memory of the console they emulate.
RiftWii can't copy such an app with its own code, which the copy would
overwrite while it runs, so, as the Homebrew Channel does, it hands the
last step to a small routine (`channel/common/dolfar.S`) at the top of
MEM2's free part, where neither program is: it copies the sections, clears
the BSS, writes the argument line and its `_arg` block, flushes the caches
and jumps to the app. `session.log` then says `Homebrew app: it loads over
RiftWii's own memory, so a small copier at 0x9... finishes starting it`.
An app clear of RiftWii is copied as before. Besides a damaged DOL (a
section past the end of the file) or one whose entry point is outside the
sections it loads, an app is refused only when it would leave MEM1's free
part (`0x80003F00`–`0x81700000`), land on its own file copy, or (over
RiftWii) find no room for the routine. An app that reads an argument line
(the `_arg` block) is also refused when the line has no place: past MEM1's
free part, or on RiftWii without the routine's room. It would otherwise
start without its arguments; `session.log` then says `Homebrew app: its
argument line has no place in memory`. The routine itself is checked on the
host: `channel_farcopy_tests` runs its assembled bytes
(`tests/fixtures/dolfar.bin`) in a small PowerPC interpreter, and the
channel build in CI fails when that file no longer matches `dolfar.S`
(`make -f Makefile.channel check-dolfar`; `dolfar-fixture` rewrites it).
