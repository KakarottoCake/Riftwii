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

RiftWii {{VERSION}} fixes RiftPlay rooms that ended while a game was starting, and some European games that crashed when you set them to NTSC. RiftWii also has a theme of its own now. RiftWii offers this update by itself, or you can get it from Settings > Online > Check for updates.

**Everyone in a RiftPlay room needs this version.**

![The new RiftWii theme on Home]({{SCREENSHOTS}}2612-1673-riftwii-theme.png)

## What changed

### RiftPlay
- **A room no longer ends because the Wii loses one network answer.** Some Wii Sports rooms stood still for 15 seconds as the game started, and then everyone was dropped. RiftPlay now switches to a spare connection after about a second, and the game goes on.
- **If someone drops out while the game is starting, the others are told right away.** Before, they waited 15 seconds.

### Games
- **Some European games no longer crash when you set them to NTSC.** The same goes for American and Japanese games set to PAL 60. We found it in Wii Party, which looked for its language files in the wrong place. We only have the American version, so we tested that one on PAL 60.
- **A mistake that could mix up a game's numbers is fixed.** RiftWii's own code could, very rarely, leave a game calculating with the wrong numbers. We found it while looking into a Wii Party game that froze after more than an hour. We can't say for sure that it was the cause.

### Menu
- **RiftWii has a theme of its own**, with the starry sky from our website. Pick it in Settings > Menu > Theme.
- **Channels you deleted on the Wii Menu no longer stay on Home.** They're gone at the next start.
- **Menu music goes on after an Ogg song.** In a folder or a playlist, the music stopped after the first one.
- The menu starts faster when the music folder is full of MP3 songs and RiftWii's MP3 add-on is missing.

## What to test

1. Start a Wii Sports or Wii Party room in RiftPlay. Does everyone get into the game?
2. If you can, play Wii Party for more than an hour. If it freezes or drops you, send a report from every console.
3. Do you have a European game that crashed on NTSC? Try it again and tell us which one it is.
4. Try the new theme. Is everything easy to read?

We tried all of this in an emulator so far, not yet on a real Wii. If something doesn't work, send a problem report (Settings > Help > Send a problem report).

## Known issues

### RiftPlay
- Every console needs this version. Older ones are turned away when they join.
- A connection that changes before the game has started still ends the start.
- In Mario Strikers Charged, a Classic Controller hasn't been tried, and with a cheat that changes how the game reads its controllers, each console only sees its own buttons.
- Wii Sports and Wii Party can stay on a black screen as they start. We fixed one cause in this version, but there may be another one. RiftWii saves what we need to know.
- London 2012 freezes on the ESRB page at the start on some real Wiis. We haven't found out why yet, and RiftWii saves what we need to know. Its opening movie also runs slightly apart on the consoles.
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
