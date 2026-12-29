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

RiftWii {{VERSION}} brings the Rift Store back. It had been down, and now it's fixed and has more apps than before. RiftWii offers this update by itself, or you can get it from Settings > Online > Check for updates.

**Everyone in a RiftPlay room needs this version**, even though RiftPlay itself hasn't changed.

![The Rift Store]({{SCREENSHOTS}}2612-1650-store.png)

## What changed

- **The Rift Store works again.** It couldn't load its list of apps. You need this update for it: older versions still look for the list in its old place.
- **There are more apps than before.** The store now has more than 300, with new games, emulators and tools among them.
- A few of the older apps are no longer listed.
- **The website's [Apps page](https://riftwii.com/apps.html)** shows the same apps.

New apps can come to the store at any time, without a RiftWii update.

## What to test

1. Open the Rift Store (the bag on Home, or Settings > Online > Rift Store). Does the list load?
2. Install an app or two and start them.
3. If an app doesn't install or start, tell us which one.

We tried the store in an emulator so far, not yet on a real Wii. If something doesn't work, send a problem report (Settings > Help > Send a problem report).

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

### Rift Store
- "Without a Wii Remote" is empty for now. We're adding which controllers each app works with again.
- Some apps have no icon of their own yet.
- Some apps come as RAR, 7z or tar files. The store shows them, but you have to unpack them on a computer.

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
