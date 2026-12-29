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
RiftWii {{VERSION}} makes RiftPlay steadier in Wii Sports Resort, Mario Super Sluggers and other games, shows 4:3 games properly on a Wii U, and fixes three things for people who play Wii games with other controllers. RiftWii offers it by itself, or you can get it from Settings > Online > Check for updates.

**Everyone in a RiftPlay room needs this version.** Versions before 2612-1489 also can't host a RiftPlay room from January 6, 2027, so please update before then.

![What's new in this version]({{SCREENSHOTS}}2612-1647-whats-new.png)

## What changed

### RiftPlay
- **You can shoot in Wii Sports Resort's 3-on-3 basketball.** Pressing B did nothing before, for any player.
- **Mario Super Sluggers stays in step better.** Two testers saw a strikeout on one console and a single on the other. A file could reach the game a moment earlier on one console, and now it arrives at the same moment on all of them. This helps every game that loads while you play.
- **Some games stand still less.** RiftPlay notices sooner that a game has finished its background work. London 2012's opening movie runs at about 23 steps a second instead of 14 in our test.
- **If Wii Sports, Wii Party or Mario Sports Mix freezes, RiftWii now saves where it stopped**, as it already did for London 2012. This doesn't fix the freezes yet, but your next report can show us where to look.

### Wii U
- **4:3 games are no longer stretched across a 16:9 TV.** They're shown in 4:3 with bars at the sides. Virtual Console games and GameCube games do this by themselves. For a Wii game, set Aspect ratio to 4:3 on its page or in Settings.
- To fill the whole TV as before, pick *Game's own* (or *16:9*) for that game. For a GameCube game with a widescreen mode in its own options, *Game's own* is the one to pick.
- If Settings > Widescreen menu is on 4:3, RiftWii's menu now has bars too. *Automatic* takes them away.
- Nothing changes on a Wii, where the TV decides the shape.

### Controllers
- **Super Paper Mario's menus work with a GameCube, USB or Classic Controller.** The D-pad and stick now move the hand in the file select, the Yes/No boxes and the pause menu.
- **HOME on a Classic Controller is no longer missed.** With Sideways Wii Remote picked, Super Paper Mario and New Super Mario Bros. Wii missed about half of the presses.
- **A layout file can shake just one hand.** `shake remote` and `shake nunchuk` are new, so The Legend of Zelda: Twilight Princess can have its spin attack on a button. The guide has an example. Without such a layout nothing changes.

## What to test

1. Wii Sports Resort's 3-on-3 basketball in RiftPlay.
2. A whole game of Mario Super Sluggers in RiftPlay.
3. Mario Sports Mix in RiftPlay: are the pauses in Special Shots, How To Play and the credits shorter?
4. Wii Sports and Wii Party in RiftPlay on a real Wii. **If a game freezes, leave it like that for a full minute**, turn the Wii off, start RiftWii again and send the report it offers. The report from the console that froze matters most.
5. On a Wii U: a Virtual Console game, a GameCube game and a Wii game with Aspect ratio on 4:3. Do RiftWii's menu, the Wii Menu and the Homebrew Channel fill the TV again afterwards?
6. Super Paper Mario with a controller other than a Wii Remote.

The RiftPlay changes were tried in emulators, not yet on a real Wii. The 4:3 picture and most of the controller changes were tried on a Wii U. If something doesn't work, send a problem report from every console (Settings > Help > Send a problem report).

## Known issues

### RiftPlay
- Every console needs this version. Older ones are turned away when they join.
- A connection that changes before the game has started still ends the start.
- In Mario Strikers Charged, a Classic Controller hasn't been tried, and with a cheat that changes how the game reads its controllers, each console only sees its own buttons.
- London 2012 freezes on the ESRB page at the start on some real Wiis, and Wii Sports and Wii Party can stay on a black screen as they start. We haven't found out why yet. RiftWii saves what we need to know. Its opening movie also runs slightly apart on the consoles.
- Mario Sports Mix can stay on a black screen in the "Advanced How to Play Basketball" tutorial. We don't have the game, so your reports are all we have.
- Wii Sports Resort can show each console a different match (other teammates and another crowd) without RiftPlay noticing.
- Mario & Sonic at the Olympic Winter Games loads very slowly and goes out of step during a race.
- Wii Party can still go out of step during one minigame. In our tests it was the one where one player leads a step routine and the others copy it. If you're dropped in a minigame, please tell us which one.
- Mario Super Sluggers can still split when nothing arrives from the other console for 15 seconds. Reports from both consoles help us find why.
- Going back to the Wii Menu during a game can leave some real consoles on a black screen. Hold POWER to turn the Wii off.
- New Super Mario Bros. Wii went out of step in World 1-4 for one pair of players, and we haven't found out why yet.
- Mario Party 9 went out of step after 5 to 20 minutes in an older test build. It hasn't since, but no whole board was played again.
- Super Mario Galaxy 2, Excite Truck, F-Zero GX, Kirby Air Ride, Mario Power Tennis and Super Monkey Ball 2 have trouble or were barely tried.

### Everything else
- On a Wii U, a RiftPlay guest or watcher keeps their own console's picture shape, even when the host plays in 4:3.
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
