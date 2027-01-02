# Plugins: a design

Third-party emulators use a separate, data-only
[`riftwii-emulator.ini` add-on](EMULATORS.md), with game folders, settings
and launch arguments. The `.rwp` plugins described here are RiftWii's own
code, built with and tied to its exact version. They are not the interface
for external emulator authors.

Status: stage (a) is built (the loader, API 1, the
packaging and the checks; "Stage (a) as built" below). Stage (b), the
GameCube loader as the `gamecube` plugin, is built too ("Stage (b): the
GameCube loader as a plugin" has its design, "Stage (b) as built" what
came out and the sizes), and so is the native CTGP-R launch's planning as
the `ctgpr` plugin ("The ctgpr plugin"); stage (c) is still the design. No number here was measured on a Wii; the sizes
of stage (a) are from the Wii build, the rest are estimates. The words
"must" and "will" describe the design.

## Stage (a) as built

| Piece | Where |
| --- | --- |
| The tables, API 1 | `include/riftwii/plugin_api.h`: `rwp_host` (log; arena, MEM1 and cache; file read; version and build stamp) and `rwp_plugin` (shutdown). Both start with their size and the API number; the Menu, Launch and System groups are left to stage (b), at the end |
| The file | `include/riftwii/pluginfile.hpp` has the header's byte layout; `src/data/pluginfile.cpp` the checks, the relocations and the file names; `tests/plugin_tests.cpp` covers them |
| The build | `Makefile.plugin` (run by `Makefile.wii` before the DOL, with its version and stamp), `plugins/plugin.ld`, `tools/make_plugin.py` (two-base check, relocation list, header and SHA-256; `check` for the version match, `variant` for refusal tests) |
| The loader | `wii/core/plugins.cpp`: on first use, from the running DOL's folder |
| Crash attribution | `wii/core/crash.cpp`: `PC is in plugin gamecube +0x...`, the same for LR and each stack address, and the loaded plugins with their stamps; the restart note carries the PC's line; problem reports list the run's plugins |
| Packaging | `apps/riftwii/plugins/` in the zip and the update pack's apps part (`AppsFileAllowed`), checked against the zip's DOL by `tools/make_update_pack.py`; CI's stamp check and size rows |

Decided while building it, against the open questions of section 9:

- **Location:** `sd:/apps/riftwii/plugins/`, next to the running
  `boot.dol` (`argv[0]`'s folder, else `sd:/apps/riftwii/plugins/`, or
  `plugins = <folder>` in `settings.txt` for tests).
- **Names:** stamped with the version, `<name>.<version>.rwp`; the header
  carries the full build stamp, the version and the commit
  (`2610-469-ga5ef290f`), and both are checked. A file of another version
  is never opened: when it is the only one there, the refusal says the
  plugin is from a different RiftWii and names both versions. Once the
  update's apps part is written, the other versions' files are removed.
- **Format:** an image with a relocation list for every plugin (a pure
  position-independent plugin simply has none).
- **Strings:** the refusal sentences are the loader's, in the DOL's
  tables. `tools/lang_source.py` also scans `plugins/` for `tr()` text.

Measured: the loader costs 26 KiB of MEM1 (the program's end moves from
`0x810D4840` to `0x810DB0C0`; `plugins.o` 14 KiB, `pluginfile.o` 7 KiB,
`sha256.o` 2 KiB, built with `-Os`), the saving comes with stage (b).

Still to run in Dolphin for stage (a), beyond the runs in the pull
request:

- **The arena that stays taken.** `ReleaseArena` gives the 384 KiB back
  only when arena 2's high end is still where the loader left it
  (`SYS_GetArena2Hi()` equal to the arena's low end); when something has
  moved it since, the log says `the arena at 0x... stays taken (MEM2's
  top moved since)` and the memory is lost to the heap until RiftWii
  restarts. No code in RiftWii is known to move it, so the test is to
  find out whether any real path does: load `gamecube` by the test
  switch, then go through what can touch MEM2's top before "the menu
  closed" (a Wii launch, a GameCube launch from a disc, an ISO and an
  RVZ, a failed launch coming back, a theme and a language restart, an
  IOS reload, the in-app update, the network on) and search each
  `session.log` for `stays taken`. Every run should say `is the heap's
  again`; a run that does not names the path to fix.

