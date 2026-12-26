<!--

The GitHub release notes for the next release. The release workflow

(.github/workflows/release.yml) fills in the {{...}} names and drops these

comments; docs/DEVELOPING.md (Releasing) says how to run it.



  {{VERSION}}      2610-500            {{TAG}}        v2610-500

  {{DOL_SHA256}}   the DOL's SHA-256   {{DOL_BYTES}}  the DOL's size

  {{SCREENSHOTS}}  this tag's docs/screenshots/ on raw.githubusercontent.com,

                   so ![...]({{SCREENSHOTS}}2610-500-menu.png) shows a

                   screenshot committed before the release



Only what a player notices goes in: leave out CI and workflows, review

bots (CodeRabbit), tools/, tests, docs and refactors (docs/RELEASING.md).



Rewrite the intro, What changed, What to test and Known issues for every

release, then delete the line below: the workflow refuses notes that still

have it, or that haven't changed since the last release's tag.

-->
RiftWii {{VERSION}} fixes what testers found in their first RiftPlay games, lets you look at your game boxes in 3D, and brings a long list of smaller fixes. RiftWii offers this update by itself, or you can get it from Settings > Online > Check for updates.

**Please update before January 6.** From January 6, 2027, older versions can't host a RiftPlay room, because every guest drops out after five seconds. This version fixes it, and everyone in a room needs it.

