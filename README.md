<p align="center">
  <img src="docs/images/banner.png" alt="RiftWii" width="640">
</p>

<p align="center">
  <b>A USB loader and Riivolution replacement for the Wii.</b> Play your games from a USB drive, the SD card or the disc, with or without Riivolution-format mods.
  <br><br>
  <a href="https://github.com/KakarottoCake/Riftwii/releases/latest"><b>Download</b></a> ·
  <a href="docs/GUIDE.md">Guide</a> ·
  <a href="docs/GUIDE.md#troubleshooting">Troubleshooting</a> ·
  <a href="https://github.com/KakarottoCake/Riftwii/issues">Report a problem</a> ·
  <a href="https://discord.gg/gGsTdjjQaK">Discord</a>
</p>

<table>
  <tr>
    <td width="50%"><img src="docs/images/home.png" alt="Home"><br><p align="center">Your games, with covers from GameTDB</p></td>
    <td width="50%"><img src="docs/images/covers3d.png" alt="3D covers view"><br><p align="center">Or as 3D cases on a turning wheel</p></td>
  </tr>
  <tr>
    <td><img src="docs/images/carousel.png" alt="Carousel view"><br><p align="center">Fanned out on a carousel</p></td>
    <td><img src="docs/images/shelf.png" alt="Shelf view"><br><p align="center">On a shelf (the Bookshelf theme)</p></td>
  </tr>
  <tr>
    <td><img src="docs/images/channels.png" alt="Channels view"><br><p align="center">Or as channels, with each game's own icon</p></td>
    <td><img src="docs/images/channel-banner.png" alt="A game's banner"><br><p align="center">and its banner, as on the Wii Menu</p></td>
  </tr>
  <tr>
    <td><img src="docs/images/game.png" alt="A game's page"><br><p align="center">Each game's own page</p></td>
    <td><img src="docs/images/mods.png" alt="Mods"><br><p align="center">Turn mod packs on and pick their options</p></td>
  </tr>
  <tr>
    <td><img src="docs/images/cheats.png" alt="Cheats"><br><p align="center">Cheats, downloaded for you</p></td>
    <td><img src="docs/images/settings.png" alt="Settings"><br><p align="center">Settings, a section at a time</p></td>
  </tr>
  <tr>
    <td><img src="docs/images/midnight.png" alt="The Midnight theme"><br><p align="center">Themes (Midnight)</p></td>
    <td><img src="docs/images/homemenu.png" alt="HOME Menu"><br><p align="center">A HOME Menu, like the Wii's</p></td>
  </tr>
  <tr>
    <td><img src="docs/images/themes.png" alt="Six more themes"><br><p align="center">More themes, downloaded from inside RiftWii</p></td>
    <td><img src="docs/images/store.png" alt="The Rift Store"><br><p align="center">The Rift Store: homebrew apps in a few presses</p></td>
  </tr>
</table>

## Features

