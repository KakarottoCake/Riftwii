# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

The project's agent instructions live in AGENTS.md: build and test commands,
Dolphin testing, code style, player-facing text, clean-room and licensing
rules, commits. They apply in full and are not repeated here.

@AGENTS.md

## Commands not spelled out in AGENTS.md

Every command runs inside devkitPro's MSYS2 shell, as AGENTS.md shows:
`MSYSTEM=MSYS /c/devkitPro/msys2/usr/bin/bash -lc "cd '<your checkout>' && <command>"`.
Python tools run as `py -3.13 tools/<name>.py` from the repository root.

- One test suite: `ctest --test-dir build-host -R '^gametdb$' --output-on-failure`,
  or run its binary directly (`build-host/gametdb_tests.exe`). Suites are
  listed in the `foreach(suite ...)` of `CMakeLists.txt`; a new
  `tests/<area>_tests.cpp` must be added there. `compat` and `rvz` take
  `tests/fixtures` as their argument. Exit code 77 means "skipped".
- A clean Wii build (needed for a release, so every object picks up the
  new version number): `make -f Makefile.wii clean` before `make -f Makefile.wii -j8`.
  The version is `YYMM-N`, N being the commits since `RIFTWII_BASE_TAG` in
  `CMakeLists.txt`; check it with `cat build_wii/riftwii_version.stamp`.
- Generated files, rerun after changing their inputs and commit the output:
  - `tools/lang_source.py`: translation table to `wii/lang/*.po`.
  - `tools/make_theme_kit.py build-host/theme_kit.exe --repo`: theme kit
    templates; build the `theme_kit` target first.
  - `tools/make_bookshelf_theme.py`: the Bookshelf theme's pictures. Its
    shelf rows must match the grid geometry in `wii/menu/gui_gamegrid.cpp`.
  - `tools/make_input_icons.py`: `src/art/inputicons_data.cpp`, from
    `vendor-kenney/input-prompts`.

## Big picture

A launch runs in four phases ([docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
has a section for each, with the files that own it):

1. **Menu** (`wii/menu/`, libwiigui in `vendor-libgui/`). `rift_menu.cpp`
   holds every screen as a function with its own event loop. Widgets are
   `gui_gamegrid.cpp`/`gui_shelf.cpp` (Home's views), `gui_tiles.cpp`,
   `gui_flowlist.cpp` and `gui_prompts.cpp`. Artwork is painted at start
   from the theme's colours (`src/art/skinpaint.cpp`, uploaded by
   `wii/menu/skin.cpp`); a theme can replace any picture with a PNG.
2. **Planning** (`src/patching/`). The Riivolution XML is parsed and
   resolved into byte sources and memory patches as plain, host-tested
   data (`LaunchModel`). A feature the runtime can't carry out fails the
   plan instead of starting the game half patched.
3. **Booting** (`wii/launch/boot.cpp`). IOS/cIOS reload, the apploader,
   per-game fixes, and installing the in-game blobs. `boot.log` stops when
   the SD card is handed to the game, so anything decided after that has
   to be recorded somewhere else, such as a blob's own saved state.
4. **In the game** (`runtime/`). Position-independent C blobs with no
   heap: the resident file server, the pad, screenshot, crash and Wii
   Remote log hooks, and the virtual SD. They are placed in MEM1/MEM2
   between the game's arena limits (ARCHITECTURE.md, "Memory");
   `Makefile.wii` checks their size and position independence.

`src/` and `include/riftwii/` are the platform-free library shared by the
host tests and the Wii build. Wii-only code is in `wii/`. Host tests that
need Wii code use the mocks in `tests/wii_mock`.

## Working on the menu

- The menu draws a 640x480 view; a widescreen menu is wider
  (`Menu_SafeArea`). Every element stays inside a TV's 5% overscan margin
  (x 32 to 608, y 24 to 456). Check new layouts against Dolphin
  screenshots.
- Things that can be pressed look like buttons (cards, prompts); text that
  is only read stays plain text.
- Center text by measuring a screenshot rather than trusting offsets in the
  code. The menu font sits low in its line.
- A new picture a theme can replace needs a row in `src/art/theme.cpp`'s
  list, an entry in `docs/THEMES.md`, a regenerated theme kit, and an
  update to the expected count in `tests/theme_tests.cpp`.

## TOOL CALL WINS

- Run anything that may take over a minute (builds, CI, reviews, AI helpers)
  with `run_in_background` and do other work. Never sleep or loop on a
  background job's output: a notification arrives when it ends.
- Calls sent together run one after another. To overlap them, use
  `run_in_background`, or `&` and `wait` in one command.
- Run the Wii build and the host tests side by side: one Wii build at a time,
  about -j5 and -j4, and not while emulators are running.
- Keep release and TEST=1 builds in separate worktrees. Switching in one
  folder recompiles about 400 files (140-160 s instead of 20 s).
- Configure host tests with -O1 for C and C++, plus
  -Wno-error=array-bounds -Wno-error=maybe-uninitialized
  -Wno-error=stringop-overflow (14-19 s instead of 34-41 s). Still run all of them.
- In emulator runs, wait for the real signal with a time limit, not a fixed
  sleep. `tools/dolphin/waitfor.py` waits for a log line, the memory bridge
  or the emulator's end (docs/HARNESS.md, "Waiting"). Delete the old log
  first.
- End a scripted menu run (`guiscript.txt`, test build) with `poweroff` and
  wait with `--exit`: 14-15 s instead of 63-79 s, and the run lasts until
  the script is through.
- When a test starts two consoles, go on as soon as each one's memory bridge
  answers (`--bridge`): 21 s instead of 30 s.
- Use 128 MiB test cards unless the test needs more.
- Find files with es.exe and text with `git grep`, not `find`, `du` or
  recursive searches.
- Send slow output to a log file and search that; don't rerun to see more.
