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

**RiftWii {{VERSION}}.** RiftWii can now start when you turn the Wii on, if you have Priiloader. Zelda: Master Quest on GameCube saves again, Mario Kart: Double Dash!! can be left again, and a USB drive that never answers no longer holds up the game list. Every RiftWii offers this update by itself (Settings > Online > Check for updates).

![Settings > Help > Start at power-on]({{SCREENSHOTS}}2612-474-poweron.png)

## What changed

### Start at power-on
- **RiftWii can start when the Wii turns on.** On a Wii with Priiloader, Settings > Help has a new **Start at power-on** switch. Turn it on and Priiloader starts RiftWii every time you power on. Priiloader gets the RiftWii channel's small starter, not a copy of RiftWii, so it always loads the RiftWii on your SD card or USB drive and updates apply right away. Whatever Priiloader started before is kept in `sd:/riftwii/priiloader` and put back when you turn the switch off. Tried in Dolphin with a copy of a real Wii U's Wii mode and Priiloader, not yet on a console (#737).

### GameCube
- **The Legend of Zelda: Ocarina of Time / Master Quest (USA) saves again, and its file-select music plays.** The bonus disc's game calls itself the Japanese version inside, so RiftWii set it up for Japanese text. The game then took the memory card for a Japanese one, said it was corrupted and couldn't format it either. Its music was missing because it kept checking the card. RiftWii now goes by the disc's own region. The memory card file itself was never damaged (#743).
- **Mario Kart: Double Dash!! can be left again** with the leave buttons (hold HOME and MINUS together on a Wii Remote, L+R+Z+Start on a GameCube controller). The game checks its memory card about 30 times a second, and RiftWii counted every check as the card being busy, so it waited forever to write the card back. Now only real saves count (#741).

### USB drives
- **A USB drive that never gets ready no longer holds up Home for over a minute.** RiftWii now really gives up after 10 seconds. It then says the drive was found but couldn't be read, and suggests another USB enclosure (the case or adapter the drive sits in), instead of saying no drive is there. `session.log` now records what the drive answered, which helps us with enclosures that don't work yet (#742).

### Controllers and network games
- **Player numbers opens again after a Wii Remote was unpaired.** A tester's Wii U went from 8 paired remotes to 7, and from then on the screen refused to open. It now just frees that player's slot.
- **Network games keep their connection with the GameCube adapter on.** Starting a game from a network share with the GameCube adapter setting on could cut the game's own connection, so it stopped at "An error has occurred".

## What to test

1. **Start at power-on** on a Wii or Wii U with Priiloader: turn it on, power the Wii off and on, and check RiftWii starts. Then turn it off and check Priiloader starts what it did before.
2. **Zelda: Ocarina of Time / Master Quest (GameCube)**: load your save, save again, restart and load it.
3. **Mario Kart: Double Dash!!**: leave the game with HOME and MINUS, and check your save is still there next time.
4. **A USB drive that didn't show up before**: send a problem report even if it still doesn't work.
5. **Anything that doesn't work: send a problem report** (Settings > Help > Send a problem report).

## Known issues

- **Start at power-on and the USB drive change** have been tried in Dolphin only, not on a real Wii or Wii U yet.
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
