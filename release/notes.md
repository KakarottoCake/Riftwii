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
RiftWii {{VERSION}} brings save states to Wii games. Mario Sports Mix and Wii Party play better in RiftPlay, and both Family Party games start now. RiftWii offers this update by itself, or you can get it from Settings > Online > Check for updates.

![Save states in a Wii game's Options]({{SCREENSHOTS}}2701-2-wii-save-states.png)

![The bar after saving in New Super Mario Bros. Wii]({{SCREENSHOTS}}2701-2-wii-save-bar.png)

## What changed

### Wii save states
- **You can save many Wii games at any moment and go back to it later**, even after turning the Wii off. Turn on **Save states** in the game's Options first. It's new and experimental, so it's off by default.
- **To save, hold - and + with Down for one second. To go back, hold - and + with Up.**
- The game stops for a moment and shows a bar. Green means it worked. Red means it didn't, and the game goes on as it was.
- There's one state per game, and it takes 80 MB on the SD card.
- Games with an online mode, and games RiftWii doesn't know, don't have the option. It also can't be used in RiftPlay or together with cheats.

### RiftPlay
- **Mario Sports Mix's "Advanced How to Play Basketball" no longer stops for five seconds again and again.** That was with the American disc. Two players also saw a black screen there. We never saw that ourselves, so please tell us if it's gone.
- **Poserobics in Wii Party stays in step.** That's the minigame where one player leads a step routine and the others copy it.
- If Mario Sports Mix, Wii Sports, Wii Party or London 2012 stands still, RiftWii saves more about why, and your problem report includes it.
- Everyone in the room needs this version.

### Games
- **Family Party: 90 Great Games Party Pack and Family Party: Fitness Fun start now** instead of staying on a black screen.
- **On a Wii U with the ProMote plugin, a Pro Controller works in GameCube games.** The guide also explains how to use the GamePad with ProMote or PadMote. Problem reports include their logs.

### Menu
- **Home no longer stands still for up to a minute** when you have a lot of emulator games.
- Left and Right choose between a question's two buttons again.
- Round buttons light up with a round ring.

## What to test

1. Turn on Save states for a Wii game. Save, play on for a minute, then go back. Turn the Wii off and try going back again. Which game was it?
2. Play Mario Sports Mix with someone in RiftPlay, and open the advanced basketball tutorial.
3. Start one of the Family Party games.
4. Play Poserobics in Wii Party with someone in RiftPlay.

If something doesn't work, send a problem report (Settings > Help > Send a problem report).

## Known issues

### RiftPlay
- Every console needs {{VERSION}} or newer. Older ones are turned away when they join.
- A connection that changes before the game has started still ends the start.
- In Mario Strikers Charged, a Classic Controller hasn't been tried, and with a cheat that changes how the game reads its controllers, each console only sees its own buttons.
- Wii Sports and Wii Party can stay on a black screen as they start. We fixed one cause in 2612-1675, but there may be another one. RiftWii saves what we need to know.
- London 2012 freezes on the ESRB page at the start on some real Wiis. We haven't found out why yet, and RiftWii saves what we need to know. Its opening movie also runs slightly apart on the consoles.
- In Mario Sports Mix, two players saw a black screen in the "Advanced How to Play Basketball" tutorial. We fixed the long stops there but never saw the black screen ourselves. The European disc still has the stops.
- Wii Sports Resort can show each console a different match (other teammates and another crowd) without RiftPlay noticing.
- Mario & Sonic at the Olympic Winter Games loads very slowly and goes out of step during a race.
- Wii Party went out of step in Delivery Duel, the scooter minigame, for one pair of players. We haven't found out why yet.
- Mario Super Sluggers can still split when nothing arrives from the other console for 15 seconds. Reports from both consoles help us find why.
- Going back to the Wii Menu during a game can leave some real consoles on a black screen. Hold POWER to turn the Wii off.
- New Super Mario Bros. Wii went out of step in World 1-4 for one pair of players, and we haven't found out why yet.
- Mario Party 9 went out of step after 5 to 20 minutes in an older test build. It hasn't since, but no whole board was played again.
- Super Mario Galaxy 2, Excite Truck, F-Zero GX, Kirby Air Ride, Mario Power Tennis and Super Monkey Ball 2 have trouble or were barely tried.

### Rift Store
- "Without a Wii Remote" is empty for now. We're adding which controllers each app works with again.
- Some apps come as RAR, 7z or tar files. The store shows them, but you have to unpack them on a computer.

### Wii save states
- They're new, so keep saving in the game too. If you save in the game after going back to an older state, you replace your newer progress.
- A state only loads in the RiftWii version that made it, and with the same mods and options.
- Sometimes the game doesn't pause long enough to save or load, and on some screens it never does, like "Select Players" in New Super Mario Bros. Wii. RiftWii then gives up after four seconds with a red bar, and the game goes on. Try again a moment later or on another screen.
- Some games don't have the option: games with an online mode, WiiWare and Virtual Console, and games from a network share. Games that read the SD card themselves, and a few others, can't save: RiftWii shows a red bar or nothing at all then, and a problem report tells us why.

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
- The Wii U GamePad's buttons need the ProMote or PadMote plugin for Aroma. Without one, they only work in the menu of a Wii VC inject. We haven't tried the GamePad in games ourselves yet.
- Japanese and Korean players can search Settings only by the English words each setting carries, because the search keyboard has a to z.
