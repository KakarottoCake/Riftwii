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
**RiftWii {{VERSION}}.** The 3D covers view turns your games on a big wheel, and the disc drive gets a 3D case of its own. Under the hood, RiftWii takes less memory and its download is smaller, which leaves room for what comes next. Every RiftWii offers this update by itself (Settings > Online > Check for updates).

![The 3D covers wheel on Home]({{SCREENSHOTS}}2612-495-wheel.png)

## What changed

### Home
- **3D covers turn on a big wheel.** The picked game stands largest at the top and grows a little when you pick it. The others get smaller and lean as they go down the wheel's sides, each with its reflection. A small library (10 games or fewer) lies in one row instead of going round. A game without a 3D cover shows its flat cover in the wheel (#744).
- **The disc drive has a 3D case of its own** in that view: a plain white case with a disc, drawn for RiftWii. A theme can bring its own (`disc_case3d.png`).

### Memory and download
- **RiftWii takes less memory.** The translations, the credits and the 40 built-in USB controller layouts are packed tighter and unpacked only when they're needed, and the controller button pictures take less room. That frees memory for the menu now and for new features later (#745, #746).
- **The download and the update are smaller** (about 140 KB less), because the menu's six translations no longer each carry their own copy of the English text.
- **Reading the Wii's own files is fixed on a real Wii.** A read whose size wasn't a multiple of 32 bytes could wipe a few bytes right after it in RiftWii's memory. Dolphin doesn't show this, only a console does. Thanks to quatric for finding it (#745).
- **A USB controller's built-in layout is tried again** if memory ran short the first time, instead of leaving that controller unmapped until you unplug it.

## What to test

1. **Start RiftWii on a real Wii or Wii U**, from the Homebrew Channel and from the RiftWii channel, and check the menu comes up. The memory changes have been checked in Dolphin, which doesn't behave exactly like a console at start-up.
2. **3D covers** (Settings > Home layout): scroll through your library, and check the picked game, the edges of the screen and the disc drive's case look right.
3. **A USB controller with no file on the SD card** (one of the built-in ones): check it works in a game.
4. **Anything that doesn't work: send a problem report** (Settings > Help > Send a problem report).

## Known issues

- **The memory changes, the 3D covers wheel and Start at power-on** have been tried in Dolphin only, not on a real Wii or Wii U yet.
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
