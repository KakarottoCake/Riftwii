# RiftWii's MEM1: what takes it, and the start-up stash

RiftWii (`boot.dol`) is linked at `0x80A00000` and must stay below the
game's apploader at `0x81200000` (`kMem1Ceiling`, below). Everything
between the end of the program and that line is RiftWii's MEM1 heap; when
it is full, the heap carries on in MEM2. `session.log` shows the room at
start:

```
Memory (start): MEM1 <taken> KiB taken, <free> KiB free; MEM2 ...
Memory (start): MEM2 by part: heap <KiB>, covers <KiB>, ..., not named <KiB>
```

The second line says who holds MEM2, biggest first: the heap's share, each
part of the menu that took blocks with `skin::Mem2Alloc` (the part is its
second argument, `riftwii/mem2ledger.hpp` lists them), and as "not named"
the rest (IOS's and libogc's own memory, a block taken without a part). A
problem report from a menu that ran out names who was holding the memory.

Upstream build 2610-454 ended at `0x811cc000` and had 4 KiB of MEM1 left at
start (208 KiB of room, 204 of them used before the menu). Stage (b) of
the plugins moved the GameCube loader out of the DOL: the program's end
went from `0x810F40A0` to `0x810C2FC0`, 196 KiB more heap at every start
([PLUGINS.md](PLUGINS.md#stage-b-as-built)). This page
measures where the 8 MiB went and records what the start-up stash moved
out of it.

**The three tables below are history, not today's DOL.** They are from
upstream `main` at `5e9f5dd6` (the build before the stash), with
`powerpc-eabi-readelf -S`, `powerpc-eabi-nm --size-sort -S` and the linker
map (`build_wii/riftwii.elf.map`). Since then the menu font left the DOL
(an external `font.ttf`, 750 KiB), most of the unwinding and exception
tables went (`-fno-exceptions`, "Linked out" below), and the GameCube loader moved into its
plugin. For today's numbers, read the "Size report" step of CI's Wii build
(`tools/size_report.py`) or run the same commands on a fresh build. Of the
items still in MEM1, the largest that could move are the menu sounds (226
KiB, below). The controller button pictures (`src/art/inputicons_data.cpp`)
were 56 KiB of alpha masks; they are stored as runs of equal bytes now,
about 8 KiB, and unpacked only while a picture is drawn.

## The sections

| Section | Start | End | KiB | What it is |
| --- | --- | --- | ---: | --- |
| `.init` + `.text` | `0x80A00000` | `0x80E3B440` | 4,333 | Code |
| `.rodata` | `0x80E3B440` | `0x80FFFA54` | 1,810 | Constants and every embedded file (below) |
| `.eh_frame_hdr`, `.eh_frame` | `0x80FFFAA8` | `0x81083964` | 528 | C++ exception unwinding tables |
| `.gcc_except_table` | `0x81083964` | `0x8109E241` | 106 | C++ exception tables |
| `.ctors`, `.dtors`, `.data`, `.sdata` | `0x8109E244` | `0x810A28C0` | 18 | Writable data (the restart snapshot copies it) |
| `.sbss`, `.bss` | `0x810A28C0` | `0x811BB680` | 1,124 | Zeroed at start: buffers, stacks, pools |
| Heap (to the ceiling) | `0x811BB680` | `0x81200000` | 274 | Of which libogc's start took about 66 KiB before `main` |

After the stash (this branch), `.rodata` is 927 KiB smaller, the program
ends at `0x810D4840` and the stash section sits from there to `0x811BC520`
until crt0 has copied it out.

## By area

The linker map's input sections, added up per source folder or library
(code, constants, unwinding tables and BSS together):

| Area | KiB | Mostly |
| --- | ---: | --- |
| `wii/menu` | 944 | code 665, constants 140 |
| The menu font, zstd (`menufont.zst`) | 750 | one file, read once at start |
| `wii/launch` | 585 | code 403, BSS 70 |
| `src/patching` | 547 | code 464 |
| libstdc++ | 490 | code 406, unwinding 53 |
| `wii/storage` | 398 | code 241, BSS 122 (32 KiB bounce buffers) |
| `vendor-libgui` | 379 | BSS 315 (the GX FIFO, 256 KiB) |
| libogc | 366 | BSS 176 (main and exception stacks), code 154 |
| libbte (Bluetooth) | 339 | BSS 290 (its buffer pools) |
| FreeType | 320 | code 258 |
| `src/fs` | 310 | code 267 |
| `src/data` | 287 | code 245 |
| newlib's libc | 246 | code 201 |
| Menu sounds, raw PCM | 226 | four sounds |
| `src/art` | 218 | code 136, constants 61 |
| `src/disc` | 182 | code 161 |
| Runtime blobs | 173 | copied into the game at a launch |
| Translations, zstd | 166 | six catalogs, one used at a time |
| `wii/online` | 123 | code 96 |
| Tremor (Ogg Vorbis) | 103 | the menu's music decoder |
| Everything else | 600 | `wii/hooks` 80, libwiiuse 79, the unwinding index 60, bearssl, pugixml, zstd, libfat, ... |

## The largest symbols

| Symbol | Kind | KiB |
| --- | --- | ---: |
| `menufont_zst` (the menu font, zstd) | data | 750.1 |
| `__EH_FRAME_BEGIN__` (all of `.eh_frame`) | unwinding | 467.8 |
| `gp_fifo` (libwiigui's GX FIFO) | BSS | 256.0 |
| `memb_mem_pool_pbufs` (libbte) | BSS | 200.6 |
| `s_mainStack` (libogc's main thread stack) | BSS | 128.0 |
| `home_open_pcm` | data | 93.8 |
| `home_close_pcm` | data | 84.4 |
| `ram_block` (libbte) | BSS | 64.0 |
| `__GNU_EH_FRAME_HDR` | unwinding | 59.9 |
| `private_ogg` (the menu music's decoder state) | BSS | 48.7 |
| `riftwii_rt_rvz_zst` (RVZ resident runtime) | data | 46.2 |
| `button_click_pcm` | data | 39.4 |
| `riftwii_gc_rvz_zst` (GameCube RVZ reader) | data | 36.9 |
| `__wpdcb` (libwiiuse) | BSS | 34.3 |
| Four 32 KiB bounce buffers (USB raw disc, d2x USB view, `wii::g_bounce`, `di::g_bounce`) | BSS | 128.0 |
| `boot_after_unmount` | code | 30.2 |
| `ko_po_zst`, `ja_po_zst`, `fr_po_zst`, `es_po_zst`, `it_po_zst`, `pt_po_zst` | data | 165.4 |
| `riftwii_gc_bin` (GameCube runtime) | data | 25.6 |
| `riftwii_rt_zst` (resident runtime, in the start-up stash since the netplay work) | data | 21.7 |
| `LaunchGcNative`, `RunAutorun`, `MenuSource`, `MenuHome`, `MenuSettingsSection` | code | 88.3 |
| `g_line` (20.0), `g_tmd` (18.5), `g_stack` and `g_fallback_stack` (16 each), `g_pool` (15.6) | BSS | 86.1 |
| `vwin8192` (Tremor), `s_excptStack`, `audio_buf`, `__conf_buffer`, `ReadPadPairings::conf` | data/BSS | 80.0 |
| printf and scanf's engines (`_vfprintf_r`, `_svfprintf_r`, `_svfwprintf_r`, `__svfscanf_r`, `__ssvfscanf_r`) | code | 67.3 |
| `TT_RunIns` (FreeType), `check_rvz` | code | 28.6 |

## Before and after, in Dolphin

The same SD card, the menu in Japanese (so the font and a catalog are both
used), `session.log`:

```
main (5e9f5dd6):  Memory (start): MEM1 168 KiB taken, 28 KiB free; MEM2 164 KiB taken, 44764 KiB free
with the stash:   Start-up data: 927 KiB in MEM2 at 0x90809020 (copied from the DOL at this start); its 927 KiB in MEM1 at 0x810d4840 are the heap's
                  Memory (start): MEM1 168 KiB taken, 952 KiB free; MEM2 1092 KiB taken, 43836 KiB free
```

After a warm restart (a scripted crash, then the crash screen's
automatic restart), the log reads `none in the DOL at this start, kept
from an earlier one` with the same figures, and the menu comes back in
Japanese with RiftWii's font.

## The embedded data

| Item | KiB in MEM1 | Used | Choice | MEM1 saved |
| --- | ---: | --- | --- | ---: |
| Menu font (`wii/font/menu.ttf`) | 0 | Read from `apps/riftwii/font.ttf` once at start | **External file**, copied completely into MEM2, no font bytes in the DOL or stash. Replaces the former 310,920-byte core plus 384 KiB stream pool; see `wii/menu/fullfont.hpp`. | 750 |
| Six translations (`wii/lang/*.po`, zstd: the English lines once, then each language's translations alone, `tools/split_po.py`; with the GPL the stash is 216 KiB, where whole files took 357) | 166 | At start and when the language changes, one catalog | **Start-up stash** (built) | 165 |
| The GPL (`LICENSE`, zstd) | 11 | On the credits page | **Start-up stash** (built) | 11 |
| The credits (`wii/menu/credits.txt`, zstd) | 9 | On the credits page | **Start-up stash** (built) | 9 |
| The built-in USB controller layouts (`builtinpads.zst`, the same text as `src/data/builtinpads_text.cpp`) | 16 | When a USB controller without a file on the card is plugged in | **Start-up stash** (built); the table of names and offsets stays in the DOL | 16 |
| Disc drive boxes | 77 | The flat cover at menu start and the 3D one when shown, unless the theme supplies them | **Start-up stash**: `tools/make_disc_case.py --rgba` expands the host painter's checked-in colours and corners before compression; the 3D PNG is stored unchanged | 77 |
| newlib's time zone parser (`TZ`, with the scanf engine and locale tables it pulls in) | 29 | Never: nothing on a Wii sets `TZ` | **Left out**: `wii/core/notimezone.c` stands in for it, with the same result | 29 |
| newlib's `strftime` (with the `snprintf` engine only it used) | 19 | Dates in file names, logs and the game details | **Replaced** by `format_time` (`src/data/timetext.cpp`, six fields) | 19 |
| Menu sounds (`button_click`, `button_over`, `home_open`, `home_close`, raw PCM) | 226 | Played from memory by the DSP whenever the menu makes a sound | Stash next (played straight from the MEM2 copy, as theme sounds already are), not built: `vendor-libgui` names the sounds as linked arrays | 217 (all but the 8 KiB hover tick, which could stay) |
| Runtime blobs (`riftwii_rt`, `_rvz`, `_gc`, `_gc_rvz`, pad, shot, fault, wlog, vsd, code handler) | 173 | Copied into the game at a launch | The GameCube ones (`riftwii_gc.bin`, `riftwii_gc_rvz.zst` and `.rel`, 73 KiB) are the `gamecube` plugin's since stage (b) ([PLUGINS.md](PLUGINS.md)), and the six pad builds the `pads` plugin's (the DOL copies the one a game takes at the launch, [PLUGINS.md](PLUGINS.md#the-pads-plugin)); the rest stay: their MEM2 copy would have to survive everything a launch does in MEM2 | 73 (with the GameCube loader's code: 196 KiB in all) |

The main font is copied into MEM2 in full before the GUI starts. Korean is
supplied separately by `apps/riftwii/korean.ttf` (457 KiB, Noto Sans KR
under OFL 1.1), and also retained in MEM2 on first use. Korean's FreeType
face, temporary bitmap and glyph textures share the existing 384 KiB MEM2
pool; allocations that do not fit still use the heap. There are no open
font files to close on unmount or while an update replaces them. Historical
size tables above describe the older builds named in their headings.

The **start-up stash** keeps translations, the GPL, the credits and the
built-in USB controller layouts in `boot.dol`,
outside RiftWii's resident image. Menu fonts are now external. `tools/dol_stash.py` adds
them after the link as one more DOL data section placed right above `.bss`,
which is where libogc starts the heap. crt0 copies the section to MEM2
before `.bss` is cleared (the wrapped `__CheckARGV`, `wii/core/stash.cpp`)
and erases its magic. From then on those bytes of MEM1 are ordinary heap.

### Files next to the DOL

The menu font is now external. `font.ttf` is already installed by older
in-app updaters before the new DOL. A missing file uses the Wii Menu's NAND
font, and libogc's built-in console can explain recovery when NAND is also
unavailable. This removes the earlier reason to embed the font.
Translations, the GPL, the credits and the controller layouts remain in
the stash; they cost no MEM1 after start.

## The limits

### Sharing MEM2 in the menu

`skin::Mem2Alloc` and malloc's `_sbrk_r` both grow from the low end of
arena 2, above the restart area and stash. There is no fixed menu pool:
unused space stays available to malloc, and the cover budget still uses
the gap between the arena ends for its 12 MiB allowance. Plugins lower the
high end as before. Menu allocations check that end every time they grow.
The menu, GUI and cover threads update the free list and arena ends with
interrupts off, just as heap growth does. No menu reservation carries over
to the game's arena at handover.

The USB drive's memory is taken at every start, drive or none, before the
menu fills the arena (`ReserveUsbBuffers`): 146 KiB of MEM2, being two 32 KiB
bounce buffers, the scan's 64 KiB of request buffers (which the first USB
scan already took) and libogc's 18 KiB storage heap. That heap comes off the
arena's top, so the "MEM2 by part" line doesn't count it.

Each menu block has a 32-byte header followed by 32-byte-aligned data.
`Mem2Release` joins touching free blocks in address order. If the result
reaches the low end of the arena, it moves that end back so either user
can take the space. Otherwise the menu reuses the smallest gap that fits
before growing again. Equal-sized slots fit exactly; larger gaps split
when enough remains for another block. This keeps large stretches together
for temporary buffers such as the theme browser. Live buffers and malloc
segments cannot move, so several gaps may still not fit one large request.
Short-lived buffers (a NAND save's copy, CTGP-R's program) use
`TryMem2Alloc` and `free` instead: their space goes back to malloc, not the
menu list. The update pack is never held whole: it goes to the SD card as it
downloads.

In `Memory (label)` the MEM2 free count includes both the shared gap and
released menu spans (including their headers). A separate line reports the
menu-only part when present. Space already claimed by malloc still counts
as taken, even if malloc can reuse it. In test builds `ballast_kib` still
holds malloc blocks and `heap_pieces` still interleaves small live menu
blocks with heap growth.

### `kMem1Ceiling` (`0x81200000`)

`wii/core/memlimits.hpp`, added in 33b9dbcd ("Enforce the Wii's memory
limits and poison IOS reloads in Dolphin"). Every disc game's apploader
is loaded at `0x81200000` and runs while RiftWii is still running, so
RiftWii's code, data and heap must stay below it. The wrapped `_sbrk_r`
refuses heap growth past it. The address is fixed by the apploader format,
not chosen by RiftWii, so **moving it is not safe**: a heap block above it
would be overwritten in the middle of every disc launch. The other side of
RiftWii's 8 MiB, its link address `0x80A00000`, is where game DOLs stop
(ARCHITECTURE.md, "The loader's size and the game's room").

### The 16 MiB line (`0x81000000`)

libogc's `SYS_Init`, which crt0 runs before `main`, boots the DSP by
copying 128 bytes of DSP code to `0x81000000` (where the DSP starts
from) and copies the old bytes back afterwards. On a real Wii the code
was still there when libogc next used that memory; Dolphin never shows
it. 2611-239 died on every console: about 3 KiB of new code moved
libogc's list of reset handlers (`sys_reset_func_queue`) from just under
the line to `0x81000014`, and `SYS_RegisterResetFunc` then followed
`0x029F0037`, the DSP code's sixth word, as a pointer (a DSI before the
session log opened). The same code linked 3 KiB lower started normally
on a tester's Wii.

So the line must never be left to chance. `wii/core/mem1tail.ld` puts the
buffers of `wii/core/mem1tail.o` in a section of their own right after
`.bss`, but never higher than `0x80FFF000` nor lower than `0x81001000`
less their size (the linker works it out from the section's size).
The section starts with the blank buffers, the ones that need no
starting contents (about 420 KiB, between `__riftwii_blank_start` and
`__riftwii_blank_end`), and `tools/check_mem1_line.py` fails the build
unless the line is at least 4 KiB inside them: between those two limits
they always span it with that margin. They are thread stacks (including
Home's 64 KiB scan stack), the 128 KiB graphics queue, the bounces
reads go through, the shelf's backdrop pictures and a launch's copy of
low memory: each is written before it is read, long after `SYS_Init`, so
the DSP code copied over one of them is overwritten by its own use.

After the blank buffers come the ones that must start zeroed: the
launch's two USB controller snapshots. With the smaller scan stack and
graphics queue, the Bluetooth packet pools (`libbte`, about 290 KiB) fit
back in ordinary `.bss` and fill what would otherwise be a gap. If room
runs short, `Makefile.wii` can still link a copy of a library with its
`.bss` sections renamed `.latebss` (`LATE_BSS_LIBS`). `mem1tail.ld` puts
those sections after the snapshots. crt0 clears everything from `.sbss`
to `__bss_end` before `SYS_Init`, including these sections. Small data
(`.sbss`) stays where it was, since the code reaches it through a register.

Moving more of a library's buffers past the line isn't always better.
Below the section's floor (`0x81001000` less the blank buffers' size) the
section can't start, so when the program ends lower than that, the bytes
between them are lost to everyone; the build says how many. libmad's
120 KiB (libogc's MP3 player) moved too at first, and the release build
then ended 41 KiB below the floor, so libmad stays in `.bss`: the room to
grow is smaller, and the heap 41 KiB bigger. A library joins
`LATE_BSS_LIBS` only when the room runs short again.

The line's safety no longer depends on the DOL's size: a `.bss` that
grows past `0x80FFF000` fails the link with an overlap there instead of
moving the stack up. Every Wii build prints how much room is still left
before that (and CI's size report shows it), with a note under 4 KiB,
and fails under 2 KiB with a message that names `mem1tail`. When `.bss`
ends below the section's floor, the build says how many bytes between
them nothing uses. The section's end
is where `tools/dol_stash.py` puts the start-up stash and where the heap
starts (libogc's `__Arena1Lo`, and the `__bss_end` that
`wii/core/stash.cpp` reads): the tool reaches the DOL's BSS that far, so
every loader clears it, and crt0 copies the stash to MEM2 before anything
else runs, after which its bytes are heap. The heap runs from there to
`0x81200000`, the arena's top (the `arena1` line at the start of
`boot.log`).

From 5 to 8 Dec 2026 the section was pinned at `0x80FFC000`. That kept
the line `0x4000` bytes into the scan stack in every build, but the room
between the end of `.bss` and `0x80FFC000` sat unused (53 KiB in the
release build), and the test build, about 51 KiB bigger, was down to
1.9 KiB of it on a local build. Following `.bss` gives that room back to
the heap in the release build and moves the test build's limit 12 KiB
higher. The test build still gets there first.

Before the pin every byte added before the stack moved it up. By
November 2611 the line was only `0x6C0` bytes into the scan stack, and
moving the Wii Menu music thread's stack into the file gave back about
30 KiB; at 2611-387 the test build had `0x6360` bytes of room left, which
is why the launch's and the d2x SD reads' bounce buffers moved there.

### The SD card's start-up buffer

libogc's SD driver reads the card's list of features into a 64-byte
buffer, `__sd0_functions`, as it starts the card. libogc's master says IOS
has a bug with that kind of read (command type 1): it never ends when the
buffer crosses a 4 KiB line. libogc 3.1.0 aligns the buffer to 32 bytes
only, so any change to the code before it could move it across one.
Build 2612-1772, a test build, had it at `0x80F9EFE0`, across `0x80F9F000`,
and stopped on a black screen on a real Wii as it started the SD card,
before `session.log` opened, which fits that bug. Dolphin starts the same
build.

`Makefile.sdbuffer` makes a copy of libogc with the buffer aligned to
64 bytes, where it can't cross a line, for `riftwii.dol`, the channel's
two forwarders and its installer. `tools/check_sd_buffer.py` fails the
build of any of them when the buffer isn't on such a boundary. It takes no
memory beyond up to 32 bytes of padding. RiftWii's own SD code
(`wii/storage/sdio.cpp`, `runtime/`) reads with command type 3 only.

### Where the stash may load

The stash is dead before a launch starts, so the apploader may overwrite
it. What limits it is the loaders that load `boot.dol`:

- The Homebrew Channel refused a DOL section at `0x81300000` on a real Wii
  (the Wii test agent had to move down to `0x81100000`). Its exact limit
  isn't documented, so it is taken to be somewhere below that.
- The RiftWii channel's loader (`channel/common/dolboot.c`) accepts
  sections from `0x80003F00` up to `0x81700000`.
- Dolphin accepts anything, so it can't show this limit.

Since the DOL is packed ([ARCHITECTURE.md](ARCHITECTURE.md), "Memory"),
a loader no longer writes the stash or any of RiftWii's sections itself.
It sees two sections: the packed bytes right under `0x80900000` (from
`0x8059D140` today, 3.5 MiB) and the stub, whose code and workspace end at
`0x8093D9C0`. The stub then writes every section of the unpacked DOL, the
stash included, at its own address. So the highest address a loader is
asked to fill is now about `0x80940000`, far under the Homebrew Channel's
limit. `pack_dol.py` refuses packed bytes below `0x80200000`, where the
RiftWii channel's forwarders and their heaps lie. `STASH_LIMIT` still
holds for an unpacked DOL (`make -f Makefile.wii PACK=0`, and
`build_wii/riftwii-unpacked.dol`), which loaders still load as it is.

So the build fails when the stash would end past `STASH_LIMIT` in
`Makefile.wii`, which is `0x81200000`, the same line as the heap ceiling.
When the stash came in it ended at `0x811BC520`, where the program used
to end, so loaders saw the same highest address they already accepted.
By 21 Oct 2026 code and BSS growth had brought it to `0x811FF500`, 2.8
KiB under the line, which stopped pull requests that added code. The DOL
is now built with `-Os` (below), and the stash ends at `0x810A7380`
(build 2610-589), about 1.3 MiB under the line. Room under the line is
what code and BSS growth can use before the build stops. When it runs
out again, something has to leave the DOL (files or plugins), or the
limit has to be measured on the Homebrew Channel and raised.

### Built for size

`Makefile.wii` compiles the whole DOL with `-Os`. Against `-O2` for
everything, that took the stash's end from `0x811FF500` to `0x8109BC00`
(1.4 MiB; `pugixml.o`, `usbcatalog.o`, `patch.o`, `boot.o` and the
launch code gave the most). A few files keep `-O2` because the CPU, not
the card, the drive or the player, waits on their loops: the software
AES and SHA-1 (WAD contents, banners from a USB or SD image), the RVZ
junk generator (`rtrvz.c`), the launch's scans of the game's code
(`symsearch.cpp`, `codehook.cpp`, and after the hand-over
`videopatch.cpp`, `gamelang.cpp`, `gxpatches.cpp`) and the menu's
painters and PNG decoder (`skinpaint.cpp`, `canvas.cpp`,
`pngdecode.cpp`). They cost about 73 KiB together; the list and the
reason for each are in the comment above it in `Makefile.wii`. Measured
in Dolphin: with everything `-Os` the menu's art took 1009 ms to draw at
start instead of 850 ms, and a Brawl launch from disc ended 122 ms
later; with the list at `-O2` both are as fast as with `-O2` for
everything.

### Linked out

Two things the DOL carried and never used, 45 KiB of MEM1 together (on
main 21172fe0 the program's end went from `0x80ED37A0` to `0x80EC8280`):

- `.eh_frame_hdr`, 17 KiB: the sorted index of the unwinding tables
  that the prebuilt libraries (libstdc++, libogc, FreeType and the
  others) still carry since RiftWii's own code is built without
  exceptions. libgcc's unwinder here finds frames through the list
  `crtbegin.o` registers at start (`__register_frame_info`) and reads
  the index only through `dl_iterate_phdr`, which a DOL has not.
  `Makefile.wii` links with `--no-eh-frame-hdr`. (Checked in Dolphin
  before exceptions went, when it was 61 KiB: a `std::bad_alloc` thrown
  by `operator new` was still caught.)
- libc's `sscanf` and `fscanf`, 28 KiB: newlib's formatted input, for a
  handful of one-line files and an IP address. Those are read by hand
  now and RiftWii calls no scanf; the first call would bring about 13
  KiB back for `sscanf` and 13 more for `fscanf`. (`siscanf` stays:
  libfat's `mktime` reads the time zone with it.)

Build 2610-734 (`213eb368`), measured with devkitPPC 16.1.0, had brought
`sscanf` back through the moved channel's cleanup-list reader. A further
size pass reads those exact lowercase paths by hand, shares `snprintf`'s
formatter with FILE and console output, and drops the prebuilt libraries'
unused exception tables:

| Change, measured separately | MEM1 heap gained | Packed DOL saved |
| --- | ---: | ---: |
| Read cleanup paths without `sscanf` | 14,080 bytes | 4,320 bytes |
| FILE output through `vsnprintf` and `fwrite` | 17,952 bytes | 1,952 bytes |
| Keep only libgcc's own unwind records | 124,096 bytes | 47,232 bytes |
| Total | 156,128 bytes (152.5 KiB) | 53,504 bytes |

The release program's end moves from `0x80F34C60` to `0x80F0EA80`, and
the stash's end from `0x80F88440` to `0x80F62260`. The unpacked DOL is
4,162,496 bytes (156,160 fewer; its file padding also shrinks by 32),
and the packed one 2,257,024. This leaves 3,085,696 bytes (3,013.4 KiB)
of MEM1 heap below the apploader before start-up allocations. In Dolphin,
the test DOLs on the same card start with `Memory (start): MEM1 248 KiB
taken, 2656 KiB free` against 2504 KiB free for 2610-734: the 152 KiB
above. The stash's bytes and MEM2 reservation are unchanged.

FILE output (`wii/core/streamprint.cpp`, `src/data/streamformat.cpp`) keeps
short messages on the stack, including the crash screen's lines. Longer
messages get a checked allocation and are written whole, including any
NUL bytes. `fwrite` takes stdio's stream lock, and the caller still decides
when to flush, so `logf`'s timestamps, truncation, batches and card sync
are unchanged. Host tests compare bytes and return counts with `vfprintf`,
including long lines, floats, NULs, buffering and a failed write.

None of the remaining unwind records was RiftWii's own: all came from
prebuilt libraries. `wii/core/noexcept.ld` discards their `.eh_frame` and
`.gcc_except_table` sections before the ordinary `rvl.ld` layout, keeping
3,012 bytes of libgcc's `unwind*.o` records and crtend's four-byte zero
terminator. Keep these when updating the toolchain: disassembly of this
16.1.0 build shows `uw_init_context_1` needs libgcc's own caller record or
it aborts before a throw can reach `terminate`. With those records kept,
`_Unwind_RaiseException` initializes normally, the missing record for
`__cxa_throw` returns `_URC_END_OF_STACK` (5), and `__cxa_throw` calls the
existing `terminate` handler. Frame registration and deregistration both
handle an empty table too (they return on a null pointer or a zero first
word), and the normal marker and terminator remain. The default handler
is still `abort`, which calls `_exit` and libogc's loader/reset path.
The menu crash report (`wii/core/crash.cpp`) and the in-game crash recorder
(`runtime/rtfault.c`) walk registers and the PowerPC stack's back chain;
neither reads exception tables. The Wii ELF still keeps its debug frames
for tools; those are not loaded into MEM1.

### The MEM2 copy

The copy goes to `mem::kStashArea`, which is `0x90809000`, right above the
restart snapshot (`0x90800000`–`0x90809000`). It is 32 bytes of notes plus
927 KiB of stash, and `mem::Init` starts arena 2 above it (`0x908ED000`
today). Checked against the other users of MEM2:

- **IOS reloads** write below `0x90800000`, so they never reach it.
- **The menu's MEM2 heap**, covers and textures come from arena 2, which
  starts above the stash.
- **The plugin arena** ([PLUGINS.md](PLUGINS.md)) is taken from the top of
  the loader's MEM2 heap downward, at the far end from the stash: 384 KiB
  (`RWP_ARENA_BYTES`) just below where arena 2 ends, only once a plugin is
  used, and given back when the plugins shut down at the menu's close.
  #113's Reset restart snapshot copies MEM1 (24 MiB) into MEM2 at
  `0x91500000` up to about `0x92D00000`, inside the menu's arena-2 range,
  once a game runs. The `gamecube` plugin (stage (b)) outlives the menu:
  a GameCube launch loads it after "the menu closed" has given the arena
  back, and its code runs to the jump, through the writes of the card's
  image, the blob's buffers and that snapshot. The arena is at arena 2's
  top, above `0x92D00000` (it ends under IOS at `0x933E0000`), so none of
  them reaches it; the plugin checks this before it writes anything
  (`plugin_clear_of` in `plugins/gamecube/gchost.cpp`: its code more than
  one arena's size from `0x91000000`-`0x92D00000`) and stops the launch
  with a sentence saying so if it ever is not. Any other plugin that
  outlives the menu needs the same check.
- **IOS at `0x933E0000`** is far above.
- **The GameCube runtime** (`0x91000000` up: the memory card, the data
  buffers at `0x91200000`, the RVZ buffers at `0x91300000`, a later Reset
  snapshot from `0x91500000`) is above the stash.
- **A GameCube game's ARAM** (`0x90000000`–`0x91000000`) does cover it, but
  only once the game runs, as it does the restart snapshot. RiftWii never
  needs the stash after a handover: a game always returns to RiftWii
  through a fresh load.

The pack's memory patches keep off the copy (`boot.cpp`), as they keep off
the restart area: a launch that fails comes back through a warm restart,
and that restart unpacks the font again from the copy.

### Warm restarts

A warm restart re-enters crt0 without loading the DOL again. By then the
MEM1 bytes hold heap leftovers, and the magic crt0 erased after its copy
is gone, so crt0 keeps the MEM2 copy. Each copy carries the build's version
and a checksum. `stash::Check` tests both once per start, so a copy left
by another build, or one that was damaged, is never used.

### Start-up breadcrumbs and the saved NAND patch

The restart area's last half page holds two small records below the
stash, so a start that dies before the log can open still leaves a trace
for the next one (`mem::kStartupTrace` at `0x90808800`,
`mem::kNandPermissionNote` at `0x90808900`, inside `kRestartBytes` up to
`0x90809000`; the snapshot and handoff above them are capped by a
`static_assert`). IOS reloads write below `0x90800000`, the heap starts
above the stash, and a soft return to the Homebrew Channel keeps MEM2,
so both records survive exactly the starts that need them; only a
power-off clears them.

- The start-up note (`wii/core/startuptrace.cpp`, `include/riftwii/startupnote.hpp`) records each step reached before the log opens. Once
the log is open it reports `The last start stopped at: <step>` when the
previous start never got that far, then clears the note.
- The NAND permission note (`wii/launch/nandpermissions.cpp`) is written
before the running IOS's permission check is patched open, and the next
start closes a patch an interrupted run left behind before anything else
runs. Neither record is trusted on its own: the start-up note carries a
magic, a layout tag, the build version and a checksum; the NAND
permission note a magic and a checksum over the IOS number, the patched
word's address (inside IOS's code) and the instruction word before and
after, and the next start restores it only when the live word is exactly
the one RiftWii wrote.

### `riftwii.elf`

The stash is added to the DOL only. A `riftwii.elf` started directly has
none: it logs `Start-up data: MISSING` and leaves at the menu font. Start
the `.dol`. The ELF is still the one to keep for `addr2line`.