What the in-app update did in stage (a): it wrote the new `boot.dol`, and
the next start wrote the release's apps part (plugins included) from
`riftwii-update.pack`. Between the two, the new DOL found no file of its
own version and said the add-on was missing; it never ran an old one.
Stage (b) makes the update write the plugins before the DOL ("Updates:
plugins first" below), so the GameCube loader is there from the first
start.

## Stage (b): the GameCube loader as a plugin

The maintainer's choice for the boundary (pull request #121, option 2): a
C interface, a table of plain C function pointers, with the C++ kept
inside the plugin. A throwaway link of the loader against `plugin.ld`
found 99 undefined symbols (117 after #113, #115 and #116): libstdc++'s
out-of-line parts, the C library, libogc, Zstandard, four embedded blobs
and 24 of RiftWii's own functions that take `std::string`, `std::vector`
or `Settings()`. None of them may cross as C++. This section is the design
for moving it; "Stage (b) as built" below records what came out.

### What moves

The plugin is `gamecube` (`plugins/gamecube/`). Its one job is what
`LaunchGcNative` did: read the game's DOL and FST, find and hook its
functions, lay out MEM1 and MEM2, hand the SD card over and jump. Into
it go:

- `wii/launch/gcnative.cpp`, moved to `plugins/gamecube/gcnative.cpp`;
- the GameCube runtime blobs, which only it copies into a game:
  `riftwii_gc.bin`, `riftwii_gc_rvz.zst` and `riftwii_gc_rvz.rel`;
- its own copies of the platform-free code it calls from `src/`
  (`gcclock`, `gcreset`, `gclayout`, `gccontrols`, `gcvideo`, `gcoverlay`,
  `rvz`, `sha1`, `symsearch`, `codehook`, `hook`, `redirect`, the game
  lists of `gxpatches`), linked with `--gc-sections` so only what it reaches
  is kept. The ones nothing else in the DOL uses (`gcclock`, `gcreset`,
  `gclayout`, `gccontrols`) leave the DOL; the others stay in both, as
  section 4 allows ("linked into the plugin that needs them").

What stays in the DOL: listing the games, their pages, their options and
the packs' plan (`gclaunch.cpp`), the memory card backup, the crash
screen the menu draws in its font, and the way back (the ES ticket views):
`wii/launch/gcplugin.cpp` keeps `FindGcWayBack` and `SetGcCrashScreen`,
and `LaunchGcNative` there becomes the call into the plugin.

### The plugin's table: launch

`rwp_plugin` gains one entry, after `shutdown`:

    int32_t (*launch)(const void* request, uint32_t request_bytes);

It starts what the plugin starts and returns only on failure. The request
is the plugin's own C structure, here `rwp_gc_launch` in
`include/riftwii/plugin_gamecube.h`, which begins with its size: the game
(path, ID, whether it is an RVZ, the game's options as numbers), the packs'
plan as flat arrays (the new FST, the header bytes, the window's entries),
a snapshot of what the launch reads from the settings and the launch's
extras (rumble off, Dolphin or a Wii, the cheats' code list and count,
whether a code build's own codes were picked, the code handler's bytes),
the crash screen's bytes and whether its hint promises a way back, the way
back (its title, kind and ticket view, fetched by the DOL), and an error
buffer. The plugin turns the arrays back into `GcImage` and
`GcOverlayPlan` and runs the moved code. `kPluginTableBytes` becomes 28,
and `plugin_check_table` checks `launch`: NULL or a
word of code inside the image.

### The host table: API 3

API 3 has 74 host functions. Plugins and the loader must agree on their
order, so build them together. Each entry is a plain C function with C
types (pointers and sizes, out-structures with fixed fields), grouped by
what the loader needs:

| Group | Entries | Replaces |
| --- | --- | --- |
| C runtime | `format` (vsnprintf), `move_bytes` (memmove), `fill_bytes` (memset) | `snprintf`, `memcpy`, `memmove`, `memset` |
| Log | `log_text` (a line as it is, its own "GameCube: " start and line end), `log_close` | `logf`, `LogClose` |
| Files | `stream_open`, `stream_close`, `stream_read`, `stream_write`, `stream_seek`, `stream_tell` (an opaque handle, 64-bit offsets), `path_info` (size, folder or file), `make_directory` | `fopen` and the rest, `stat`, `mkdir` |
| The SD card, raw | `sd_file_fragments` (a file's sectors as `rwp_fragment` pairs and its size), `sd_forget_layout`, `sd_hand_over` (unmount, shut the interface down, open the card for the game: `rwp_sd_card` with its fd, RCA and SDHC flag) | `resolve_sd_file`, `forget_sd_layout`, `fatUnmount`, `sd_interface()->shutdown()`, `sdio::open_card` |
| System | `ios_open`, `read_sram` (`rwp_sram`: the clock bias, the language, slot A's flash ID), `video_framebuffer`, `shut_down_for_game` (the TV mode as a number, `RWP_TV_NTSC` or `RWP_TV_PAL`, and for test switches `RWP_TV_NTSC_480P` or `RWP_TV_KEEP`; configures the video encoder, two retraces, `SYS_ResetSystem(SYS_SHUTDOWN)`) | `IOS_Open`, `__SYS_LockSram*`, `VIDEO_*` with `TVNtsc480IntDf`/`TVPal528IntDf` (`TVNtsc480Prog` for the test), `SYS_ResetSystem` |
| Zstandard | `zstd_decompress`, `zstd_frame_size`, `zstd_is_error` | the three `ZSTD_*` the RVZ reader and the RVZ blob need |
| The USB drive, after API 2 | `usb_read` (512-byte sectors through d2x's `/dev/usb2`, once a GameCube game's launch has opened it; checked with `RWP_HOST_HAS`) | `ums::Read` |
| Slot B's card ID, after `heap_free_bytes` | `set_sram_flash_id_b` (as `set_sram_flash_id_a`, for slot B: the real card in slot B a GameCube game uses beside its emulated slot A) |
| zlib, after `set_sram_flash_id_b` | `zlib_inflate_init2`, `zlib_inflate`, `zlib_inflate_end` (the loader's own zlib on a `z_stream` the plugin owns, with its own `zalloc`/`zfree`; checked with `RWP_HOST_HAS`) | `inflateInit2_`, `inflate`, `inflateEnd` (the `ctgpr` plugin's unpacker of CTGP-R's channel program) |
| Progress, after `zlib_inflate_end` | `progress` (the launch screen's stage and bar, `ProgressStage`; checked with `RWP_HOST_HAS`) | nothing: new, called at each of the `gamecube` plugin's launch steps |
| Slot A's card ID, after `usb_read` | `set_sram_flash_id_a` (12 ID bytes; compares ID and complemented byte-sum checksum, changes only those 13 bytes in SRAM-ex; 1 committed to RTC SRAM, 0 already matched, -1 unable to commit; checked with `RWP_HOST_HAS`) | `__SYS_LockSramEx`, `__SYS_UnlockSramEx(1)`, `__SYS_SyncSram` |
| Zstandard with a dictionary, after `ask_risky` | `zstd_decompress_dict` (`zstd_decompress` for a frame packed against a dictionary the plugin passes, raw content or trained; the decoder's state comes from the loader's heap for the call; checked with `RWP_HOST_HAS`) | `ZSTD_decompress_usingDict` (the `pads` plugin's builds) |
| Closing an IOS handle, after `zstd_decompress_dict` | `ios_close` (`IOS_Close` of an fd from `ios_open`, for a launch that fails after opening one, and checked with `RWP_HOST_HAS`) | `IOS_Close` (the GameCube plugin's way back, on a refused launch) |

The SRAM setter leaves the `rwp_sram` read structure unchanged. The host checks the checksum under
the SRAM lock so the plugin can also repair an invalid checksum when the
ID already matches. Call it before `shut_down_for_game`, while libogc's
EXI and interrupts work: the host waits up to one second for a deferred
write to reach RTC SRAM. A failure is logged and the GameCube launch goes
on, so the game may report the card as damaged; a host without this entry
logs the limitation and continues with the card unchanged. The game reads RTC SRAM through its own SDK over EXI,
so updating only libogc's cached copy would not suffice.

The cache entries of API 1 (`flush_range`, `sync_code`) replace
`DCFlushRange` and `ICInvalidateRange`, and `mem1_alloc` and `mem1_free`
(the loader's heap, which carries on into MEM2) back the plugin's
`operator new`. Not in the table, because the DOL does them before the
call: the ES ticket views of the way back, `Settings()`, the launch's
extras, the memory card backup (`gcbackup`, which the menu uses too) and
whether the image is an RVZ.

### C++ inside the plugin

Built with `-fno-exceptions -fno-rtti -fno-threadsafe-statics`.
`plugins/common/rwpruntime.cpp`, linked into every C++ plugin, gives the
link what libstdc++ and the C library would: `operator new` and `delete`
on `mem1_alloc` and `mem1_free`, `memcpy`, `memmove`, `memset`, `memcmp`,
`strlen`, the stdio calls and `stat` and `mkdir` over the Files group,
`snprintf` over `format`,
`abort`, `__cxa_pure_virtual`, and the `std::__throw_*` functions.
`plugins/common/rwpzstd.cpp` supplies the `ZSTD_*` names over the
Zstandard group. It is built separately in host tests, with a mocked
loader table, to check error codes and RVZ error messages.
`std::string`'s members are instantiated in the plugin itself (an explicit
instantiation in `rwpruntime.cpp`, compiled without exceptions), so
nothing of libstdc++'s exception-built objects is linked. The one
`dynamic_cast` (the RVZ reader's) goes: the plugin opens the disc itself,
so it keeps the RVZ source it made.

Nothing may throw, so the `__throw_*` functions and an `operator new`
that finds no memory do not trap: during a launch they jump back to the
plugin's `launch` (`__builtin_setjmp`, no library needed) and it returns
the failure. Out of memory comes back as its own result, and the DOL
returns the launch's own out-of-memory error for it (`mem::kLaunchOutOfMemory`,
"RiftWii ran out of memory while starting the game").
What the launch had allocated is not freed: the failure path restarts
RiftWii anyway (`OfferRestart`). Outside a launch (its `init`) such a
failure stops the plugin with a trap, which the crash report names.

The one global with a constructor, the crash screen's `std::vector`,
leaves the plugin: the DOL keeps the screen and passes its bytes in the
request.

### Where the plugin runs, and staying out of the game's way

The plugin outlives the menu: it is loaded at the launch, after "the menu
closed" (the menu's `ShutdownAll` runs before any launch), and its code
runs to the jump. Its arena is the top of arena 2, above everything a
GameCube launch writes in MEM2 (the card and buffers from `0x91000000`,
the Reset snapshot to `0x92D00000`; MEMORY.md). The plugin checks this
before it writes anything: when its own image is within one arena's size
of that range, the launch stops with a sentence saying so instead of
overwriting its own code. Everything it calls after `shut_down_for_game`
(the cache functions, `move_bytes`, `fill_bytes`) is DOL code above
`0x80A00000`, which no game section reaches (`read_dol` refuses one that
does).

### When the plugin is missing

`LaunchGcNative` (DOL) asks `plugin::Launch("gamecube", ...)`, which loads
the plugin on first use. When it cannot be used (missing, damaged, from
another RiftWii, no memory), the launch fails with the loader's sentence
on screen (translated, "A part of RiftWii is missing (the gamecube
add-on). Update RiftWii again.") and the log says
`GameCube games need RiftWii's gamecube plugin in <folder> (<file>): ...`
with the refusal's reason. RiftWii comes back as for any failed launch.

### Updates: plugins first

The in-app update knows the release's `riftwii-update.pack` from the
update check (its URL, size and SHA-256 kept in the update note with the
DOL's). It downloads the pack with the DOL, checks both, and writes the
pack's plugin files (`riftwii/plugins/<name>.<version>.rwp`, the new
version's names) next to the running DOL before it writes `boot.dol`; a
plugin it cannot write stops the update before the DOL is touched. The
stamped names keep the old DOL working until the new one is in place,
and the new DOL's first start finds its own plugins. The rest of the apps
part and the themes are written at that start, as before, which also
removes the old version's plugins. The order is planned by
`plan_update_writes` (`src/net/update.cpp`, host-tested).
`tools/make_update_pack.py` puts the plugins first in the apps part and
fails a zip without the `gamecube` plugin.

### Tests

Host: the table's size and packing (`plugin_tests`), the request's layout
and the round trip of a packs' plan through it (`gcrequest_tests`), the
update's order. Build: `make_plugin.py check` for
`gamecube`, the size report. Dolphin: an ISO and an RVZ started by
`autorun.txt` with the plugin there, and with it missing; the arena's
"stays taken" check in each `session.log`.

## Stage (b) as built

| Piece | Where |
| --- | --- |
| The tables, API 3 | `include/riftwii/plugin_api.h`: `rwp_host` and `rwp_plugin` with `launch` (28 bytes, `kPluginTableBytes`) |
| The request | `include/riftwii/plugin_gamecube.h` (`rwp_gc_launch`), `src/patching/gcrequest.cpp` (the packs' plan flattened and built again, the plugin's check of a request; `tests/gcrequest_tests.cpp`) |
| The DOL's side | `wii/launch/gcplugin.cpp`: `LaunchGcNative` fills the request and calls `plugin::Launch("gamecube", ...)`; `FindGcWayBack`, `SetGcCrashScreen` and the card's backup stay here; `wii/core/plugins.cpp` has the host functions and `Launch` |
| The plugin | `plugins/gamecube/`: `gcnative.cpp` (the loader, moved), `gcentry.cpp` (`rwp_init`, the table, `launch`), `gchost.cpp` (the loader's helpers on the table: `logf`, `resolve_sd_file`, the disc opened as an ISO or an RVZ, the arena check), `gcblobs.S` (the three `runtime/gc` blobs by `.incbin`) |
| A C++ plugin's runtime | `plugins/common/rwpruntime.cpp`: `operator new` and `delete`, `memcpy`, `memmove`, `memset`, `memcmp`, `memchr`, `strlen`, `snprintf`, the stdio calls, `stat`, `mkdir`, `abort`, `__cxa_pure_virtual` and the `std::__throw_*` functions; `std::string` instantiated here. `plugins/common/rwpzstd.cpp`: the `ZSTD_*` names (a decoding context stands for "make one per call"), checked by `tests/rwpzstd_tests.cpp` |
| The build | `Makefile.plugin`: `.cpp` and `.S` sources, `plugins/common/` for C++ plugins, `<name>_SRC` for the `src/` files a plugin links its own copy of, and libstdc++'s `tree.o` (the red-black tree's balancing, for `std::map`) taken out of the library alone with its unwinding table removed |
| Out of the DOL | `Makefile.wii`: `gclayout`, `gcclock`, `gcreset` and `gccontrols` in `EXCLUDES`, the `riftwii_gc*` blobs out of `BINFILES` |
| Updates | `plan_update_writes` (`src/net/update.cpp`, `tests/plugin_tests.cpp`), `WriteUpdatePlugins` (`wii/online/online.cpp`, the pack's asset kept in the update note), `tools/make_update_pack.py` (plugins first, the `gamecube` plugin required) |

Changed from the design while building it:

- `place_on_fragments` moved out of `src/patching/redirect.cpp` into
  `src/fs/fragments.cpp`: the redirect table's builder beside it caught
  `std::bad_alloc` then, which cannot be built without exceptions, and the
  plugin needs only the one function.
- `src/patching/launch.cpp` (for `gc_pal_game`) and `runtime/rtrvz.c`
  (the RVZ reader's unpacking) are linked into the plugin too.
- `std::make_shared` is not used in the plugin: libstdc++ asks RTTI for
  its tag. The disc's `shared_ptr` is made from `new`.
- libogc's headers stay out of the moved code except for its types and
  `_CPU_ISR_Disable`: `gettime` is the plugin's own (two reads of the time
  base), and `DCFlushRange` and `ICInvalidateRange` are names in
  `gchost.hpp` over `flush_range` and `sync_code`.

Measured (Wii build of this branch, against the merge of upstream main it
starts from):

| | Before | After |
| --- | ---: | ---: |
| `boot.dol` | 7,091,712 bytes | 6,890,752 bytes |
| The program's end in MEM1 (`__bss_end`) | `0x810F40A0` | `0x810C2FC0` |
| MEM1 back to the heap at every start | | 200,928 bytes (196 KiB) |
| `gamecube.<version>.rwp` on the card | | 192,328 bytes |
| Its share of the arena (256 KiB at the time; 384 KiB since #286) | | 180,000 bytes (image 179,936, `.bss` 40, 1,022 relocations) |

Of the plugin's image, 75,106 bytes are the three blobs (`riftwii_gc.bin`
31,488, `riftwii_gc_rvz.zst` 40,822, `riftwii_gc_rvz.rel` 2,796), 90 KiB
the loader's code and its copies of `src/`. The DOL's saving is net of
what stage (b) added to it (the host table's 24 functions, the request,
the update's plugin step).

Still to run in Dolphin for stage (b): a GameCube ISO and an RVZ started
by `autorun.txt` with the plugin there (the log has `Plugins: gamecube 1
read from ...`, its arena, `Plugin gamecube: version 1 ready` and then the
loader's `GameCube: ...` lines as before), the same with the plugin
missing (the launch fails with the add-on sentence and the log line
`GameCube games need RiftWii's gamecube plugin in ...`, and RiftWii comes
back), and the arena check of stage (a) for each (`is the heap's again`).
Only a Wii shows the timing, the SD card's hand-over and the d2x cases.

## The gcnet plugin

GameCube netplay lives in its own plugin, `gcnet`, built from the same
`plugins/gamecube/` sources as `gamecube` with `-DGC_NETPLAY=1`
(`Makefile.plugin`). Keeping netplay in the main `gamecube` plugin pushed
it to 388,928 bytes (release) / 391,584 bytes (TEST) of the 384 KiB
(393,216-byte) MEM2 arena, leaving no room for per-game netplay fixes.

`wii/launch/gcplugin.cpp` chooses the plugin at launch time: it loads
`gcnet` when netplay is active (`NetplayArmed` / `NetplayFileUsable` and
`sd:/riftwii/netplay.txt`), and `gamecube` for every other GameCube
launch, logging which add-on was chosen as a plain sentence.

- **`gamecube` (`GC_NETPLAY=0`):** everything GameCube games use except
  netplay. Omits `gcnetsearch.cpp`, the netplay hooks and card sync in
  `gcnative.cpp`, and `gc_netplay.o` / netplay runtime paths in
  `riftwii_gc.{zst}` and `riftwii_gc_rvz.{zst}`. Refuses any request with
  a netplay role set.
- **`gcnet` (`GC_NETPLAY=1`):** GameCube netplay (`gcnetsearch.cpp`,
  netplay patching and card sync, `riftwii_gc_net.zst` and
  `riftwii_gc_net_rvz.zst` with `gc_netplay.o`). To leave room in the
  arena, it omits features that a netplay launch cannot use and already
  refuses: Broadband Adapter LAN play (`gclan.cpp`, `gc_bba.c`,
  `gc_bbanet.c`, `gc_bbadhcp.c`), Triforce arcade (`gctriforce.cpp`,
  `gc_tri.c`), real and external memory cards (`real_*` in `gc_card.c`),
  and TGC bonus discs / multi-program switching (`gctgc.cpp`,
  `gcprograms.cpp`). Asking for any of them during netplay fails cleanly
  before the game starts, never half patched.

Measured sizes against the single-plugin baseline (arena limit 393,216 bytes):

| Plugin | Build | File (`.rwp`) | Image | `.bss` | Relocs | Arena used | Arena free |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `gamecube` (before) | Release | 415,164 | 388,192 | 720 | 2,237 | 388,928 | 4,288 |
| `gamecube` (before) | TEST | 417,940 | 390,848 | 720 | 2,247 | 391,584 | 1,632 |
| `gamecube` (after) | Release | 380,900 | 354,624 | 720 | 2,179 | 355,360 | 37,856 |
| `gamecube` (after) | TEST | 383,948 | 357,600 | 720 | 2,185 | 358,336 | 34,880 |
| `gcnet` (after) | Release | 335,964 | 313,024 | 720 | 1,901 | 313,760 | 79,456 |
| `gcnet` (after) | TEST | 338,708 | 315,744 | 720 | 1,903 | 316,480 | 76,736 |

`tools/make_release_zip.py` and `tools/make_update_pack.py` require
`gcnet` alongside `gamecube`, and CI tracks `gcnet.rwp` in
`tools/size_report.py`.

## The ctgpr plugin

The native CTGP-R launch ([CTGPR.md](CTGPR.md)) builds its plan in the
`ctgpr` plugin (`plugins/ctgpr/`): CTGP-R's package disks opened and
decrypted, its hash lists and their signatures checked, its code linked, its
settings, cup layouts and files worked out. The DOL keeps what needs no
plugin (whether a pack is CTGP-R's, the cheat and pack lockout, the menu's
notes, the translated sentences) and what must happen after the plugin is
gone (the plan checked against the loaded game and written into MEM1,
`src/ctgpr/ctgpplace.cpp`; the memory map started). The table
"Where the code lives" in CTGPR.md lists every file on each side.

| Piece | Where |
| --- | --- |
| The request | `include/riftwii/plugin_ctgpr.hpp`: `CtgprLaunchRequest` (the game's ID, CTGP's way back to RiftWii, the DOL's `CtgpArena` and its raw SD reads in; the plan, a `CtgprFailure` and the technical reason out) and `ctgpr_request_check` (`tests/ctgplaunch_tests.cpp`) |
| The DOL's side | `wii/launch/ctgpr.cpp`: `prepare_ctgpr_launch` checks what it can alone (not an RVZ, a Mario Kart Wii disc, CTGP-R's files there), reserves the 6 MB MEM2 block, calls `plugin::Launch("ctgpr", ...)` and then `plugin::ShutdownAll`, and turns a failure into its sentence |
| The plugin | `plugins/ctgpr/ctgprentry.cpp` (`rwp_init`, the table, `launch`, the `inflate*` names on the host's zlib), `ctgprprepare.cpp` (the launch's steps, moved from `wii/launch/ctgpr.cpp`), and its own copies of `src/ctgpr/` but `ctgpplace.cpp`, `src/fs/fat32.cpp`, `src/fs/fragments.cpp`, `src/disc/fst.cpp` and `src/data/sha1.cpp` (`Makefile.plugin`'s `ctgpr_SRC`) |
| Out of the DOL | `Makefile.wii`: `src/ctgpr/` but `ctgpplace.cpp` in `EXCLUDES` |
| Updates | `tools/make_release_zip.py` and `tools/make_update_pack.py` require it beside `gamecube`; `plan_update_writes` writes it with the other plugins before the DOL |

Unlike `rwp_gc_launch`, the request is C++: the plan the plugin fills is the
DOL's own `CtgpLaunchPlan`, whose big buffers (`CtgpBytes`) the plugin
allocates from the DOL's `CtgpArena` (its copy of `g_ctgp_arena` points at
the DOL's for the length of the launch), and whose small ones come from the
loader's heap through `mem1_alloc` (`memalign` and `free`, as the DOL's own
`new` and `delete`). The DOL then reads and frees the plan with its own code
after the plugin is shut down. That is sound because the loader only loads a
plugin with its own build stamp (the same compiler and headers), and
`CtgprLaunchRequest::layout`, a number made of the shared types' sizes, makes
a mismatch a refusal rather than a crash. The plan holds no pointer into the
plugin's image. `launch` returns `kCtgprPlanReady` (0) with the plan built,
which is the one difference from the gamecube plugin's launch (it returns only
on failure). An escape (no memory, or what would have thrown) unwinds
nothing, so while the launch runs the runtime notes every heap block its
`new` and `malloc` hand out (`plugins/common/rwptrack.hpp`, a 256 KB table
in the MEM2 block) and the escape gives back what is left, allocating nothing.
The plan's blocks go with them, so the request says `escaped`: the DOL then
frees only the plan object itself, starts its `CtgpArena` afresh (its
bookkeeping nodes went too) and gives the MEM2 block back whole. For that to
hold, RiftWii's own code must never free a block the plugin allocated: the
plugin hands the DOL's SD reads only empty objects and moves what they fill
into its own.

What building it needed:

- `std::unordered_map` (the record table, the hash lists): libstdc++'s
  `hash_bytes.o` and `hashtable_c++0x.o` are taken out of the library as
  `tree.o` is (`<name>_LIBSTDCXX` in `Makefile.plugin`), and the runtime
  gives them `floor`.
- The runtime (`plugins/common/rwpruntime.cpp`) has `malloc` and `free` (on
  `mem1_alloc`, as `new`), `strtol`, `tolower` and `strnlen` too.
- `ctgpfields.cpp`'s settings table is a constant array (`CtgpFieldList`), not
  a `std::vector` a static constructor would have built.
- `ctgpefa.cpp` makes its `shared_ptr` from `new`, as the gamecube plugin's
  disc does.
- zlib's header comes from devkitPro's portlibs (`<name>_CXXFLAGS`); its
  inflater is the loader's, through the three new host entries.

Measured (Wii build of this branch, release, against the same commit with
CTGP-R in the DOL):

| | Before | After |
| --- | ---: | ---: |
| `boot.dol` (packed) | 2,504,992 bytes | 2,449,408 bytes |
| The DOL unpacked | 4,895,328 bytes | 4,784,960 bytes |
| The program's end in MEM1 (`__bss_end`) | `0x80FDCDA0` | `0x80FC1920` |
| MEM1 back to the heap at every start | | 111,744 bytes (109 KiB) |
| CTGP-R symbols left in the DOL | 99,799 bytes | 7,493 bytes |
| `ctgpr.<version>.rwp` on the card | | 171,460 bytes |
| Its share of the arena (384 KiB) | | 158,880 bytes (image 156,896, `.bss` 1,971, 1,203 relocations) |

Run with the plugin there: in Dolphin with the real Wii system software
(real IOS, d2x, Mario Kart Wii from USB) for layouts 0 and 1, and for a
CTGP-R install that updated itself, each reaching CTGP-R's title screen and
demo races; and on a real PAL Wii (USB through d2x 249), where the
alphabetical and default layouts raced and a ghost saved. The log has
`Plugins: ctgpr 1 read from ...`, `Plugin ctgpr: version 1 ready`, the
`CTGP-R: ...` lines as before, the most heap blocks the plugin held at once,
then `Plugins: ctgpr shut down (CTGP-R's plan is built)` and the arena `is
the heap's again`. With the plugin missing (Dolphin), the launch fails with
the add-on sentence and `CTGP-R: the native launch needs RiftWii's ctgpr
plugin in ...`. Not run yet: a real-Wii launch from the SD card or the disc,
NTSC-U and NTSC-J, layout 2 (`cuplayout.cup`) on a Wii, and the missing
plugin on a Wii.

RiftWii's loader (`boot.dol`) is linked at `0x80A00000` and grows upward
toward the apploader at `0x81200000`; its heap is the space between its
image end and that address ([ARCHITECTURE.md](ARCHITECTURE.md#the-loaders-size-and-the-games-room)).
The Homebrew Channel loads the whole DOL into RAM and the Wii does not page,
so every feature RiftWii has costs MEM1 whether or not a player ever uses
it. The start-up stash ([MEMORY.md](MEMORY.md)) already moves the data
only needed now and then (the menu font, translations, GPL) to MEM2. This
document is about the other half: code that most launches never run can
stay on the card until it is needed.

## The ctgpupd plugin

RiftWii's own CTGP-R update check, download and install live in the
`ctgpupd` plugin (`plugins/ctgpupd/`), which is loaded only when an update
waits on the card (`sd:/ctgpr/update.dif`) or a check runs, just before a
CTGP-R launch, and shut down as soon as that is done. Nothing of it is in
memory the rest of the time.

| Piece | Where |
| --- | --- |
| The request | `include/riftwii/plugin_ctgpupd.hpp`: `CtgpUpdRequest` names one operation (`Inspect`, `Check`, `Download`, `Install`), carries the card paths, the DOL's raw SD reads and C library calls, the connection (`connect_next`, `io`), the disc reader and the progress callbacks in, and the update's header, the check's reply and the technical reason out. `ctgpupd_request_check` refuses a request of another size or layout |
| The DOL's side | `wii/launch/ctgpupdatenet.cpp`: `CtgpUpdater` fills the request, calls `plugin::Launch("ctgpupd", ...)` for each operation and `plugin::ShutdownAll` when it goes; it keeps the network (`NetStart`, the servers, the socket), the console's MAC address, the raw SD reads jelly.bin needs, and `CtgpRecoverPackJournal`. The menu (`InstallCtgpUpdateIfWaiting`) keeps the prompts and the progress box, and reads the game's own files through `read_image_disc_file` |
| The plugin | `plugins/ctgpupd/ctgpupdentry.cpp` (`rwp_init`, the table, `launch` and the four operations; `remove`, `rename`, `fflush`, `fileno` and `fsync` on the DOL's own), and its own copies of the updater's `src/ctgpr/` files, the pack's crypto, `src/disc/fst.cpp` and `src/data/sha1.cpp` (`Makefile.plugin`'s `ctgpupd_SRC`) |
| Out of the DOL | `Makefile.wii`: the updater's `src/ctgpr/` files (`ctgphashupdate.cpp` among them) in `EXCLUDES`; the DOL keeps `ctgpjournal.cpp` (the start-up replay) and `ctgpchain.cpp` (the menu's chain) |
| Updates | `tools/make_release_zip.py` and `tools/make_update_pack.py` require it beside `gamecube` and `ctgpr` |

Every update is checked against CTGP-R's own signature before it is used:
after the download, when a waiting one is looked at, and again just before
the install writes anything (`ctgp_dia_verify_signature`, the same digest the
channel makes, over the whole file, with the public key RiftWii already
carries for the hash lists). An update whose tables or files were changed
after CTGP-R signed it, or one with no signature, is refused, and the menu
sets it aside as `update.dif.bad`. Each rebuilt file is then also checked
against jelly.bin's `CTGPR.HSH` before it is stored.

Two kinds of update are installed: CTGP-R's pack (`CTGPR`, into blob.bin)
and its hash lists (`HASH`, into jelly.bin, `src/ctgpr/ctgphashupdate.cpp`).
The server offers one at a time, in whatever order it likes, and the menu
installs them one after another until it has nothing newer
(`riftwii/ctgpchain.hpp`: one prompt for the whole chain, the installed
versions read again after every step, at most ten steps, a step that fails
ends it and CTGP-R starts on what went in).

A HASH update's lists are rebuilt and checked in memory first, each against
its own signature as well as the update's, before anything is written.
jelly.bin is then written only where it already lies on the SD card, through
the DOL's `write_sd_file_in_place`: its directory entry, the FAT and FSInfo
are never written, so CTGP-R keeps opening it as before. jelly.bin is never
made larger: an update that would need more room stops the chain before
anything is written, and its file is removed, not set aside, so CTGP-R's
channel installs it itself. A card that refuses writes also stops the step
before anything is written, and the file stays for the next start. The writes
go through their own undo journal (`sd:/ctgpr/update-journal-jelly.bin`);
everything is read back and checked before the journal is removed, and any
failure tries to put jelly.bin back. When the card refuses that too, the
journal stays on the card and CTGP-R can't be launched until the next start's
replay succeeds.

The start-up replay of the undo journal stays in the DOL on purpose. An
install cut off by a power loss or a crash leaves blob.bin half written, and
it must be put back before anything reads it (jelly.bin's journal first, then
blob.bin's, each tried whatever the other gives), even when the plugin can't be
loaded (missing, from another RiftWii, or damaged). It needs only
`ctgpjournal.cpp`, which copies raw 32 KiB chunks back and needs none of the
pack's crypto. If a journal can't be played back (the card won't give its
bytes, or the journal itself is damaged), it stays on the card and every
CTGP-R launch, through the channel or native, tries again and refuses to
start while it can't (`CtgpPackReady`).

On the Wii a sync can't be trusted: libfat sits on libdvm, whose cache drops
the result of the sector writes it flushes, and whose fsync always says yes.
So the journal reads its own work back from the card itself, past that cache
(the DOL's `read_sd_file` and `read_sd_file_from_card`): each entry, with the
journal's directory entry looked up afresh, before its chunk is changed; and
every chunk the update or a replay wrote, before the journal is removed. A
mismatch stops that step and keeps the journal. The journal's header also
holds the pack's identity, from its directory entry (size, first cluster and
creation time; for jelly.bin its write time too, which the in-place writes
never change) and the first 512 bytes of 128 chunks spread over the pack. A
journal is not played back into a pack with another identity, or where one
of those samples outside the chunks the journal covers (which the update
can't have written) differs: after CTGP-R is installed again, the old chunks
don't belong in the new pack. The samples are a spot check: a reinstall that
keeps blob.bin's directory entry and differs only between them is not
caught. Such a journal stays on the card, and the player deletes it.

The request is C++, as with the ctgpr plugin, and every operation runs inside
the runtime's escape window with its heap blocks tracked (a 64 KB table from
the heap). An escape first closes every file the operation still had open
(`close_open_streams`, so what blob.bin's and the journal's streams held is
written before anyone else touches them), then gives back the tracked blocks
and says `escaped`. The DOL then puts empty strings in place of the request's
and, after an `Install`, plays the journal back at once; every chunk of
blob.bin was saved to the journal before it was changed, so the pack goes back
as it was. One place needs more: the disc reader is the DOL's, and it calls
the plugin's sink while it holds the USB lock and buffers of its own. The sink
runs under `run_guarded` (`plugins/common/rwpruntime.hpp`), so an escape
inside it returns false to the DOL, which cleans up and returns normally, and
`raise_pending` carries the escape on from the plugin's side. The plugin
borrows the DOL's `std::function`s for an operation rather than copying them,
and hands the DOL's callbacks only empty strings of its own to fill.

The install's memory is the largest section of the update (read once into one
buffer sized for the largest, 3.5 MB for the update it was tested with) plus a
few hundred KB of windows and buffers; an update with a larger section needs
that much more, and one that doesn't fit stops through the escape and is
rolled back. Each base file is unpacked to a scratch file
on the card as it is read, and each packed result waits in a scratch file
(`sd:/ctgpr/update-base-*.tmp`) until it is checked and stored; leftovers are
removed at the next start.

## The pads plugin

The in-game pad code (`runtime/pad`: the GameCube adapter, the other USB
pads and the HOME Menu by the controller) is six builds of one blob
(`Makefile.runtime`: the full one, adapter only, other USB pads only, and
each again without the HOME Menu), and a seventh for code builds: the
full one without the HOME Menu and without the Switch Pro Controller's
and DualShock 3's start-ups (`GCAD_NO_SPECIAL`, `riftwii_padln.bin`, last
in the table), for a code build started with neither of those two. A game takes one of these seven.
The first six used to be embedded in the DOL; all of them are the `pads`
plugin's now (`plugins/pads/`), and the DOL keeps only their sizes.

The Wii controller stand-ins (#587, `runtime/rtgcwii.c`) are ten more
builds there: the full and adapter-only HOME Menu builds again with
`RT_PAD_STANDIN`, once for each form (GameCube controllers as Classic
Controllers, with `RT_PAD_FORM_NUNCHUK` as a Wii Remote + Nunchuk, with
`RT_PAD_FORM_SIDEWAYS` as a sideways Wii Remote, with
`RT_PAD_FORM_POINTING` as a pointing Wii Remote, and, the other way round,
with `RT_PAD_FORM_GAMECUBE` Classic Controllers as GameCube controllers).
Only a game that takes the stand-ins (`PadHook::standin`) takes one, of its
form (`kind_of` in `padhook.cpp`); every other game takes one of the
seven, whose bytes the stand-ins don't change (their code is in `#ifdef
RT_PAD_STANDIN` blocks). The pad context starts the same in all seventeen:
the builds without the HOME Menu have only that common start
(`RT_PAD_CONTEXT_BASE_BYTES`), the others the whole context
(`RT_PAD_CONTEXT_BYTES`; `context_bytes` in `padhook.cpp`). More forms
can come the same way without the DOL or other games growing.

The builds share most of their code, so the plugin keeps them packed against one dictionary: the adapter-only build and the sideways Wii Remote's full stand-in end to end (`Makefile.runtime`'s `PADDICTBUILDS`), which between them hold nearly all of the rest. Packed one by one the fourteen took 233 KB of the plugin; against the dictionary they and its own frame take 53 KB, and the launch takes 64 KB of the plugin arena to unpack the dictionary into. A new build adds only what it doesn't share; one that differs a lot (another family of builds) can join `PADDICTBUILDS`, at the cost of its plain size in the arena at the launch.

| Piece | Where |
| --- | --- |
| The request | `include/riftwii/plugin_pads.h`: `rwp_pads_request` (which build, the DOL's buffer and its size in; the bytes copied and a reason out) |
| The plugin | `plugins/pads/pads.c` (`rwp_init`, the table, `launch` unpacking the build asked for into the DOL's buffer), `padsblobs.S` (the seventeen builds as zstd frames by `.incbin`, each packed against one dictionary they share, and the dictionary as a plain zstd frame, from `build-runtime/` (`Makefile.runtime`'s `PADZST` and `PADDICT`), with a table of each frame's start and size; `launch` unpacks the dictionary into the plugin arena once, then the build asked for with the loader's decoder, `zstd_decompress_dict`) |
| The DOL's side | `wii/hooks/padhook.cpp`: `PadsPluginForLaunch` loads the plugin while the card is RiftWii's; `fetch_pad_build` decides the build (`decide_pad_inputs`, `wants_home_build`: the same answer `plan_pad_hook` gets later), copies it from the plugin into a buffer of its own and shuts the plugin down; `blob(kind)` reads that copy. `wii/launch/boot.cpp` loads it before a disc launch's IOS reload and before a channel's tries, and calls `fetch_pad_build` right after `prepare_gc_pads` |
| The sizes | `build-runtime/riftwii_pad_sizes.h` (`Makefile.runtime`): the files', for the copy's buffer, and what a game gets of each, for the game page's memory budget (`wii/menu/memorybudget.cpp`) |
| The segments | `runtime/pad/pad.ld`, `tools/pad_segments.py` (the table, at build time), `src/patching/padseg.cpp` (the close-up, at the launch) |
| Out of the DOL | `Makefile.wii`: the `riftwii_pad*.bin` builds out of `BINFILES` |
| Packaging | `tools/make_release_zip.py` and `tools/make_update_pack.py` require it beside `gamecube`, `ctgpr` and `appstore`; CI's size report lists it |
| Its budget | `tools/check_pads_arena.py` (`Makefile.plugin`): the plugin and the dictionary unpacked, together, against 256 KiB of the 384 KiB plugin arena (150,816 bytes on 8 Dec 2026, with the pad builds built with LTO) |

**When.** The build a game takes is known only once the game is loaded
(the search for the HOME Menu's functions reads it), but by then a launch
may have let go of the card: an IOS reload unmounts it, and for a channel
d2x's NAND emulation may keep it. So the plugin is loaded before that
(`PadsPluginForLaunch`, in `boot_game` before the reload and in
`boot_channel` before its tries), while the card is RiftWii's, and stays
loaded through the reload in RiftWii's own MEM2 (the plugin arena at the
top of its heap; an IOS reload uses MEM2 below `0x90800000`). Right after
`prepare_gc_pads`, `fetch_pad_build` decides the build, has the plugin
copy it and shuts the plugin down, so its arena is the heap's again before
the resident runtime and the extras are placed and nothing of the launch
lands in it. A launch that fails and comes back, or whose game takes no
pad code, shuts it down when `PadsPluginForLaunch` goes out of scope. The
copy itself is an ordinary heap block (the biggest build is about 33 KB)
that lives until `install_pad_hook` has put the code into the game.
CTGP-R started natively never loads it (`LaunchMayTakePadCode`,
`Session::ctgpr_native`): CTGP-R takes none of RiftWii's in-game extras,
and the ctgpr plugin needs the arena: with the pads plugin (233792 bytes)
already in it, 159424 bytes were left where ctgpr needs 160160, and the
launch stopped with "not enough memory for the ctgpr add-on". As a
second guard, `prepare_ctgpr_launch` shuts down anything still loaded
before it runs the ctgpr plugin.
`plan_pad_hook` decides the build again from the same catalog snapshot
and checks it is the one copied. In-game, nothing changes: the same bytes
go to the same place, less the segments the game can't use (below).

**Segments.** Each stand-in build ends with five parts a game may never run, in this order: WPADGetInfoAsync's hook (`.seg.info`, 512 bytes, and the install hooks it only where the game has that function), WPADRead's hook (`.seg.wread`, 672 to 1,312 bytes, likewise), KPADGetUnifiedWpadStatus's hook (`.seg.unified`, 640 to 1,856 bytes, likewise, a later KPAD's function that few games have: Mario Kart Wii, Donkey Kong Country Returns, Batman: The Brave and the Bold, Tetris Party Deluxe among the dumped ones), the Wii's own ports' code (`.seg.native`, about 2 KB: `rtnative.o`, whose `.text` is renamed so, and it runs only on a Wii where the game has no PADRead and no pack reads the ports) and the gesture player (`.seg.gesture`, 1.5 to 1.6 KB in the Wii Remote forms' builds, empty in the others: `runtime/rtshape.c`'s gesture code, and it runs only where the game's layout, a controls pack's or the player's own, names a gesture). `runtime/pad/pad.ld` links them after the core, each 32-byte aligned. `tools/pad_segments.py` links each build again with 32 bytes inserted at each segment boundary: every word that moves is a reference across that boundary, and the tool fails the build on any that can't be corrected by a segment's size, or that points into a segment from outside it. Two kinds may: the header's hook words (zeroed when the segment is left out, with their replay and way back) and calls to the guarded entries: `pad_native_read`, which the core makes only where the ports' code runs, and the gesture player's `rtshape_gesture_step`, `rtshape_gesture_motion` and `rtshape_gesture_at`, made only where the stand-in has gestures (`rtshape.gesture` set, which the loader does only with that segment kept). It appends a table of those words after the build (the header's size word still ends before it) and checks the close-up against links with the segments placed elsewhere, for every set a launch can leave out. At the launch `fetch_pad_build` checks the table whole, and `plan_pad_hook` leaves out what the game can't use (`segments_to_drop`, `close_up_build` in `padhook.cpp`, and `pad_close_up` in `src/patching/padseg.cpp`, tested in `tests/padseg_tests.cpp`): it corrects the words, moves the rest down and checks that the header's size word, corrected with them, is the size left. The six builds without the stand-in have empty segments and a table with no words. `build-runtime/riftwii_pad_sizes.h` carries both sizes: the files' (`RIFTWII_PAD_BUILD_BYTES`, for the copy's buffer) and what a game gets of each with every segment kept (`RIFTWII_PAD_GAME_BYTES`, for the game page's memory budget). `tools/check_ingame_mem1.py` caps each build as a launch without gestures gets it (every segment but the gesture player's, which has a cap of its own).

**When the plugin is missing**, damaged or from another RiftWii, the
launch stops with the loader's sentence ("A part of RiftWii is missing
(the pads add-on). Update RiftWii again.") and the log line `GameCube
adapter and USB controllers: the game can't start without the pad code
from RiftWii's pads plugin in <folder>: ...`. Starting the game without
the adapter instead would leave a player whose only controllers are
GameCube or USB ones unable to play, or to leave. Only launches that
would put the pad code in are stopped: with the game's GameCube
controllers setting Off, and Settings > GameCube adapter Off and no USB
pad plugged in, or Automatic with no adapter or USB pad plugged in, it
is never needed. With that setting on, the stand-in's build is needed
whenever the game has the KPAD read and WPADProbe it uses, adapter or
not, since it plays from the Wii's own GameCube ports too (with no
adapter, the game's PADRead as well: it reads those ports); a game
without them takes no pad code at all with the adapter Off, so a
missing plugin doesn't stop it. A plugged-in USB pad with a layout turns
Off into Automatic for that launch (settle_gc_adapter), so then the pad
code goes in and a missing plugin stops the launch too; with USB pads
only set up, not plugged in, the plugin is loaded early in case one is
(pads_may_be_wanted), and nothing stops if it is missing.

Measured: see the pull request (the DOL and MEM1 before and after).

## The ftp plugin

The launcher provides `FtpStart` and `FtpStop` for the menu. No listener
starts when the plugin is installed. A confirmed start loads
`ftp.<version>.rwp`. The plugin accepts connections,
processes commands and streams files. The launcher supplies the Wii system
calls and checks login credentials. The plugin receives no password record.

Anonymous clients can list and download shared files. They cannot change
files, even with permissions saved by an older build. A verified password
allows new uploads and folders. Replacement and deletion each need an
additional setting. Access to Wii saves also requires consent for that
one start attempt. Before remounting, Home checks for open FTP files
again in case a transfer started while it was scanning the SD card.
A mandatory unmount waits outside the USB lock. Changing the mount
number prevents a pending transfer from following a replacement drive.

Home groups file changes until the last client leaves and the service
has been quiet for three seconds. This refresh keeps the USB game list
for card-only changes. After USB writes it refreshes the mounted file
views without closing the driver or probing devices again. The manual
Rescan button still looks for newly connected drives. While FTP is using
USB, repeated requests from Home and Settings queue one full scan. It
replaces the automatic refresh after three seconds without USB activity.
A download can take longer than that to connect. Home keeps the queued
scan while a client has a data port reserved. The transfer takes its USB
hold before giving up the reservation. Cancelling, disconnecting or
letting an unused port expire releases it too. An idle login alone never
holds a manual scan, and a reservation never locks the drive.

One worker gives each open file a turn before returning to the control
connections. A long upload cannot consume another client's passive port
timeout. The server polls passive listeners alongside the other sockets.
Before a command, it can try the same port on a new socket once if the
connection has not arrived. After a command, it keeps the listener open.
The peer may already have connected while IOS is still waiting to hand
over the socket. A stalled client still has its own 15-second
deadline. Active files keep their slots and USB claims until close or
cancellation.

After a listing or download, the worker shuts down the sending half of
that socket. Other transfers keep their turns while it waits for the
peer to close. A reset fails the transfer. For clients that wait for the
completion reply first, the worker ends the wait after eight seconds.
An active upload asks for a 32 KiB receive window if the stack reports a
smaller one. When readiness signals are missed it checks for new data
after 5 ms, returning to the normal 50 ms wait after 100 ms of silence.
With logging enabled, long uploads report time spent on storage and
verification and the longest gap between blocks.

Directory listings, network reads and downloads share a 16 KiB scratch
block. A download keeps a private copy only while it has unsent bytes.
Each active upload allocates its own aligned 16 KiB block and combines
short network reads before writing. For a short USB write, the worker
checks the end of the staging file and continues with just the missing
bytes. It makes at most two more attempts. A driver reopen, failed sector
write, full drive or unexpected length stops recovery.
SHA-256 checks the assembled bytes
against the incoming stream before each write. The worker closes and
reopens the temporary file and reads it back one block per turn. It
checks each 4 MiB of SD or USB data and the final tail, or the whole
file for size-limited NAND uploads. Only a verified upload can replace
the destination. Errors discard the staged copy unless the USB drive
may have changed. In that case the worker leaves the temporary name
alone so it cannot remove a file on a different drive.

A client signed in with a password can ask for USB space before uploading
with `SITE USBFREE`. It returns `213` and the number of available bytes.
The check can read the whole FAT, so it only runs on request, with USB
enabled and no data transfers or reserved data ports.

Ordinary FTP provides no source checksum. A signed-in client with write
access can use the advertised `SITE EXPECTSHA256 <64 hex digits>` before
`STOR` to check the source too. The next upload attempt consumes the
checksum, even on failure. Sending `ABOR` or logging in again clears it.
A mismatch returns `451`. A successful readback checks the filesystem's
view of the bytes and cannot establish that a card has flushed its cache.

FTP can still be running when the player leaves the store. It therefore
uses a checked, aligned allocation sized to its image and state, separate
from the shared plugin arena. The normal version, hash and relocation
checks apply. Closing a store page releases its own arena without removing
code from under the FTP thread. Before launching a game, the caller must
drain transfers and stop the server. Stopping joins the worker before
releasing the plugin. There is no FTP game hook or in-memory log history.

## The mp3 plugin

MP3 menu music (a theme's or the player's `music_file`) is decoded by the
`mp3` plugin, so libmad and its 120 KiB of buffers are no longer in the DOL
(about 198 KiB of MEM1). The plugin is only a decoder: its `launch` takes
`rwp_mp3_request` (`include/riftwii/plugin_mp3.h`) to open a song, decode the
next block of PCM or close it. The thread, the two 16 KiB PCM buffers (MEM2)
and ASND voice 0 stay in the DOL (`wii/menu/mp3plugin.cpp`), so the plugin
owns no thread that could outlive it. It links libmad's decoder objects only
(not libogc's `mp3player.o`), taken from devkitPro's `libmad.a`;
`tools/patch_mad_sda.py` rewrites the one small-data reference in `layer3.o`
that a plugin can't keep, and fails the build if the library ever changes.

The plugin stays loaded while the music plays. When another plugin's
`ShutdownAll` runs (the store, the CTGP-R updater), the music is stopped
first and started again from the song's beginning once the arena is back.
A launch always stops MP3 music, even with Launch music on, since the
GameCube and pad plugins need the whole arena then. Without the plugin
file, MP3 music doesn't play and `session.log` says why. Once one MP3
of a list shows that the plugin can't be used, the others are skipped unread
for the rest of that look through the list. Ogg songs are still tried. The next
look through the list asks for the plugin again.

## The appstore plugin

The app store ([APPSTORE.md](APPSTORE.md)) is a plugin with a screen of its
own: its `launch` takes `rwp_appstore_request`
(`include/riftwii/plugin_appstore.h`), runs the store and returns
`RWP_LAUNCH_DONE` when the player leaves; the menu (`MenuAppStore` in
`wii/menu/rift_menu.cpp`) then calls `plugin::ShutdownAll`, so its code and
arena go back at once.

It uses the table's last group, added after `progress` (checked with
`RWP_HOST_HAS(host, list_directory)`):

| Group | Entries | Where RiftWii has them |
| --- | --- | --- |
| Screen | `screen_open`, `screen_frame`, `screen_close`, `texture_create`, `texture_free`, `text_width`, `translate`, `sound`, `ask_search`, `ask_choice`, `ask_risky` (after `sd_free_kib`: check `RWP_HOST_HAS`; its first button is the safe one A, B and HOME press; the second needs the pointer, or +) | `wii/menu/pluginscreen.cpp` |
| Network | `net_ready`, `http_get`, `http_download`, `background_start`, `background_running`, `background_cancel` | `wii/core/pluginhost.cpp` |
| Files | `remove_path`, `rename_path`, `list_directory`, `sd_free_kib` (after `list_directory`: check `RWP_HOST_HAS`) | `wii/core/pluginhost.cpp` |

The screen is immediate mode: each frame the plugin hands over a list of
`rwp_draw` commands (the theme's cards, pill buttons, title
band and page arrows; a theme's own PNG by its name, `RWP_SKIN_PICTURE`,
read the first time it is asked for, with a texture of the plugin's for a
theme without one: `rwp_screen_info.glyph` gives the colour to paint it
in, so pictures only a plugin uses stay out of the DOL; text in the theme's colours; pictures it made with
`texture_create`; progress bars; QR codes; a controller's button faces)
and gets that frame's input back (`rwp_input`: the pointer and the
buttons of every controller, mapped as the menu maps them, with the
menu's repeat on the directions). The GUI thread draws the last list and
gathers the input; the plugin runs on the menu's thread, between
`HaltGui` and `ResumeGui`. `screen_open` says how wide the view is
(`rwp_screen_info`): 640 on a 4:3 menu, more on a 16:9 one, with the safe
area inside a TV's overscan. Popups and the search keyboard are the
menu's own (`ask_choice`, `ask_search`).

The network calls block, so the plugin runs them as a job on RiftWii's
network thread (`background_start`), one at a time, and looks at the
answer once `background_running` says it ended. The plugin runs no escape
window: an escape taken on the network thread would jump across threads.
Its big buffers are taken on the menu thread before a job starts, and every
count it allocates for is capped by the list's rules.

| Piece | Where |
| --- | --- |
| The plugin | `plugins/appstore/`: `storeentry.cpp` (`rwp_init`, the table, `launch`, zlib on the host's), `storedata.cpp` (the list, icons, installs and removals as jobs), `storeui.cpp` (the pages) |
| Its own copies | `src/net/applist.cpp`, `src/net/appcatalog.cpp`, `src/fs/zipread.cpp`, `src/art/pngdecode.cpp`, `src/data/sha256.cpp` and what they call (`Makefile.plugin`'s `appstore_SRC`) |
| Out of the DOL | `Makefile.wii`: `src/net/applist.cpp` and `src/net/appcatalog.cpp` in `EXCLUDES` |
| Its text | `tr("...")` in `plugins/appstore/`, translated through `translate`; `tools/lang_source.py` checks them with the menu's |
| Updates | `tools/make_release_zip.py` and `tools/make_update_pack.py` require it beside `gamecube`, `ctgpr` and `pads` |

## The netplay plugin

The Netplay rooms (docs/NETPLAY.md, "Playing from the menu") are a plugin
with a screen of its own, built like the appstore one. Its `launch` takes
`rwp_netplay_request` (`include/riftwii/plugin_netplay.h`: the game, its
title, revision and kind, the build, the console's nickname and the mods
fingerprint) and sets `start` when the room started the game. The menu
(`OpenNetplay` in `wii/menu/rift_menu.cpp`) then calls
`plugin::ShutdownAll` and, on a start, arms `netplay.txt` for that launch
(`wii/launch/netplayarm.cpp`).

It adds a network group at the table's end (check
`RWP_HOST_HAS(host, milliseconds)`):

| Entries | What they do |
| --- | --- |
| `udp_open`, `udp_close`, `udp_send`, `udp_receive`, `udp_broadcast` | A non-blocking UDP socket on a port, and broadcast finds rooms on the home network |
| `net_local_ip` | This console's address, for the room card |
| `port_open_upnp`, `port_close_upnp` | Ask the router to open the room's port only while an open plugin socket is bound to it. Opening returns a ticket that closing or detaching must present |
| `milliseconds` | A clock for pings, timeouts and the start countdown |
| `net_resolve` | The meeting server's address from its name (check `RWP_HOST_HAS(host, net_resolve)`). It blocks, so it runs on the network thread |

The room messages (hello, welcome, refusal, roster, ping, start and its
acknowledgement) are `src/net/netlobby.cpp`, host-tested in
`tests/netlobby_tests.cpp`, and the file the room writes goes through
`src/net/netplayconfig.cpp`, the one reader and writer of `netplay.txt`
(`tests/netplayconfig_tests.cpp`).

| Piece | Where |
| --- | --- |
| The plugin | `plugins/netplay/`: `session.cpp` (the sockets, the room's messages, room codes, saving `netplay.txt`), `netmenu.cpp` (the pages) |
| Its own copies | `src/net/netlobby.cpp`, `src/net/netplayconfig.cpp` (`Makefile.plugin`'s `netplay_SRC`, and in `Makefile.wii`'s `EXCLUDES`), and `src/net/meet.cpp`, which the DOL has too |
| The host side | The network entries in `wii/core/plugins.cpp` |
| Updates | `tools/make_release_zip.py` and `tools/make_update_pack.py` require it with the others |

## The wiinet plugin

Wii netplay's launch-only code (reading `netplay.txt`, opening the UDP
session, transferring the shared save and Miis, finding the game's hooks
and installing `runtime/wiinet/`) lives in the `wiinet` plugin
(`plugins/wiinet/`), separate from the menu's `netplay` plugin. A launch
without Wii netplay never loads it.

| Piece | Where |
| --- | --- |
| The request | `wii/hooks/wiinetplugin.hpp`: `WiinetRequest` (C++ request checked by `size` and `layout`, as in `ctgpr` and `ctgpupd`) and `WiinetServices` (DOL callbacks for logging, UDP/UPnP, FAT/directory calls and NAND/ISFS) |
| The DOL's side | `wii/hooks/wiinetplugin.cpp` (shim for `read_wiinet_config`, session setup, save/Mii transfer, hook planning/install and `release_wiinet_plugin`, and keeps `NetplayFileUsable` check and `close_wiinet_session` in the DOL so non-netplay launches and failure cleanup never load the plugin) and `wii/storage/netsavedel.cpp` (`NetplaySaveFolder` and `DeleteNetplaySave` for Home's keep/delete prompt) |
| The plugin | `plugins/wiinet/wiinetentry.cpp`, linking `wii/hooks/wiinethook.cpp`, `wii/storage/netsavepack.cpp`, `wii/storage/netmiis.cpp`, `src/patching/wiinetsearch.cpp`, `src/patching/motionplus.cpp`, `src/net/wiinetconfig.cpp`, `src/net/netplaysave.cpp`, `runtime/rtwnet.c` and its own copies of shared helpers (`Makefile.plugin`'s `wiinet_SRC`) |
| Out of the DOL | `Makefile.wii`: those eight launch-only sources in `EXCLUDES` |
| Updates | `tools/make_release_zip.py` and `tools/make_update_pack.py` require it with the others, and CI tracks `wiinet.rwp` |

**Arena lifetime.** `Session::ensure_probe()` loads `wiinet` early (via
`read_wiinet_config`, while SD/USB are mounted and before any IOS reload)
so a missing or mismatched plugin stops the launch immediately with the
loader's refusal sentence. While `wiinet` is loaded, `PadsPluginForLaunch`
is skipped (netplay already disables the pad hook) and `boot.cpp`,
`resident.cpp` and `vsdhook.cpp` keep staged MEM2 data, top-of-MEM2 hooks
and `<memory>` patches clear of `[plugin_lo, plugin_hi)`
(`avoid_plugin_arena`, `plugin_arena_top_bounds` in `blobstate.hpp`).
Right after `confirm_wiinet_policy`, `release_wiinet_plugin` calls
`plugin::ShutdownAll`, returning the arena before WFC patching,
`SYS_ResetSystem` and resident copy-down.

## 1. Goals and non-goals

Goals:

- **MEM1 relief.** The code and read-only data of a feature that is not in
  use leave `boot.dol` and so leave the MEM1 image.
- **Optional features loaded on demand.** A plugin is read from the card
  the first time its feature is used, into MEM2, and can be dropped again.
- **One bundle.** Plugins ship inside the release zip and
  `riftwii-update.pack`, and are written together with `boot.dol`. A player
  installs and updates RiftWii once; there is nothing else to find, trust
  or keep in step.

Non-goals:

- Third-party plugins, a plugin store, or any download of a plugin from a
  network. The maintainer's constraint is that everything stays bundled.
- Running untrusted code. A plugin runs with the loader's full rights, in
  the same address space, exactly like the rest of RiftWii. Nothing in this
  design sandboxes it, and nothing will claim to. Because only RiftWii's
  own build produces plugins and the update pack's SHA-256 already guards
  what is written, no signature scheme is proposed either (section 7).
- A stable public API. The function table is versioned (section 4) but is
  private to the project: it changes whenever RiftWii needs it to, and a
  plugin of another build is simply refused.
- Replacing the in-game blobs under `runtime/`. Those run inside a game,
  already are position independent and are installed by their own hooks;
  this design reuses their build rules but does not move them.
- Saving MEM1 inside a running game. Plugins relieve the *loader*; the
  game's own MEM1 is a separate matter.

## 2. Format

A plugin is one file, `<name>.rwp`, built like the runtime blobs: freestanding
C or restricted C++ for the 750CL, no libc and no heap of its own, linked
twice at two different bases and refused if the two images differ in
anything but a relocation. `Makefile.runtime` already does this for the
resident runtime, and `tools/rtreloc.py` already writes a relocation list
for the two blobs that carry constant tables (the RVZ runtime and the
GameCube RVZ blob), applied by the loader that copies them. The plugin
format uses both mechanisms:

- **Pure position-independent code** where the plugin is small and plain
  (a small launcher, for example).
- **An image plus a relocation list** where the code has tables of
  pointers (the GameCube loader, which is C++ with `std::` containers from
  `src/`, has plenty). The loader adds the load address to each listed word.
  This is the existing RVZ-blob approach, not a new loader.

Allowed in a plugin: code, read-only data, zero-initialised `.bss` (its size
is in the header and the loader clears it), and writable data only inside
a state structure the plugin asks for. Not allowed: static constructors and
destructors, exceptions, RTTI, thread-local data, `.sdata` (the build uses
`-msdata=none`, as `Makefile.runtime` does), and calls to any libogc or
RiftWii symbol by name. Everything the plugin needs from outside comes
through the function table it is given (section 4). The build's blob check
refuses a plugin whose link map holds an undefined symbol or a section
outside this list. Constructors, destructors and exception tables are kept
by `plugins/plugin.ld` and refused by name, never silently dropped: a link
that discarded them would load a plugin with a global never constructed, or
one that ends RiftWii at its first throw.

### Header

All fields are big-endian, the header is 128 bytes, and everything past it
is the image:

| Field | Meaning |
| --- | --- |
| magic | `RWPL` and a one-byte header version |
| name | Up to 16 characters, `A-Za-z0-9_-`, the same as the file's base name |
| plugin version | A number the plugin's own table reports, for logs |
| API version | The version of the function table the plugin was built against (section 4) |
| build stamp | The RiftWii build the plugin was made with: the same version string and commit as the DOL prints (`YYMM-N` plus the short hash of the checkout, or `dev` plus the hash of the source files for a local build) |
| entry table | Offsets of `init`, `shutdown` and the plugin's own table inside the image (all 24 bytes of the table, `kPluginTableBytes`, not just its first words) |
| sizes | Image size, `.bss` size, relocation count and the state size the plugin wants |
| flags | Whether the plugin can be unloaded; which memory it needs (section 3) |
| hash | SHA-256 of the header (this field zeroed), the image and the relocations after it, so a half-written or damaged file is caught before it runs |

The byte offsets are in `include/riftwii/pluginfile.hpp`; the relocation
list follows the image, 12 bytes per record (offset, type, target).

The image's first word is reserved, a zero that `plugins/plugin.ld`
places before any code: a shutdown offset of 0 means "none", so a
function linked at offset 0 could not be named. The first `gamecube`
plugin had its `rwp_shutdown` there, and the loader refused it at every
load (its table said the arena's base, the header said none). Now
`make_plugin.py` refuses any entry or table pointer at offset 0 when it
builds a plugin, and the loader refuses an init, shutdown or launch
there.

### Refusal

The loader checks, in this order, and stops at the first failure with one
plain sentence in the log and on screen:

1. Magic, header version, sizes inside the file and inside the budget:
   "The GameCube add-on file is damaged. Update RiftWii again."
2. Hash: the same message.
3. API version not equal to the loader's: "The GameCube add-on is from a
   different RiftWii (API 3, this one is 4). Update RiftWii again."
4. Build stamp not equal to the DOL's: the same message with both stamps.
5. After the relocation, the plugin's own table: its size and API, its
   `launch` NULL or a word inside the image, its `shutdown` the header's
   (`plugin_check_table`): the damaged message, before `init` runs.

An older plugin next to a newer DOL (a card from before an update, or a
copy from an earlier zip) is therefore never run. The feature it provides
stays off, its menu entries show as unavailable with the sentence above,
and the rest of RiftWii works. Nothing is ever loaded in a degraded mode.
Version and build stamp are both checked because the stamp catches a
rebuild with the same API number and the API number gives a clearer
message when only the table changed; a local build stamps both the DOL and
its plugins in one `make`, so developers meet the check only when they copy
files by hand.

### Where the files live

Two places were weighed.

- `sd:/riftwii/plugins/` sits with the player's data: themes, covers, saves,
  settings. Players copy, back up and delete that folder, and a file there
  looks like theirs to change.
- `sd:/apps/riftwii/plugins/` sits next to `boot.dol`, in the folder that
  the zip already unpacks and the Homebrew Channel already treats as the
  application.

**Proposed: `sd:/apps/riftwii/plugins/`.** A plugin is program code that
must match one specific `boot.dol` exactly; it belongs to the application
folder, not to the player's data, and anyone replacing `boot.dol` by hand
(or unpacking a zip over it) then replaces the plugins too. The in-app
update already writes into `sd:/apps`: `AppsFileAllowed` in
`wii/online/online.cpp` lists what it may touch, and the plugin folder
becomes one more entry there, written by the same apps part of
`riftwii-update.pack`. The cost is that a loader started from another
folder, for example by `wiiload` from a development tree, must find its
plugins next to the DOL that is running: the loader takes the directory of
its own `argv[0]` (what the Homebrew Channel passes) and falls back to
`sd:/apps/riftwii/`. A development override, `plugins = <path>` in
`sd:/riftwii/settings.txt`, is allowed for tests.

### Naming across updates

The in-app update writes several files; a power cut between them must not
leave a card the old DOL refuses. Two options:

- **Fixed names** (`gcnative.rwp`). Simple. Update order matters: write the
  plugins, then the DOL last. A cut in between leaves the old DOL with new
  plugins, which the old DOL refuses until the update is run again.
- **Stamped names** (`gcnative.2610-440.rwp`). The old DOL still finds its
  own plugins until the new DOL is written, after which the new DOL
  deletes the other stamps. More files briefly; no refusal window.

Stamped names are proposed for the cost of a few lines in the loader and
the pack. This is a question for the maintainer (section 9).

## 3. Loading

**Decided: plugins load automatically on first use.** A plugin is read
into MEM2 the first time RiftWii needs it, for example when a player
presses Play on a GameCube game or opens a Settings row the plugin owns. It
costs nothing until then, and it stays loaded until RiftWii closes. A source
the player has hidden with the existing settings (such as Games from) never
asks, so its plugin is never loaded. Nothing is loaded at start-up except
what the menu needs to draw its first frame.

There are **no per-plugin on/off switches** for the built-in plugins. The
reason: everything ships together in one bundle, so a plugin is never
missing by choice, and memory is only spent on what is used, so a switch
would add a setting without saving anything. Hiding a feature stays the job
of the settings that exist.

1. Open `<plugins dir>/<name>.<stamp>.rwp` through RiftWii's own file
   layer (the same `sd:` mount the rest of the loader uses).
2. Read the 128-byte header and check it (section 2) *before* allocating.
3. Allocate the image, `.bss` and state in MEM2 (below), read the image in,
   apply relocations.
4. `DCFlushRange` the image and `ICInvalidateRange` it, then `ICSync`/a
   `sync; isync` pair before the first call. The virtual SD card install
   (`wii/hooks/vsdhook.cpp`) does exactly this after writing code into
   MEM2, and the resident runtime for code builds runs from MEM2 under the
   same rules; the plugin loader reuses that sequence rather than inventing
   one.
5. Call `init(api)`. A non-zero return unloads it again and logs the
   plugin's own reason.

Where the plugin goes in MEM2: the loader's MEM2 heap runs from
above the start-up stash's copy (`0x90809000` up, about 927 KiB, after the
restart snapshot; MEMORY.md) to just under IOS at
`0x933E0000`. The current users inside it are the menu's covers and
decoded art, file downloads, the screenshot buffer
and the game being read for a launch. A game launch then puts its own
data at the arena ends, and a GameCube launch uses `0x90000000`–`0x91500000`
([Memory](ARCHITECTURE.md#memory)). A plugin therefore:

- is allocated from the **top** of the loader's MEM2 heap downward (a small
  arena of its own, sized from the largest plugin plus its `.bss` and
  state, a few hundred KB at most), so it does not fragment the heap used
  for covers and downloads, and does not sit inside any range a launch
  writes. The arena's size is set by the budget table in the first stage's
  measurement, not guessed here;
- must not be needed after a launch hands over. The GameCube loader's last
  act is a jump into the game; nothing of it is called after that, and
  the blob it left under the FST is a separate thing the loader places
  (and which does not live in the plugin's memory). The launch hand-off
  calls `shutdown` and then forgets the arena.

**Unload.** Call `shutdown` before releasing the plugin's arena.

A plugin that fails to load never takes the menu down: the call site gets
a plain "not available" and a `logf` line saying which check failed.

## 4. The API

Two tables, both plain structures of function pointers, both versioned.

### The table RiftWii gives the plugin

Passed to `init`. It starts with its own size and the API version, so a
plugin built for a longer table than it received refuses to start instead
of calling a pointer past the end. It stays small; each group below is
a handful of functions, not a wrapper around libogc.

| Group | What a plugin can ask for |
| --- | --- |
| Log | `logf` with the plugin's name prefixed in the line, so every log line names where it came from |
| Memory | Allocate and free from the plugin's own MEM2 arena; allocate and free from the loader's MEM1 heap (for short-lived buffers that must be in MEM1); flush data and sync code before it runs |
| Files | Open, read, write, seek, size, directory listing and stat on `sd:` and the USB mounts, through RiftWii's own layers (the FAT32/NTFS/WBFS engines under `src/fs/` and the mounts `wii/storage/` sets up), never libogc directly; a read of a sector range of an image for the launch code |
| Menu | Add a source to the Home screen (a title, an icon the plugin supplies as a small ready texture, a callback to list games), add an action to a game's page, add rows to Settings; every string given as English and passed through the loader's `tr()` (section 5) |
| Launch | Hand a prepared launch (a plan from `LaunchModel`, a chosen IOS, the SD/USB image) to the loader's boot code; ask for the controller state; ask for the video mode |
| System | The few things a launcher needs: shut down the loader's IPC cleanly, reload an IOS, read the time |

The table never exposes the loader's `riftwii::wii` classes. It exposes
what the function would do, so a menu refactor does not break plugins.
Pieces of `src/` that both the loader and a plugin need (the vcdiff reader,
the GameCube FST rewrite) are linked into the plugin that needs them, or
into the DOL and handed over by a function, never both; which one is
decided per function by size.

### The table the plugin gives RiftWii

Returned from `init` (as the entry table's third offset):

- **list**: add the games it finds to RiftWii's game list, in the shape the
  menu already uses for Wii games (id, title, a cover key, a flag for which
  source it is). This is what `wii/launch/gclaunch.cpp` does today for
  `sd:/games/<folder>/game.iso`.
- **details**: for one game, the facts the game page shows (region,
  size, features the plugin can offer, its extra rows).
- **launch**: start it. Does not return on success.
- **shutdown**: release what `init` took.

A plugin implements only what its kind needs; absent entries are null.
There is no plugin-to-plugin call.

### Staying stable

"Stable" means two things here, and only one is promised.

- **Within a build, nothing moves.** A plugin and its DOL are built together
  and checked together (build stamp), so internal consistency does not
  depend on freezing anything.
- **Across builds, the API number tells the truth.** The table has a
  version; any change to the layout or meaning of a function bumps it. The
  version is written into every plugin by the build from a single header
  (`include/riftwii/plugin_api.h`, to be created in stage (a)), and the same
  header is what the loader builds against, so the two cannot drift
  silently. Adding a function at the end of a group is an additive change
  and does not need a bump if the plugin checks the table's size field
  before using it; anything else does.

Because everything ships together and a mismatch is refused, an early
mistake in the table costs a rebuild of RiftWii and its plugins, not a
broken ecosystem. Section 8 comes back to the risk of freezing too early.

## 5. Translations and strings

Every menu string is English in the source, goes through `tr()` and has
its six translations in `tools/lang_source.py` (AGENTS.md). Plugins keep
that rule.

- A plugin shows a string by giving the loader the English text through
  the menu part of the API; the loader's `tr()` looks it up in the
  translation table the DOL already carries (`wii/core/i18n.cpp`,
  `wii/lang/*.po`, a card's own `.po` on top) and returns the translated
  text, copied into the loader's memory.
- `tools/lang_source.py` already checks that every string in `T`, `KO` and
  `FR` still appears in the code. Its search is extended in stage (a) to
  look in `plugins/<name>/` as well, so a plugin's string without its six
  translations fails `lang_source.py` and CI like any other.
- New Japanese text must exist in `wii/font/menu.ttf`;
  `tools/make_menu_font.py cut` rebuilds it from the pinned M PLUS 1 source.

Where the translated text *lives* is the one open point. In stage (a) and
(b) the plugin's strings stay in the DOL's tables (a few KB per plugin,
all languages together): simplest, and the saving is the code. If the
strings of a large plugin prove a real part of what stays in MEM1, a
later stage lets a plugin carry its own table, `<name>.<lang>.po` packed
beside it and loaded with it, with `lang_source.py` writing one set of
files per plugin. That changes where `lang_source.py` writes, so it is
left for a later decision (section 9).

Log lines from a plugin follow the same rules as the loader's: plain
sentences, US spelling where players read them, and the plugin's name at
the start of each line.

## 6. First candidates

Sizes below are estimates from source sizes and the shape of the code, not
measurements; stage (a)'s first job is to produce a table from the linker
map of a real build (`size` on the ELF by object file) and replace these.

| Rank | Candidate | Estimated MEM1 saving | What it would take |
| --- | --- | --- | --- |
| 1 | **The GameCube native loader** | The largest single block: `plugins/gamecube/gcnative.cpp` is about 125 KB of source, with `gclaunch.cpp` and `gcpatch.cpp` another 33 KB, plus the vcdiff reader, the overlay and layout code and the GameCube memory card tools in `src/`, and the embedded `runtime/gc` blobs (compressed in the DOL). A rough first guess is 100-200 KB of image, to be measured | The cleanest cut: the code has one entry (a launch) and one list function. It needs the Launch group of the API; `PrepareGcGameInMenu` in `rift_menu.cpp` and the Home source for GC games move behind the plugin's list/details. The shared helpers (patch application, the FST rewrite used for Riivolution packs) must be split into what only GC uses (goes in the plugin) and what Wii launches also use (stays). The plugin needs its blobs from the DOL: they move into the plugin's file, which also moves their compressed bytes out of MEM1 |
| 2 | **Code-build tools** (Project+ and the like) | Tens of KB: the code-build planning in `gameextras.cpp`, the code list placement and hook code in `src/patching/`, the MEM2 veneer logic | Harder than rank 1 because code builds touch the Wii launch path (`boot.cpp`) at several points and the cheat code handler is shared with ordinary cheats. It would take a defined set of hook points (before apploader, after, before jump) in the API, so a plugin can add its work to a launch without being the launch. Do not attempt before the hook list is clear from stage (b) |
| 3 | **Emulator launchers** (Not64, mGBA: a user request) | None today (they do not exist), which is the point: each would otherwise add to the DOL. Small each (a launcher is a loader for another DOL plus a game list) | They need the generic parts to be in place: list/launch for a non-disc source, a way to start another DOL with arguments (the headless code path in `wii/launch/headless.cpp` points the way), and files for ROMs in the file layer. Each is a plugin of a few KB plus whatever the emulator's own DOL is, and the emulator DOL is a separate question (it is not RiftWii's to ship unless its license allows; this document does not decide that). Worth listing because they are the case where the plugin shape is right and a DOL feature would be wrong |

Other things left out on purpose: the online (WFC) code and the RVZ reader
are used by ordinary Wii launches and stay in the DOL; the theme and cover
code are too tied to the first frame to defer.

## 7. Build and release

**Make targets.** `Makefile.plugin` (new in stage (a)) with one rule per
plugin under `plugins/<name>/`, driven by `Makefile.wii` like
`runtime-blob` is: `make -f Makefile.wii plugins` builds all of them;
`make -f Makefile.wii` still produces the DOL, and now depends on the
plugin step so that the DOL and its plugins carry the same stamp. The
rules reuse `Makefile.runtime`'s flags and its two-base link check;
`tools/rtreloc.py` writes the relocation list and a new
`tools/make_plugin.py` writes the header and the hash. The build fails if
a plugin has an undefined symbol, a forbidden section, an image larger
than the arena budget, or two links that differ beyond relocations.

**Source layout.** `plugins/<name>/` for a plugin's own sources, using
`src/` for shared platform-free code as everything else does. The
"no two sources share a base name" rule (AGENTS.md) covers plugin sources
too, since one flat output folder is how devkitPPC builds here.

**Release.** Today the zip is packed by hand (DEVELOPING.md, "Releasing"):
`sd-card/apps/riftwii/` with `boot.dol`, `meta.xml`, `icon.png`,
`music.ogg`. Plugins join as `sd-card/apps/riftwii/plugins/*.rwp`, in
the same step and in the same zip, so there are still exactly three
release assets. When the nightly draft's `tools/make_release_zip.py`
lands, that script packs them; until then the manual step in DEVELOPING.md
grows one line. `tools/make_update_pack.py` already carries the zip's
`sd-card/apps` files besides the DOL, `meta.xml` and `music.ogg`; the
plugin files ride in that same apps part, and `AppsFileAllowed` gains the
`riftwii/plugins/` prefix (and only `.rwp` files in it) so the pack's
reader still refuses anything else. The apps part is written before
`boot.dol`, or by stamped name as in section 2.

**The channel.** The Wii Menu channel is a forwarder that starts
`sd:/apps/riftwii/boot.dol` ([CHANNEL.md](CHANNEL.md)), so plugins in that
folder are found with no change to the channel. A DOL started by the
channel or the Homebrew Channel gets its directory from `argv[0]`
or the fallback, as above.

**Warm restarts.** A restart ([ARCHITECTURE.md](ARCHITECTURE.md#restarts-and-crashes))
re-enters `__app_start` with the writable data copied back from
`0x90800000` and starts exactly like a first run. A plugin's memory is
not part of that snapshot and is gone after a restart: the new run
loads again on demand. That is the safe behaviour (a plugin never
survives into a state it did not initialise) and costs one more file read.

**CI.** The three CI jobs (host tests; Wii and channel builds; translations)
gain these checks:

- the Wii job builds the plugins and runs the blob check;
- a size check: every plugin image plus `.bss` within its budget, and the
  DOL not larger than its limit, so a change that moves code back into
  the DOL is visible;
- a version match check: every `.rwp` in the build output carries the
  DOL's build stamp and the current API number;
- the translations job covers `plugins/`.

Host tests cover the parts with no hardware in them: the header parser
and the refusals, the relocation applier, and the function table's size
and version rules, in a new `tests/plugin_tests.cpp`.

## 8. Risks

**Code in MEM2.** The design relies on MEM2 being executable and cacheable
for code the loader writes. Evidence it works: the virtual SD card blob
and the resident runtime for code builds already run from MEM2 under
libogc's default BAT setup, and `vsdhook.cpp` flushes and invalidates
around the copy. What is not yet shown is *the loader itself* calling into
MEM2 code on a real Wii (not just Dolphin, which does not model BAT
permission faults the same way). Check a plugin through the test switch:
Dolphin first, then a real Wii with
the d2x cIOS and with the original IOS 58 (the Wii-only checks AGENTS.md
says cannot be called tested in Dolphin). If it fails, the fallback is
setting a BAT for the arena in the plugin loader, which libogc allows; the
decision there is to treat it as a design failure and stop, not to hack
around it.

**Debugging and crash reports.** A crash inside a plugin shows a PC in MEM2
that `addr2line -e riftwii.elf` cannot resolve. Required from stage (a):

- the plugin's name, base address and build stamp are kept in a small
  table the loader owns;
- the crash screen (`wii/core/crash.cpp`) and `sd:/riftwii/crash.txt` print,
  for every address in the report that falls inside a plugin's arena,
  `plugin gcnative +0x1a40` instead of a bare address; the log has the
  load address at load time;
- the plugin build writes a map file and a stripped-but-symbolic ELF per
  plugin, and the release notes' "keep `riftwii.elf`" advice grows to "keep
  the plugins' ELF files" (the zip can carry them in a `symbols/` folder
  that the problem report names, not the player's card);
- the problem report names every loaded plugin with its stamp.

The in-game crash screen (`runtime/fault/`) and the GameCube blob's crash
screen are unaffected: they are in the game, not in a plugin.

**An API frozen too early.** The first design of a function table is the
one most likely to be wrong, and the first plugin to move (the GameCube
loader) is a large one. The mitigation is the build stamp rule: the API
has no outside users and every release ships a matching set, so a wrong
table is changed in the next build with no compatibility cost. The risk
is a team that treats the version number as a promise. The document
says plainly that it is not one. A second mitigation is the order of the
stages: the table starts small, grows with the
GameCube loader's real needs, and only then is looked at again for
others.

Smaller risks:

- **Two ways to fail.** A card lacking a plugin (an interrupted copy) must
  read as "update again", not as "GameCube games vanished". The list shows
  the unavailable source with the plain sentence, and a plugin-needed
  setting is not silently dropped from the settings file.
- **MEM2 pressure.** The start-up stash keeps about 927 KiB of MEM2 for the
  whole run (MEMORY.md); both together must not starve the covers and
  downloads. The plugin arena's
  size is therefore in the memory map (ARCHITECTURE.md, Memory) once
  built, and the heap check in `session.log` prints it.
- **The unseen cost of splitting.** Code shared between the DOL and a
  plugin is either duplicated (size) or called through the table (a
  dependency). Moving the GameCube loader will show which; the size check
  in CI keeps a drift visible.
- **Performance.** Every call into a plugin is an indirect branch through
  a table. Nothing that runs per frame is proposed for a plugin.
- **Clean room.** The design is RiftWii's own and uses names from this
  project (`.rwp`, function tables, build stamp). It follows no other
  loader's plugin interface, and a plugin must be written from this
  document and the code here, not ported from elsewhere (AGENTS.md).

## 9. Staged plan

Each stage is its own pull request, and each ends with the host tests,
the Wii and channel builds, and the translation check passing, plus
Dolphin for anything a player can see.

1. **(a) Loader and API skeleton.**
   `include/riftwii/plugin_api.h`, the header and refusals
   (`src/` portable code, host-tested), the loader in `wii/core/`, the
   MEM2 arena, the debugging table in the crash screen,
   `Makefile.plugin`, `tools/make_plugin.py` and the CI checks. Measure the
   real sizes and replace the estimates in this document. Test in Dolphin,
   then on a real Wii (IOS 58 and d2x) for the MEM2 code question.
   *Built* ("Stage (a) as built" above). The Menu group of the API goes
   with the GameCube loader's real needs in (b).
2. **(b) Move the GameCube loader.** `plugins/gcnative/`, the Launch group
   of the API grown to what it needs, `gclaunch.cpp`, `gcnative.cpp` and
   `gcpatch.cpp` and the GC-only helpers out of the DOL. Report the
   measured MEM1 saving, and that every GameCube checklist item
   (HOME, saves, 480p, 16:9, crash screen, RVZ) still passes. Changes to
   behavior are out of scope: this is a move.
3. **(c) Others, one at a time:** code-build tools if the hook points
   hold up, then each emulator launcher a player asks for.

Stages (b) and (c) wait on the maintainer's answers below and on the MEM2
start-up work, whose memory map they must not contradict.

### Decisions for the maintainer

- Is the format right: a relocatable image with the header in section 2,
  or should plugins be restricted to pure PIC C like the in-game blobs?
- Location: `sd:/apps/riftwii/plugins/` (proposed) or `sd:/riftwii/plugins/`.
- Fixed file names with the DOL written last, or names stamped with the
  build.
- Plugin strings stay in the DOL's tables (proposed) or each plugin carries
  its own translation files later.
- Is "the API is private and changes freely" acceptable as the rule?
