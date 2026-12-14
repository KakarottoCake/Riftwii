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
**RiftWii {{VERSION}}.** The menu no longer runs out of memory when it's left open for a long time with a big game library, and USB controllers play as Classic Controllers on Default. Every RiftWii offers this update by itself (Settings > Online > Check for updates).

![What's new in this release]({{SCREENSHOTS}}2612-629-whats-new.png)

## What changed

### Memory
- **The menu no longer runs out of memory in a long session.** A player with 138 games turned on the Wii Menu sounds, and the next game scan ran the menu out of memory and restarted it. Memory the menu frees can now be used again; before, it only ever filled up.
- **Screens give their memory back when you leave them**: the theme browser (also right after installing a theme), RiiTag, screenshots once saved, rating badges, homebrew icons, mod pictures and the save list. Menu music, MP3 music, the Wii Menu sounds and music and the theme's sounds give theirs back when you turn them off.
- **Wii Menu sounds or music turned on when memory is short wait for the next start**, with a note under the setting saying so, instead of taking the memory the menu needs for its game list.
- **Problem reports say what is using the menu's memory**, biggest first, so the next "ran out of memory" report shows what filled it.

### Controllers
- **On Default, USB controllers play as Classic Controllers**, and the GameCube adapter's controllers stay GameCube controllers. A USB pad beside the adapter's controller is Wii Remote 1. Not for New Super Mario Bros. Wii or code builds.
- **Screenshots work from GameCube, USB and Classic Controllers** playing as Wii controllers (Controllers act as), not only from a real Wii Remote.
- **A Wii U Pro Controller no longer keeps disconnecting in games that look for a Wii MotionPlus**, such as Pro Evolution Soccer 2013. A tester confirmed it on a Wii U.

### Home and USB drives
- **Bookshelf boxes stay put** for games with a USB Loader GX or WiiFlow cover on the card, instead of turning into plain cases after a few seconds. The other loader's cover is still used for games with no box.
- **A game on a USB drive with 4 KB sectors now stops with a clear message** instead of starting and reading wrong. Wii discs in a USB DVD drive aren't affected.
- **Problem reports for USB games show more**: RiftWii also reads the end of the game file before it starts and logs how long that took.

## What to test

1. **Leave RiftWii open for a while with a big library**: scroll, switch views, open the theme browser and Settings, turn the Wii Menu sounds and music on and off. The menu shouldn't restart. These memory changes have been tried in emulators only.
2. **A USB controller on Default** (Settings > Controllers > Controllers act as), alone and beside a GameCube controller on the adapter, in Mario Kart Wii or another game with Classic Controller support.
3. **Screenshots in a Wii game** from a GameCube or USB controller: hold L and R, then press Down.
4. **The Bookshelf theme** with covers from USB Loader GX or WiiFlow on the card.
5. **Anything that doesn't work: send a problem report** (Settings > Help > Send a problem report).

## Known issues

- **The memory changes (this release's and the last two), the All games page, the 3D covers wheel, Start at power-on and USB controllers as Classic Controllers on Default** have been tried in emulators only, not on a real Wii or Wii U yet.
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
