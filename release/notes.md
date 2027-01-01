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

RiftWii {{VERSION}} brings save states to GameCube games. You can also reach every button in the menu with the D-pad now, and games start from Windows 11 and Mac shares. RiftWii offers this update by itself, or you can get it from Settings > Online > Check for updates.

![Save states in a GameCube game's Options]({{SCREENSHOTS}}2701-1-save-states.png)

![The D-pad on Home's buttons]({{SCREENSHOTS}}2701-1-dpad.png)

## What changed

### GameCube save states
- **You can save a GameCube game at any moment and go back to it later**, even after turning the Wii off. Turn on **Save states** in the game's Options first. It's off by default.
- **To save, hold L + R + Z + Down** on the +Control Pad for about half a second. **To go back, hold L + R + Z + Up.** On a Wii Remote with a Nunchuk, it's C + Z + minus with Down or Up.
- The game stops for a few seconds and shows a bar. Green means it worked. Red means it didn't, and the game goes on as it was.
- There's one state per game, and it takes 41 MB on the SD card. Going back to an older state never undoes a newer memory card save.

### Menu
- **Every button can be reached with the D-pad.** Press Down from Home's bottom row to get to Settings, Search and the others.
- On the shelf and the carousel, Up turns the box around and Down goes to those buttons. Before, both turned the box.

### RiftPlay
- **In Wii Sports Resort's archery, pulling or shaking the Nunchuk draws the bow fast again.** Everyone in the room needs this version.

### Network shares
- **Shares from Windows 11 Pro open, and games start from them**, without changing anything on the PC. They ask for signed connections, which RiftWii now supports.
- **Shares from a Mac work too.**

### Games
- **Family Party: 90 Great Games and Family Party: Fitness Fun** should no longer stop at a black screen with no controllers. We don't have these games, so please tell us if they start.

### RiftWii channel
- The channel installer tries d2x v11 before older versions, and tries the next one if the first refuses. That should fix the "ES would not encrypt the channel's key" error.

## What to test

1. Turn on Save states for a GameCube game. Save, play on for a minute, then go back. Turn the Wii off and try going back again.
2. Move around the menu with only the D-pad. Is there a button you can't reach?
3. Play archery in Wii Sports Resort with someone in RiftPlay.
4. If you have a Windows or Mac share, start a game from it.

If something doesn't work, send a problem report (Settings > Help > Send a problem report).

## Known issues

### RiftPlay
- Every console needs {{VERSION}} or newer. Older ones are turned away when they join.
- A connection that changes before the game has started still ends the start.
- In Mario Strikers Charged, a Classic Controller hasn't been tried, and with a cheat that changes how the game reads its controllers, each console only sees its own buttons.
- Wii Sports and Wii Party can stay on a black screen as they start. We fixed one cause in 2612-1675, but there may be another one. RiftWii saves what we need to know.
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
- Some apps come as RAR, 7z or tar files. The store shows them, but you have to unpack them on a computer.

### GameCube save states
- A state only loads in the RiftWii version that made it. After an update, old states are refused, so keep saving in the game too.
- There are no save states in RiftPlay, LAN play, Triforce games and homebrew, or when the game uses a real memory card.
- Star Fox Adventures and a few other games wait 1.5 seconds before each save or load.
- Games with two discs haven't been tried.

### Everything else
- On a Wii U, a RiftPlay guest or watcher keeps their own console's picture shape, even when the host plays in 4:3.
- The GameCube games Def Jam: Fight for NY and Sonic Riders crashed at the start for one player, and Cars for another. We don't know why yet, so reports help.
- Each d2x cIOS that can't see a USB drive waits 20 seconds before the next one is tried. Picking the one that works in Settings skips the wait.
- GameCube LAN games have been tried mostly in Dolphin.
- Games on a network share have been tried with a Linux share and a Mac, in Dolphin. A Windows PC and a real Wii haven't been tried yet. They can't use mod packs yet, and GameCube games on a share can't start yet.
- DLC is read from the SD card only. A pack on a USB drive or from a network server can't bring DLC yet.
- New Super Mario Bros. Wii (newer discs) can hang at the first screen with Sideways Wii Remote picked and a Classic Controller connected at start.
- Super Monkey Ball: Banana Blitz and WarioWare: Smooth Moves don't work with Controllers act as yet.
- For some players, the GameCube crash screen doesn't go back to RiftWii on A or HOME, and the console has to be turned off. A photo of the screen helps.
- Super Smash Bros. Brawl's Reset still loses the GameCube adapter on an SD card over 2 GB.
- Phantasy Star Online Episode I & II Plus doesn't start yet without patches.
- The Wii U GamePad works in the menu only when RiftWii runs as a Wii VC inject, and never in games.
- Japanese and Korean players can search Settings only by the English words each setting carries, because the search keyboard has a to z.