![A game's box up close, with its disc taken out]({{SCREENSHOTS}}box-inspect-disc.png)

![What's new in this version]({{SCREENSHOTS}}2612-1489-whats-new.png)

## RiftPlay

- GameCube, USB and Classic Controllers can play as Wii Remotes in Wii games. Set Controllers act as on the game's page, for example to Sideways Wii Remote for New Super Mario Bros. Wii. Only the player with that controller needs to. Before, RiftPlay turned these controllers off in Wii games.
- In Wii Party, players no longer get different minigames after a while. Some music changes finished sooner on one console than on the other. They now finish at the same moment everywhere.
- One failed read of the SD card or USB drive no longer ends a shared game. It was one of the two ways testers lost their Mario Super Sluggers games.
- When nothing arrives from another console for 15 seconds, the problem report now says how much was sent and received. With reports from both consoles we can see where it got lost.
- Rooms start on any date. Older versions can't host from January 6 to 31, 2027, and later again about half of the time.

## Menu

- On a game's page, press A on the box to see it up close as a 3D case. A turns it over, Left and Right or tilting the Wii Remote spin it, Up and Down tip it, and the pointer can drag it. With Settings > Disc art on, 2 takes the disc out.
- Homebrew apps can be moved on Home like games: hold B and press A on an app. Homebrew keeps an order of its own, so your Favorites don't move. Moving one puts Home in Your order. Where a tile can't be moved (a search, Recently played, the Shelf), a message says why.
- Settings > Drives > Look for games at start can be turned off. Home then shows the games it found last time and leaves the USB drive alone until you open a game, and USB controllers answer as soon as Home opens. Use Look for games again after adding games.
- RESET or HOME while you type on an on-screen keyboard no longer drops you to the Wii Menu.
- When a setting can't be saved, the reason stays on screen until you move on.
- Home's own order and the game lists survive a pulled plug while they're being saved.
- A channel opened after a mod's tile no longer gets that mod's name and choices.
- Remove in the Rift Store works while pictures are still loading, and themes with a space in their folder name show their updates.
- The menu's own music is found again after you swap the SD card.

## GameCube

- LAN play: Join over the internet now lists the public rooms for your game, with how many players are in each. Pick one, or type a code as before. The two consoles connect directly, so each one learns the other's internet address.
- GameCube controllers on the adapter work in a GameCube game started without the menu, or one that switches to another program on its disc.
- GameCube games start a little sooner.

## Mods, drives and saves

- Mods with a big code file start, such as Mario World Series for Mario Super Sluggers. Code files can be up to 4 MB now instead of 1 MB.
- A mod with files on the SD card starts when the game's saves are kept on the USB drive.
- Mods can use files and folders with spaces in their names.
- Wii games in RVZ format on a USB drive go on to the next d2x cIOS when the first one can't read the drive. On a Wii U this fixes "d2x can't read the USB drive in this port" when another cIOS could read it.
- When a game's own cIOS option keeps the one from Settings from being used, its Options button says "1 changed".
- A games drive that needs a few seconds to start is found when a Wii U's own drive is plugged in too.
- After a game, RiftWii only warns about SD card problems when a save really failed to write.
- A full SD card can no longer damage a file that a download replaces.
- A sound or channel too big for the free memory gives an error instead of stopping RiftWii.
- The Wii Remote log hides Bluetooth addresses in a few more places.

## Cleanup

The whole code went through a cleanup in seven steps. Thousands of lines that did the same thing twice or that nothing used are gone, RiftWii is 22 KB smaller, and the 18 bugs it turned up are fixed (most are in the lists above). Nothing else should look different. If something worked in the last version and doesn't now, please send a problem report.

## What to test

1. RiftPlay with a GameCube or USB controller as a Wii Remote, for example in New Super Mario Bros. Wii.
2. Wii Party and Mario Super Sluggers in RiftPlay. If a game splits, send a report from both consoles.
3. Start RiftWii from its Wii Menu channel, then go back to the Wii Menu.
4. A disc with a pack on the SD card, and a game from a USB drive. Save, quit and load again.
5. In a game played with a GameCube controller, open the HOME Menu and close it with Start. Take a screenshot in a game.
6. GameCube LAN play from the list of public rooms.
7. Settings > Games > Manage emulated NAND: copy a Mii over an older copy of itself.

Numbers 3 to 7 are the places the cleanup touched most. They were tried in emulators, not yet on a real Wii.

If something doesn't work, send a problem report (Settings > Help > Send a problem report).

## Known issues

### RiftPlay
- Every console needs this version. Older ones are turned away when they join.
- Mario Super Sluggers can still split when nothing arrives from the other console for 15 seconds. Reports from both consoles help us find why.
- Going back to the Wii Menu during a game can leave some real consoles on a black screen. Hold POWER to turn the Wii off.
- New Super Mario Bros. Wii went out of step in World 1-4 for one pair of players, and we haven't found out why yet.
- Mario Party 9 went out of step after 5 to 20 minutes in an older test build. It hasn't since, but no whole board was played again.
- Super Mario Galaxy 2, Excite Truck, F-Zero GX, Kirby Air Ride, Mario Power Tennis and Super Monkey Ball 2 have trouble or were barely tried.

### Everything else
- Each d2x cIOS that can't see a USB drive waits 20 seconds before the next one is tried. Picking the one that works in Settings skips the wait.
- GameCube LAN games have been tried mostly in Dolphin.
- Windows 11 Pro shares need a PowerShell step until RiftWii supports signed connections. Run `Set-SmbServerConfiguration -RequireSecuritySignature $false` once, as administrator.
- Games on a network share have only been tried with a Linux share and in Dolphin so far, not with a Windows PC or on a real Wii. They can't use mod packs yet, and GameCube games on a share can't start yet.
- DLC is read from the SD card only. A pack on a USB drive or from a network server can't bring DLC yet.
- New Super Mario Bros. Wii (newer discs) can hang at the first screen with Sideways Wii Remote picked and a Classic Controller connected at start.
- Super Monkey Ball: Banana Blitz and WarioWare: Smooth Moves don't work with Controllers act as yet.
- For some players, the GameCube crash screen doesn't go back to RiftWii on A or HOME, and the console has to be turned off. A photo of the screen helps.
- Super Smash Bros. Brawl's Reset still loses the GameCube adapter on an SD card over 2 GB.
- Phantasy Star Online Episode I & II Plus doesn't start yet without patches.
- The Wii U GamePad works in the menu only when RiftWii runs as a Wii VC inject, and never in games.
- Japanese and Korean players can search Settings only by the English words each setting carries, because the search keyboard has a to z.
