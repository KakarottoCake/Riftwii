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
Merry Christmas, everyone! RiftPlay is my gift to you. RiftWii {{VERSION}} lets you play Wii and GameCube games online with your friends, each on your own Wii, including games that never had online play. RiftWii offers this update by itself, or you can get it from Settings > Online > Check for updates.

![Three games on two consoles at once, showing the same picture]({{SCREENSHOTS}}riftplay-side-by-side.png)

## RiftPlay

Open a game, pick **RiftPlay**, host a room and give your friends its code. You don't need port forwarding, a PC or an extra app. Everyone runs their own copy of the game, and RiftWii only sends what the players press.

- Up to four consoles can play in a room, each with its own screen, and others can watch.
- Rooms on your home network show up by themselves. Friends elsewhere join with a room code. What the consoles send each other is encrypted.
- Wii Remote motion, the pointer and MotionPlus all work, and so do GameCube controllers in GameCube games.
- Everyone plays on the host's save. Your own save isn't touched, and afterwards you can keep the host's save or delete it. The host's Miis, language and TV shape are shared too.
- Mods work as long as everyone has the same ones. The room checks that and says what differs.

| | |
| --- | --- |
| ![Pick RiftPlay on a game's page]({{SCREENSHOTS}}riftplay-game-page.png)<br>Pick RiftPlay on a game's page | ![Host, join or watch]({{SCREENSHOTS}}riftplay-start.png)<br>Host, join or watch |
| ![Your room and its code]({{SCREENSHOTS}}riftplay-host.png)<br>Your room and its code | ![A friend types the code]({{SCREENSHOTS}}riftplay-type-code.png)<br>A friend types the code |
| ![Rooms at home show up by themselves]({{SCREENSHOTS}}riftplay-join.png)<br>Rooms at home show up by themselves | ![Four players on two Wiis]({{SCREENSHOTS}}riftplay-room.png)<br>Four players on two Wiis |
| ![Others can watch]({{SCREENSHOTS}}riftplay-watch.png)<br>Others can watch | ![Everyone sees which controller is theirs]({{SCREENSHOTS}}riftplay-ready.png)<br>Everyone sees which controller is theirs |
| ![Keep or delete the host's save]({{SCREENSHOTS}}riftplay-keep-save.png)<br>Afterwards, keep the host's save or delete it |  |

**Games that stayed in step in our tests** (★ means it was also played on real consoles. The others were tried in emulators only.)

| Wii | GameCube |
| --- | --- |
| New Super Mario Bros. Wii ★ | Mario Party 4 |
| Newer Super Mario Bros. Wii ★ | Mario Party 6 ★ |
| Wii Sports ★ | Mario Party 7 |
| Wii Sports Resort ★ | Mario Kart: Double Dash!! |
| Wii Play | Soulcalibur II |
| Wii Play: Motion | |
| Wii Party | |
| Mario Party 8 | |
| Mario Party 9 | |
| Donkey Kong Country Returns | |
| Mario Super Sluggers | |
| Kirby's Epic Yarn | |
| Fortune Street | |
| Dragon Ball Z: Budokai Tenkaichi 3 | |

**Started fine, but not played far yet:** Mario Party 5, Super Mario Strikers, Luigi's Mansion, The Wind Waker and Resident Evil 4.

**Every other game is untested, so please try yours** and tell us if it works. If it doesn't, send a problem report from every console in the room (Settings > Help > Send a problem report), and we'll work on supporting it. [How to use RiftPlay](https://github.com/KakarottoCake/Riftwii/blob/main/docs/RIFTPLAY.md)

Mario Kart Wii, Super Smash Bros. Brawl and Melee aren't in RiftPlay, because they have online play of their own.

If you make videos and have been thinking about showing RiftWii on YouTube, now is the time. Grab a friend and play something online that never had online play. Come say hi on the [Discord](https://discord.gg/gGsTdjjQaK) if you need a hand or a second player.

## What else changed

### Online
- GameCube games with a LAN mode, such as Mario Kart: Double Dash!!, Kirby Air Ride and 1080° Avalanche, can link up over the internet with a room code, without port forwarding. The host can also make the room public.

### Mods and cheats
- Cheats work together with mods such as Newer Super Mario Bros. Wii.
- A controls pack, which is a small text file, gives a game its own button layout, motion and gestures for GameCube, USB and Classic Controllers.
- RiftWii now tells you when a mod was made for another region's version of your game. Before, the mod just didn't start.
- Project M 3.6 gets past its opening screen again.
- RiiFS packs whose settings file has missing or curly quotation marks now load.
- A cheat file in sd:/codes no longer makes a game look modded.
- The Mods page keeps its width when you turn a mod on.

### Controllers
- The Wii U Pro Controller works in Project+, Super Smash Bros. REX and Project M.
- A GameCube controller's L and R react to a lighter press when it plays as a Wii controller.
- A USB controller's own HOME button opens the HOME Menu in every game.
- Excite Truck and other early Wii games now open their HOME Menu from a GameCube or USB controller. They used to leave the game or freeze.

### GameCube games
- GameCube games get about 74 to 90 KB of their 24 MB of memory back.
- Battle for Bikini Bottom DELUXE no longer crashes at a new game's first cutscene.
- Bink movies play at normal speed.

### Menu and drives
- The menu shows up sooner, games are found sooner, and RiftWii comes back faster after you play a channel from the SD card.
- If you don't use a USB drive, you can turn the search off in Settings > Drives > Games on a USB drive, and RiftWii won't wait for one.
- USB drives that need a moment no longer fail with "d2x sees no USB drive".
- A new RiftWii channel (version 17) starts RiftWii sooner from the Wii Menu. If you have an older one, RiftWii asks once whether to update it, and you can say Not now.
- A only presses the button that is lit, also when the pointer just left the screen.
- Problem reports have more places to go to, so long ones get through.
- The Rift Store has new apps and now gets app updates every day.

## What to test

1. Any game you own in RiftPlay, above all one that isn't in the list. Everyone needs this version.
2. The games without a star in the list, on real consoles.
3. GameCube LAN games with a room code (the game's Options > LAN play).
4. GameCube games you already play. Their memory changed a lot in this release, so tell us if one stopped working.

If something doesn't work, send a problem report (Settings > Help > Send a problem report).

## Known issues

### RiftPlay
- Every console needs the same RiftWii version. Older test builds can't connect to this one.
- Going back to the Wii Menu during a game can leave some real consoles on a black screen. Hold POWER to turn the Wii off.
- New Super Mario Bros. Wii went out of step in World 1-4 for one pair of players, and we haven't found out why yet.
- Mario Party 9 went out of step after 5 to 20 minutes in an older test build. It hasn't since, but no whole board was played again.
- Super Mario Galaxy 2, Excite Truck, F-Zero GX, Kirby Air Ride, Mario Power Tennis and Super Monkey Ball 2 have trouble or were barely tried.

### Everything else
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
