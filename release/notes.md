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
RiftWii {{VERSION}} is a small update for RiftPlay, made from testers' reports about Wii Sports, Wii Party and London 2012. RiftWii offers it by itself, or you can get it from Settings > Online > Check for updates.

**Everyone in a RiftPlay room needs this version.** Versions before 2612-1489 also can't host a RiftPlay room from January 6, 2027, so please update before then.

![What's new in this version]({{SCREENSHOTS}}2612-1587-whats-new.png)

## What changed

- **Wii Sports boxing works with both hands.** The Nunchuk's own movement is now shared, so the hand that holds it punches and blocks too. Before, only the Wii Remote's hand did anything.
- **Wii Sports baseball starts with two players.** Pressing A on the "VS." screen did nothing before.
- **Wii Party stays in step when the island comes back after a minigame.** One player was told that their Wii Remote was disconnected, though the connection was fine. The game never sets a timer of its own, so each Wii started it at a different value.
- **London 2012: graphics that take a moment are no longer cut off.** In RiftPlay the game thought the graphics chip was stuck after about 14 milliseconds and reset it. We don't know yet if this is what freezes some Wiis on the ESRB page.
- **If London 2012 freezes in RiftPlay, RiftWii now saves where it stopped.** Leave it frozen for a full minute, turn the Wii off, start RiftWii again and send the report it offers.

## What to test

1. Wii Sports boxing with a Wii Remote and Nunchuk for each player, and a whole baseball game.
2. Wii Party's Board Game Island for a few rounds, so that it comes back from several minigames.
3. London 2012 from the menu. If it freezes, wait the full minute as above. The report from the console that froze matters most.
4. If Wii Party drops you during a minigame, tell us which minigame it was.

All of this was tried in emulators, not yet on a real Wii. If something doesn't work, send a problem report from every console (Settings > Help > Send a problem report).

## Known issues

### RiftPlay
- Every console needs this version. Older ones are turned away when they join.
- A connection that changes before the game has started still ends the start.
- In Mario Strikers Charged, a Classic Controller hasn't been tried, and with a cheat that changes how the game reads its controllers, each console only sees its own buttons.
- London 2012 freezes on the ESRB page at the start on some real Wiis. We haven't found out why yet, and this version saves what we need to know. Its opening movie also runs slightly apart on the consoles.
- Mario & Sonic at the Olympic Winter Games loads very slowly and goes out of step during a race.
- Wii Party can still go out of step during one minigame. In our tests it was the one where one player leads a step routine and the others copy it. If you're dropped in a minigame, please tell us which one.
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
