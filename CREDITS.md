# Credits

- **netslug-wii** by MrBean35000vr and Chadderz: controller sync, disc timing
  and shared randomness as design references for GameCube netplay.
- **miniupnpc** by Thomas Bernard (https://github.com/miniupnp/miniupnp,
  BSD-3-Clause): how home routers misbehave when asked to open a port, read
  for RiftWii's own port forwarding (no code copied).
- **Nintendoesn't** by AveyCole (https://github.com/AveyCole/Nintendoesnt):
  its 3D case inspect, read as the design for RiftWii's box close-up (turn
  it over, spin it, tilt the Wii Remote, slide the disc out). No code copied.

RiftWii stands on a lot of other people's work. Code that follows or
contains theirs names them in its file header, and
[NOTICE.md](NOTICE.md) lists each piece: what it is, where it came from
(with the commit), and its license.

- **USB Loader GX** (https://github.com/wiidev/usbloadergx, GPL-3.0):
  its fixes for particular games (Kirby's Return to Dream Land's
  MetaFortress, New Super Mario Bros. Wii, Prince of Persia, Resident
  Evil 4, Excite Truck, the error #002 and 480p fixes), the region
  strings fix and the aspect ratio, rumble and speaker options, the
  online server patches and Mario Kart Wii security fix, and the Gecko
  code handler's hook (`load_handler`). Thanks to the people whose work
  it carries: ToadKing (wiilauncher-nossl), Leseratte and the Wiimmfi
  team (the Wiimmfi patches), giantpune (the return-to-channel patch),
  Nuke and the GeckoOS authors (the language patch), crediar, dcx2,
  container12345 and blackb0x (MetaFortress) and WiiPower. Read as a
  reference for its automatic cIOS choice, d2x's emulated NAND and USB
  drive, the Wiinnertag file, the Wii Menu's fonts, the channel ticket
  layout, the video mode tables and the disc language fallback.
- **Gecko OS** by Nuke, brkirch, Link and the Gecko authors: the cheat
  code handler and its WiiRD debugger builds (full source in
  [vendor-gecko](vendor-gecko)).
- **Brainslug** by Alex Chadwick and Florian Bach (MIT): the boot
  sequence. **wup-028-bslug** by Alex Chadwick (MIT): the GameCube
  controller adapter.
- **ProMote** by yossariano, from **fakemote** by xerpi (GPL-2.0): how a
  controller that stands in for a Wii Remote connects in GameCube games
  (read as documentation, nothing copied).
- **Nintendont** by FIX94 and contributors: the USB controller layouts
  RiftWii carries and the GameCube sound program patches, used with its
  developers' permission. Its USB HID driver and controller.ini format
  were read as a reference.
  **WiiDRC** by FIX94: the Wii U GamePad. **dolxz** by FIX94 (MIT): the
  idea of the packed DOL (RiftWii's own stub and format).
- **CTGP-R's channel**: how CTGP-R signs its update files and hash
  lists (what the signature covers and the 48-byte filler pattern that
  stands in for it), read as documentation of behavior. The pattern and
  CTGP-R's public signing key are carried as data; no code is copied
  (details in NOTICE.md).
- **Priiloader** by DacoTaco: how to tell it is installed, from its
  installer, and the layout of its settings and installed-file files, for
  Start at power-on (read only; no code copied).
- **Pro2vWii** by siahisaforker: which of the Wii U's IOS kernels are known
  and where they would be changed, and the next-IOS call's state and job, for
  RiftWii without an installed cIOS (used with the developer's OK; no code
  copied).
- **NPLL** by the Wii-Linux contributors (GPL-2.0-or-later) and **saoirse**
  by Palapeli and mkwcat (MIT): how the public `/dev/sha` call makes IOS run
  code at the start of MEM1, read as documentation (no code copied).
- **d2x cIOS** (GPL-3.0, its files mostly GPL-2.0-or-later or
  GPL-3.0-or-later; see NOTICE.md), **RVLoader** (GPL-3.0), **saoirse** (MIT), **Pro2vWii** (GPL-3.0) and DacoTaco's
  **StarStruck** (GPL-2.0): how IOS starts its own pieces, how one is
  added, where IOS's disc drive program is looked in on, and what a drive's
  commands are answered with for a game image, read as documentation (no
  code copied; details in NOTICE.md).
- **libogc** (zlib-style), **d2x cIOS** (GPL-3.0) and **saoirse** (MIT, its
  drive code by Pablo Stebler and Palapeli): how a USB drive is read from
  inside IOS, read as documentation (no code copied).
- **Mario Party 4 community decompilation**: documentation of GameCube font
  encoding behavior (read only; no code copied).
- **Swiftshine's Kirby's Epic Yarn decompilation**: documentation of the
  MSL C library random-number generator and how the game seeds it, so
  netplay can watch the seed (read only, with no code copied).
- **OGWS community decompilation**: documentation of Wii sequence envelopes,
  volume controls and pan, checked against the Wii Menu in Dolphin, and of
  how a reconnecting Wii Remote gets its player number, with libogc and
  Dolphin (`docs/PLAYER_ORDER.md`; read only, no code copied).
- **libwiigui** by Tantric, **FreeTypeGX** by Armin Tamzarian,
  **oggplayer** and **libasnd** by Hermes: the menu's toolkit, text and music
    player, and the streaming mixer API reference.
- **WiiLink WFC** (wfc-patcher-wii): WiiLink online play.
- **wad2bin** and **Yet Another BlueDump Mod** by DarkMatterCore (GPL-3.0):
  the layout of the content.bin the Wii Menu writes when it moves a
  channel to the SD card, which RiftWii reads to start such a game.
- **wfslib** and **wfs-tools** by koolkdev (MIT), with **Dolphin**'s IOS59
  WFS devices: the WFS drive format Dragon Quest X installs to, which
  RiftWii reads to find the game (its own reader; commits in NOTICE.md).
- **WiiFlow Lite** (https://github.com/Fledge68/WiiFlow_Lite, GPL-3.0):
  the USB Gecko output sent with interrupts off (`gecko.cpp`), the WiiRD
  debugger's handler choice and pause at start (`load_handler`); channel
  application type and BI2 setup, checked alongside USB Loader GX; RiftWii's
  boot context and SD mount lifetime also follow the behavior documented by
  USB Loader GX, d2x and Dolphin (source commits in NOTICE.md). Its disc
  install is the model for Settings > Copy a game disc (the WBFS file, its
  folder and its pieces; RiftWii keeps every partition). Its cover
  flow's boxes are the model for the Home shelf's and carousel's cases:
  the plastic lip showing round the paper in the case's color, chosen from
  the player's own colors, then the color GameTDB's database on the card
  gives the game, then RiftWii's built-in copy of GameTDB's colors, then
  black for GameCube cases and white for Wii ones.
- **d2x cIOS**: the USB and SD game loading interface, and how its FAT
  module mounts and lets go of the SD card for its emulated NAND. USB
  Loader GX documents the generic channel identity; libogc and d2x document
  the channel launch and ticket-view interfaces used by the fallback.
- **devkitPro and libogc** (Michael Wiedenbauer, Dave Murphy, Hector
  Martin, Sven Peter and others): the toolchain and the Wii library;
  libogc also documents the physical GameCube card read protocol, SRAM behavior
  and MEM1-only EXI DMA, SD card initialization when IOS cannot do it,
  network cleanup before a launch, and USB storage request lifetime and interfaces.
- **Dolphin**, **wiibrew**, the **Riivolution patch format wiki** and
  **libruntimeiospatch**: how the Wii, IOS and the patch format behave,
  including read-only WAD title-key decryption through IOS
  (read as documentation); Dolphin and libogc also for timed network waits
  used by the in-game read deadline, and Dolphin for how the Wii Remote extension's
  encryption key is used (the Pro Controller translator), and Dolphin and libogc for how the
  GameCube Broadband Adapter behaves (the adapter model for LAN play). **libwbfs** by Kwiirk and contributors: the
  WBFS drive layout. **Friivolution** by december: the launch argument
  other loaders pass (both read as documentation, nothing copied).
- **naari3's Mario Kart Arcade GP2 decompilation** and **Dolphin**'s
  Triforce boards: how the arcade boards answer the game, read as
  documentation; no code copied.
- **projectPiki's Pikmin 2 decompilation**: GameCube SDK controller
  lifecycle behaviour, read as documentation; no code copied.
- **The Mario Kart: Double Dash!! decompilation** (doldecomp): how the
  game asks SIProbe before it reads a controller port, read as
  documentation; no code copied.
- **zeldaret's oot-gc decompilation**: how the N64 emulator on the Zelda
  Ocarina of Time / Master Quest disc takes its ROM and options as
  arguments, read as documentation; no code copied.
- **Heimdal** by Kungliga Tekniska Högskolan, as published by Apple
  (BSD-3-Clause): what macOS accepts in a network share's login, read as
  documentation; no code copied.
- **dekuNukem's Nintendo Switch reverse engineering notes**, **HIDtoVPAD**
  by Maschell (its controller_patcher, GPL-3.0), Linux's
  **hid-nintendo** and **SDL**'s Switch driver: the wired Switch Pro
  Controller's start-up messages and reports, read as documentation; no
  code copied.
- **pugixml** by Arseny Kapoulkine, **Zstandard** by Meta, **BearSSL**
  by Thomas Pornin, **FreeType**, **zlib**, **libogg**, **Tremor**, **libmad**.
- **usmb2** (MIT) and **unfs4** (BSD-2-Clause) by Ronnie Sahlberg, for
  read-only network shares. usmb2 includes the RSA Data Security, Inc.
  MD4 Message-Digest Algorithm and code derived from the RSA Data
  Security, Inc. MD5 Message-Digest Algorithm; their notices are retained.
- **libretro-thumbnails** and its contributors (including MobyGames and Fandom)
  for emulator covers, and **SteamGridDB** and its contributors for optional
  fallback covers. Original game artwork belongs to its developers and publishers.
- **GameTDB** for game names and covers, **RiiConnect24** for the cheat
  archive, **GameHacking.org** for the cheat codes RiiConnect24's archive
  lacks (fetched at most once a month, when a game needs them), **M+ Fonts**
  for M PLUS 1 SemiBold (the menu font) and M PLUS Rounded 1c Bold (the logo and rare fallback characters),
  both SIL Open Font License 1.1, **Adobe and the Noto authors** for Noto Sans KR
  (the Korean font, SIL Open Font License 1.1), **Zane Little** for the menu
  music, **Kenney** (kenney.nl) for the controller and button pictures,
  **Lucide** (lucide.dev, ISC; from Feather by Cole Bemis, MIT) for the Rift Store's bag,
  **Wikimedia Commons** for the age rating boards' marks (public domain).
- **Animated GameCube banners**: the community's banners, hosted by
  RiiConnect24 (banner.rc24.xyz).
- The soyjak in one theme you may find: from soyjak.party, used with their permission.
- **DDinghoya** for the Korean translation, **MidyGamy** for the French
  one.
