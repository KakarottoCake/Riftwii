<p align="center">
  <a href="https://riftwii.com"><img src="docs/images/brand/riftwii-banner.png" alt="RiftWii: all-in-one Wii and GameCube gaming" width="860"></a>
</p>

<h3 align="center">Everything your Wii can play, in one place</h3>

<p align="center">
  RiftWii is an all-in-one Wii and GameCube gaming platform.<br>
  Your games, mods, channels, cheats, themes and homebrew apps, in one menu that feels at home on a Wii.
</p>

<p align="center">
  <a href="https://github.com/KakarottoCake/Riftwii/releases/latest"><b>Download</b></a> |
  <a href="https://riftwii.com">Website</a> |
  <a href="docs/GUIDE.md">Guide</a> |
  <a href="https://riftwii.com/compatibility.html">Compatibility</a> |
  <a href="docs/GUIDE.md#troubleshooting">Troubleshooting</a> |
  <a href="https://discord.gg/gGsTdjjQaK">Discord</a>
</p>

<p align="center">
  <img src="docs/images/home.png" alt="Home, with your games as covers" width="860">
</p>

## What it does

RiftWii plays Wii and GameCube games from a USB drive or the SD card, and Wii games from the disc. Your WiiWare and Virtual Console channels are right next to them.

With [RiftPlay](docs/RIFTPLAY.md), up to four consoles can play the same Wii or GameCube game together online, including games that never had online play. Host a room and share its code.

Riivolution-format mods load into the game as it starts, so your game files are never changed. You can find and install mods from the menu.

RiftWii downloads cheats for you, can keep saves from modded games apart from your own, and gets homebrew apps from the built-in Rift Store.

You can see your games as covers, 3D cases, a carousel, a shelf or animated channels, and change the theme, sounds and music.

<table>
  <tr>
    <td width="50%"><img src="docs/images/covers3d.png" alt="3D cases view"><br><p align="center">Your games as 3D cases</p></td>
    <td width="50%"><img src="docs/images/channels.png" alt="Channels view"><br><p align="center">Or as channels, with their own animated icons</p></td>
  </tr>
  <tr>
    <td><img src="docs/images/game.png" alt="A game's page"><br><p align="center">Each game's own page</p></td>
    <td><img src="docs/images/mods.png" alt="Mods"><br><p align="center">Turn mods on and pick their options</p></td>
  </tr>
  <tr>
    <td><img src="docs/images/store.png" alt="The Rift Store"><br><p align="center">The Rift Store: homebrew in a few presses</p></td>
    <td><img src="docs/images/themes.png" alt="Four themes"><br><p align="center">Themes, with more to download</p></td>
  </tr>
</table>

<details>
<summary><b>More pictures</b></summary>
<br>
<table>
  <tr>
    <td width="50%"><img src="docs/images/carousel.png" alt="Carousel view"><br><p align="center">The carousel</p></td>
    <td width="50%"><img src="docs/images/shelf.png" alt="Shelf view"><br><p align="center">The Bookshelf theme</p></td>
  </tr>
  <tr>
    <td><img src="docs/images/channel-banner.png" alt="A game's banner"><br><p align="center">A game's banner, as on the Wii Menu</p></td>
    <td><img src="docs/images/cheats.png" alt="Cheats"><br><p align="center">Cheats</p></td>
  </tr>
  <tr>
    <td><img src="docs/images/settings.png" alt="Settings"><br><p align="center">Settings</p></td>
    <td><img src="docs/images/homemenu.png" alt="HOME Menu"><br><p align="center">The HOME Menu</p></td>
  </tr>
</table>
</details>

<p align="center">
  <img src="docs/images/riftplay.png" alt="RiftPlay: the same game on two consoles" width="640"><br>
  RiftPlay: two consoles, one game
</p>

## Features

### RiftPlay

- Play Wii and GameCube games online, each player on their own console, with up to four consoles in a room and others watching.
- Friends anywhere join with a room code, without port forwarding. Rooms on your home network are found by themselves.
- Motion, the pointer and MotionPlus work. Everyone plays on the host's save, and mods work as long as everyone has the same ones.
- See [which games work, and how to play](docs/RIFTPLAY.md). Other games are untested, so try yours and tell us.

### Games

- Wii games run from the disc, a USB drive (FAT32, NTFS or formatted as WBFS) or the SD card, as WBFS, ISO or Dolphin's RVZ.
- GameCube games are files in their own folders (`games/<name>/game.iso` or `game.rvz`), with memory cards, controllers and mods.
- WiiWare and Virtual Console channels on your Wii, and those in an emulated NAND on the SD card, are on Home with the rest, with cheats and video settings. Settings can install WAD files into that emulated NAND.
- Supported controllers are the Wii Remote, Classic Controller, GameCube controller, the GameCube adapter for Wii U, the Wii U Pro Controller (in games, as a Classic Controller), the Wii U GamePad (in the menu and Wii games with the ProMote or PadMote plugin for Aroma; without it, only in the menu of a Wii VC inject), and USB DS3/DS4 pads through fakemote. The menu also takes a USB keyboard, mouse or pen tablet, and the uDraw GameTablet.
- Burned Wii discs, in the Wii's drive or a USB DVD drive, are experimental.

### Mods

- Riivolution-format packs use the same XML and folders, from the SD card, a USB drive or a PC on your network (RiiFS).
- Big mods work. That includes Pulsar and CT-CODE packs such as CTGP Revolution (1.03 from the disc or a USB drive, its updates installed by RiftWii) and other Mario Kart Wii distributions, and Gecko code builds like Project+ and REX without their launchers.
- Modded saves can live on the SD card, away from your Wii saves, or in the same emulated NAND as USB Loader GX's.

### Each game your way

- Cheats are downloaded for you, or you can use your own.
- Each game has its own settings for picture width, deflicker, borders, video mode (480p, PAL 60), language and cIOS, and shows your play time.
- Games with their own online modes can play on Wiimmfi, WiiLink WFC, AltWFC, RiftWFC (RiftWii's own server) or your own, or NoSSL (the game's own server without https).

### The menu

- Home can show your games in several ways, with covers, names and details from GameTDB, your own order (move games around as on the Wii Menu), favourites, recently played, search and genres.
- You can download themes from inside RiftWii, and use sounds and music read from your own Wii Menu into memory.
- The Rift Store downloads and updates homebrew apps and emulators without a computer.
- The menu speaks English, Spanish, Japanese, Portuguese, Italian, French, Korean and Russian.
  With Russian selected, game names download in English. If an older version
  without Russian support saves your settings, select **Русский** again after upgrading.
- RiftWii has a Wii Menu channel, on a Wii or a Wii U, and updates itself to the latest release.
- When something goes wrong, RiftWii uploads its logs and shows a QR code to send us. You don't need to take out your SD card.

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
USB drive, and Riivolution never allowed it. Its developer was firmly
against USB loading. RiftWii exists to finally get past that.

## Credits

MrBean35000vr and Chadderz's [netslug-wii](https://github.com/MrBean35000vr/netslug-wii)
showed how to keep controllers and disc reads in step over a network.

RiftWii stands on a lot of other people's work. [CREDITS.md](CREDITS.md)
thanks each project and person, and [NOTICE.md](NOTICE.md) lists every
piece of third-party code with where it came from and its license.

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