- **Mods, no patching.** Riivolution-format packs (the same XML and folders) load into the game as it starts. Your game files are never changed.
- **Play from anywhere.** The disc, a USB drive (FAT32, NTFS or formatted as WBFS) or the SD card, as WBFS, ISO or Dolphin's RVZ.
- **WiiWare and Virtual Console.** The channels on your Wii, and those in an emulated NAND on the SD card, are on Home with the rest, with cheats and video settings. WAD files can be installed into that emulated NAND from Settings.
- **GameCube games.** GameCube discs as files in their own folders (`sd:/games/<name>/game.iso`, same on a USB drive, or `game.rvz`), with memory cards, controllers and packs.
- **Big mods work.** Pulsar and CT-CODE packs such as CTGP Revolution (1.03 from the disc or a USB drive, its updates installed by RiftWii) and other Mario Kart Wii distributions, plus packs over the network from a PC (RiiFS), and Gecko code builds like Project+ and REX without their launchers.
- **Saves kept apart.** Modded saves can live on the SD card, away from your Wii saves, or in the same emulated NAND as USB Loader GX's.
- **Per game settings.** Play time, cheats (downloaded for you), picture width, deflicker, borders, video mode (480p, PAL 60), game language and cIOS.
- **Online play.** Wiimmfi, WiiLink WFC, AltWFC, RiftWii's own server or your own server.
- **Feels like a Wii.** Covers, names and game details from GameTDB, several ways to show your games (covers, names, 3D cases on a turning wheel, a carousel, a shelf of boxes, or channels with each game's animated icon and banner), your own order (move games around as on the Wii Menu), themes (more to download from inside RiftWii), optional sounds and music read from your own Wii Menu into memory, favourites, recently played, search, letter jumps (hold B, or L on a GameCube controller, and press Left or Right), genres from GameTDB (hold B or L and press Up or Down), a HOME Menu and seven languages (English, Spanish, Japanese, Portuguese, Italian, French and Korean).
- **Any controller.** Wii Remote, Classic Controller, GameCube controller, the GameCube adapter for Wii U, the Wii U Pro Controller (in games, as a Classic Controller), the Wii U GamePad (in the menu, when RiftWii runs as a Wii VC inject), and USB DS3/DS4 pads through fakemote; in the menu, a USB keyboard, mouse or pen tablet, and the uDraw GameTablet.
- **A Wii Menu channel**, on a Wii or a Wii U, and **updates** from inside RiftWii, always to the latest release.
- **The Rift Store.** Homebrew apps and emulators to download and update from Home, without a computer.
- **Problem reports in one step.** When something goes wrong, RiftWii uploads its logs and shows a QR code to send us; no need to take out your SD card.
- **Experimental:** burned Wii discs, in the Wii's drive or a USB DVD drive.

## Getting started

You need a Wii (or a Wii U in Wii mode) with the Homebrew Channel and a FAT32 SD card. Wii games on USB or SD, and GameCube games on USB, need a [d2x cIOS](docs/GUIDE.md#what-you-need).

1. Download the zip from [Releases](https://github.com/KakarottoCake/Riftwii/releases/latest).
2. Copy everything inside its `sd-card` folder to the top of your SD card (and everything inside `usb-drive` to the top of your USB drive, if you use one).
3. Put mod packs in `sd:/riivolution` (or `usb:/riivolution`) and games in `wbfs` or `games` on the SD card or USB drive.
4. Start RiftWii from the Homebrew Channel.

Questions, test builds and help are on the [RiftWii Discord](https://discord.gg/gGsTdjjQaK). The [guide](docs/GUIDE.md) covers everything else: each screen, online play, the GameCube adapter, writing packs, and what to send when something goes wrong.

## About AI assistance

Yes, RiftWii was written with AI assistance, and I won't pretend
otherwise. But it was not vibecoded. Every step was supervised closely,
because even the best models make terrible calls when you just throw
them at a project and walk away. Left alone, they suggested "fixes" like
patching discs at random based on assembly fingerprints to make a
problem go away, and seemed to think that was fine. I can't imagine what
a truly vibecoded version of this would look like. The design decisions,
the testing on real hardware and the refusal to ship shortcuts like that
are mine.

This is a hobby project. As a kid I wanted to play mods straight from a
USB drive, and Riivolution never allowed it; its developer was firmly
against USB loading. RiftWii exists to finally get past that.

## Credits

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
- **Nintendont** by FIX94 and contributors: the USB controller layouts
  RiftWii carries and the GameCube sound program patches, used with its
  developers' permission. Its USB HID driver and controller.ini format
  were read as a reference.
  **WiiDRC** by FIX94: the Wii U GamePad. **libwiiinput** by quatric: the
  USB keyboard, pen tablet and uDraw GameTablet drivers. **Bero's SDHC
  Extension**, as quatric's Wii-Patches apply it: SD cards over 2 GB in games
  with the SDK's old SD card driver. **dolxz** by FIX94 (MIT): the
  idea of the packed DOL (RiftWii's own stub and format).
- **CTGP-R's channel**: how CTGP-R signs its update files and hash
  lists (what the signature covers and the 48-byte filler pattern that
  stands in for it), read as documentation of behavior. The pattern and
  CTGP-R's public signing key are carried as data; no code is copied
  (details in NOTICE.md).
- **Priiloader** by DacoTaco: how to tell it is installed, from its
  installer, and the layout of its settings and installed-file files, for
  Start at power-on (read only; no code copied).
- **Mario Party 4 community decompilation**: documentation of GameCube font
  encoding behavior (read only; no code copied).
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
  flow's boxes are the model for the Home shelf's cases: the plastic
  showing round the paper in the case's color, chosen from the player's
  own colors, then GameTDB's, then a series', then black for GameCube
  cases and white for Wii ones.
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
  encryption key is used (the Pro Controller translator). **libwbfs** by Kwiirk and contributors: the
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

## License

GPL-3.0-or-later ([LICENSE](LICENSE)). RiftWii contains no Riivolution
code. Its third-party components, their origins and licenses are in
[NOTICE.md](NOTICE.md). Each release zip carries `LICENSE.txt`,
`NOTICE.md` and `SOURCE.txt` (which commit of this repository it was
built from), and RiftWii shows its license and credits in Settings >
Credits and license.

### A note for the license enthusiasts

Good news: RiftWii follows the GPL to the letter, and then some. For
anyone who needs it spelled out:

- Every file that follows someone else's work says so at the top, with
  the project, the file and the functions.
- [NOTICE.md](NOTICE.md) lists every component, where it came from (down
  to the commit) and its license.
- Every release zip carries the full license, the notices and the exact
  commit it was built from.
- The Gecko code handlers ship with their assembly source, which rebuilds
  them byte for byte. That's more than most Wii loaders bother with.
- RiftWii itself will show you all ~840 lines of the GPL, in Settings >
  Credits and license. Scrolling to the end is left as an exercise for
  the reader.

If you still think something is missing a credit, open an
[issue](https://github.com/KakarottoCake/Riftwii/issues). It'll be
fixed, politely, and probably faster than it took to write the comment.

This is a free hobby project that loads mods into games for a console
from 2006. It's not that serious.

Developers and forks: start with [docs/MAP.md](docs/MAP.md) (every file, and
where each feature lives), then [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
and [docs/DEVELOPING.md](docs/DEVELOPING.md).

## Disclaimer

I don't condone piracy. RiftWii doesn't come with any games and won't
download them for you. Play your own games: discs you own, or backups you
made from them yourself.

RiftWii exists for preservation, and to move Wii development forward:
out of the stone age of needing an aging disc in an aging drive every
time you want to play.
