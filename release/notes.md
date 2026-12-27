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
RiftWii {{VERSION}} brings RiftPlay fixes from testers' reports, a Home that opens games right away, a search for cheats, and the menu in Russian. RiftWii offers this update by itself, or you can get it from Settings > Online > Check for updates.

**If you play over RiftPlay, everyone in the room needs this version.** Versions before 2612-1489 also can't host a RiftPlay room from January 6, 2027, so please update before then.

![Searching a game's cheats]({{SCREENSHOTS}}2612-1570-cheat-search.png)

![The menu in Russian]({{SCREENSHOTS}}2612-1570-russian-home.png)

![What's new in this version]({{SCREENSHOTS}}2612-1570-whats-new.png)

## RiftPlay

- A shared game goes on when a player's internet connection changes in the middle of it, as phone hotspots do. Before, both players lost each other 15 seconds later and the game said the other Wii Remote was interrupted. The other player's router still has to let the new connection in. If it doesn't, forward the port on that router.
- Mario Strikers Charged can be played by two. Both consoles now get every player's buttons and Nunchuk sticks. Before, the guest's game ignored the host, and player 2 could never join. It also no longer resets its graphics when the other console is gone.
- Mario & Sonic at the London 2012 Olympic Games no longer stays on a black screen when you start it from the menu.
- While a console waits for the others at the start, the screen counts down from 60 seconds. If someone doesn't connect, the message says who is missing.
- Problem reports say more: how often a player's connection changed, and what a console was waiting for when loading didn't catch up.

## Menu

- Home shows your whole library at once, with channels, WADs and emulator games too, and any game opens right away. RiftWii looks for new and deleted games quietly in the background. The first start after this update still does one full look.
- The Cheats page has a search (thanks to JackW6809). Pick the magnifier, or press 1, Y on a Classic Controller or GameCube controller, or X on the GamePad. On a GameCube controller, what Y did on this page is on L now.
- RiftWii warns you before it starts a game with a cheat whose code is cut short, and names the cheat. Such a cheat can crash the game or leave a black screen.
- The menu is available in Russian. If you speak it and something reads oddly, please tell us.
- The menu no longer runs out of memory and restarts when an update's themes can't be downloaded. It could happen with the Wii Menu's font and sounds turned on (#750).
- RVZ games no longer show the "RVZ is experimental" note before they start.

## Games and mods

- Before a game from the SD card or a USB drive, RiftWii checks all four cIOS slots of our guide (248 to 251), once each time you use it. If some are missing or out of date, it lists them and shows the guide. The game still starts after OK. Until now it only looked at the slot that game uses, so you may see this for the first time.
- A mod that names a file without its folder replaces only the first file of that name on the disc, as Dolphin does. Before, it replaced all of them, which crashed Wii Sports Resort with some mods (#895).
- Leaving the menu of the Zelda: Ocarina of Time / Master Quest disc no longer says that the memory card failed.

## What to test

1. RiftPlay with a player on a phone hotspot, for more than 20 minutes. If it drops, send a report from every console.
2. Mario Strikers Charged with two players in RiftPlay.
3. London 2012 in RiftPlay: start it from the menu and play an event.
4. Start RiftWii and open a game in the first seconds, from the SD card and from a USB drive. Then add or delete a game and see if Home notices.
5. The search on the Cheats page with your controller.
6. If the cIOS reminder shows, does its list match what is installed on your Wii?

All of this was tried in emulators, not yet on a real Wii. If something doesn't work, send a problem report (Settings > Help > Send a problem report).

## Known issues

### RiftPlay
- Every console needs this version. Older ones are turned away when they join.
- A connection that changes before the game has started still ends the start.
- In Mario Strikers Charged, a Classic Controller hasn't been tried, and with a cheat that changes how the game reads its controllers, each console only sees its own buttons.
- London 2012's opening movie runs slightly apart on the consoles. Mario & Sonic at the Olympic Winter Games loads very slowly and goes out of step during a race.
- Mario Super Sluggers can still split when nothing arrives from the other console for 15 seconds. Reports from both consoles help us find why.
- Going back to the Wii Menu during a game can leave some real consoles on a black screen. Hold POWER to turn the Wii off.
- New Super Mario Bros. Wii went out of step in World 1-4 for one pair of players, and we haven't found out why yet.
- Mario Party 9 went out of step after 5 to 20 minutes in an older test build. It hasn't since, but no whole board was played again.
- Super Mario Galaxy 2, Excite Truck, F-Zero GX, Kirby Air Ride, Mario Power Tennis and Super Monkey Ball 2 have trouble or were barely tried.

### Everything else
- The GameCube games Def Jam: Fight for NY and Sonic Riders crashed at the start for one player, and Cars for another. We don't know why yet, so reports help.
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
