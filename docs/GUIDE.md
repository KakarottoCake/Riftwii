# RiftWii guide

Everything about installing and using RiftWii. New here? Do the steps in
**Start here**, one at a time. Everything after that is reference, for when
you want to know more.

## Start here

For third-party emulators, see [Emulators](#emulators) below.

### Choose controller numbers

Press HOME in RiftWii and select the P1–P4 battery button, **Player
numbers**. Choose **Assign** under a player, release the opening button,
then press a button on that player's Wii Remote or Wii U Pro Controller.
A controller moved from another player leaves that player empty. Assign
the displaced controller too if you want to keep using it; otherwise it
disconnects when you close the screen. Waiting ends after 15 seconds if
no button is pressed. Closing without changes keeps everything as it was.

The chosen numbers take effect when a Wii game starts; RiftWii's menu
keeps its current controller numbers. Controllers must already be paired
with the console using SYNC. GameCube ports, USB controllers and the Wii U
GamePad keep their existing behavior. Dolphin does not save this order.
GameCube games currently keep their own Bluetooth connection order.

### Step 1: Check you have these

- [ ] A **Wii**, or a **Wii U**, with the **Homebrew Channel** on it.
  (Don't have it? Follow [wii.hacks.guide](https://wii.hacks.guide)
  first, then come back.)
- [ ] An **SD card** (any size; FAT32).
- [ ] A **computer** to copy files to the SD card.
- [ ] Your **games**: the disc, or game files (`.wbfs`, `.iso` or `.rvz`).
- [ ] **Only if you play Wii games from files** (or any game from a USB
  drive): the **d2x cIOS** v11 beta3 in slots 248, 249, 250 and 251.
  Follow [wii.hacks.guide/cios](https://wii.hacks.guide/cios) to install
  it. Discs, and GameCube games on the SD card, don't need it.

### Step 2: Put RiftWii on the SD card

1. Download the newest `riftwii-v….zip` from the
   [releases page](https://github.com/KakarottoCake/Riftwii/releases/latest).
2. Open the zip. Inside is a folder called `sd-card`.
3. Copy **everything inside** `sd-card` to the **top** of your SD card.
   If your computer asks, choose to **merge** folders.

Your SD card now looks like this:

```
SD card
├── apps
│   ├── riftwii            ← RiftWii itself
│   └── riftwii_channel    ← puts RiftWii on the Wii Menu (Step 7)
├── riftwii                ← RiftWii's settings, covers and saves
├── riivolution            ← your mod packs go here (Step 4)
├── games                  ← game files go here (Step 3)
└── wbfs                   ← game files go here too (Step 3)
```

### Step 3: Add your games (skip this if you play from the disc)

Copy your game files into these folders. You can use the SD card or a
USB drive (FAT32 or NTFS). On a USB drive, make the same `wbfs` and
`games` folders at its top; the zip's `usb-drive` folder has them ready.

| Your game file | Where it goes | Example |
| --- | --- | --- |
| Wii game, `.wbfs` | `wbfs` | `wbfs/Mario Kart Wii [RMCE01]/RMCE01.wbfs` or just `wbfs/RMCE01.wbfs` |
| Wii game, `.iso` | `wbfs` or `games` | `games/Mario Kart Wii.iso` |
| Wii game, `.rvz` | `games` | `games/Mario Kart Wii.rvz` |
| GameCube game (`.iso`, `.gcm` or `.rvz`) | a **folder of its own** inside `games` | `games/Luigi's Mansion/game.iso` |

GameCube game folders kept in another folder at the top of the drive
(`game1/Luigi's Mansion/game.iso`, say) are found too, as long as the
image is named `game.iso`, `game.gcm` or `game.rvz` as Nintendont names it.
RiftWii decides by looking in that folder's first four subfolders only: if
none of those holds such an image, the folder is passed over. To be sure
every game is found, keep them in `games`, or name the folder in
`game_folders` (see [Installing](#installing)).

A big `.wbfs` that was split into pieces (`.wbfs`, `.wbf1`, `.wbf2`, …)
is fine: keep all the pieces together in the same folder.

### Step 4: Add your mods

A mod pack comes as an **XML file plus some folders**. Copy it to the
**top** of the SD card **exactly as it came** (merge folders if asked).
The XML file must end up in the `riivolution` folder; the pack's other
folders go wherever the download puts them, usually at the top of the
card:

```
SD card
├── riivolution
│   └── MyMod.xml          ← the pack's XML file
└── MyMod                  ← the pack's own folder, next to riivolution
```

If the pack's instructions say something different, follow them: the
XML file decides where its folders must be. That's the same layout
Riivolution uses, so packs you already have work as they are. (A USB
drive works too: `usb:/riivolution`.)

To keep the XML files elsewhere, open **Settings > Drives > Pack folder**,
choose **Choose a folder**, open the folder on SD or USB, and press **Use
this folder**. For example, `usb:/mods/riivolution`. RiftWii reads it after
the usual `sd:/riivolution` and `sd:/apps/riivolution` folders and the USB
drive's usual folders, so those keep working as before. **Use default
folders** clears the extra folder.
Packs are read again when you leave Settings.

The XML still decides where the pack's files live: a relative `root` starts
beside the XML, and an absolute `root` starts at the top of the same drive.
Moving only the XML does not move those files. Saved choices stay in
`sd:/riftwii/choices`, shared Riivolution settings in `sd:/riivolution/config`,
and pack saves stay on SD. Choosing a pack folder does not move existing
files or saves. USB packs need d2x and a FAT32 or NTFS drive with 512-byte
sectors; RiftWii stops before launch if it cannot read the drive's files.

### Step 5: Start RiftWii

1. Put the SD card (and the USB drive, if you use one) in the Wii.
2. Open the **Homebrew Channel** and start **RiftWii**.
3. The first time, a short tour shows the basics. Read it, then press A.

You're on **Home**: your games as tiles. At first it shows only games
that have a mod pack. Press **1** to see **all** your games, or point at
the **Show** button in the bottom left and pick what Home shows.

### Step 6: Play a game with a mod

1. Point at the game and press **A**. Its page opens.
2. Choose **Mods**.
3. Point at the mod pack and press **A** to switch it **on**. If it has
   choices, pick them the same way.
4. Press **B** to go back to the game's page.
5. Choose **Play**. The game starts with your mod.

RiftWii remembers your choice: next time, just choose **Play**.

To play **without** mods, switch the pack off in **Mods** again, or pick
a game that has none and choose **Play**.

**Where your saves go:** on the game's page, **Saves** chooses:

| Choice | What it means |
| --- | --- |
| Default | Whatever **Settings > Games > Wii saves** says for every game (On the Wii unless you change it). |
| On the Wii | Saves go on the Wii, as with the disc. |
| SD, fresh start | Modded saves go on the SD card and start empty. Your Wii save is not touched. |
| SD, from Wii save | Like the one above, but starts from a copy of your Wii save. |
| Emulated NAND | Saves go in an emulated NAND on the SD card or the USB drive (the way USB Loader GX keeps them). |

If you're not sure, pick **SD, from Wii save**: your mod gets its own
save, and your real Wii save stays safe.

**RiftPlay** (netplay) uses the host's save for everyone. The host plays on the game's save on the SD card: the folder its **Saves** choice uses, or the *SD, from Wii save* folder when Saves keep it on the Wii. When there's no SD save yet, RiftWii copies the Wii's save there first, except when the game's Saves is *SD, fresh start*: then the host starts with no save (the launch stops and says how much room it needs if the card is too full). The launch screen says which it did. The other consoles play on a copy of it, and their own saves aren't touched. After the game, the first Home screen asks the guest once whether to **Keep** that save as the game's SD save (the *SD, from Wii save* folder, which a host plays on when Saves is *On the Wii* or *SD, from Wii save*) or **Delete** it. If the game already has an SD save, RiftWii asks before replacing it and keeps the old one as a backup, and the game's **Saves** page then has **Restore an older save** to bring it back. In the room, the host can pick **Saves: Fresh** so everyone starts a new save instead, the host's own saves untouched. A host whose save is on a USB drive picks another Saves choice for RiftPlay, or **Saves: Fresh** in the room. A pack that keeps its own saves is the exception: each console plays on, and writes to, its own save for it. The game also uses the host's language and TV shape on every console, so a guest whose TV is set the other way sees a stretched or squeezed picture (the setup screen says so).

To play with friends online, see [RiftPlay](RIFTPLAY.md).

### Step 7: Put RiftWii on the Wii Menu (optional, but recommended)

This needs the d2x cIOS from Step 1.

1. Open the **Homebrew Channel** and start **RiftWii Channel Installer**.
2. Press **A** to install. (If it's already installed, A updates it;
   **−** removes it.)
3. When it says it's done, press **HOME** to leave.

Now RiftWii has its own channel on the Wii Menu. It also lets games go
**back to RiftWii** when you quit them (Step 8).

### Step 8: Quit a game

- **Wii game:** press **HOME**, choose **Wii Menu**, then **Yes**. With
  the RiftWii channel installed (Step 7), you land back in RiftWii.
  Playing with a GameCube controller, in the adapter or in the Wii's
  own GameCube ports? Hold **L, R, Z and Start** for two seconds to open
  the game's HOME Menu; **Start** is its HOME button there. In the
  Wii's own ports, plug the controller in before you start the game.
  A USB controller with a HOME button of its own (an Xbox 360 pad's
  Guide, a Switch Pro Controller's HOME, or a PlayStation pad's PS button
  where its layout has a Home key, as RiftWii's own layouts do) playing
  as a Classic Controller or a Wii Remote opens it with that button, in
  every game, but the combo doesn't on it.
  **Settings > Games > Leaving a game > HOME only** turns the combo off.
  (To land on the Wii Menu instead: **Settings > Games > Quitting a
  game > Wii Menu**.)
- **GameCube game:** **hold** for two seconds:
  - **HOME** on a Wii Remote with a Nunchuk, a Classic Controller, or a
    Wii U Pro Controller;
  - **HOME and −** together on a Wii Remote alone;
  - **L, R, Z and Start** together on a GameCube controller (unless
    Settings > Games > Leaving a game is *HOME only*).

### Step 9: If something goes wrong

1. Start RiftWii again.
2. If it crashed, it asks whether to send a **problem report**: choose
   **Send**. Otherwise go to **Settings > Help > Send a problem report**.
3. A link and a QR code appear. Send that link to us on the
   [Discord](https://discord.gg/gGsTdjjQaK), with what you did and what
   you saw. No need to take out your SD card.

[Troubleshooting](#troubleshooting) has answers to the most common
problems.

---

The rest of this guide explains everything in more detail.

## What you need

- A Wii (or a Wii U in Wii mode) with the Homebrew Channel.
- An SD card, FAT32, for RiftWii itself and your mod packs.
- Your games, any of:
  - a Wii game disc (on a console with a working Wii disc drive);
  - `.wbfs` images (split `.wbf1`, `.wbf2`, ... too) or `.iso` images on
    the SD card or a USB drive. Wii images need a **d2x cIOS, v11 or
    newer** ([wii.hacks.guide/cios](https://wii.hacks.guide/cios)),
    installed in slots 248, 249, 250 and 251 as that guide does. Put
    v11 beta3 (or newer) in all four. Different games use different
    slots, so before a game from the SD card or a USB drive RiftWii
    reminds you once a session when none of the four has it ("Your cIOS
    is out of date") or only some do ("Your cIOS installation is
    incomplete"). The game still starts. A game never starts on a slot
    with a d2x older than v11 or another kind of cIOS. A USB drive may be FAT32 or NTFS, or a drive
    formatted as WBFS by a WBFS manager or USB loader (its games are
    listed straight from the drive). The SD card and the USB drive both
    need 512-byte sectors. A Wii U's own storage drive (formatted by the
    Wii U) can't be read: RiftWii recognizes it, says so once, and leaves
    it alone, so it can stay plugged in;
  - Dolphin's compressed `.rvz` images, from the same places (below).

GameCube games on the SD card need no cIOS. See [GameCube games](#gamecube-games)
for their folders and controllers.

## Installing

1. Download the newest `riftwii-vYYMM-N.zip` from the
   [releases](https://github.com/KakarottoCake/Riftwii/releases).
2. Copy everything inside the zip's `sd-card` folder to the top of your SD card, merging it with
   what is there. That puts RiftWii in `sd:/apps/riftwii/`.
3. Put the mod pack's XML in `sd:/riivolution/` (or
   `sd:/apps/riivolution/`). Put its data folders where the pack's
   instructions say: its XML decides where to find them, often at the
   top of the SD card beside `riivolution`, rather than inside it. Packs
   can also go in `usb:/riivolution/` on the USB drive, FAT32 or NTFS
   (see below). Code builds (Project+, REX) must stay on the SD card.
4. Game images go in `wbfs` (`.wbfs` or `.iso`, also in `Title [ID]`
   folders the way USB Loader GX keeps them) or `games` (`.iso`, `.rvz`)
   at the top of the SD card or the USB drive. The zip's `usb-drive` folder shows
   where. Games kept somewhere else can be added in Settings > Drives >
   Game folders: Add a folder, open the folder that holds them, and pick
   Use this folder (press a folder in the list to remove it; up to 8).
   The page writes the `game_folders` line of `sd:/riftwii/settings.txt`,
   which can also be edited by hand, folders split by `;`:
   `game_folders = /Wii Games; usb:/iso/wii` (a plain `/path` is looked
   for on both drives; `sd:/` or `usb:/` in front limits it to one). A
   drive with several partitions is read from the one holding those
   folders, `wbfs` or `games`.
   A drive formatted as WBFS has no folders: RiftWii lists every
   game on it, and only reads it.
5. Start RiftWii from the Homebrew Channel. The first time, a short
   tour shows the basics (Settings > Help > Tutorial shows it again).

## Using RiftWii

### Home

RiftWii reads the SD card and the USB drive and shows your games as
tiles, with the disc drive first. The games it found the last time show
at once while it reads the drives again; one you pick meanwhile opens
as soon as they are read. At first it shows only games that
have mod packs (they carry a **MODS** tag). The round button at the
bottom left (or **1**) switches between **Mods** (the games with mods),
**All games**, **Homebrew** and,
once you have played something, **Recently played**, then
**Favourites** once you mark a game as one (the star on its banner, or
**Favourite** on its page). Homebrew apps can join Favourites too: open
an app and press the star on its Start question (**1** on a Wii Remote,
**Y** on a Classic or GameCube controller, **X** on the Wii U GamePad).
Press it again to remove the app; a filled star means it is a favorite.
With the D-pad, press **Up** to light the star, **A** to press it, and
**Down** to leave it.
**Minus** and
**Plus** turn to the previous and next page of games (the arrows at the
sides and the D-pad at a page's edge do too). **L/R** also turn pages on
a Classic Controller or GameCube controller. On GameCube, pull all the
way to the digital click: a light pull does nothing. L alone pages left
when released; L held with a D-pad letter jump does not page again on
release. L and R together never page, keeping L+R+Down for screenshots.
Hold **B** (L on a
GameCube controller) and press **Right** or **Left** to jump to the first
game of the next or the previous letter; B pressed alone on a Wii Remote,
Classic Controller or GamePad jumps to the next letter. Letter jumps work in
A to Z order. Hold **B** (L on a GameCube controller) and press **Down** or
**Up** to pick a genre: a list of the genres your games have shows in the
middle of the screen (the most common first), and holding Down or Up scrolls
through it. Let go of B (or L) and Home shows only that genre's games; pick
**Every genre** to see them all again. The genres come from GameTDB's game
details, so they need Settings > Online > Downloads on (without a local
GameTDB copy, a game's About page offers the download only when Downloads
is on). The magnifier button
above the settings button (B on a GameCube controller, ZL
on a Classic Controller) opens a keyboard to search every game by name
or game ID; point and press A on the keys, or use the D-pad, and Minus
deletes a letter. A search looks through every game, whatever the view;
press 1, or search with nothing typed, to go back to
the view. Point at the magnifier and hold **B** on a Wii Remote for about a
second (or just hold the magnifier's own button: **B** on a GameCube
controller, **ZL** on a Classic Controller or Wii U Pro Controller) to
start a game at random from the ones shown (not the disc drive, a
homebrew app or a mod's own Home tile); its page presses Start for you,
so its checks and warnings still come up. On a GameCube controller or Classic Controller, a short
press of B or ZL opens the search when you let go, not when you press it.
In the Covers view, point at a game's cover and press **1** or **2** to
see the cover up close (**Y** or **Z** on a GameCube controller, **Y** or
**X** on a Classic Controller or Wii U Pro Controller, pointing with the
stick); press the same again, A or B to put it back. Pointing at
anything else, those buttons stay the view and settings buttons.
To look for new games on the drives, use Settings > Drives > Look for
games again (or X on a GameCube controller).

Every button on Home can be reached with the D-pad alone. Press **Down**
from the bottom row of games (or from a game with none below it) to light
the buttons on the bar: Show, Layout, Rift Store, Search and Settings.
**Left** and **Right** move along them, **A** presses one and **Up** goes
back to the game you left. A held Down stops at the bottom row, so press it
again to reach the bar. On the shelf, the carousel and 3D covers, Down goes
straight to the bar. When there are no games to show, any direction lights
it. Pointing at the screen puts the bar out.

RiftWii remembers the view
and opens on the last game
you played, as soon as the drive that game is on has been read, unless you have already
pressed a button or moved the stick (Settings > Home > Home starts on > First page opens on page 1
instead). When the Wii is online,
games show their real names from GameTDB (Super Mario Galaxy 2, not the
disc's SUPER MARIO GALAXY MORE), in the menu's language. The line at the
bottom says how many games the view holds.

**Homebrew** lists apps in `sd:/apps`. Each app needs `boot.dol`; its
picture is `icon.png` and its name comes from `meta.xml` when present.
Pick one and confirm **Start**. The question says where the
app will return when it exits. Use **Look for games again** after adding
an app.

For homebrew covers, put `<name>.png` in `sd:/riftwii/covers`, using the
`<name>` from the app's `meta.xml`: for example, `ScummVM.png`. Its own
3D case picture goes in `sd:/riftwii/covers3d/ScummVM.png`, and its full
box scan in `sd:/riftwii/boxes/ScummVM.png`, in the same formats as games
below. RiftWii removes `/ \ : * ? " < > |` and control characters from
the name, and trims spaces and dots at its ends. Each folder also accepts
the app's folder name (for `sd:/apps/scummvm`, use `scummvm.png`) as a
fallback. Your pictures work offline and come before downloaded pictures;
the metadata name wins over the folder name in each picture folder.
Use **Look for games again** after adding or changing pictures. Channels
continues to use the app's `icon.png`.

Favorites follow the app's folder, so changing its metadata name keeps
its star. Moving or renaming the folder makes it a different app.

To put games in your own order in a tile view, hold **B** (**L** on a
GameCube controller) and press **A** on a game. With the pointer, drag it
and release A to put it down; hold it at a side to turn the page. Without
the pointer, move it with the D-pad, press A to put it down, or B to cancel.
**Settings > Home > Home order > Your order** keeps that order. Homebrew
apps move the same way. They keep an order of their own, so moving one
doesn't move apps in Favorites. Moving a tile while Home is in another
order switches it to Your order. A game's move starts from the order you
see. An app's move brings back the order you gave your games and
Favorites before. Moving is unavailable on the shelf,
carousel and 3D ring, in searches and in Recently played, and the Disc
Channel stays first. Pressing B and A there shows a note that says why.

With Screen Burn-In Reduction on in the Wii's own settings, the menu dims
after five minutes without input, as the Wii Menu does. Any button, or
moving the pointer, brings it back; that press does nothing else.

The tiles show each game's cover, the name of the one you point at
under them. Covers come from GameTDB while Home is open (about a second
each, the page on screen first) and are kept in `sd:/riftwii/covers`;
a game GameTDB has no cover for shows its name. To use your own cover,
put a PNG named after the game's ID in `riftwii/covers` on the SD card
or the USB drive: `sd:/riftwii/covers/RMCE01.png`. For a mod's own Home
tile, add its tile key: `sd:/riftwii/covers/RMCE01@retro-rewind.png`
(a tile without cover art of its own shows the game's cover). Some mods are
on GameTDB as games of their own (Retro Rewind, Project+). Pick a
**GameTDB entry** for the tile, or let RiftWii find one clear match by name.
That cover is kept under the tile key.
Your own cover comes
before GameTDB's, works offline and is never written over. Some games
have a second cover on GameTDB: switch to it with **GameTDB cover** in
the game's settings, next to **Cover**. **Choose cover**, below it, shows
every cover GameTDB has for the game (all four of its sets, each region) and keeps
the one you pick as your own; **Back to automatic** there removes it.
**Home tiles** in
Settings switches to 3D covers, the carousel, the shelf, channels or
name tiles. The small **Layout** button at Home's top left shows the
current layout. Press it to open the six layouts and, on a second row,
Home's four orders (*A to Z*, *Last played*, *Most played*, *Your
order*, the same as Settings > Home > Home order). Point at one or move
with the D-pad and press **A** to choose; **B** closes without changing
anything. The current layout and order are marked when the picker opens. Classic
Controller **ZR**, Wii U GamePad **R**, and a USB keyboard's **F2** open
it too. GameCube L/R keep their page and letter controls; use the D-pad or
the control-stick pointer to press Layout. In Channels, Layout and Search sit on the bottom
bar beside the filter and settings buttons. A change keeps the same game
focused and is saved to the SD card.
On Home, press **1 and 2** together on a Wii Remote to step
to the next of these without opening Settings (**Y and Z** on a GameCube
controller, **Y and X** on a Classic Controller or Wii U Pro Controller,
**X and Y** on the Wii U GamePad: the view and settings buttons on each);
the pair then does nothing else. Pressed alone, each does its usual job
when you let go of it.

On the **shelf**, your games stand as boxes, spine out. The one you're
on slides out and turns to show its front; Left and Right move along the
shelf (hold one to speed up), Minus and Plus step one game, and A opens
the game. **Up** turns the box round to show its back. Point at a
box and press **1** or **2** to see it up close, as in the Covers view
(its back, if you turned it round). With the
pointer, point at a spine (it lifts), press A to pull that box out, and
A again to open it; hold A and move the pointer sideways to drag the
shelf, and let go while moving to send it gliding. Behind the shelf
is a blurred copy of the game's cover, and under its name are where the
game is, its region, how often you've played it and whether it has mods.
Each box's spine and front come from GameTDB's full
cover scan, fetched after the covers while Home is open and kept in
`sd:/riftwii/boxes`. A game GameTDB has no scan for gets a white spine
with its name and its cover on the front. A mod's tile that gets its own
cover from GameTDB (above) gets that mod's box too, when GameTDB has one,
kept under the tile key; your own cover for the tile still comes first.

To use your own box, put a whole case's scan (back, spine and front, as
GameTDB's full covers are, for example 1024 x 680) in `riftwii/boxes` on
the SD card, named as a cover is: `sd:/riftwii/boxes/RSBE01.png`, or a
mod tile's key, `sd:/riftwii/boxes/RSBE01@project-v3-2-1.png`. Your own
3D cover goes in `riftwii/covers3d` the same way, as a picture of the
case like GameTDB's 3D covers: `sd:/riftwii/covers3d/RSBE01@project-v3-2-1.png`.
They come before every other box or 3D cover of that tile or game, your
own flat cover included, and a mod tile's need no GameTDB entry, so the
tile can be called anything. RiftWii cuts each one the first time it is
shown and keeps the cut copy beside it (`.own.rw2`, `.own.rw3`); replace
the PNG and it is cut again. `riftwii/session.log` says when a picture
can't be used and why.

The **carousel** uses the same boxes, fanned out on an arc with every
front showing: the one you're on stands forward in the middle, and the
others turn away and drop back the further out they are. It moves and
opens games as the shelf does.

With **3D covers**, GameTDB's pictures of the cases (each one turned a
little) stand close together round a ring with no end: past the last game
comes the first again. The one you're on stands large in front and the
ring's far side shows small behind it. Left and Right turn the ring (hold
one to speed up), and the pointer picks and drags as on the shelf. The
pictures come from GameTDB while Home is open and are kept in
`sd:/riftwii/covers3d`; a game without one shows its cover meanwhile.
A mod's tile with its own cover from GameTDB gets the mod's own case
here too, when GameTDB has one; your own cover for the tile comes first.

With **Channels**, each tile plays the game's own animated icon, the one
the Wii Menu shows for a disc channel, and the tile you're on shows the
game's name. Pick a game and its full banner plays, as the Wii Menu opens
a channel: **Start** (A on it, or Start on a GameCube controller) plays
the game with the mods and settings already chosen for it, **Settings**
(or 2) opens the game's page to change them (B there comes back to the
banner), the star between them (or 1) makes it a favourite,
the arrows (or + and -, or Left and Right) go to the game after or
before, and B or HOME return to Home. With the D-pad, press **Down** or
**Up** to light Start; Left and Right then move between Settings, the star
and Start, A presses the lit one, and Up goes back to changing games
(+ and - still change games meanwhile). Each game's banner is read from its image the first time its page
of tiles is shown (a moment per game) and kept in `sd:/riftwii/banners`.
For ISO and WBFS games RiftWii decrypts it with your Wii's own key, read
from the console while it runs; nothing like it ships with RiftWii or is
written to the card. A game without a banner shows its name tile.

Emulator games show a title screen from libretro, then an optional wide
SteamGridDB picture, with their cover's middle band as the fallback. You can
supply a picture at `sd:/riftwii/banners/emulators/<system>/<game name>.png`;
it works offline and takes priority. Pictures fill the tile without stretching.
With Online on, open the game's page and choose **Picture** to browse title
screens, screenshots, box art and optional SteamGridDB pictures. Six tiles
load one at a time per page; Minus/Plus or the arrows turn pages, A saves a
picture to SD, and B leaves. Only the current page's pictures are downloaded.
Your saved choice appears on Home at once and works offline. **Back to
automatic** removes it; a picture added or changed by hand needs confirmation.
The picker needs **Settings > Online > Downloads** on; its SteamGridDB
pictures also need **SteamGridDB covers**. **Covers for emulator games**
only turns the automatic pictures on or off, not the picker. See
[Emulator Channels pictures](EMULATORS.md#channels-pictures).

### Start your last game

Home already opens on the last game you played, unless **Home starts on**
is set to **First page**. In **Settings > Home**, turn on
**Auto-start last game** to start it after a five-second
countdown when RiftWii opens. It is off by default. Press any button to
cancel, or hold B while RiftWii starts to skip it. If the game is gone,
Home opens as usual. The disc drive is never started this way. The usual
parental checks and game warnings still apply.

### A game's page

Games you start show on the Wii Message Board with how long you
played, as discs from the Wii Menu do (`message_board = off` in
`sd:/riftwii/settings.txt` turns that off).

Pick a game to open its page: its box on the left, its name in the band
at the top with a line of facts (its ID, year, genre, how many can play,
whether it plays online, how often you played it), and large tiles. The
D-pad moves between the tiles, A opens the one that is lit, and the line
under them says what it does. The prompts at the bottom right name the
buttons that work on the screen (A, B, +); with the pointer, they can be
pressed too.

- **Play** (the large tile, or Plus) starts the game; it says how many
  mods are on.

- **The box** can be lit too (Left from Play, Up from Favourite, or
  point at it). A shows it up close as a real case, as large as the
  screen takes, and you can look at it from any side:
  - **A** turns it over to its back, or to its front again.
  - **Left** and **Right**, held, spin it round. Tilting the Wii Remote to
    one side while you point at the screen spins it that way too.
  - **Up** and **Down**, held, tip its top towards you or away.
  - With the pointer, hold **A** on it and drag: it turns and tips with
    the pointer, and keeps turning a little when you let go.
  - **2** (**Z** on a GameCube controller) slides the disc out of the
    case's open side and back in, when **Disc art** is on and the game has
    a disc picture. From the back you see the disc's silver underside.
  - **B** puts the disc away, turns the box to its front and puts it back
    on the page.

  The back and spine come with the full cover the Home shelf downloads.
  With only the small cover, the back is made up from the front, as on
  the shelf.

- **Mods** opens the packs made for this game. Each pack has an On/Off
  switch; once it is on, its settings show under it, with arrows on
  either side of the value (Minus steps back). A pack whose XML is broken
  shows the error under it. Settings that several packs share show once,
  as in Riivolution.
- **About** shows what GameTDB says about it: when it came
  out, its genre, who made it, its age rating, how many can play (and
  online, with the server it would use), the controllers it needs and
  those it also takes, each marked *Connected* or *Not connected* when
  the Wii can tell, and its story. The details come from GameTDB's
  database of every Wii game, `sd:/riftwii/wiitdb-all-<language>.zip` (about
  3 MB, with WiiWare, GameCube and homebrew apps; in the menu's language with English where there is no
  translation): the first visit offers to download it, and a `wiitdb.xml`
  another loader left on the card is used when it is there. The first page opened reads
  it for all your games at once (a few seconds); after that they open at
  once, from `sd:/riftwii/gameinfo-<language>.txt`.
- **Saves**: *On the Wii* saves as usual. *SD, from Wii save* keeps this
  game's saves on the SD card, starting from a copy of the Wii's save
  (`sd:/riftwii/saves/<ID>/clone`); *SD, fresh start* starts a new one
  (`sd:/riftwii/saves/<ID>/fresh`). While a pack that brings its own
  saves is on, the row reads *Kept by the pack*. For a game from the SD
  card or a USB drive, d2x itself keeps the save on the card (its NAND
  emulation, as in USB Loader GX); a disc game's is kept by RiftWii. The
  save is in the folder's `title/<type>/<ID in hex>/data`.
  *Emulated NAND* uses the folder **Settings > Games > Emulated NAND**
  names (below). An empty save starts from a copy of the Wii
  save. The note names the folder before you play. *Default* follows
  Settings for every game.

### One emulated NAND for every game

**Settings > Games** has three rows for keeping every game's saves in one
emulated NAND, for example on a USB drive you share between two Wiis:

- **Wii saves**: *On the Wii* or *Emulated NAND*, for every game whose own
  Saves row says *Default*. A game's page can still pick something else.
- **Emulated NAND**: where it is: *USB Loader GX's* (the folder in its settings,
  `NandEmuPath` in `apps/usbloader_gx/GXGlobal.cfg`, or a game's own),
  *SD card* (`sd:/nands/01`) or *USB drive* (`usb:/nands/01`, on the
  partition RiftWii uses). A folder USB Loader GX names on the USB drive
  (`usb1:/nands/01`) works too.
- **NAND keeps**: *Saves* (only the game's own save) or *Saves,
  settings and Miis* (the whole emulated NAND, as USB Loader GX's "Full"
  mode: games also see its Wii settings and Miis). The second needs a
  whole NAND in the folder; without the Wii's settings file
  (`shared2/sys/SYSCONF`) RiftWii keeps only the save there and says so in
  the log.

d2x's NAND emulation keeps the emulated NAND, as in USB Loader GX, so the
game must start from the SD card or the USB drive on a d2x cIOS. On the
USB drive, the folder must be on a FAT32 partition that is one of the
drive's first four (primary) partitions of an MBR table: d2x can't use a
GPT drive or a logical partition. A disc game can't keep its saves on the
USB drive: choose another Saves option on its page.
- **Cheats** opens the game's cheat list. When the Wii is online, the
  first visit downloads the latest cheats from the GeckoCodes archive
  (**Download** gets them again later; cheats you added yourself and
  values you filled in stay). Tick the ones you want; **Use cheats**
  turns them all on or off. To find one in a long list, press the
  magnifier at the top (or 1, Classic Controller Y, GameCube Y, GamePad
  X, or press Up from the top of the list and then A) and type words of
  its name: only the matching cheats show, and Back
  brings the whole list back. The list is a plain text file,
  `sd:/riftwii/cheats/<ID>.txt`, in the format other loaders use, so you
  can add your own on a computer. Codes with values to fill in (`XXXX`)
  show **Set values**: A asks for each value on a keypad (0-9, A-F; +
  is OK), with the cheat's notes above it, and turns the cheat on.
  **Its values** under it changes them later.
  Put extra lists beside the main file with names such as
  `RMCE01 online.txt` or `RMCE01-mod.txt`. RiftWii also finds text files
  in `sd:/txtcodes/` and `sd:/codes/`, and on mounted USB drives. When
  there is more than one, **Cheat file: ...** opens a list to choose from.
  Each game and named Home tile remembers its file, and each file keeps
  its own ticked cheats. If the chosen file is gone, the main file is
  used with its own ticks. **Download** only updates the main file.
  **Edit code** under any cheat lists its code lines. Pick a line to
  change its digits on the same keypad, then choose **Save** to write
  the changes to that file. **Cancel** or B leaves it untouched. Notes,
  other cheats and line endings stay as they were. A temporary file and
  backup protect the original during saving. USB files can be edited on
  writable FAT32 drives; NTFS files can only be read.
  If the RiiConnect24 archive has no cheats or cannot be reached,
  RiftWii tries GameHacking.org instead and names it on the page. Its
  downloaded archive stays in `sd:/riftwii/cheats/gamehacking/` for later
  visits.
- **Favourite** (under the box) puts the game in Home's Favourites view.
- **Options** opens the game's own settings, a list of rows; the tile
  says how many differ from Settings. The rows look and work as on
  Settings' pages: a short line under each, *Next game* on the ones read
  when the game starts, A on a choice for its list of values, and
  **Show advanced settings** at the end for the cIOS, the region fixes
  and the loading speed (one you changed is shown either way):
- **Picture width**, **Deflicker** and **Black borders** change how the
  game draws its picture, like USB Loader GX's video settings:
  - *Picture width*: 720 fills the TV from side to side; many games
    draw 640 pixels and leave black bars that old TVs hid. *Framebuffer*
    matches the game's drawing width; 704 is the broadcast-safe width.
  - *Deflicker*: the filter that blurs the picture to hide interlace
    flicker. *Off* gives the sharpest picture, especially over
    component or HDMI.
  - *Black borders*: *Remove* stretches the picture over the bars at
    the sides; only the TV picture changes, never what the game draws.
    *Remove all (experimental)* also stretches it over the bars at the
    top and bottom. That one changes the game's own frame sizes, and
    some games then show a shifted or broken picture, flash or crash
    (the Kirby games' pink bar; Resident Evil 4 was reported): use
    *Remove* for those. After a game has run once, the page tells you
    which borders it left.
- **Video mode** makes the game use another TV signal: *NTSC (480i)*,
  *PAL 60 Hz*, *PAL 50 Hz*, *480p* (needs a component cable), *240p* or
  *The console's* setting. *Game's own* leaves it to the game.
  *240p* is for CRT TVs and pixel art: a game that draws a whole
  480-line picture sends every other line of it, progressive at 60 Hz,
  with no interlace flicker and the flicker filter off (European Wii games switch to 60 Hz for it). Games that draw fewer lines keep their own
  picture. In Settings it also applies to GameCube games whose Picture
  lines are on *Default*. Some TVs and capture devices don't take
  240p. Settings' choice also sets the colour signal of GameCube games:
  a US or Japanese game goes out as *PAL 60 Hz* when you pick PAL 60 or
  PAL 50 (a 60 Hz game can't run at 50), or *The console's* on a European
  Wii, for a TV that shows no colour or the wrong colours with NTSC; 480p
  stays NTSC. 240p keeps PAL 60's colours on a console set to PAL, for
  Wii and GameCube games alike (a GameCube game's own Picture lines 240p
  too), and for a GameCube game also when you pick PAL 60 or PAL 50
  instead: an RGB SCART cable shows an NTSC picture red or without
  colour. A European GameCube game at 60 Hz (its Game speed)
  goes out as PAL 60, or NTSC if you pick NTSC; at 50 Hz it stays PAL.
- **Region video fix** (off unless you turn it on) is for a US or
  Japanese game that shows no picture on a console from another region:
  the game is told the video hardware matches its region.
- **Aspect ratio** makes the game use *4:3* or widescreen *16:9*
  whatever the Wii's TV setting says (*Game's own* leaves it; *Default*
  follows Settings > Picture > Aspect ratio, but is *4:3* for a Virtual Console game on
  a Wii U, whose picture is always a 4:3 one). Not every game reads the setting in a
  way that can be changed. On a Wii U, *4:3* also shows the picture with bars at the
  sides instead of stretched across a 16:9 TV, and *16:9* fills the screen, for WiiWare
  and Virtual Console games too. A WiiWare game started from
  the Real NAND keeps the Wii U's own shape. RiftWii puts the Wii U's picture back to the
  Wii Menu's own setting (Wii Settings > Screen) when it starts again. If a game looks squashed
  in *4:3*, it can't be told to draw for it: leave it on *Game's own*. On a Wii, the TV
  decides whether a picture is stretched.
- **Wii Remote rumble** and **Wii Remote speaker**: turn either off for this game.
- **Crash logs**: *On* (the default) saves a record when the game crashes,
  for a problem report. Turn it *Off* if the game's own crash screen stops
  working: for example, a Super Mario Galaxy 2 pack's crash screen that no
  longer scrolls with the Wii Remote. This also applies to Wii channels
  started by RiftWii's loader.
  A code build's **Crash logs** switch on its Mods page must also be *On*
  to record crashes; either switch being *Off* stops recording.
- **Region strings fix** (off unless you turn it on) is for a game from
  another region: where the game looks up the console's country names, it
  finds its own region's.
- **Game language** normally uses the Wii's language. If the disc's region
  doesn't use that language, RiftWii tries the region's default (for example,
  English for a US disc on a Japanese Wii). You can still choose a language
  yourself. Pick one the game has: a game missing it may stop.
- **cIOS** (SD and USB games) picks the d2x slot the game runs under,
  248 to 252. *Automatic* uses the Menu IOS slot if that is a d2x cIOS.
  Otherwise it first tries the d2x cIOS whose base is the IOS the game asks
  for (Super Smash Bros. Brawl gets base 56, which its mods need; a game
  on the SD card gets a base from 56 to 60), then 249, 250 and 251,
  then other installed d2x slots. With no slot fixed, a Wii U with the
  GameCube adapter tries a d2x based on IOS 58 first so every USB port can work.
  A game's own *Automatic* also wins over the slot in Settings > **Game cIOS**;
  choose *Default* to follow Settings. `boot.log` says where the choice came from.
- **Online server** lets the game play online again (below).

  *Default* follows Settings, where the same rows apply to every game.

Options also shows **Memory for RiftWii's extras**, an estimate of the
memory used by mods and features such as screenshots and the adapter.
If it says that is a lot and the game crashes or stays black, turn off
extras you do not need and try again.

**Play** (or Plus) boots the game with what you chose; with nothing on,
the game starts as it is. While it starts, its progress prints on
screen. Your choices are saved for each game.

For a game on the SD card or USB drive, **Mods > Make a Home tile with
these mods...** adds a named tile with its own mods, cheats, saves and
options. You can keep several setups for the same game. Open that tile's
Mods page to **Rename this tile...** or **Remove this tile from Home**.
Removing it keeps the game and the mod files.

When making the tile, choose a **GameTDB entry** to give it that entry's
cover, box, 3D cover and **About** details. Press OK to keep GameTDB's name
for it, or edit the name to use your own. On an existing tile, open
**Options > GameTDB entry** to change the choice; the list starts on the
one saved. A name you typed or set with **Rename this tile...** always
wins. A tile that kept GameTDB's name takes the new entry's name when you
pick another entry. **Automatic** matches covers by the tile's name, as
before, shows the base game's details, and says which entry the name
matches now. Going back to it gives a tile that had GameTDB's name the name
it had before (or the mod's name). **Type an ID** looks up a six-character
code in the GameTDB data already on the SD card, even if the entry isn't
in the list for this game; an ID GameTDB doesn't have changes nothing.
RiftWii saves the choice with the tile in `sd:/riftwii/profiles.txt`.
It changes what the tile shows, not the game or mods it starts.

In every list, hold A and move the Wii Remote to drag it (a quick flick
keeps it going); the D-pad works too. A longer list has up and down
arrows on its right edge: point at one and press A to move a row, or hold
A to keep going. Each arrow goes away at its end of the list.

### Hide, rename or delete a game

Open a game's **Manage game** page. **Hide from Home** leaves its files
and saves in place. In **Settings > Home**, turn on **Show hidden games**
to find it again, then choose **Unhide from Home**. Parental controls
still hide or lock games according to their own rules.

**Rename** uses the on-screen keyboard and changes the name used for
Home's search and sorting. **Restore name** returns to the original name.
These choices are stored in RiftWii's settings; no game file is renamed.
**About** is also on the management page.

For games stored as image files, **Delete this game** removes the image,
all its split WBFS parts, and RiftWii's covers and cheat files. A game's
folder is removed only when it is empty. The confirmation names the game,
says it cannot be undone, and starts on **Keep it**. The disc drive and
installed channels and NTFS USB images have no delete action. Patch-only entries and games on
a WBFS-formatted drive have no image-file delete action either.

**Delete its saves too** starts off. Turning it on also deletes RiftWii's
separate saves and that game's own GameCube card and backups. Shared and
named cards, pack-managed saves, other loaders' saves and the Wii's internal saves are
kept. Saves are also kept when another copy with the same game ID remains.
USB deletion needs FAT32; NTFS drives remain read-only.

### Settings

The gear at the bottom right (or **2**, **Z** on a GameCube controller
on Home) opens Settings: the sections in a list on the left and the
lit section's options on the right. *Picture* and *Games* are the defaults
for every game; then *Controllers*, *Home*, *Menu* (language, theme, font,
sounds, music), *Online*, *Drives* (finding games) and *Help* (reports,
tutorial, the channel, reset, credits); **Exit RiftWii** is a button of its
own under them. The options follow the lit section before you press
anything. Left and Right go between the list and the options, Up and Down
move within one, A opens the lit section or changes the lit option, and B
goes from the options back to the list and from the list out to Home. With
the pointer, pointing at a section shows it and A on it moves into its
options.

**Settings > Drives > Network shares** lets you add, edit, remove and test
SMB or NFS shares. Enter the server and share/folder there; SMB also has
user name and masked password fields (leave both empty for guest access).
Test connection checks the folder without saving. Save and Remove refresh
the network games when you return to Home. See [Network shares](NETSHARES.md)
for server setup, limits and the alternative `shares.txt` file.

Each row shows what it is set to now, with a line under it that says
what it does in plain words; the note under the list explains the row you
are on in more detail. A small tag at the end of that line says when a
change shows: *Next game*, or *After a restart* of RiftWii; without one it
changes at once.

- **Switches** turn something on or off.
- **Choices** step through their values with their small arrows (or **-**,
  **L** on a GameCube controller, to go back); **A opens a list** of every
  value, the one in use marked, with a note on each.
- **Buttons** (*Test*, *Rescan*, *Import*, *Send*) do something at once.
- **Show advanced settings**, at the end of a page, shows the settings
  most players never need: system software (cIOS), the emulated NAND's
  folder and contents, debugging and network packs. It is remembered.
- **Search**: the magnifier at the top right (or **1**, **Y**
  on a Classic or GameCube controller, or **Up** from the top section or
  row and then **A**; Down goes back) searches every setting by name,
  what it does and words like *memory card* or *video*. The results are
  the rows themselves, each with its section, and change as they do on
  their page; advanced settings are found too.

- **Language**: English, Español, 日本語, Português, Italiano, Français,
  한국어 (Korean) or *Wii* to follow the console. Korean needs **Menu font** set
  to *RiftWii* with `apps/riftwii/korean.ttf` from the release zip beside
  `boot.dol`, or to *Wii Menu* on a Korean Wii whose font has Hangul.
  Without either, the menu stays in English and says which file to copy. A
  translation can be corrected by putting a copy of `wii/lang/<lang>.po` at
  `sd:/riftwii/lang/<lang>.po`.
- **Picture width**, **Deflicker**, **Black borders**, **Video mode**,
  **Aspect ratio**, **Game language**, **Game cIOS**, **Online server**:
  the defaults for every game.
- **Home tiles**: covers, 3D covers, carousel, shelf, channels or names.
- **Grid spacing**: *Roomy* makes Names and Channels tiles smaller with
  more space between them. In Channels, **Channel corners** changes how
  round the tiles are, **Channel background** adds a white box behind
  banners, and **Pages at the sides** shows the neighboring pages' edges;
  point at an edge and press A to turn the page.
- **Games from**: *All games*, *SD card*, *USB drive*, *GameCube* or
  *Wii channels*: which games Home lists, every place's or one's only.
- **Play history**: *Off* stops counting the games you start (Recently
  played, Home order and a game's page use the counts) and hides them.
- **Home order**: *A to Z* (a leading "The" is skipped), *Last played*,
  *Most played* or *Your order* (move games on Home as described above).
  Last played and Most played put the games you played from RiftWii
  first, the rest after them A to Z.
- **Home starts on** (Settings > Home > Home starts on): *Last game*
  opens Home on the page
  of the game you played last, with that game selected, as soon as its
  drive has been read (the SD card's games come first, then the USB
  drive's), unless you have already pressed a button or moved the stick;
  *First page* always opens on page 1. Pointing with the Wii Remote does
  not count as moving: a tile it rests over is the one selected, on the
  last game's page. After a button or the stick, your game stays selected
  (more games can still come in around it and change its page).
- **Disc Channel**: the Disc drive's tile on Home, for playing from a
  disc. It shows in the Mods, All games, Wii and GameCube views. A new SD card asks whether you want it after the tour.
- **Widescreen menu**: on a 16:9 TV the menu is drawn narrower, so covers
  and pictures keep their shape instead of looking stretched. It starts
  at *Automatic*, which follows the Wii's own TV setting (Wii Settings >
  Screen > Widescreen); *4:3* and *16:9* choose one for good. On a Wii U *4:3* also
  shows the menu with bars at the sides, not stretched.
- **Screen size**: 100% down to 80%. If your TV cuts off the edges of the
  menu (overscan, common with HDMI adapters), lower it until the whole menu
  shows. Setting the TV's picture size to "Just scan", "Direct" or "Fit"
  does the same from the TV's side.
- **Theme**: steps through *Default* (RiftWii's own light look, no files
  needed) and every folder in `sd:/riftwii/themes/` that has a `theme.ini`,
  shown by the theme's `name` (or the folder name if it has none).
  Leaving Settings, RiftWii offers to restart its menu to show it (once,
  for the theme and the font together). The choice is
  saved as `theme = <folder>` in `sd:/riftwii/settings.txt`
  (`theme = default` for the default). The zip comes with four:
  *RiftWii* (the website's look: blue and violet clouds on a starry sky),
  *Midnight* (dark), *Bookshelf* (a light wooden bookcase: your covers
  stand on its shelves, with paper panels) and *Indigo* (indigo and violet
  glass on a fine dark grid, gold for what is lit). More in
  [THEMES.md](THEMES.md).
- **Get more themes** (Settings > Menu > Get more themes): previews and
  downloads community
  themes to `sd:/riftwii/themes/`. The browser can also update or delete
  downloaded themes. Downloads must be on.
- **Clock**: how Home's clock writes the time: *12-hour* (with AM and
  PM), *24-hour*, or *Automatic*, as the menu's language writes it. Saved
  as `clock = auto`, `12` or `24`.
- **Menu font**: *RiftWii* uses M PLUS 1 SemiBold from `font.ttf` beside
  `boot.dol` on the SD card or USB drive. *Wii Menu* uses your own Wii's
  font, read from its memory (nothing is downloaded, and it covers Japanese).
  Leaving Settings, RiftWii offers to restart its menu to switch. Both
  stay readable while a drive is unmounted or an update replaces the font.
  If `font.ttf` is missing or damaged, RiftWii uses the Wii Menu font and
  asks you to copy `apps/riftwii/font.ttf` from the release zip. If neither
  font can be read, a plain text screen explains how to restore the file.
  If the Wii Menu font was selected but cannot be read, RiftWii tries its
  own instead. Saved as `menu_font = riftwii` or `menu_font = wii`. The
  first NAND read copies the Wii font to `sd:/riftwii/fontcache/`; later
  starts read that copy. Delete the folder to read from the Wii again.
- **Quitting a game**: *Back to RiftWii* makes the Wii Menu button of a
  game's HOME Menu start RiftWii again (it needs the RiftWii channel);
  *Wii Menu* leaves it as it was.
- **Leaving a game**: *HOME or buttons* (at first) lets L, R, Z and Start
  held on a GameCube controller go back to RiftWii, as holding HOME does;
  *HOME only* turns those buttons off (see [Leaving a
  game](#gamecube-games)). Saved as `leave_buttons = on` or `off`.
- **Menu sounds** (Normal, Quiet, Off) and **Menu music**: the music is
  `music.ogg` (Ogg Vorbis, up to 6 MB) from `sd:/riftwii/`, or else the one
  the release puts in `sd:/apps/riftwii/`, looped while the menu is open.
- **Music file** (right after Menu music): your own menu music from the SD
  card or the USB drive. Press A to open a picker that walks the drives'
  folders, then pick one of:
  - a song, `.ogg` or `.mp3` (up to 6 MB each), which loops;
  - a playlist, `.m3u` or `.m3u8`, as a PC's music player saves it (paths
    with `\` and a drive letter like `E:\Music\song.mp3` are read from the
    top of the drive the playlist is on; relative paths from the playlist's
    own folder). Paths starting with `/` are read from the top of the
    playlist's SD card or USB drive: `/Music/song.mp3` in
    `sd:/lists/car.m3u` means `sd:/Music/song.mp3`. Its songs play in a
    shuffled order;
  - **Shuffle this folder**, which plays every `.ogg` and `.mp3` in that
    folder and up to three folders inside it, in a shuffled order, and
    shuffles again when it has played them all.

  These are the formats WiiFlow Lite's music player takes. Your pick plays
  ahead of a theme's music and the Wii Menu music; if nothing in it can be
  played (the file is gone, the USB drive is not plugged in), RiftWii's own
  music plays and the note says why. A pick on the USB drive starts once
  RiftWii has read the drive. When a song ends the screen holds still for
  the moment the next one takes to read. *RiftWii's own music* at the top of
  the picker goes back to `music.ogg`. Without the picker, write it in
  `settings.txt`: `music_file = usb:/Music/` (a folder, ending in `/`),
  `music_file = sd:/music/song.mp3` or `music_file = sd:/lists/car.m3u`;
  `music_file =` with nothing after it is RiftWii's own.
- **Wii Menu sounds** and **Wii Menu music** (both Off at first): use your
  console's own System Menu sounds and background music. RiftWii reads
  `IplSound.brsar` from the System Menu title on your Wii's NAND, once per
  menu session, and keeps it in memory. Nothing is downloaded or saved to
  the card, and no Nintendo audio comes with RiftWii. A theme's sounds and
  music take priority; missing or unsupported sounds use RiftWii's own
  instead, with the reason in `session.log`. Turned on when a large library's
  covers have already filled the menu's memory, they wait for the next start
  (the setting's note says so) rather than leave the menu short of memory.
  **Menu sounds** still sets the volume and **Menu music** still switches
  music off. Saved as
  `wii_menu_sounds = on|off` and `wii_menu_music = on|off`.
  The music uses the console's sequence and instrument samples; RiftWii's
  renderer approximates envelopes and does not reproduce Nintendo's
  reverb or filters exactly. Different regions, menu versions and vWii
  need checking on those consoles.
- **Launch music** (Keep playing, Fade out; right after Menu
  music): *Keep playing* lets the menu's music play on under the launch
  screen's themed progress bar and log and fade out before the game takes
  over (it pauses while the game's IOS is loaded, and comes back after). *Fade out*
  is the default: it fades the music out as the launch screen appears and
  keeps it off for the whole launch. `launch_music_keep = on|off` in
  `settings.txt` (the older `launch_music` key, which every settings file
  had written in it, is ignored).
- **Launch screen** (Game's box, Log; right after Launch music): while a
  game starts, *Game's box* shows its box on the launch screen's card, as
  on its page, with the progress bar under it. Press any button to see
  the log instead: a GameCube pad's in the Wii's own ports at any time
  (not one on a USB adapter), a Wii Remote's until the launch hands the
  Wii Remotes over (before a cIOS is loaded). A
  launch that fails always shows the log, and `boot.log` on the SD card
  has it either way. *Log* prints every step on the card, as before.
  `launch_log = off|on` in `settings.txt`.
- **Game page music** (off at first): opening a game's page
  from Home's covers, shelf, carousel, 3D covers or names plays the game's
  banner music, as the Channels view's banner screen does, with the menu's
  music paused until you leave the page (a looping one keeps looping on
  the pages opened from it, such as Mods). The Channels view already plays
  it on its banner screen, so the row is dimmed there. A game whose banner
  is not on the SD card yet has it read from its image first (a moment on
  USB). `page_banner_sound = on|off` in `settings.txt`.
- **Disc art** (off at first): GameTDB's picture of the game's disc,
  under the box on the game's page, with the Favourite tile narrowed to
  its star beside it. It is downloaded the first time the
  page opens with Downloads on, kept in `sd:/riftwii/discs` exactly as
  GameTDB serves it (a PNG, over HTTPS), and asked for again after a week
  when GameTDB had none. A stored picture that can't be read is downloaded
  again. `disc_art = on|off` in `settings.txt`.
- **In-game screenshots** (experimental, off at first): see Screenshots
  below. The picture is written straight from the screen, using almost
  none of the game's memory (games need it: keeping a copy of the
  picture took 0.8 MB, and Newer Super Mario Bros. Wii and HAL's Kirby
  games stopped on a black screen), so a picture taken during fast
  motion may shear slightly. Some games and mods may still not work with
  it: turn it off for those.
- **Downloads** (Settings > Online > Downloads) allows downloads of game
  names, covers, cheats, game details, themes and updates. Files already
  on the card still work when it is off. **Settings > Online > Get the
  latest game names** downloads the names again.
- **RiftPlay rooms** without a room code, or where a friend couldn't
  connect with it, show **Set up internet play** when the router won't
  open the port by itself, with the port to forward. After **I've
  forwarded it**, a room whose router didn't give its internet address
  asks api4.ipify.org (or ipv4.icanhazip.com) for it, once. Those sites
  only see the address the question comes from.
- **Download missing covers** (Settings > Online > Download missing
  covers): retries the covers, boxes
  and 3D covers Home is missing when you return to Home, with downloads on.
  Games GameTDB has no picture for stay without one.
- **GameCube adapter** (experimental), and **Test USB controllers** (below).
- **GameCube rumble**: *Off* stops GameCube controllers rumbling in games,
  in the adapter and in the Wii's own ports.
- **Wii Remote rumble**: *Off* stops the Wii Remotes rumbling in every game
  (a game's own page has **Wii Remote rumble** for that game alone). In a GameCube
  game a Wii Remote rumbles when the game rumbles the port it plays on, and
  stops when the game stops it, leaves or crashes.
- **USB keyboard, mouse and tablet** (on at first): a USB keyboard, a USB
  mouse, a USB pen tablet or a uDraw GameTablet works the menu as player 1.
  *Off* leaves them all alone; turn it off if the menu acts up with one
  plugged in, or with none, and say so in a problem report.
- **Menu IOS**: IOS 58, or a d2x cIOS slot (248 to 252). Pick the slot that has
  fakemote to use USB DS3/DS4 pads as Wii Remotes (Settings > Menu > Menu IOS).
- **Find network packs (RiiFS)** and **Copy network packs again** (below).
- **Games on the SD card** (Settings > Drives > Games on the SD card):
  *Don't look* skips the
  card's Wii and GameCube images. Packs, themes and saves still work.
- **Games on a USB drive** (Settings > Drives > Games on a USB drive):
  *Don't look* doesn't look for a USB drive at all, for a Wii that keeps
  everything on the SD card. RiftWii starts sooner: it no longer waits up
  to 10 seconds for a drive that isn't there, the GameCube adapter answers
  as Home opens, not once the games are read, and USB controllers answer
  sooner too. Nothing on a USB drive is used (games, packs or music) until
  it is set back to *Look for them*.
- **Look for games at start** (Settings > Drives > Look for games at start,
  on at first): RiftWii remembers everything it found on your drives. The
  next time it starts, Home shows it all at once and you can open any game
  right away. Behind that, it checks the drives for games you added or
  deleted, opening only the files that changed. The check stops when you
  open something and goes on when you are back on Home. *Off* skips the
  check. Home shows what it found last time, and the USB drive isn't used
  until you open a game. That game then opens once the drive is ready, which
  can take a few seconds the first time. USB controllers answer sooner too,
  as they no longer wait for the drives to be read.
  - After you add, move or delete games on a computer, use **Look for games
    again**. A game that has gone from the drive says so when you open it.
  - Mod packs on the SD card are still read at every start.
  - RiftWii still opens the USB drive at the start if the menu's music is
    on it.
  - RiftWii still looks once when it has no list yet (also the first time
    after an update from an older version), or when the USB drive couldn't
    be read last time.
- **Test network** (Settings > Online > Test network) checks the network
  connection.
- **My RiiTag** shows your RiiTag (see RiiTag below).
- **Settings > Drives > Look for games again**, **Settings > Online >
  Check for updates** (on GitHub; with downloads on, RiftWii also
  looks at every start and asks before it updates), and **Exit RiftWii**,
  which opens the HOME Menu (below).
- **Settings > Help > Send a problem report**: see Reporting a problem below.
- **Settings > Help > What's new** shows this version's main changes
  again (RiftWii shows
  them once after an update).
- **Settings > Help > USB drive help**: what a USB drive needs, step by
  step, with a code
  for the guide. RiftWii also offers it when a USB drive can't be read.
- **Settings > Help > Tutorial** shows the short tour of the basics
  again: a new SD card
  starts with it, once.
- **Settings > Help > Start at power-on** (only on a Wii with Priiloader)
  starts RiftWii by itself when the Wii is turned on. RiftWii gives
  Priiloader a small program, the same one the RiftWii channel runs, and
  sets Priiloader to start it. That program only loads
  `apps/riftwii/boot.dol` from the SD card (or the USB drive), so it never
  gets out of date: every RiftWii update is started as it is, with nothing
  to set up again. It needs the RiftWii Channel Installer on the card
  (`sd:/apps/riftwii_channel/boot.dol`, in RiftWii's zip). If Priiloader
  already started another program, RiftWii keeps a copy of it and of
  Priiloader's choice in `sd:/riftwii/priiloader/`, and turning the setting
  off puts both back. Hold **RESET** while the Wii turns on to open
  Priiloader's own menu, as before. Going to the Wii Menu from RiftWii
  still goes to the Wii Menu: Priiloader starts RiftWii only when the Wii
  is turned on.
- **Test switches are on** shows up only when `sd:/riftwii/settings.txt`
  has a `debug_off =` line, which turns parts of RiftWii off for
  testing. Clear it unless the RiftWii developers asked you to keep it.
- **Settings > Help > Credits and license**: RiftWii's license (the GNU
  GPL, version 3 or
  later, in full), where its source is, and who its parts come from.
- **Parental controls** (Settings > Games > Parental controls): set a
  4-digit PIN, then choose the **Highest age allowed** (3, 6, 7, 10, 12,
  13, 15, 16, 17 or 18), whether games rated too old are locked (they
  stay on Home and ask for the PIN at Start) or hidden (left off Home; a
  game started another way, like a disc, still asks), and whether games
  with no rating are allowed or treated as too old. **HOME Menu
  buttons** chooses what the HOME Menu does with its ways out of
  RiftWii past the games (to the Homebrew Channel and Priiloader, or
  Restart on a Wii without Priiloader): shown, behind the PIN, or hidden,
  so the HOME Menu has only Wii Menu and Power off. **Settings** can ask
  for the PIN before Settings opens from Home. Opening the page and
  turning parental controls off both ask for the PIN. Ratings come from
  GameTDB (ESRB, PEGI, CERO, USK and the Korean and Taiwanese boards), so
  turn on **Downloads** in Settings, or open a game's About page, to fetch
  them. `settings.txt` holds only a salted hash of the PIN, never the PIN;
  deleting the `parental_pin` line in `sd:/riftwii/settings.txt` removes
  every lock, which is the way back if the PIN is forgotten. A game started
  by another loader (headless mode, `launch.txt` or a WiiFlow plugin file)
  skips parental controls, since anyone who can do that can also edit the SD
  card.
- **Reset all settings** (Settings > Help > Reset all settings) restores
  the defaults and
  restarts RiftWii. It keeps games' own choices, favorites, play history,
  mods, parental controls and any extra game folders you set.

### Disc slot light

The Wii's blue disc slot light blinks slowly while RiftWii loads or patches a
game, or copies a disc. It turns off when the work ends, including a cancelled
copy or a failed launch, and before the game starts. It is off by default
(on some Wiis it disturbed USB and SD-image launches); **Settings > Games >
Disc slot light** turns it on. It never blinks while a cIOS (such as d2x) is
the running IOS, so a USB launch that reloads into one stays dark. This uses the Wii's own light, so Dolphin does not show
it.

### HOME Menu

HOME on Home (or **Exit RiftWii** in Settings) opens the HOME Menu, as
on the Wii: **Homebrew Channel**, **Wii Menu**, **Priiloader** (its menu)
or **Power off**. Where Priiloader is not installed, the third button is
**Restart**: it restarts the console, which on a Wii U leaves the Wii side
for the Wii U Menu (or whatever starts at power-on). **Close**,
B or HOME goes back, so a HOME pressed by mistake costs nothing. Without
a pointer, the D-pad moves between the buttons, starting on Close. The
bar at the bottom shows each Wii Remote's batteries.

### WiiWare and Virtual Console games

The WiiWare and Virtual Console games installed on your Wii are on Home
with your other games, badged **WII**, each with its own icon and banner
in the Channels view. Those USB Loader GX keeps in an emulated NAND on
the SD card (its channel folder, `sd:/nands/01` unless you changed it)
are there too, badged **SD**. **Settings > Home > Games from > Wii channels**
shows only these.

A channel you delete on the Wii Menu leaves Home too, once RiftWii has
looked for games, unless the SD card or USB drive has a copy of it. With
**Look for games at start** off, it goes when you open it or use **Look
for games again**.

Homebrew channels (forwarders such as Nintendont's, and loaders) stay off
Home. For a channel GameTDB's title list does not name, RiftWii reads its
program to tell, and keeps the answer in `sd:/riftwii/channelchecks.txt`
so the next start does not read it again while the channel is the same.
**Settings > Drives > Look for games again** checks every unlisted
channel afresh.

A channel game has a page like any game: **Play**, **Cheats**,
**Options** (the picture, language and the other game settings),
**Favourite**, **About** and **Boot**. Boot chooses *Automatic*, *On the
Wii* or *SD, emulated NAND*, when those copies exist. *On the Wii* uses
the Wii Menu's way of starting it, without cheats or RiftWii's extras.
With Automatic, RiftWii starts it itself, on the same
launch screen as a disc, so the cheats, the settings, screenshots, the
crash recorder, the GameCube adapter, the Wii U Pro Controller and the
Wii Menu button's way back to RiftWii work as they do for discs. This
needs a d2x cIOS, as SD and USB games do; when it cannot start a game
from the Wii itself, the Wii starts it as the Wii Menu would, without
those extras. For a game in an emulated NAND, RiftWii also tries the Wii's
own launch if no attempt with extras could start it, keeping that NAND
active for the launch. The log says which way was used and why. A game
in an emulated NAND keeps its saves in that folder.

To play your own backed-up `.wad` files, put them in **`sd:/wiiware/`**
or **`usb:/wiiware/`**. RiftWii also reads numbered USB partitions
(`usb1:/wiiware/`, `usb2:/wiiware/`, and so on), on FAT32 or NTFS, and one
level of subfolders. WADs in your **Game folders** (Settings > Drives) are
found too, so they can sit beside your other games (`sd:/roms/wiiware`).
The games appear on Home with their own names,
banners and icons. An SD card is needed even when the WAD is on USB.

Press **Play**. The first start shows **Getting <game> ready, first time
only** while RiftWii checks and unpacks the game into the channel emulated
NAND on the SD card (`sd:/nands/01` unless configured otherwise). Later
starts reuse those files. Replacing the WAD with a changed version prepares
it again. This uses free space on the SD card as well as the space holding
the WAD; updating an existing copy temporarily needs room for both copies.
The console's own NAND is never written.

Removing a WAD removes its Home tile after the drives are read again.
Its save stays at `<emulated NAND>/title/00010001/<title ID>/data/`, and is
used again if the WAD is put back. An independently installed copy keeps
its own tile and save location; the same title is shown only once.
RiftWii first tries your Wii's hardware key, then asks IOS to read the
game's title key. It checks the banner before trusting either result.
If neither works, put your own Wii's BootMii `keys.bin` backup at
`sd:/keys.bin`. Keys stay in memory only, and the session log says which
source worked. Korean-key and vWii-key WADs are not supported by this key reader.
The regular d2x channel-launch requirements still apply.

The old way also works: put `.wad` files in `sd:/wad/` (or `sd:/wads/`)
and pick **Settings > Games > Manage emulated NAND > Install WAD files**. These copies stay on
Home independently of the WAD. This installs into the same emulated NAND.

**Downloadable content** (a game's songs or extras, such as Rock Band's
songs: a WAD whose title ID starts `00010005`) goes in the same
`sd:/wad/` folder and is installed by the same **Install WAD files**. It
does not go into an emulated NAND and gets no tile on Home. RiftWii
checks each content against the WAD's own hashes, decrypts it and writes
it to `sd:/private/wii/data/<code>/` on the SD card, unencrypted, in the
layout a pack's `<dlc>` uses (below): `<NNN>.bin` files, the WAD's
`title.tmd`, and a small `riftwii-dlc.txt` that marks the folder as a
whole install. The files are written to `<code>.riftwii-stage` first and
the folder only takes its own name once everything is in it, so a
failed or interrupted install never leaves a folder that looks complete;
an earlier install of the same title is kept until the new one is whole,
and one cut off by a power cut is put back in order the next time the
game starts or a WAD of that title is installed. Songs often come as
many WADs for one title: each one adds its contents to what is already
installed, and the title's `title.tmd` lists them all (where two WADs
differ on one content, the one with the newer title version wins).
RiftWii checks the card's free space first and uses the same keys as for
channels. A `<code>` folder RiftWii did not install there (the game's
own song backups, or a pack's files) is never written over: the install
stops and says so. A WAD must hold every content its TMD lists (the Wii
Menu's own SD backups don't, and can't be installed this way).
Downloadable-content WADs in a `wiiware` folder are skipped, with one
line in the log saying how many and to install them this way.

When you start the game from RiftWii, from the disc, a USB drive or the
SD card, its installed content is served to it automatically, as a pack's
`<dlc external="/">` would serve it, and `boot.log` names the folders it
used. No d2x NAND emulation is involved. The game's own titles are the
installed folders whose code matches the game's: its first letter in
either case and the same second and fourth letters (a game with more
content than one title holds asks for further titles that differ only
in the third). A picked pack's own `<dlc>` still works and wins: the
installed content is then not used for that launch, and `boot.log` says
so. With the Saves choice that has d2x keep the save on the SD card, the
card is d2x's while the game runs, so the game starts without the
installed content and `boot.log` says why. Installed content never stops
a game from starting: whatever would (a damaged folder, a game that
checks its own code, a picked code mod or replacement program) is
written to `boot.log` and the game starts without it.

In a netplay room no console serves its installed content, since the
players may have different songs. A pack's `<dlc>` is still served there.

For a game the Wii Menu moved to the SD card, RiftWii looks in
`sd:/private/wii/title/<code>/content.bin`. If it can read that copy,
it puts the game's data back on the Wii for the launch and removes its
temporary copy the next time RiftWii starts. This needs free space on
the Wii. If neither place has usable data, RiftWii says so.

**Settings > Games > Show non-game channels** also lists channels that
are not detected as games. It is off at first.

### GameCube games

RiftWii plays GameCube games itself, in Wii mode. Each game goes in a
folder of its own in `sd:/games` on the SD card, or `usb:/games` on a USB
drive, named as you like, for example
`sd:/games/Super Mario Sunshine [GMSE01]/game.iso`. An image can be an
`.iso`, a `.gcm` or a Dolphin `.rvz` (checked as RVZ games are, below).
A GameCube image left loose in `sd:/games`, or put in `sd:/wbfs`, is not
listed as a GameCube game.

For a two-disc game, keep both images in the same game folder. Their
names can differ: RiftWii reads the game ID and disc number inside each
image, lists the game once, and changes discs when the game asks.

Games on the SD card need no cIOS. A game on the USB drive runs under a
d2x cIOS (chosen as for USB Wii games), which reads the drive
while it plays. Its memory cards and the rest stay on the SD card, so a
USB game still needs the SD card in. Its packs can be on either drive, as
a Wii game's can; a game on the SD card with a pack on the USB drive
runs under d2x too. On an NTFS drive a pack's tiny files (under about
700 bytes, which NTFS keeps inside its file table) can't be read during
play: such a pack says so when you choose Play, and plays from the SD card or a
FAT32 drive. The drive needs 512-byte
sectors (FAT32 or NTFS, as for Wii games). A hard drive that sleeps when
idle is read once every 30 seconds while the game is quiet, so it does
not stop spinning and turn a later load into a disc error. GameCube games
on the USB drive are new and have not been tested on a Wii yet. `.ciso` images are not supported: turn them
back into an ISO or an RVZ with Dolphin's **Convert File...** first.

GameCube games are on Home with your other games, badged **GC**.
**Settings > Home > Games from > GameCube** shows only these; the other
choices, and Home's Show button (All games, Mods, Recently
played, Favourites), can hide them as they hide any game.

A GameCube game's page has its own options in place of a Wii game's
picture and online settings: **Memory card** (*Default*, which follows **Settings > Games > GameCube
memory card**, *This game's own*, *Shared*, *A named card* or, on an original Wii, *Real
card in slot A*, *Real card in slot B* or *Real card in slot B, as slot A*), **Picture lines** (*On (480p)*, *240p* for a CRT TV, as
Settings > Picture > Video mode describes, or *Off*; European GameCube games never get 480p or
240p), **Sharper
picture**, **Widescreen**, **Picture width**, **Volume boost** (all of a quiet game's sound
+3 or +6 dB louder), **Game language** and, for European
games, **Game speed** (60 Hz instead of 50). **Widescreen** *16:9* draws
the game's 3D world wider for a widescreen TV; its menus and text stay
4:3 and are stretched. Pick it only with the TV set to fill a 16:9
screen: a TV set to 4:3, zoom or pillarbox shows the picture squashed.
*Default* keeps the game's own picture unless **Settings > Picture > Aspect ratio**
is *16:9*. Super Mario Sunshine and its mods don't offer it yet. On a Wii U, *Default*
shows the game in 4:3 with bars at the sides, and *Game's own* stretches it across a 16:9 TV (with
the Wii side set to widescreen): pick that when you turn on a widescreen mode in the game's own options. GameCube games also follow
the Wii's own **Screen Position** (Wii Settings > Screen), as Wii games
do, when RiftWii finds where the game reads its position (the log says
so); otherwise the game keeps its own.

With **Picture lines** on *On (480p)*, games start in 480p without asking
"Display in progressive scan mode?". Many games, Paper Mario: The
Thousand-Year Door and Luigi's Mansion among them, would ask at every
start, so RiftWii tells them no component cable is plugged in and
switches their picture to 480p itself. With 480p off, games don't ask
either, even on a component cable.

**Memory cards** are files on the SD card, in `sd:/riftwii/gc/cards/`:
one for each game (`GMSE01.raw`), or with **Memory card** set to
*Shared* one for every game that shares it (`shared.raw`, and
`shared-jp.raw` for Japanese games). These files can be scattered across the
SD card and still work. Switching copies no saves: move
them on the game's **Saves** page. With **Settings > Games > Back up
GameCube saves** on (it is at first), the card is copied to
`sd:/riftwii/gc/backups/` before the game starts, when it has changed;
the newest five copies are kept, and **Restore an older save** on the
Saves page puts one back.

If RiftWii can't connect an SD memory card, the game starts and can't
load or save on that card. Your existing saves stay safe. When you return
to Home, RiftWii names the game and asks you to send a problem report from
**Settings > Help** (one game per start: if several games had this
happen, the others are named at later starts). The next time that game
starts with an SD card in slot A (its own, shared or named card, **Real
card in slot B**, or the SD card offered when a real card can't be read),
you can choose **Play anyway** or **Cancel**. The warning and the note on the game's **Saves** and
**Memory Card** pages clear once RiftWii connects the SD card again.

**Named cards** are extra cards with names you choose, for more than one
card per game (a card for each player, a card for trading) or one card
for a few games. Step **Memory card** on past *Shared*: a page lists your
named cards, and **New card** names a new one with the keyboard (letters,
digits, spaces, `-` and `'` only, no dots, up to 32). A new card is made the first time
a game uses it. Press A on the row again to switch to another named card,
or pick **Other kinds of card** to go back to the usual choices. They are
kept in `sd:/riftwii/gc/cards/named/` (`named-jp/` for Japanese games, whose
cards use another text encoding), are backed up to
`sd:/riftwii/gc/backups/named/` like any card, and their saves show on
the game's **Saves** page. Settings' **GameCube memory card** has no named
cards: they are chosen game by game.

On an original Wii with GameCube memory card slots, **Real card in slot A**
lets the game read and write that physical card directly. Its saves are not
on the SD card and RiftWii does not automatically back them up. If slot A
has no readable card, the card is damaged, or its Japanese/Western text
encoding differs from the game, RiftWii offers **Use this game's SD card**
or **Cancel**. Accepting uses *This game's own* for this launch; the saved
real-card choice stays.

**Real card in slot B, as slot A** is for a game that only looks in slot A:
the physical card in slot B becomes the game's slot A (its saves go to that
card, not the SD card), and slot B looks empty to the game. RiftWii passes
the game's card commands to slot B as they are; check it with a card whose
saves you have copied first.

**Real card in slot B** keeps the game's own card from the SD card in slot
A and lets the game use the physical card in slot B as well, as a
GameCube with two cards would (Animal Crossing's saves on the SD card's
card, a real card in slot B to trade items or keep other saves). RiftWii
only ever takes over slot A, so slot B is the real hardware; before the
game starts RiftWii reads that card's ID into the console's settings, as
it does for slot A, so a card formatted on another console is accepted.
If slot B has no readable card, the card is damaged, its text encoding
differs from the game's, or the console is a Wii U, RiftWii offers **Use
this game's SD card** or **Cancel**, as for slot A; the game then starts
with only its own card in slot A.

**Settings > Games > GameCube memory card** sets the card for every
GameCube game whose own **Memory card** is *Default*: *This game's own*
(at first), *Shared*, or on an original Wii *Real card in slot A* or *B*.
A game's own choice wins. Wii U has no memory card slots; the real
choice is unavailable there.

The GameCube **Saves** page offers the SD **Memory Card** tools and
**Copy from a memory card in the Wii**. Choose **Slot A** or **Slot B** (with
a card in only one slot it is used without asking), then **This game's saves** (the game's own SD image, even when it currently
uses a shared/real card; its named card when it uses one) or **Every save** (the shared SD image for the
physical card's encoding). RiftWii shows the matching count, how many will
fit, duplicates left alone and unusable saves, plus the destination, before
you confirm. It never overwrites a same-name save for the same game/maker.
A full image may receive only the saves that fit. Japanese and Western
cards are kept separate. Existing images are backed up first; **Restore
an older save** in that image's SD tools can undo an import. A missing SD
image is made during the copy. Keep the card inserted until copying ends;
removal or replacement before the final check cancels the operation.

**Save a copy of the whole card** reads all flash bytes into a Dolphin
`.raw` image in `sd:/riftwii/gc/backups/real/`, named by date/time. These
manual backups are kept until you remove them. This requires a formatted,
readable card; RiftWii does not repair an unreadable card. Both copy tools
read the card and never write to it. Mounting a card (in slot A or B) does
make the Wii note the card's ID in its own settings memory (SRAM), as a
GameCube does; that is the console's memory, not the card's, and RiftWii
logs a line when it changes. Reading a card is shown with a progress bar:
a 16 MB card takes a while. See ARCHITECTURE.md for the mount side effects.

In real-card mode the SD tools are dimmed, and the page explains where
the game's saves live; the copy tools remain available. On Wii U they
are dimmed with a note.

**Bring your Dolphin saves** (on a game's Memory Card page, once Dolphin's
`GC` folder is copied to `sd:/riftwii/gc/dolphin/`) copies every save in it
to that game's card. **Bring your Nintendont saves** does the same from
Nintendont's memory cards, for all games at once:

- With Nintendont's memory card emulation on, its cards are in `/saves` on
  the device it loads from, so RiftWii looks in `sd:/saves` and
  `usb:/saves`. It reads only the names Nintendont gives them: `<ID>.raw`
  (one card for a game, such as `GMSE.raw`), `ninmem.raw` and `ninmemj.raw`
  (the Multi cards: USA and PAL games, Japanese and Korean games) and the
  slot B names (`<ID>_B.raw`, `ninmemb.raw`, `ninmemjb.raw`). The Triforce
  arcade files in the same folder (`GP1.bin`, `AX.bin`, `*settings.bin`...)
  and anything else are ignored, and so is a file that is not between 0.5
  and 16 MB.
- When RiftWii finds Nintendont's cards it asks once, after Home has looked
  at the drives: **Bring your Nintendont saves?** with **Choose saves**,
  **Bring all** and **Not now**. Any answer, Not now too (and B or HOME),
  is kept in the settings (`nintendont_saves = asked`), so it is not asked
  again. **Settings > Games > Bring your Nintendont saves** opens the
  choose-saves screen whenever you want it.
- **Choose saves** lists every save found, one row each with a switch: the
  game's name, then the save's name, its blocks and the card file it is in
  (and whether that is on the SD card or the USB drive). Switch on the ones
  you want (**Tick all** does every save that can be brought; a damaged
  save is dimmed and cannot be) and press **Bring the ticked saves**.
- Each save goes to the card of its own game, by the game and maker code in
  the save itself, not by the name of Nintendont's file: a `ninmem.raw` with
  twenty games fills twenty RiftWii cards, and a `GMSE.raw` that also holds
  another maker's game does not mix them. A game set to a **Shared** memory
  card on its page gets its saves on `shared.raw` (or `shared-jp.raw` for a
  Japanese game) instead, and a game set to a named card gets them on that
  card. A game with no card yet gets a new one.
- RiftWii then says what happened, as Bring your Dolphin saves does: added,
  already there (and skipped), could not be used, and a full card. A save a
  card already has (same game, maker and name) is never overwritten, and
  when a card is full the saves that fit go in.
- **Nintendont's files are never changed or deleted**: they are only read,
  so you can keep using Nintendont. Each RiftWii card is backed up before it
  is written, so **Restore an older save** can undo the import.

**Leaving a game:** hold for two seconds

- HOME on a Wii Remote with a Nunchuk, a Classic Controller or a Wii U
  Pro Controller;
- HOME and − together on a Wii Remote alone (its HOME is the game's Y);
- L, R, Z and Start together on a GameCube controller.

RiftWii waits for a save in progress before it goes back to the menu.
If a game's own button combos (or a pad held in a bag) keep leaving it
by accident, set **Settings > Games > Leaving a game** to *HOME only*:
L, R, Z and Start then leave nothing, in GameCube games and in Wii
games played with a GameCube controller, and HOME (HOME and − on a Wii Remote
alone, HOME on a Classic Controller or a Wii U Pro Controller) still
leaves. A USB pad's Guide button presses L, R, Z and Start, so it
leaves nothing either. Without a Wii Remote or a Wii U Pro Controller,
only the console's **Reset** button then gets back.
The console's **Reset** button restarts the game, as on a GameCube, in
the games where that is known to work (Super Mario Sunshine, USA, and
Super Mario Eclipse); in the others it goes back to RiftWii, as holding
HOME does.

**Controllers:** GameCube controllers in the Wii's own ports, and Wii
Remotes (sideways, with a Nunchuk or with a Classic Controller) and Wii
U Pro Controllers, which play as GameCube controllers: see [Wii Remote
controls in GameCube games](#wii-remote-controls-in-gamecube-games) for
the buttons and how to change them. A remote takes the port its light
shows, or the next free one when a GameCube controller is plugged into
that port. Controllers in the [GameCube controller adapter for
Wii U](#gamecube-controller-adapter-for-wii-u) play too, on the same
rule: each takes its adapter port's number, or the next free one, before
the Wii Remotes take what is left. On a Wii U, a Wii Mini and a Family
Edition Wii, which have no GameCube ports, the adapter is the only way
to play with GameCube controllers.

**Mods:** Riivolution packs for a GameCube game go in
`sd:/riivolution/` as for Wii games, and are picked on the game's page.
RiftWii serves their files to the game without changing the image.
A pack's memory patches (`<memory>`: plain, with an `original`, from a
`valuefile`, `search` and `ocarina`) are written into the game just
before it starts, after RiftWii's own changes, as Dolphin does. One
whose `original` differs is skipped and logged; one that would write
over RiftWii's own part of memory stops the start, with the reason.
A game that switches to another program on its disc (a compilation
starting one of its games) keeps its packs and their choices: that
program gets the same files and memory patches. `<shift>` patches
work as for Wii games. Packs with savegame patches don't start, and
say so: a GameCube game saves to its memory card, not to the Wii's
save folders. A modded image bigger than a real disc (1.36 GB) plays
too, as an ISO or an RVZ, as long as its disc is smaller than 4 GB, the
most a GameCube game can address; packs on such an image need room for
their files after it, below that limit. A mod shipped as a patch (`.xdelta` or `.vcdiff`) goes in
`sd:/riftwii/patches/`: it is listed as the game it makes when its
original is in `sd:/games` or `usb:/games`, and the first start makes that game as
`sd:/games/<its ID>/game.iso` (the card needs room for it), an ordinary
game from then on. RiftWii cannot read a patch whose contents are
compressed, which is how xdelta3 makes them unless it is told not to: such
a patch is not listed, and `sd:/riftwii/session.log` says why. A patch made
with `xdelta3 -S none -e -s original.iso modded.iso mod.xdelta` works.

**LAN play (Broadband Adapter):** Games that support the GameCube
Broadband Adapter LAN mode (such as *Mario Kart: Double Dash!!*, *Kirby
Air Ride*, and *1080° Avalanche*) can play together over Wi-Fi or a USB
Ethernet adapter. Open the game's **Options** page and set **LAN play**:

- **This network:** Finds and plays with other Wiis on the same home
  network (no router setup needed).
- **Host over the internet:** Lets this Wii act as the host so friends
  outside your home can connect. Before playing, open your router's
  settings and forward **UDP port 53780** to the Wii IP address shown
  before the game starts, then give friends your public IP address (look
  it up by searching "what is my IP" on a phone or computer). Up to 7
  friends can join. **Room** under it is Unlisted (only friends with the
  room code) or Public: a public room is listed for everyone, and whoever
  joins can see your internet address.
- **Join over the internet:** Pick **Type a code or address** and enter
  the host's room code, or their public IP address or host name (with an
  optional `:port` if different from `53780`). Or pick one of the public
  rooms listed under it, each with its players, for example 2 of 4; only
  rooms for your game and disc revision with a free place are shown.
  **Refresh** asks for the list again. The two consoles connect directly,
  so joining a public room also lets its host, who may be a stranger, see
  your internet address. The list needs **Settings > Online >
  Downloads** turned on; typing a code works without it. RiftWii remembers
  the last code or address per game.

RiftWii gives each Wii its own local LAN address automatically so
connecting finishes in a couple of seconds, and reconnects in the
background if Wi-Fi drops briefly during a race.

### RVZ games

Dolphin's compressed `.rvz` images play straight from `games` on the SD
card or the USB drive, without turning them back into an ISO, and packs
work on them as on any game. RiftWii checks each RVZ when you pick it:

- Zstandard (any level) or no compression, with chunks of 32 to 128 KiB,
  plays. Most RVZs are made this way.
- Chunks of 256 or 512 KiB play after a warning (choose Play again).
- Larger chunks, bzip2, LZMA and LZMA2 and WIA files are refused, with
  the reason. So is a GameCube RVZ among the Wii games: it goes in a
  folder of its own ([GameCube games](#gamecube-games), below).

The SD card must be in the Wii even for an RVZ on the USB drive: RiftWii
keeps a small launch file for each Wii RVZ in `sd:/riftwii/rvz/`.
An RVZ on the
drive is read through d2x (the drive needs 512-byte sectors). An RVZ
copied in more than 1024 pieces has to be copied again. More in
[RVZ.md](RVZ.md).

### Burned discs (experimental)

A Wii game burned to a DVD-R or DVD+R (the `.iso` as it is) plays from
the disc drive on older Wiis only: later Wii drives read nothing but
Nintendo's own discs, and no software changes that. To see whether
yours can, play a movie DVD in WiiMC.

The Wii's own IOS refuses a burned disc, so when the Disc tile cannot
read one, RiftWii offers to restart its menu under your d2x cIOS for
that session. d2x reads the burn as a plain DVD, and the game then
starts as from any disc, mods included. With the menu IOS set to a d2x
slot in **Settings > Menu > Menu IOS**, burned discs work straight away.

**Burned discs are at your own risk.** A burned disc reflects less light
than a pressed one, so the drive works harder and retries more, and a
drive that plays many of them can wear out sooner. RiftWii says so
before each launch of one. Use good discs (Verbatim DVD-R), burn slowly
(4x or less) and re-burn a disc that loads slowly. Games on a USB drive
or the SD card, and a USB DVD drive (below), do not use the Wii's drive
at all.

### Copying a disc to the USB drive or SD card

**Settings > Drives > Copy a game disc** copies the Wii disc in the drive
to a `.wbfs` file, so the game then plays from Home without the disc. It
goes to `wbfs/<name> [<ID>]/<ID>.wbfs` on a FAT32 USB drive or the SD
card (you pick when both are there). A copy bigger than 4 GB is saved in
pieces (`.wbfs`, `.wbf1`, ...), as FAT32 needs; keep them together.

When the copy is done it is on Home, unless something there leaves it
out; the message at the end then says which, and what to change:

- Home's **Show** is on **Mods** (where Home starts), and the game
  has none: choose **Show > All games**.
- **Settings > Home > Games from** names another place (the other
  drive, Wii channels or GameCube): set it to All games.
- The copy is on the SD card and **Settings > Drives > Games on the SD
  card** is Don't look: set it to Look for them.
- Parental controls are set to hide games, and the game's age rating is
  above the highest age allowed.

When none of these leave it out, a search or a genre you picked on Home
before is cleared, so the new copy shows.

The copy keeps every partition of the disc: the game, the system update
and any channel the disc installs, so it works like the disc in every
loader. Only the parts of the disc that are used are copied, which makes
most copies much smaller than the disc. A part RiftWii cannot look
inside (a Korean disc, for one) is copied whole rather than left out.

Reading a whole disc needs a d2x cIOS: the Wii's own IOS reads only the
start of a disc. When the menu is not already running under d2x,
RiftWii offers to restart it under one for that session; pick Copy a
game disc again afterwards. A d2x on base 58 is used first when you have
one, since the menu can then also write to the USB drive; with other
bases only the SD card may be offered. A copy takes a few minutes per
gigabyte and can be stopped at any time; nothing is kept from a stopped
copy. NTFS drives cannot be written to: with one plugged in, only the
SD card is offered, and RiftWii says why.

A d2x cIOS that is set as Settings > Menu > Menu IOS is used as it is;
when that setting names a cIOS that is not d2x, choose IOS 58 or a d2x
there first. A Menu IOS chosen since RiftWii started takes effect only
after it starts again. Copying needs a real Wii: Dolphin cannot read a whole disc.

### USB DVD drives (experimental)

On a Wii whose own drive cannot read burned discs, a USB DVD drive can:
burn the game's `.iso` as it is to a DVD-R or DVD+R, put it in the drive
and plug the drive in instead of a USB hard drive (d2x uses one USB
device at a time). RiftWii lists the disc among the USB games and d2x
plays it straight from the drive, mods included. Pressed Nintendo discs
do not work: computer DVD drives cannot read them.

Most USB DVD drives need more power than one Wii USB port gives: use a
drive with a Y-cable in both ports (the data plug in port 0, the one on
the edge of the Wii) or one with its own power supply. Expect disc-like
loading, a little slower on seeks. d2x reads the drive every 10 seconds
while it is idle, so it does not go to sleep mid-game.

### Network packs (RiiFS)

Packs can come from a PC running a RiiFS server, as with Riivolution.
Put an XML in `sd:/riivolution` with
`<network protocol="riifs" address="192.168.1.20" port="1137"/>`, or
turn on **Settings > Drives > Find network packs (RiiFS)** to look for
servers on your
network. A server's packs show with `@ address` after their name.
RiftWii copies what a launch needs into `sd:/riftwii/riifs/` first (only
files whose size changed), then boots from the card. Saves stay on the
card. More in [RIIFS.md](RIIFS.md).

### Online play

Nintendo's Wi-Fi Connection closed in 2014; **Online server** points a
game at a replacement:

- *Wiimmfi* (https://wiimmfi.de). Mario Kart Wii gets Wiimmfi's own
  patch, as USB Loader GX applies it.
- *WiiLink WFC* (https://wfc.wiilink.ca), for the games in WiiLink's
  list: the game downloads WiiLink's patch when it connects, as WiiLink's
  own launcher does it. Online communications credit to WiiLink WFC.
- *AltWFC* (zwei.moe).
- *Custom*: the server in `wfc_domain = <domain>` in
  `sd:/riftwii/settings.txt` (4 to 16 characters, as it replaces
  "nintendowifi.net").
- *RiftWii*: RiftWii's own server (wfc.riftwii.com). Mario Kart Wii
  keeps its secure connection and trusts RiftWii's certificate instead
  of Nintendo's (if that can't be set up for a copy of the game, it
  connects without encryption instead, as other games do, and
  `boot.log` says why); other games are pointed at it as for a custom
  server. A Mario Kart Wii license that has been online on another
  server (Wiimmfi, Nintendo's) would stop with error 60000 here; when
  RiftWii can find the game's code for it, the license signs up again
  the first time it goes online on RiftWii's server instead, and gets a
  new friend code on this server, which friends have to add. If an old
  license still gets error 60000, `boot.log` says why that fix could
  not go in for this copy of the game.
- *NoSSL*: only makes the game's https addresses plain http and leaves
  its server names alone, as USB Loader GX's NoSSL does: for a game
  already patched for a server, or a network that redirects
  nintendowifi.net itself (DNS).

Nothing changes while packs are on: Mario Kart Wii distributions bring
their own online setup. On AltWFC, NoSSL, a custom server or RiftWii, Mario Kart Wii
also gets the fix for its remote code execution hole (Wiimmfi's and
WiiLink's patches fix it themselves).

### RiiTag

[RiiTag](https://riitag.t0g3pii.de) shows the game you are playing on
your tag (USB Loader GX calls it Wiinnertag). Make an account there and
copy your key, then either:

- put `riitag_key = <your key>` in `sd:/riftwii/settings.txt`, or
- use a `Wiinnertag.xml` you already have for USB Loader GX: RiftWii reads
  `apps/usbloader_gx/Wiinnertag.xml` as it is, on the SD card or the USB
  drive, and also `riftwii/Wiinnertag.xml` on either (same format, one
  `<Tag URL="..." Key="..."/>` per server, `{ID6}` and `{KEY}` in the
  URL).

When you choose Play, RiftWii tells each server the game's ID, while the
Wii is still online (with Settings > Online > Downloads on). `session.log` says
`RiiTag: ... updated`, or what the server answered. The key never goes in
the logs or problem reports.

To see your tag on the TV, put your Discord ID in the same file:

```
riitag_id = 123456789012345678
```

(in Discord: Settings > Advanced > Developer Mode, then right-click
yourself and Copy User ID). **Settings > Online > My RiiTag** then
downloads `https://riitag.t0g3pii.de/<id>/tag.max.png` and shows it; A
downloads it again. It needs the Wii online and **Settings > Online >
Downloads** on. Like the key, the ID is hidden in problem reports.

### Mario Kart Wii distributions

Pulsar packs (Retro Rewind and others) save their settings, ghosts and
leaderboards to the SD card, as they do under Riivolution. CT-CODE
packs that replace the game's `main.dol` (CTGP Revolution 1.02) work
too.

If a pack can't use its files on the SD card, RiftWii says why before
starting the game. You can cancel or play anyway, and the files already
on the card stay safe.

CTGP Revolution 1.03 can start from RiftWii **offline only**: online
play, LAN play and ghost uploads are off, and nothing in RiftWii turns
them on. Ghosts are saved with a key RiftWii made that can't sign
them, so CTGP's server will not take them. Whether ghosts save and
replay on the console with that key has not been checked yet. Start CTGP from the
Homebrew Channel when you want to play online.

RiftWii loads Mario Kart Wii itself and puts CTGP's code into it (it
doesn't start the CTGP-R Channel). You need no extra files for it: just
install CTGP Revolution on the card as usual (`sd:/ctgpr/`), and RiftWii
reads everything it needs from your own copy at launch. The part of
RiftWii that does this is an add-on that comes with every RiftWii
(`sd:/apps/riftwii/plugins/ctgpr.<version>.rwp`); if it is missing or from
another RiftWii, starting CTGP says so, and updating RiftWii again puts it
back. The game page says "offline only" while CTGP's pack is on. Your cup
layout setting (default, alphabetical or your own) is read from your CTGP
install, so a CTGP track update works without a RiftWii update. An update
to CTGP's core code is different: RiftWii only starts the core it was
tested with, and after such an update it says so when you start CTGP and
doesn't start it. The Mario Kart Channel and Rankings buttons in CTGP's
menu are meant to bring you back to RiftWii, but that is not confirmed:
on a real Wii the channel button is known to end on a black screen. Leave
CTGP with the Wii's power button or Reset.

Without CTGP Revolution installed, RiftWii starts the CTGP-R Channel the
way the Homebrew Channel does, which stops on a black screen from a disc
and a green one from USB; the game page says so.

### Code builds (Project+, REX and other Gecko code mods)

Some mods are not Riivolution packs at all. Project+ and builds made
from it (REX, for Super Smash Bros. Brawl) are a big Gecko code file
that loads the mod's files from the SD card while the game runs. They
usually come with their own launcher or a USB loader set up for them.
You don't need either: RiftWii runs the codes itself, and the game can
be on a disc or a USB drive.

1. Copy the build's folder to the top of the SD card, as the build's
   instructions say (`sd:/Project+`, `sd:/rex_`, with the `pf` folder
   inside).
2. Keep the build's `gameconfig.txt` (Project+ and Legacy XP call it
   `gc.txt`) inside the build's folder, or copy it to the top of the SD
   card. It says where the codes go in memory, and RiftWii needs it for
   any build bigger than a handful of codes.
3. Open the game's page, then **Mods**. The build shows up as
   **Project+ (codes)** (or whatever its folder is called). Turn it on
   and choose Play.

RiftWii finds a build by its code file, named after the game
(`RSBE01.GCT` for Brawl, any case), in a folder at the top of the card
or in that folder's `codes` folder. Plain code files work too: put
`<game ID>.gct` in `sd:/codes` and it shows up as **sd:/codes**.

If a build doesn't show up (its code file has another name, or sits
deeper), pick it yourself: **Add a code build...** at the bottom of the
Mods page lets you open the build's folder on the SD card and pick its
`.gct` file. It's turned on and remembered for that game.
**Remove from the list** under it takes it off again (the files stay on
the card).

You can skip the build's `apps` folder (the launchers). Cheats you pick
for the game run alongside the build.

A few things to know:

- Play the game from the disc or a USB drive. The build reads the SD
  card while the game runs, so RiftWii won't start it with the game on
  the SD card. The build's folder has to be on the SD card too: one on
  the USB drive is found and refused, with a note saying to move it.
- If Play says the codes don't fit, `gameconfig.txt` (or `gc.txt`) is
  missing or is not the build's own. Copy the one that came with the
  build.
- On a Wii U, a code that writes to memory card slot B is switched off:
  a Wii U has no memory card slots, and such a code (a log for a USB
  Gecko, as REX has) would wait for an answer forever, leaving the game on
  a black screen. On a Wii it stays on.
- Code builds are **experimental**. Tested in Dolphin with Project+ 3.2,
  REX and PMEX Remix, and on a Wii with PMEX Remix from a USB drive (it
  reached a match). Older builds that go in `sd:/codes` with
  `gameconfig.txt` at the top of the card (Project M, Brawl Minus,
  Legacy XP's setup for USB loaders) use the same files.
- Each code mod has two rows under it on the Mods page, kept for that
  mod (in `sd:/riftwii/codemods.txt`) on the game's page and on every
  Home tile it is on:
  - **Extras**: **On** starts it with RiftWii's extras: Return to
    RiftWii from the HOME Menu, Reset, the game page's video and other
    settings, the 480p fix and online play. Project+ runs this way.
    **Off** starts it as the mod's own loader would: its codes,
    `gameconfig.txt` and the USB controllers, nothing else (HOME > Wii
    Menu goes to the Wii Menu). Try Off when a mod stays on a black
    screen. **Ask every launch** (where a new mod starts) asks at every
    Play, With extras or Without extras, and remembers nothing.
    With two code mods on that are set differently, RiftWii asks too.
  - **Crash logs**: **On** saves a crash report to the SD card when the
    game crashes, with extras or without. It takes about 4 KB of the
    game's memory, which some mods don't have, so it is **Off** until
    you switch it on.
- A code mod takes only the USB controllers plugged in when it starts:
  plug the GameCube adapter and any other controllers in before Play. A
  controller plugged in later works from the next start. This keeps the
  most memory for the mod (Project M with a DualSense or an Xbox 360
  controller fits only this way); other games keep room for one plugged
  in mid-game. With nothing plugged in, no USB controller code goes into
  the game at all.
- If a mod freezes or stays black: switch its crash logs off, then try
  with fewer USB controllers plugged in, then set Extras to Off.
- A launch without the menu (autorun, another loader) starts with the
  extras, or without them with `code_build_extras = off` in
  `sd:/riftwii/settings.txt`; `code_build_crash_logs = on` switches its
  crash logs on. A start from the menu always goes by the Mods page.
- Either way, a code build runs under IOS58 (the Homebrew Channel's) or
  the cIOS RiftWii's menu runs on, and the game is told it has its own
  IOS, as the launcher Project+ and its mods ship with (MinimaLauncher)
  does. Brawl's own IOS36 is what the disc asks for.
- PMEX Remix is very heavy for a real Wii: it can lag (on the character
  select screen, for one) and its own start screen recommends Dolphin.
  That is the build, not RiftWii.
- `boot.log` lists the codes, where they went and what `gameconfig.txt`
  changed, if something goes wrong.

#### Pictures for your mods

Point at a mod on the **Mods** page and its picture shows below the list.
To give a mod a picture, put a PNG next to it, named after it:

| The mod | Its picture |
| --- | --- |
| `riivolution/Newer.xml` | `riivolution/Newer.png` |
| `riftwii/pm.raw` (or `pm.raw.001`...) | `riftwii/pm.png` |
| A code build in `Project+` | `Project+/cover.png` |

Any size works (up to 1024 pixels a side and 2 MB); it is shrunk to fit.
Box art from GameTDB or anywhere else is fine. A mod without a picture
shows none.

#### Code builds on a virtual SD card (.raw images)

A build can also live inside a card image instead of on the SD card
itself: one file, like `sd.raw`, holding a whole FAT32 SD card with the
build's folder inside, like the `sd.raw` Dolphin and Project+'s netplay
builds use. The game then gets the image as its SD card. This helps when
the build can't read your real card (an SDXC card, a card formatted
with big clusters), or when you'd rather keep the build on the USB drive.

1. Put the image in the `riftwii` folder on the SD card or the USB drive.
   Any name ending in `.raw` works, so you can keep several builds side
   by side: `riftwii/pm.raw`, `riftwii/rex.raw`, `riftwii/sd.raw`. (When
   both drives have one with the same name, the SD card's is used.) An
   image from Dolphin works as it is: its build folder (`Project+`,
   `rex_`) goes at the top of the image, as on a real card.
2. Open the game's page, then **Mods**. Each build inside shows up with
   its image's name, like **Project+ (in pm.raw)**. Turn one on and press
   Start. The game gets one SD card, so turning on a build in one image
   turns off the builds in the others (and the ones on the SD card).

RiftWii remembers which builds are in each image on the SD card
(`riftwii/vsdbuilds.txt`), so it only opens an image again at start-up
once the image's file has changed: its size or the time it was last
written. Copying a new image over the old one counts as a change unless
the copy keeps both the same. If you change what's inside an image some
other way and a build doesn't show up, use **Settings > Drives > Look
for games again**, which opens every image.

RiftWii can make the image for you, from a build already on the SD card,
with no PC: on the game's **Mods** page, pick **Make an SD image...**
under the build. It copies the build's folder, the other folders its
codes load files from (like `projectm` for a build in `sd:/codes`),
`gameconfig.txt` or `gc.txt` from the top of the card, and the game's
folder in `private/wii/app` (custom stages) into `riftwii/<build>.raw`,
then turns the build in the image on. An image over 4 GB is saved in
parts of 4000 MB (`.raw.001`, `.raw.002`...). A few things about it:

- The SD card needs room for a second copy of the build plus some free
  space for the game (5% of the build, between 128 and 512 MB). The
  popup says how much before it starts.
- It takes a while: about a minute for every 150-200 MB on a typical
  card. **Stop** gives up and deletes what was written.
- An SD card bigger than 32 GB (SDXC) needs the image: Brawl only reads
  cards up to 32 GB (SDHC), so a build straight on an SDXC card never
  loads, and RiftWii says so when you choose Play. The image is a small
  card inside a file, which Brawl reads fine from the big one.
- Once the image works, you can delete the build's own folders from the
  SD card if you want the room back (keep `riftwii`).
- New and experimental: tested in Dolphin with Project M 3.6 (a 1 GB
  image that then started the game), not yet on a real Wii.

A few things to know:

- An image on the SD card works with a game on the SD card, USB or disc.
  An image on the USB drive needs the game on USB too: d2x must have that
  drive open while you play. Play says so otherwise.
- The image should be in one piece or a few: copy it to a freshly
  formatted drive if Play says it is in too many pieces.
- FAT32 drives hold files up to 4 GB. A bigger image (REX's is about
  12 GB) can be split: in 7-Zip, right-click the image, **7-Zip > Split
  file...**, and pick a size of `4000M`. That makes `rex.raw.001`,
  `rex.raw.002` and so on; put them all in `riftwii`, and RiftWii reads
  them as one image, listed as `rex.raw`. Keep the parts together on one
  drive and don't rename them.
- What the game writes (replays, custom stages, settings) goes into the
  image.
- Builds inside an image can't be turned on together with builds on the
  SD card or in another image, or with Riivolution packs, yet.
- Tested in Dolphin with Project+ 3.2 (3 GB image) and Project M 3.6
  (1 GB image) on the SD card. Players run Project M and REX this way
  on real Wiis, with the game and the image on the same drive.

### GameCube controller adapter for Wii U

The Nintendo adapter (WUP-028) or a copy that works like it (a Mayflash
with its switch on Wii U). Plug the adapter's black USB plug into the Wii
before you start the game (the grey one only adds power for rumble). In
games that support the GameCube controller (Mario Kart Wii, Super Smash
Bros. Brawl and others), its controllers fill the ports that have no
controller plugged in, rumble included. Its controllers work the RiftWii
menu too, like a GameCube controller in the Wii's own ports.
**Test USB controllers** shows what each port reports before you
start a game. On that page, Left and Right on a Wii Remote, Classic
Controller or Wii U GamePad light the two buttons and A presses one; a
GameCube or USB controller's don't, as you are trying those out.

**Check each cIOS** on that page restarts RiftWii and asks IOS 58 and
every installed d2x cIOS whether it sees the adapter where it is plugged
in (on a Wii U it asks whether that is a front or a back port). Home
shows the answer and `sd:/riftwii/usbcheck.txt` has the details, which
a problem report carries. Games from the SD card or a USB drive run on
a d2x cIOS, so this shows whether the adapter can work in them.

**Settings > Controllers > GameCube adapter** is **Automatic** at first:
the adapter
is used when it is plugged in as the game starts, and the game is left
alone when it is not. **On** always sets it up, so it can be plugged in
during the game; **Off** never does. `boot.log` says what was found.

It needs a menu IOS with USB HID: IOS 58 (the default) or a d2x cIOS;
the game then keeps that IOS. On a Wii U it needs IOS 58 or a d2x cIOS
on base 58 (usually 251), which RiftWii picks for games on the SD card or
a USB drive while the adapter is plugged in. With Automatic, it also stays
off when d2x reads the SD card through a base older than 57. On a Wii it stays off for
games read from the USB drive (and RVZ games or packs read from it),
where it broke the game's disc reads. **On** tries it there anyway (an
experiment: if the game then fails to read its disc, go back to
**Automatic**). Wii RVZ games can use the adapter too; the blanket block
from [issue #4](https://github.com/KakarottoCake/Riftwii/issues/4) has been
lifted. The USB-drive restrictions above still apply in **Automatic**.
Wii RVZ games with the adapter still need testing from both SD and USB.
If the adapter does not fit beside the RVZ reader, the game starts without
the adapter, as any other game would, and the log says why; only an RVZ
reader that cannot be installed stops the launch. Games without GameCube controller support
ignore it, and so do mods that bring their own controller code (mkwcat's
NSMBW project) or read the controller hardware directly (Gecko codes
that add GameCube controls to NSMBW).

GameCube games follow the same setting. Games and packs on the SD card
keep the menu's IOS (usually IOS 58), so their reads do not go through d2x.
A GameCube game or pack on USB switches to d2x; see the USB requirements
above.
RVZ GameCube games get the adapter too. **Settings > Controllers > GameCube rumble**
also reaches the adapter's controllers.

> **Warning for Wii U owners: On can freeze the console.** With **On**,
> a game from the SD card or a USB drive sometimes freezes at 97% while
> it starts: the d2x cIOS never answers RiftWii's request for the
> adapter, and the whole cIOS stops with it. The same launch can work
> one time and freeze the next, and RiftWii cannot tell beforehand. Hold
> the power button to turn the console off when it happens. RiftWii asks
> twice before it turns **On** on a Wii U. Leave it on **Automatic**
> unless you are testing the adapter, and send a problem report when it
> freezes.

### USB gamepads as GameCube controllers

Turn on **Settings > Controllers > USB input devices** (on by default).
A USB pad can control the menu, GameCube games, and Wii games that support
GameCube controllers. Open **Settings > Controllers > Test USB controllers**
to see its buttons and sticks. The separate GameCube
adapter setting still controls the WUP-028 adapter.

Many pads work with nothing on the SD card: RiftWii carries the layouts
from Nintendont's controller collection (about 40 pads, among them the
DualShock 3, both DualShock 4 models, the DualSense and DualSense Edge,
Logitech's F310 and RumblePad 2, the Nvidia Shield controller and several
8BitDo, Mayflash and arcade sticks). For any other pad, or to change a
layout, use a Nintendont `controller.ini` for your device. RiftWii looks
in this order, where `VID_PID` is the pad's four-digit hexadecimal vendor
and product IDs, for example `1234_5678`:

1. `sd:/riftwii/controllers/VID_PID.ini`
2. `sd:/controllers/VID_PID.ini`
3. `sd:/controller.ini`, when its VID and PID match the pad.
4. RiftWii's own layout for the pad, if it has one.

Where **Controllers act as** has a USB pad play as a Classic Controller
(on Default too, where it reads "Default (USB: Classic)"; see
[CONTROLLER_OVERRIDE.md](CONTROLLER_OVERRIDE.md)), its buttons go by name and place, as on a Wii U Pro Controller: the top
shoulder buttons are L and R, the lower ones ZL and ZR, Select, Share,
Create or Back is −, and the home or PS button is HOME (as a Wii Remote,
a pad's − and HOME are the Wii Remote's). RiftWii's own layouts for the
DualShock 3, both DualShock 4 models, the DualSense and DualSense Edge
know these buttons, as do the Xbox 360 and Switch Pro Controllers below.
In a `controller.ini` of your own, add RiftWii's keys for them, each a
byte and a mask like the other buttons: `ClassicL`, `ClassicR`,
`ClassicZL`, `ClassicZR`, `Minus` and `Home`. Without all four shoulder
keys the pad keeps its GameCube L, R and Z as a Classic Controller (Z is
ZR). Without `Minus`, its `Power` button is − when that is one button; a
`Power` of several buttons together gives no −.

To bring an existing file over, open **Settings > Controllers > Check USB
controllers > Import from Nintendont**. Choose a file from the list and
press A. RiftWii checks `controller.ini` in the root and `nintendont` folder
on both SD and USB, plus `controllers/VID_PID.ini` on both drives. USB files
can be on FAT32 or NTFS. The original files stay where they are.

Each selected file is checked before being copied to
`sd:/riftwii/controllers/VID_PID.ini`, using the device IDs inside it.
A per-device filename must match those IDs. Existing RiftWii files ask
**Yes/No** before being replaced; **No** keeps them. Unreadable, oversized
or unsupported files are skipped with a reason (the session log has parser
details). Restart RiftWii after importing, and leave **USB input devices**
on to use the pad. Importing does not change the live controller layout.

The import list holds at most 64 files and checks at most 512 entries in
each controller folder. If it reports that limit, put the layouts you want
in a smaller folder and open the import page again. An interrupted save
may leave a `.import-new` or `.import-old` file beside the layout; RiftWii
keeps these copies rather than overwriting them. Use a computer to keep or
restore the old layout and remove those extra files before trying again.

The session log names the file or built-in layout used, the device, its
assigned port and an unplug. With no usable layout it names the IDs and the
path to use; RiftWii does not guess one. Restart RiftWii after editing a
file. A broken
file in a higher folder is reported and must be fixed or removed before
a lower folder is used. Native GameCube pads keep their ports, adapter
pads fill next, then USB pads, one per empty port.

Files are limited to 8 KiB, reports and rumble data to 128 bytes, and a
session to 16 different mappings and four USB pads. Connected devices are
loaded first. Remaining mapping slots are filled from the two controller
folders and the single file for pads plugged in during a game. If you keep
a large config collection, connect the pads you will use before launching.

Plug in at least one mapped pad before starting a game. Config files alone
do not install the USB controller driver or turn on its diagnostic log.
A pad plugged in after the game starts works only if the shared driver
was already installed for a real GameCube adapter or another connected
mapped pad. Otherwise, leave the game, plug in the pad, and start it again.
A game keeps room for the USB pads plugged in when it starts, one more for
each model the menu saw that is unplugged now, and one spare. That room is
shared: any model the game has a layout for fits while room and a free
GameCube port are left, so with one pad plugged in at the start, one more
pad of that model fits, and a pad past the room does nothing until the
next start. (A code mod keeps room only for the pads plugged in when it
starts.) The log's "room for N other USB pad(s)" line says how many. Plug
every pad in before starting for a game with more players.

The usual button masks, bit or hat D-pads, stick deadzones and radius,
digital or analog triggers, `Polltype=0/1`, `MultiIn=0/1`, and explicit
rumble data are supported. Multi-controller report formats (`MultiIn=2/3/4`)
and device-specific packed/signed stick encodings are not supported.
`Power` is accepted but does not turn off the console. Rumble stays off
unless the file supplies its commands. The same IOS and USB-drive limits
as the GameCube adapter apply; real USB pads need checking on a Wii.

### Wired Xbox 360 controllers

Wired Xbox 360 controllers work with no config file while **USB input
devices** is on: Microsoft's own and wired pads from other makers that
use the same protocol (PowerA, PDP, Mad Catz, Hori, Razer and others).
They play in the same places as the USB gamepads above and share their
four slots and ports. The light ring shows the GameCube port the pad
plays on, and the game's rumble reaches both motors.

| Xbox 360 | GameCube |
| --- | --- |
| A, B, X, Y | A, B, X, Y |
| LB or RB | Z |
| LT, RT | L, R (pressing all the way also clicks the button) |
| Left stick, right stick | Control stick, C-stick |
| D-pad, Start | D-pad, Start |
| Guide, or Back with Start | L+R+Z+Start, which held goes back to RiftWii where the way back is on |

As a Classic Controller (**Controllers act as**), LB and RB are L and R,
LT and RT are ZL and ZR, Back is − and Guide is HOME.

As with the other USB pads, plug the controller in before starting a
game. The session log names it ("an Xbox 360 maker's device, tried as a
wired Xbox 360 pad") and its port. A maker's device that is not a pad
(Logitech's USB microphone for Rock Band 3, 046d:0a03) is left to the
game: only a device with the pad's own interface counts. Wireless Xbox
360 controllers (through
the Wireless Gaming Receiver) and Xbox One or Series controllers are not
supported. These pads have been tested in Dolphin, but not yet on a real
Wii.

### Wired Switch Pro Controllers

A Nintendo Switch Pro Controller on a USB cable works with no config file
while **USB input devices** is on. It sends nothing until it gets a few
short start-up messages, which RiftWii sends when it is plugged in, and
RiftWii reads its sticks itself. It plays in the same places as the USB
gamepads above and shares their four slots and ports.

| Switch Pro | GameCube |
| --- | --- |
| A, B, X, Y | A, B, X, Y |
| R | Z |
| ZL, ZR | L, R (pressed all the way) |
| Left stick, right stick | Control stick, C-stick |
| D-pad, + | D-pad, Start |

As a GameCube controller, L, −, HOME and Capture do nothing. As a
Classic Controller (**Controllers act as**), every button is the one of
its name (L, R, ZL, ZR, −, + and HOME), and Capture still does nothing.
The sticks' resting point is taken
in the first moments after the controller is read, as for controllers in
the GameCube adapter, so leave the sticks alone while it starts; holding
X, Y and + for three seconds takes it again. There is no rumble, and the
player lights are not set. A file for it in the controllers folders is
not used.

As with the other USB pads, plug the controller in before starting a
game. The session log names it ("a Switch Pro Controller, read by
RiftWii's own support"), how its start-up went and its port. The Switch 2
Pro Controller is not supported: it needs setting up through a second
USB connection that RiftWii's USB pads can't reach. The wired Switch Pro
Controller has been checked with RiftWii's own tests only, not yet on a
real Wii.

### Wii U GamePad

By itself, a Wii U in Wii mode only shows the picture on the GamePad, and
its buttons do nothing. A separate plugin for the Wii U changes that. There
are two, and both need Aroma:

- [ProMote](https://github.com/yossariano/fakemote-wiiupro), version 0.6 or
  newer.
- [PadMote](https://github.com/JordyDLC/PadMote), made from ProMote. Its
  developer calls it experimental.

Install only one of them: they change the same parts of the system. With
either, the GamePad works in RiftWii's menu and in Wii games as a Classic
Controller or as a Wii Remote, and RiftWii needs no setting for it.

- Press a button on the GamePad to connect it. The plugin's own page lists
  its layouts and how to switch them.
- Leave **Settings > Menu > Menu IOS** and a game's cIOS as they are. An
  older ProMote or fakemote installed in a cIOS slot is used instead of the
  plugin when a game runs on that slot.
- In **GameCube games**, the GamePad plays as a Classic Controller with
  PadMote. ProMote 0.6 leaves the controllers there to RiftWii: the Wii U
  Pro Controller plays, the GamePad doesn't yet.
- If something goes wrong, send a problem report as usual. It includes the
  plugin's log (`wiiu/promote.log` or `wiiu/padmote.log`) when there is one
  on the SD card.

Without either plugin, the GamePad's buttons work only in RiftWii's menu, and only
when RiftWii runs as a Wii Virtual Console inject on the Wii U Menu. That
needs a specially patched inject, such as one built with TeconMoon's WiiVC
Injector. Starting a game from it ends its GamePad support. To play
wirelessly then, use a Wii Remote or a Wii U Pro Controller: in games, the
Pro Controller plays as a Classic Controller Pro.

### Wii Remote controls in GameCube games

In a GameCube game a Wii Remote plays as a GameCube controller. Without
files of your own the buttons are these:

| GameCube | Wii Remote alone (held sideways) | With a Nunchuk | Classic Controller |
| --- | --- | --- | --- |
| A, B | 2, 1 | A, B | a, b |
| X, Y | A, HOME | 1, 2 | x, y |
| Z | - | - | ZL or ZR |
| L, R | (none), B | C, Z | L, R |
| Start | + | + | + |
| Control stick | D-pad | Nunchuk stick | left stick |
| C-stick | (none) | D-pad | right stick |
| D-pad | D-pad | (none) | D-pad |

You can change them in text files on the SD card:

- `sd:/riftwii/gc/controls/default.txt` for every GameCube game;
- `sd:/riftwii/gc/controls/<game ID>.txt` for one game (its six-letter
  ID, `GLMP01.txt` for Luigi's Mansion), read after `default.txt`.

A file has a heading for each way of holding the controller, then one
line per button you want changed: the button, `=`, and what it presses.
Buttons you don't name keep what they had. `#` starts a comment.

```
# sd:/riftwii/gc/controls/GLMP01.txt
[remote]          # a Wii Remote alone, held sideways
B = L             # the trigger as L
- = R Z           # - presses R and Z together
shake = B         # shake the remote to press B

[nunchuk]         # a Wii Remote with a Nunchuk
C = Y
Up = Up           # the D-pad's up as the D-pad's up, not the C-stick
HOME = none

[classic]         # a Classic Controller (or Pro)
ZL = L
```

A Classic Controller laid out as in Super Mario 3D All-Stars, with ZR
opening the map in Super Mario Sunshine:

```
# sd:/riftwii/gc/controls/GMSE01.txt
[classic]
ZR = Y            # ZR opens the map (the GameCube's Y button)
ZL = Z            # ZL stays a plain Z press, as it is without a file
```

ZL and ZR are buttons that are either pressed or not, and both press Z
unless a file says otherwise. The Classic Controller's analog triggers
are L and R: the game reads how far you press them. They go with their
buttons: map `R` to something else (`R = Y`) and the trigger no longer
half-presses the GameCube's R either, so a game such as Super Mario
Sunshine doesn't spray when you press it.

- **Headings:** `[remote]`, `[nunchuk]`, `[classic]`.
- **Buttons** (left of `=`): `A`, `B`, `1`, `2`, `-` (or `Minus`), `+`
  (or `Plus`), `HOME`, `Up`, `Down`, `Left`, `Right`, `Shake`; with a
  Nunchuk also `C` and `Z`; on a Classic Controller `A`, `B`, `X`, `Y`,
  `L`, `R`, `ZL`, `ZR`, `-`, `+`, `HOME` and the D-pad (no `1`, `2` or
  `Shake`). The D-pad's directions are as you hold the controller: with
  the remote sideways, `Up` is the arrow that points up then.
- **What they press** (right of `=`, several separated by spaces):
  `A`, `B`, `X`, `Y`, `Z`, `L`, `R`, `Start`, the D-pad's `Up`, `Down`,
  `Left`, `Right`, the control stick pushed all the way (`StickUp`,
  `StickDown`, `StickLeft`, `StickRight`) and the C-stick
  (`CStickUp`, `CStickDown`, `CStickLeft`, `CStickRight`). `none`
  presses nothing. `Up = Up StickUp` presses both.
- **Shake** presses its button for a moment each time the Wii Remote is
  shaken, again and again while you keep shaking. It is off unless a file
  names it, as the remote then sends its motion all the time.
- The Nunchuk's stick and the Classic Controller's sticks always stay
  the GameCube's sticks. Its analog L and R stay the GameCube's while
  the `L` and `R` buttons do.
- A Wii U Pro Controller (synced to the Wii like a Wii Remote) plays with
  the `[classic]` controls: its buttons are a Classic Controller Pro's.
  Its L, R, ZL and ZR are plain buttons (digital), so they press the
  GameCube's L, R and Z all the way: a half-press, like Sunshine's light
  R spray while walking, isn't possible on a Pro Controller. HOME on its
  own leaves the game, as on a Classic Controller.
- Upper or lower case doesn't matter. A name RiftWii doesn't know, or a
  button the controller doesn't have, is skipped, and the log
  (`sd:/riftwii/boot.log`, lines starting `GameCube controls:`) says which
  line and why.
- Leaving the game doesn't change: hold HOME (HOME and - on a Wii Remote
  alone) for two seconds, whatever HOME presses in the game.

### For pack authors

RiftWii reads the whole documented Riivolution patch format
(<https://riivolution.github.io/wiki/Patch_Format/>): `<file>` (with
`offset`, `fileoffset`, `length`, `resize` and `create`), `<folder>`,
`<memory>` (plain, `search` and `ocarina`, `value` or `valuefile`),
`<savegame>`, `<shift>`, `<network>`, `<macro>` and `<param>`, and the
`{$__gameid}`, `{$__region}`, `{$__maker}`, `{$__ngid}` and param
placeholders. Unknown attributes and elements are tolerated and noted in
the log. Packs match a game by its `<id>` (game ID, revision and disc
number).

It reads an XML the way Riivolution does, so a pack that works there
works here:
- XMLs are read from `sd:/riivolution` and `sd:/apps/riivolution`, and
  from `usb:/riivolution` and `usb:/apps/riivolution` (listed with
  "@ USB"). A `root` without a leading `/` starts in the XML's folder,
  and no `root` means that folder.
- A pack on the USB drive reads its files from that drive while the
  game runs. This needs a d2x cIOS: an SD or USB game already runs
  under one; a disc launch switches to d2x automatically when needed. The
  drive may be FAT32 or NTFS, with 512-byte sectors (not 4K-sector
  drives). Files must not be compressed or sparse on NTFS; files small
  enough for NTFS to keep inside its file table are carried in memory.
  The pack's save folder and Riivolution's `file` device stay on the SD
  card, so a Pulsar pack (Retro Rewind and the like) on USB keeps its
  settings, ghosts and leaderboards on the SD card.
- Only `yes` and `true` (any case) mean yes; any other value means no.
- A hex value with an odd number of digits loses its last digit.
- A `{$name}` no param sets becomes empty. An option's params win over
  its choice's, and over a macro's; params inside a choice's
  `<patch id>` win over all of them, for that patch only.
- A memory patch with both `value` and `valuefile` uses the file, which
  may be up to 4 MiB. A
  `search` may write more or fewer bytes than its `original`. An
  uncached address (`0xC…`, `0xD…`) patches the same RAM as its `0x8…`,
  `0x9…` twin; an offset above 32 bits is dropped with a warning.
- An option that `<macro>`s copy is a template: the copies take its
  place in the list and it is not shown itself.
- Anything after the last `>` in the file is ignored.
- The choices are shared with Riivolution through its own file,
  `sd:/riivolution/config/<first 4 letters of the game ID>.xml`. A game
  RiftWii has never saved choices for starts from that file, and every
  change in RiftWii is written back to it, so both loaders turn on the
  same mods.

- `<shift source destination>` makes the destination disc file read the
  source's data (after the pack's other patches). Both must be disc
  files; otherwise the shift is skipped with a note.

The log notes each yes/no value, hex value and cut-off text read this way.
`<dlc external="...">` is the game's downloadable content: Rock Band
packs use it to make the game read its `00010005` title from that
folder's `private/wii/data/<code>` folder (`sZJE` is Rock Band 3's, and
`/` is the card's root) instead of from the console's NAND, where that
copy lives at `title/00010005/<code>/content`. The path is read like
every other external one and is required: an element without it stops
the pack from loading, so a game never starts without the content its
pack asked for. The title and the folder are the game's own.
Riivolution's patch-format wiki does not document the element, so
RiftWii's behaviour comes from testing. RiftWii reads the folder's
`private/wii/data/<code>` itself and answers the game from there while
it runs. Each `<NNN>.bin` file is the content the game opens by that
three-digit decimal index. A decrypted file named with its eight-digit
hexadecimal content ID, such as `000000e8.app`, works too, with any mix
of upper- and lowercase letters. These are the names used by WAD
unpackers; RiftWii does not read a WAD or decrypt its contents here
(Install WAD files does that for you, above).
If both names refer to the same content, the `.bin` wins and `boot.log`
says which file was chosen.
The folder must also hold the title's own `title.tmd`. If that name is
absent, exactly one other file ending in `.tmd` is accepted, ignoring
case. Several other `.tmd` files stop the launch: the error names them
and asks for the one to use to be named `title.tmd`.
The TMD's content records say each content's ID, type and size, which
are not made up from the numbers (Rock Band 3's content 223 has the ID
0xE8, and its first content's type is 0x0001). Only the records with a
matching `.bin` or `.app` file are served, so a pack can ship a title's whole TMD and just the
songs it adds: a full Rock Band 3 title lists 501 contents, and the
count the game reads is the number of contents the folder holds (every
listed content there, index 0 included, which is not a song). The game
also reads the title's own TMD whole: the chosen `.tmd` file is served
with its signature and all its records, as a console serves the title it
has installed, while the songs the game lists and plays are the ones on
the card. Missing contents are counted in `boot.log`, and each `.bin`
or `.app` the TMD does not list is named there. A file shorter than its
TMD size stops the launch; extra bytes, such as decryption padding, are
logged and are not served. The folder must be on the SD card: a folder that is missing,
holds no plain content, has no usable `.tmd` or lies too far into the card
for the game's paths stops the launch with the reason. A pack on a USB
drive finds its folder on that drive, so its launch stops too, saying
RiftWii reads DLC from the SD card only: put such a pack on the SD card.
A pack from a network server can't carry DLC yet; its sync says `<dlc>`
is not supported. A content file that can't be read, or is shorter than
its `title.tmd` record, also stops the launch; a longer one is served up
to the record's size. RiftWii also makes
the card log for a pack whose only redirect is its DLC, without a save
folder, so the menu's problem report says whether the card answered the
game's content requests. A folder named in capitals (`SZJE` for Rock
Band 3's `sZJE`) is served under both spellings. The folder must hold
the files as the pack ships them, unencrypted. The game keeps its own
copy of these songs in this same folder on the card when the player
answers Yes to its SD card question, in the Wii Menu's standard backup:
a 0x70-byte header whose `Bk` magic gives it away, then the TMD and the
content encrypted for the console. RiftWii refuses one of those by name
rather than serving a song that cannot play, and serves a file that is
not a U8 archive with a note in `boot.log`, except content 0, which
is a short text file in a correct pack. A `<dlc>` outside a
`<patch>` is refused the
same way,
since nothing could carry it.

### Controls

A Wii Remote (pointer or D-pad), Classic Controller or GameCube
controller, with the same button names on all of them. The GameCube
control stick and the Classic Controller's left stick move a pointer
like a Wii Remote's; the D-pad moves the highlight. With no pointer on
screen, only the highlighted tile, row or button answers to A, and the D-pad
reaches every button, with two exceptions: the buttons on the **Test USB
controllers** page with a GameCube or USB controller, and the second
button of a question that can't be undone, which **+** presses.

In a question box, **+** (**Start** on a GameCube controller) presses
the first button, as A does: Start on a homebrew app's question starts
it. With two buttons, Left and Right on the D-pad choose between them
and A presses the lit one; on the GameCube controls cards, where Left
and Right turn the card, press Down first (Up goes back to the cards). A
question whose second button can't be undone (a delete) is the exception:
Left and Right do nothing there, A and B stay on the safe first button,
and + presses the second one (as does A with the pointer on it).

The power button, on the Wii or on a Wii Remote, turns the Wii off from
the menu: the screen fades out, then the Wii goes to standby or fully
off as its own setting says (yellow light with WiiConnect24 or standby
on, red without), as the Wii Menu does. So does the HOME Menu's power off.

### Screenshots

Hold **1** on a Wii Remote and press **HOME**, or hold **L** and **R** on
a GameCube controller and press **Down**.

- In the menu the screen flashes and the picture goes to
  `sd:/riftwii/screenshots/riftwii-0001.png` (then 0002, and so on). In
  the menu, 1, L and R do their usual job when you let go of them.
- In a Wii game (with Settings > Games > In-game screenshots on) the picture is kept
  on the Wii's internal memory while you play, without pausing the game,
  and goes to `sd:/riftwii/screenshots/<game ID>-0001.png` the next time
  RiftWii starts. The HOME press that finishes the combo never reaches
  the game, so its HOME Menu does not open. A game keeps at most 32
  pictures per session. The Wii Remote combo works with the Wii Remote
  alone, not with buttons on a Classic Controller. The GameCube combo
  works in games that support the GameCube controller, and in any game on
  a controller that *Controllers act as* turns into a Wii controller: a
  GameCube controller, a USB controller (its L and R, or ZL and ZR, and
  Down) or a Classic Controller (L, R and Down). The Down that finishes it
  never reaches the game.
- With the Wii set to 16:9 (Wii Settings > Screen > Widescreen), the
  pictures are saved 854 pixels wide rather than 640, as the TV shows
  them; at 4:3 they stay 640.

## Fixes for particular games

RiftWii makes the same fixes USB Loader GX makes for some games, at every
launch:

- **Kirby's Return to Dream Land** checks its own code (MetaFortress) and
  stops on a white screen when anything changed it. Its checks are patched
  out, so screenshots, packs and games on USB work.
- **Prince of Persia: The Forgotten Sands, Driver: San Francisco, The
  Adventures of Tintin and We Dare** check their code too. RiftWii leaves
  them alone: no in-game screenshots, GameCube adapter or crash recording,
  and the video width, deflicker and borders stay as the game has them.
- **Resident Evil 4** clears the top of the Wii's main memory at its
  title screen, where RiftWii ordinarily keeps its in-game code, and **007
  Quantum of Solace** needs all of main memory. RiftWii moves all of its
  in-game features (screenshots, crash recording, the GameCube adapter and
  *Controllers act as*, the Wii Remote log, and the mod/RVZ runtime) to
  the top of the Wii's second memory instead, reached through small jump
  stubs in low memory, and places the *Return to RiftWii* stub and any
  ordinary cheat list in low memory beside them. These extras are enabled
  only when the game's memory setup is known to allow their code there;
  otherwise `boot.log` says why they are off. A cheat list that is too long
  for the remaining room is switched off in full. The Wii Remote log's
  exit hook stays off in this placement, so it cannot save a report.
  Resident Evil 4's placement has been tried in Dolphin; 007 has not been
  run with RiftWii code in this memory. Crash recording and the Wii Remote
  log have not been tested in either game.
  **Ghostbusters: The Video Game** also clears the top of main
  memory, and its memory setup keeps the second memory for data only:
  RiftWii changes that setup to allow code there too, then places its
  features the same way. Where the setup is not the one RiftWii knows
  (a pack's patch on it, for example), the runtime stays in main memory
  below the game's file table, and `boot.log` says which features are
  off.
- **The Legend of Zelda: Twilight Princess** uses the bottom of the Wii's
  second memory for itself, where RiftWii keeps its working data. RiftWii
  puts its working data at the top of that memory and keeps its code in
  the first memory. In-game screenshots, crash recording, Wii Remote logs,
  *Controllers act as*, ordinary cheats and *Return to RiftWii* remain
  available, including from an RVZ, a network share or with a mod pack.
  A code build (a mod pack that brings its own code) is the exception, as
  in every game: it needs all of the game's memory, so it runs without
  screenshots or the Wii Remote log.
  These are the planned placements; crash recording and the Wii Remote
  log have not yet been tested in this game.
- **New Super Mario Bros. Wii** (its disc check), **Resident Evil 4**
  (GameCube controllers), **Excite Truck** and Kirby from the SD card.
- Every game: the older error #002 check, and the wrong 480p setting some
  games send the video encoder.
- Every game from the SD card or a USB drive: when the game reloads IOS
  itself, it gets the same d2x cIOS again, so the game image stays
  (boot.log: "d2x keeps IOS... across the program's own IOS reloads").
- Cheats in games that start another executable, such as Metroid Prime
  Trilogy's three games: the new one is hooked too, so the cheats keep
  working after the switch.

Boot.log lists them under "Game fixes".

## Versions and updates

Versions are numbered the way Dolphin numbers its own: the year and
month of the release line (2610 is October 2026), then the number of
changes made since (2610-123), so a higher number is always newer.
(Versions before October 2026 were numbered like 2.7.0 and 3.3.9-beta.)

There is one kind of release: every new version is for everyone, and
RiftWii offers the newest one. Earlier versions had a Stable and a Beta
choice in Settings; a version that had it set to either still updates to
the newest release.

An update from inside RiftWii also brings the themes that come with it
(RiftWii, Bookshelf, Indigo, Midnight) and the channel installer
(`apps/riftwii_channel`) up to date, the first time the new version starts
online. Themes you made or downloaded and your `music.ogg` are left alone;
changes you made to RiftWii, Bookshelf, Indigo or Midnight themselves are replaced,
so copy such a theme to a folder of its own name first.

When the update is in place, **Restart** starts the new RiftWii at once
(**Later** keeps this one until RiftWii next starts); RiftWii goes back
where it would have gone before, the Homebrew Channel or the RiftWii
channel, only when you leave it.

An update is installed only when its download matches the SHA-256
GitHub gives for it. While the new RiftWii is being put in place, the
power button waits until it is: the screen stays on for a moment, then
the Wii turns off.

**Experimental** features are in releases too, but they are not
yet confirmed on real Wiis and may not work on yours. The menu marks
them (a note before the launch, or "Experimental" in the Settings note):

- **The GameCube controller adapter** in games (it works in the menu on a
  Wii U). Testers have used it with Wii games from WBFS, ISO and disc on
  2610-670, and with GameCube RVZ games. Wii RVZ games with the adapter
  still need testing from both SD and USB; use **On** to try a USB RVZ
  where **Automatic** keeps the adapter off.
- **Packs on the USB drive** (`usb:/riivolution`): if the game does not
  start, copy the pack to the SD card.

## Troubleshooting

**My games don't show up.** Home first shows only games that have mod
packs: press **1** for all games. Images must be in `wbfs` or `games` at
the top of the SD card or USB drive, or on a drive formatted as WBFS. The status line at the bottom of
Home says what went wrong with a drive.

**"No d2x cIOS in 249-251: games cannot boot yet".** SD and USB images
need a d2x cIOS. The disc drive works without one.

**The USB drive isn't found.** Settings > Help > USB drive help has the
checklist. Try a drive with its own power supply.
If the menu IOS is set to a cIOS, it must be based on IOS 58 for USB
drives to work in the menu; otherwise set **Menu IOS** back to IOS 58.

**A pack says "Broken".** Its XML has an error, shown under the pack.
Fix the file on a computer and come back.

**A mod doesn't start.** RiftWii never starts a game half patched: the
screen names the pack, option and file that stopped it. A memory patch
whose file is missing is skipped with a warning (as in Dolphin). Press A
to go back to RiftWii (it also goes back by itself after two minutes),
or HOME to leave to the Homebrew Channel.

**A game boots without mods but goes black with them.** When a pack
reads from the SD card while you play (its files there, or its saves),
RiftWii usually keeps its own IOS running and tells the game it has the
one it asked for. A few games don't accept that (Just Dance 2014 and
other games on IOS57 are switched to their own IOS automatically). For
another game, add `sd_launch_ios = game` to `sd:/riftwii/settings.txt`:
every game then starts on its own IOS. (`sd_launch_ios = menu` keeps
RiftWii's IOS for every game.) Please report the game if it helps.

**RiftWii crashed.** It shows what happened, saves it to
`sd:/riftwii/crash.txt` and starts again (A, RESET, or after a minute).
Back on Home it offers to send a report (below).

**The game crashed.** When a game started from RiftWii crashes, what the
Wii was doing is saved on the way down. Start RiftWii again: it saves
that as `sd:/riftwii/gamecrash.txt` and offers to send a report. A game
that only freezes (no crash) leaves nothing: send a report from
**Settings > Help > Send a problem report** and say what happened.

**The game shows its own error ("An error has occurred") while it
loads.** Send the logs below with your report.

**The GameCube adapter does nothing.** Open **Check the GameCube
adapter**: it says whether the adapter is found and shows what each
port presses. The menu IOS must be IOS 58 or a d2x cIOS, and the game
must support the GameCube controller. The `GameCube adapter` lines in
`boot.log` list the USB devices the Wii saw at launch.

### Reporting a problem

After RiftWii or a game crashes, or a launch fails, RiftWii asks at the next start whether
to send a report. For anything else (a black screen, a game that
freezes, a mod that does not load), use **Settings > Help > Send a problem
report** after starting RiftWii again.

A report holds what it takes to see what went wrong: the logs of this
run and the last one (`session.log`, `session-previous.log`), the last
launch's `boot.log`, `crash.txt` and `gamecrash.txt`, `settings.txt`, the last game's
choices and the XMLs of the packs it had on, the list of files in
`sd:/riivolution` and `sd:/riftwii`, and which console, System Menu,
IOS and cIOS slots, and controllers this is. It is sent to
[dpaste.com](https://dpaste.com), or to [mclo.gs](https://mclo.gs) or
[paste.c-net.org](https://paste.c-net.org) when that fails, and RiftWii
shows its link and a QR code
of it: send that link (on the Discord, or in a GitHub issue) with what
you did and what the screen showed. Anyone who has the link can read
the report, and nothing is sent unless you choose Send.

The last launch's card log also counts the game's requests for a pack's
DLC that RiftWii answered (counts, not a list of songs). Those include
the title's details, which RiftWii answers from memory without opening a
file, so the count is not the number of songs read. A card error during
play writes the counts as they were at that moment; only the game's own
Reset or **Return to RiftWii** writes the final ones, so leave the game
that way before sending a report.

The report is also saved as `sd:/riftwii/report.txt`. If it could not be
sent (no internet, or neither site answered), send that file instead.

## Emulators

An emulator can supply a small `riftwii-emulator.ini` file beside its DOL
in `sd:/apps/<folder>/` or `usb:/apps/<folder>/`. Install the emulator and
its file as its author says, and put your games in the folders that file
names. RiftWii supplies no BIOS or games.

On Home, point at the **Show** button and pick **Emulators**
(**Home > Show > Emulators**), or press **1** to step through the
categories to it, after Homebrew. These games also appear in
**All games**, with their system's name on each tile.
Open a game for **Play**, the emulator's settings, **Reset**, and **About**
(which names the emulator that starts it). Each game's settings are kept
separately. **Settings > Games > Emulators** changes each emulator's
defaults; a game's own changed values take priority. Reset on a game
returns it to those defaults.

Put your own covers in
`sd:/riftwii/covers/emulators/<system>/<game name>.png`, or the same
folder on `usb:`. The system is the add-on's `system` name; the game name
is its filename without the extension. For example:
`sd:/riftwii/covers/emulators/Dreamcast/Power Stone (USA).png`.
PNGs up to 2 MiB and 1024 pixels per side work offline and come first.

**Settings > Online > Covers for emulator games** starts on. It gets
missing covers from libretro when the add-on names its `covers` folder.
Off shows only your own PNGs. **Settings > Online > Downloads** turns off
network requests while keeping downloaded covers available.

**SteamGridDB covers** is an optional fallback and starts off. To use it,
sign in at [SteamGridDB](https://www.steamgriddb.com/), open
[Preferences > API](https://www.steamgriddb.com/profile/preferences/api),
and choose **Settings > Online > SteamGridDB key** to type your key.
The on-screen keyboard hides what you type; **Shift** switches between
lowercase and uppercase letters. A USB keyboard also works. Choose **OK**
to save, or **Cancel** to keep your previous key. The settings show only
the saved key's last four characters. **Clear SteamGridDB key** removes it.
You can still put the key alone on one line in `sd:/riftwii/steamgriddb.txt`;
menu entry saves to that same file. Your key is never put in logs.

Enable **SteamGridDB covers** to look there only after the other sources
have no cover. Downloaded pictures stay in `sd:/riftwii/covers/` and
`sd:/riftwii/banners/`; restarting RiftWii reuses them without a download.
Each source's "not found" answer is saved beside the picture's cache for a
week. Missing pictures are tried again after that, or when you use
**Settings > Online > Download missing covers**. That action keeps pictures
already saved. A full, locked or unreadable SD card prevents new pictures
and missing-picture records from being saved; RiftWii reports the failure.

After adding files, use
**Settings > Drives > Look for games again**. If an emulator or
game is missing, check its manifest, folders and file extensions; the
reason for a refused file is in `sd:/riftwii/session.log`. Arguments that
are too long are refused before Play leaves the menu.

An emulator keeps RiftWii's current IOS and hardware access. Its normal
exit follows the homebrew return stub: the Homebrew Channel if it started
RiftWii, otherwise back to RiftWii when its channel is installed, or the
Wii Menu if Quitting a game is set to Wii Menu. The emulator can override
that behavior itself. Authors can find the full format and test steps in
[EMULATORS.md](EMULATORS.md).

**Already set up for WiiFlow Lite?** RiftWii also reads WiiFlow's plugin files
(`sd:/wiiflow/plugins/`): every emulator they name that is installed shows up
under Emulators with its games from the plugin's game folder, and the covers
you already have in `wiiflow/covers/`. Nothing is changed in WiiFlow's files.

## For developers

- [`docs/MAP.md`](MAP.md): every file, and where to start for each
  feature.
- [`docs/ARCHITECTURE.md`](ARCHITECTURE.md): how a launch works and
  which file owns what.
- [`docs/DEVELOPING.md`](DEVELOPING.md): building (CMake host tests,
  `make -f Makefile.wii` for the Wii app), testing in Dolphin, releasing.
- [`docs/THEMES.md`](THEMES.md): making themes, color keys, picture
  sizes and music.
- [`docs/README.md`](README.md): every other document.

### Use another loader's files

A GameCube game's **Memory card** setting offers **Nintendont's card**
when a matching card is present in `/saves` on the SD card or any readable
USB partition. Its own `<ID4>.raw` comes first; otherwise the shared
`ninmem.raw` is used (`ninmemj.raw` for Japanese and Korean games).
Better-Nintendont's cards count too: they are the same kind of file, kept
in `/apps/gc_devo` as `<ID4>.bin`, or `memcard.bin` (`memcard_j.bin`)
for the shared one. A game's own card, from either loader, comes before a
shared one.
**Dolphin's card** uses the region's slot A raw card in the Dolphin `GC`
folder copied to `sd:/riftwii/gc/dolphin/`. Dolphin's GCI-folder cards can
still be brought in with **Bring your Dolphin saves**.

Choosing either card lets the game write to that existing file in place.
RiftWii checks the card and keeps a backup under
`sd:/riftwii/gc/backups/<game>/external` before starting; if it cannot make
the backup, it does not start the game. USB cards need FAT32. These files
can be scattered across the SD card or USB drive. The separate
**Bring your Nintendont saves** tool still only reads Nintendont's cards.
Larger cards leave less memory for Reset's restart copy; when it cannot
fit, Reset returns to RiftWii.

Before downloading a missing cover, RiftWii reads existing PNGs from USB
Loader GX's `images` or `config/images` folders (including `2D`, `3D`,
`full` and `disc`) and WiiFlow's `wiiflow/covers` or `wiiflow/boxcovers`,
on the SD card and readable USB partitions. RiftWii's own covers come
first. Files in the other loaders' folders are only read.

Cheats also work from `codes/<ID>.txt` and USB Loader GX's
`txtcodes/<ID>.txt` on either drive. RiftWii's own cheat file comes first.
Editing a cheat's values or downloading new cheats writes RiftWii's own
file and leaves the original text file alone. The Cheats page names the
file being used; choose **Cheat file** to change it when more than one is
available.

Cheat files keep their own picked cheats when you change the Cheat file row.
If a picked file is removed, its cheats do not come from a different file.
Downloads and filled values keep cheats already saved in RiftWii's own file.

## Managing an emulated NAND

Open **Settings > Games > Manage emulated NAND**, then choose the folder.
The page offers the configured save and channel folders, per-game folders
from USB Loader GX's settings, and folders found under `sd:/nands` and
`usb:/nands`. USB changes need a FAT32 partition. A folder that is missing
cannot be opened.

The list groups disc game saves, channels, system channels, hidden titles
and other titles under separate headings. Each row shows whether it is in
the emulated NAND, the Wii's memory or both. Names come from the game-name
list or the channel's banner; otherwise the four-character code is shown.
A busy window stays visible while the titles and their names are read.

Each title opens its save tools. Titles on the Wii are also listed so their
saves can be copied into the emulated NAND. The Wii Menu and IOS stay hidden.
System channels, hidden titles and console tools such as the Wii Shop and
Wii U transfer tools have no delete actions, with a reason on their page.
**Delete emulated title** removes that title's program, save
and ticket from the chosen folder. It keeps shared program files used by
other titles. **Delete emulated save** removes only its save. Both ask first
and cannot be undone. A WAD still in the `wad` folder remains available on
Home and may install its title again when played.

**Copy save from Wii** and **Copy save to Wii** replace the destination's
whole save folder, including removing old files absent from the source.
The destination is backed up first under
`<NAND folder>/riftwii-backups/<title ID>/emulated-save.bak0` or
`wii-save.bak0`. Later backups use the next free number. Copying to the Wii
requires the title to be installed there and asks twice. Only that title's
save folder is written; its program, ticket and system files are kept.
These tools copy saves, so the source stays in place.

**Miis** shows the Wii's Miis on the left and the emulated NAND's on the
right, each A to Z by name. Left and Right on the D-pad go to the other
side. Press A on a Mii to copy it to the other side: it takes a free place
there, or replaces its own older copy (the same Mii ID), and the other
Miis stay. A Mii in the emulated NAND can also be removed from it. Miis
can't be removed from the Wii here, because game saves on the Wii find
their Miis by ID. **Copy all**, at the top of each side, replaces every
Mii on the other side, as the old Miis from Wii and Miis to Wii did.

Before a change, the database being changed is backed up next to the
emulated copy as `shared2/menu/FaceLib/RFL_DB.dat.bak0`, or
`RFL_DB.dat.wii.bak0` for the Wii's. Later backups use the next free
number. Every change asks first. Copy all to the Wii asks twice; a single
Mii copied to the Wii asks once, with Cancel lit. A damaged database (its check
does not match) is not changed. An emulated NAND with no Miis yet gets a
database made from the Wii's, with its Miis taken out.

**Copy to <folder>** copies the whole title to another emulated NAND:
its program, save and ticket, the shared contents it uses and its entry in
the NAND's ownership list (`sys/uid.sys`). The original stays where it
was. RiftWii plays WiiWare and Virtual Console games only from the channel
folder on the SD card (USB Loader GX's, when that is on the SD card, else
`sd:/nands/01`), so a title in an emulated NAND on the USB drive, or in
another folder on the card such as WiiFlow's `nands/default`, is copied
there; a title already in the channel folder is copied to `usb:/nands/01`
(FAT32). An emulated NAND at the very root of a drive (ModMii's SNEEK
builds) is not listed. A title already in the destination is refused:
delete it there first to copy it again. A copy cut short is removed from
the destination again as far as possible; if the drive was taken out
during the copy, part of the title can stay there. Put the drive back,
open the destination folder in this manager and delete the title before
copying it again. Home shows the copy after the drives are read again.
A system channel, hidden title or console tool (those without delete
actions) can't be removed here: on a PC, delete its folder
`<destination>/title/<type>/<ID>` and its ticket
`<destination>/ticket/<type>/<ID>.tik` (the 8-digit halves of its title
ID, as the title's page shows it), then copy it again.

**Remove Wii settings** shows whether the emulated folder contains
`shared2/sys/SYSCONF` and `title/00000001/00000002/data/setting.txt`.
After confirmation, both are backed up beside the originals with `.bak0`
(or the next free number), then removed. There is no tool to copy settings
into the Wii. A game needing a whole emulated NAND may need these files
again; preparing a WAD for play can copy missing settings from the Wii.

Keep the Wii turned on until an action finishes. Each replaced file is
written under a temporary name and renamed into place, but a whole save
has several files: an interrupted or failed copy can leave only part of
the new save installed. The backup stays in the emulated NAND folder, and
`sd:/riftwii/session.log` records completed actions, backup locations and
failures. To recover, on a computer, keep the backup folder, empty the
title's emulated `data` folder and copy the backup's contents into it,
so no file from the cut-short copy stays behind; the manager can then
copy that save to the Wii again. Saves are limited to 4096 files and folders, eight folder
levels, 64 MiB per file and 512 MiB in total. Unsafe names and paths that
the Wii cannot store are refused before copying.

The manager's file operations and refusal cases have host tests. Its menu,
USB mounting, real-console save permissions and d2x behavior still need
testing on a Wii; Dolphin cannot exercise d2x's storage path.
