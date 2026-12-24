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
**Merry Christmas, everyone! RiftPlay is my gift to you.** RiftWii {{VERSION}} lets you play Wii and GameCube games online with your friends, each on your own Wii, even games that never had online play. Every RiftWii offers this update by itself (Settings > Online > Check for updates).

![Three games on two consoles at once, showing the same picture]({{SCREENSHOTS}}riftplay-side-by-side.png)

## RiftPlay

Open a game, pick **RiftPlay**, host a room and give your friends its code. That's it: no port forwarding, no PC, no extra app. Everyone runs their own copy of the game, and RiftWii only sends what the players press.

- **Up to four consoles in a room**, each with its own screen, and others can watch.
- **At home or across the world.** Rooms on your home network show up by themselves; for friends elsewhere there's a room code. What the consoles send each other is encrypted.
- **Wii Remote motion, pointer and MotionPlus all work**, and so do GameCube controllers in GameCube games.
- **Everyone plays on the host's save.** Your own save isn't touched, and afterwards you can keep the host's save or delete it. The host's Miis, language and TV shape are shared too.
- **Works with mods**, as long as everyone has the same ones. The room checks that, and says what differs.

| | |
| --- | --- |
| ![Pick RiftPlay on a game's page]({{SCREENSHOTS}}riftplay-game-page.png)<br>Pick RiftPlay on a game's page | ![Host, join or watch]({{SCREENSHOTS}}riftplay-start.png)<br>Host, join or watch |
| ![Your room and its code]({{SCREENSHOTS}}riftplay-host.png)<br>Your room and its code | ![A friend types the code]({{SCREENSHOTS}}riftplay-type-code.png)<br>A friend types the code |
| ![Rooms at home show up by themselves]({{SCREENSHOTS}}riftplay-join.png)<br>Rooms at home show up by themselves | ![Four players on two Wiis]({{SCREENSHOTS}}riftplay-room.png)<br>Four players on two Wiis |
| ![Others can watch]({{SCREENSHOTS}}riftplay-watch.png)<br>Others can watch | ![Everyone sees which controller is theirs]({{SCREENSHOTS}}riftplay-ready.png)<br>Everyone sees which controller is theirs |
| ![Keep or delete the host's save]({{SCREENSHOTS}}riftplay-keep-save.png)<br>Afterwards, keep the host's save or delete it |  |

**Games that stayed in step in our tests** (★ = also played on real consoles; the others were tried in emulators only):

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

**Every other game is untested, so please try yours!** Tell us if it works. If it doesn't, send a problem report from every console in the room (Settings > Help > Send a problem report), and we'll work on supporting it. [How to use RiftPlay](https://github.com/KakarottoCake/Riftwii/blob/main/docs/RIFTPLAY.md)

Mario Kart Wii, Super Smash Bros. Brawl and Melee aren't in RiftPlay, because they have online play of their own.

**Do you make videos?** If you've been thinking about showing RiftWii on YouTube, now is the time. Grab a friend and play something online that never could be. Come say hi on the [Discord](https://discord.gg/gGsTdjjQaK) if you need a hand or a second player.

## What else changed

### Online
- **GameCube LAN games over the internet, with a room code.** Games with a LAN mode, such as Mario Kart: Double Dash!!, Kirby Air Ride and 1080° Avalanche, can link up with friends far away without port forwarding. The host can also make the room public.

### Mods and cheats
- **Cheats work together with mods** such as Newer Super Mario Bros. Wii.
- **Controls packs:** a small text file gives a game its own button layout, with its own motion and gestures, for GameCube, USB and Classic Controllers.
- **A mod made for another region's version of your game** now says so, instead of just not starting.
- **Project M 3.6** gets past its opening screen again.
- **RiiFS packs** whose settings file has missing or curly quotation marks now load.
- **A cheat file in sd:/codes** no longer makes a game look modded.
- **The Mods page keeps its width** when you turn a mod on.

### Controllers
- **The Wii U Pro Controller works in Project+, Super Smash Bros. REX and Project M.**
- **A GameCube controller's L and R** react to a lighter press when it plays as a Wii controller.
- **A USB controller's own HOME button** opens the HOME Menu in every game.
- **Excite Truck and other early Wii games** now open their HOME Menu from a GameCube or USB controller, instead of leaving the game or freezing.

### GameCube games
- **More memory for GameCube games**: about 74 to 90 KB of their 24 MB back.
- **Battle for Bikini Bottom DELUXE** no longer crashes at a new game's first cutscene, and **Bink movies** play at normal speed.

### Menu and drives
- **RiftWii starts faster.** The menu shows up sooner, games are found sooner, and it's quicker again after playing a channel from the SD card.
- **No USB drive? Turn the search off** in Settings > Drives > Games on a USB drive, and RiftWii doesn't wait for one.
- **USB drives that need a moment** no longer fail with "d2x sees no USB drive".
- **A new RiftWii channel (version 17)** starts RiftWii sooner from the Wii Menu. Everyone with an older one is asked once, and can say Not now.
- **A only presses the button that is lit**, also when the pointer just left the screen.
- **Problem reports** have more places to go to, so long ones get through.
- **New apps in the Rift Store**, which now gets app updates every day.

## What to test

1. **RiftPlay with any game you own**, above all one that isn't in the list. Everyone needs this version.
2. **RiftPlay on real consoles**: the games without a star in the list.
3. **GameCube LAN games with a room code** (the game's Options > LAN play).
4. **GameCube games you already play**: their memory changed a lot in this release, so tell us if one stopped working.
5. **Anything that doesn't work: send a problem report** (Settings > Help > Send a problem report).

## Known issues

- **RiftPlay needs the same RiftWii version on every console.** Older test builds can't connect to this one.
- **RiftPlay: going back to the Wii Menu** during a game can leave some real consoles on a black screen. Hold POWER to turn the Wii off.
- **RiftPlay: New Super Mario Bros. Wii** went out of step in World 1-4 for one pair of players, and we haven't found out why yet. **Mario Party 9** did after 5 to 20 minutes in an older test build; it hasn't since, but no whole board was played again.
- **RiftPlay: these games have trouble** or were barely tried: Super Mario Galaxy 2, Excite Truck, F-Zero GX, Kirby Air Ride, Mario Power Tennis and Super Monkey Ball 2.
- **GameCube LAN games** have been tried mostly in Dolphin.
- **Windows 11 Pro shares need a PowerShell step** until RiftWii supports signed connections: `Set-SmbServerConfiguration -RequireSecuritySignature $false`, once, as administrator.
- **Network games have only been tried with a Linux share and in Dolphin** so far, not with a Windows PC or on a real Wii.
- **Network games:** no mod packs yet, and GameCube games on a share can't start yet.
- **DLC is read from the SD card only.** A pack on a USB drive or from a network server can't bring DLC yet.
- **New Super Mario Bros. Wii (newer discs)** can hang at the first screen with Sideways Wii Remote picked and a Classic Controller connected at start.
- **Super Monkey Ball: Banana Blitz and WarioWare: Smooth Moves** don't work with Controllers act as yet.
- **The GameCube crash screen doesn't go back to RiftWii** on A or HOME for some players; the console has to be turned off. A photo of the screen helps.
- **Super Smash Bros. Brawl's Reset** still loses the GameCube adapter on an SD card over 2 GB.
- **Phantasy Star Online Episode I & II Plus** doesn't start yet without patches.
- **The Wii U GamePad** works in the menu only when RiftWii runs as a Wii VC inject, and never in games.
- **Japanese and Korean players** can search Settings only by the English words each setting carries: the search keyboard has a to z.
