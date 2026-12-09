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

**RiftWii {{VERSION}}.** You can now choose which Wii Remote is Player 1 to 4, pick which cheat file a game uses and edit a cheat's code right on the Wii. A game that restarts itself shows a proper launch screen, and GameCube games stop asking about progressive scan. Every RiftWii offers this update by itself (Settings > Online > Check for updates).

![The Player numbers screen, opened from the HOME Menu's battery bar]({{SCREENSHOTS}}2612-457-players.png)

![A game's Cheats page with the Cheat file row]({{SCREENSHOTS}}2612-457-cheatfile.png)

![Edit code: a cheat's lines, ready to change]({{SCREENSHOTS}}2612-457-editcode.png)

![What's new in this release]({{SCREENSHOTS}}2612-457-whatsnew.png)

## What changed

### Controllers
- **Choose which Wii Remote is Player 1 to 4.** In RiftWii, press HOME and pick the battery bar at the bottom. Choose **Assign** on a player's card, then press a button on the Wii Remote that should be that player. RiftWii writes the order to the Wii's own controller list when you start a game, so the game hands out the same numbers. Thanks Awesome-guyy for the idea (#708).
- **A GameCube controller no longer counts as two players** when it plays as a Wii controller (Controllers act as: Classic Controller, Wii Remote + Nunchuk, Sideways or Pointing). Mario Kart Wii saw both the stand-in Wii Remote and the GameCube controller itself. Now it's one person, one player.
- **In a game's HOME Menu, every GameCube controller moves its hand with the control stick**, the same stick as whoever opened the menu. Before, the other players' hands moved only with the C-stick.
- **A rare HOME Menu mix-up is gone:** about once every 70 seconds, a game could briefly think its HOME Menu had just been open, which could disturb a Classic Controller or a loading screen for a moment.
- Thanks to grantendo for the controller work.

### Cheats
- **Pick which cheat file a game uses.** If a game has more than one cheat file (RiftWii's own in `sd:/riftwii/cheats`, or one of yours in `sd:/txtcodes` or `sd:/codes`, on the SD card or a USB drive), its Cheats page has a **Cheat file** row to choose. Each file keeps its own ticks. If the chosen file goes missing (a USB drive unplugged), RiftWii uses another one meanwhile and goes back to yours when it's there again.
- **Edit a cheat's code on the Wii.** Every cheat has an **Edit code** row: pick a line, change its digits on the keypad and choose **Save**. Only the digits you changed are written; the rest of the file, notes included, stays exactly as it was (#663).

### Starting games
- **A game that restarts itself shows a launch screen.** A GameCube game that switches to another program (like a bonus disc's menu) and a Wii game's own Reset now show "Starting" with the game's name, in your theme's colours, instead of a black screen of text. With a GameCube controller plugged in, press a button on it to see the log (#453).
- **GameCube games no longer ask "Display in progressive scan mode?"** With 480p on, the game starts and RiftWii shows it in 480p. With 480p off, a Wii on component cables doesn't ask about a picture you turned off (#654).
- **CTGP-R on a Wii U with the GameCube adapter:** started natively, it no longer freezes on its splash screen when the adapter setting is On or Automatic (#716). This only happens on a Wii U, so it hasn't been tried in Dolphin.

## What to test

1. **Player numbers** on a real Wii: assign the Wii Remotes in a different order, start a game with several players, and check the game gives each the number you picked.
2. **A cheat file of your own** in `sd:/txtcodes` or `sd:/codes`: pick it on the Cheats page, turn on a cheat, play.
3. **Edit code** on a cheat, then play with it on.
4. **A GameCube game with 480p on and off**: it should start without the progressive scan question.
5. **CTGP-R from USB on a Wii U** with the GameCube adapter plugged in.
6. **Anything that doesn't work: send a problem report** (Settings > Help > Send a problem report).

## Known issues

- **Player numbers** have been tried in Dolphin only: the order a game hands out on a real Wii hasn't been checked yet.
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